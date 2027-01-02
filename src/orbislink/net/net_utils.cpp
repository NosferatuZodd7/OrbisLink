// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/net/net_utils.h"

#include "orbislink/common/log.h"
#include "orbislink/net/console_locator.h"
#include "orbislink/net/socket_compat.h"

#ifdef __APPLE__
#	include <net/if_dl.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

namespace orbislink {

namespace {

// On Windows the first argument of select() is ignored and SOCKET is a
// 64-bit integer, so it is not converted to int.
inline int selectNfds(socket_t sock)
{
#ifdef _WIN32
	(void)sock;
	return 0;
#else
	return static_cast<int>(sock) + 1;
#endif
}

std::string ipv4ToString(uint32_t networkOrder)
{
	char buf[INET_ADDRSTRLEN] = { 0 };
	struct in_addr addr {};
	addr.s_addr = networkOrder;
	inet_ntop(AF_INET, &addr, buf, sizeof(buf));
	return buf;
}

} // namespace

std::vector<LocalInterface> localInterfaces()
{
	initSocketsOnce();
	std::vector<LocalInterface> result;

#ifdef _WIN32
	ULONG size = 16 * 1024;
	std::vector<uint8_t> buffer(size);
	ULONG ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST
			| GAA_FLAG_SKIP_DNS_SERVER,
		nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data()), &size);
	if(ret == ERROR_BUFFER_OVERFLOW)
	{
		buffer.resize(size);
		ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST
				| GAA_FLAG_SKIP_DNS_SERVER,
			nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data()), &size);
	}
	if(ret != NO_ERROR)
		return result;

	for(auto *adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data()); adapter;
		adapter = adapter->Next)
	{
		if(adapter->OperStatus != IfOperStatusUp)
			continue;
		for(auto *unicast = adapter->FirstUnicastAddress; unicast; unicast = unicast->Next)
		{
			if(!unicast->Address.lpSockaddr || unicast->Address.lpSockaddr->sa_family != AF_INET)
				continue;
			// Still being checked against the network: nothing can listen on it yet.
			if(unicast->DadState == IpDadStateTentative)
				continue;
			auto *sin = reinterpret_cast<sockaddr_in *>(unicast->Address.lpSockaddr);
			LocalInterface iface;
			iface.name = adapter->AdapterName ? adapter->AdapterName : "";
			iface.address = ipv4ToString(sin->sin_addr.s_addr);
			const ULONG prefix = unicast->OnLinkPrefixLength;
			const uint32_t mask = prefix == 0 ? 0 : htonl(0xFFFFFFFFu << (32 - prefix));
			iface.netmask = ipv4ToString(mask);
			iface.loopback = adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK;
			iface.index = adapter->IfIndex;
			if(adapter->FriendlyName)
			{
				const int size = WideCharToMultiByte(CP_UTF8, 0, adapter->FriendlyName, -1, nullptr, 0, nullptr, nullptr);
				if(size > 1)
				{
					std::string label(static_cast<size_t>(size), '\0');
					WideCharToMultiByte(CP_UTF8, 0, adapter->FriendlyName, -1, label.data(), size, nullptr, nullptr);
					label.resize(static_cast<size_t>(size - 1));
					iface.label = label;
				}
			}
			result.push_back(iface);
		}
	}
#else
	struct ifaddrs *addresses = nullptr;
	if(getifaddrs(&addresses) != 0)
		return result;
	for(struct ifaddrs *it = addresses; it; it = it->ifa_next)
	{
		if(!it->ifa_addr || it->ifa_addr->sa_family != AF_INET)
			continue;
		if(!(it->ifa_flags & IFF_UP))
			continue;
		LocalInterface iface;
		iface.name = it->ifa_name ? it->ifa_name : "";
		iface.address = ipv4ToString(reinterpret_cast<sockaddr_in *>(it->ifa_addr)->sin_addr.s_addr);
		iface.netmask = it->ifa_netmask
			? ipv4ToString(reinterpret_cast<sockaddr_in *>(it->ifa_netmask)->sin_addr.s_addr)
			: "255.255.255.0";
		iface.loopback = (it->ifa_flags & IFF_LOOPBACK) != 0;
		iface.label = iface.name;
		result.push_back(iface);
	}
	freeifaddrs(addresses);
#endif
	return result;
}

LinkCounters linkCountersForConsole(const std::string &consoleIp)
{
	LinkCounters counters;
	LocalInterface chosen;
	bool found = false;
	for(const LocalInterface &iface : localInterfaces())
	{
		if(iface.loopback)
			continue;
		if(sameSubnet(iface.address, consoleIp, iface.netmask))
		{
			chosen = iface;
			found = true;
			break;
		}
	}
	if(!found)
		return counters;
	counters.name = chosen.label.empty() ? chosen.name : chosen.label;
#ifdef _WIN32
	MIB_IF_ROW2 row {};
	row.InterfaceIndex = chosen.index;
	if(chosen.index == 0 || GetIfEntry2(&row) != NO_ERROR)
		return counters;
	counters.received = row.InOctets;
	counters.sent = row.OutOctets;
	counters.ok = true;
#elif defined(__APPLE__)
	struct ifaddrs *addresses = nullptr;
	if(getifaddrs(&addresses) != 0)
		return counters;
	for(struct ifaddrs *it = addresses; it; it = it->ifa_next)
	{
		if(!it->ifa_addr || it->ifa_addr->sa_family != AF_LINK || !it->ifa_data || !it->ifa_name
			|| chosen.name != it->ifa_name)
			continue;
		const auto *data = static_cast<const struct if_data *>(it->ifa_data);
		counters.received = data->ifi_ibytes;
		counters.sent = data->ifi_obytes;
		counters.ok = true;
		break;
	}
	freeifaddrs(addresses);
#else
	// Linux: the kernel's own counters for the interface.
	auto readNumber = [](const std::string &path, uint64_t *out) {
		std::ifstream file(path);
		unsigned long long value = 0;
		if(!(file >> value))
			return false;
		*out = value;
		return true;
	};
	const std::string base = "/sys/class/net/" + chosen.name + "/statistics/";
	counters.ok = readNumber(base + "rx_bytes", &counters.received) && readNumber(base + "tx_bytes", &counters.sent);
#endif
	return counters;
}

bool parseIPv4(const std::string &text, uint32_t *outHostOrder)
{
	struct in_addr addr {};
	if(inet_pton(AF_INET, text.c_str(), &addr) != 1)
		return false;
	if(outHostOrder)
		*outHostOrder = ntohl(addr.s_addr);
	return true;
}

bool sameSubnet(const std::string &a, const std::string &b, const std::string &netmask)
{
	uint32_t ia = 0, ib = 0, im = 0;
	if(!parseIPv4(a, &ia) || !parseIPv4(b, &ib) || !parseIPv4(netmask, &im))
		return false;
	return (ia & im) == (ib & im);
}

ServeMove serveMove(const std::string &serving, const std::string &consoleIp, const std::vector<std::string> &offeredTo,
	const std::vector<LocalInterface> &interfaces)
{
	if(serving.empty())
		return ServeMove::Now;
	const std::string best = localAddressForConsole(consoleIp, interfaces);
	if(best.empty() || best == serving) // with no network at all it waits for one
		return ServeMove::Stay;
	bool there = false, reached = false;
	for(const LocalInterface &iface : interfaces)
	{
		if(iface.loopback)
			continue;
		const auto reaches = [&](const std::string &console) { return sameSubnet(best, console, iface.netmask); };
		reached = reached || (iface.address == best
			&& (offeredTo.empty() ? reaches(consoleIp) : std::any_of(offeredTo.begin(), offeredTo.end(), reaches)));
		if(iface.address != serving)
			continue;
		there = true;
		for(const std::string &console : offeredTo)
			if(sameSubnet(serving, console, iface.netmask))
				return ServeMove::Stay;
	}
	if(offeredTo.empty())
	{
		if(there)
			return ServeMove::WhenFree;
		// On the console's own network until a moment ago: a virtual one that is always there would be given to the next
		// install, and the console cannot reach it. Waited for, as it comes back.
		// shortcut: the mask of a network that is gone is not known; /24 is what homes have.
		return reached || !sameSubnet(serving, consoleIp, "255.255.255.0") ? ServeMove::Now : ServeMove::Stay;
	}
	return reached ? ServeMove::Now : ServeMove::Stay;
}

std::string localAddressForConsole(const std::string &consoleIp, const std::vector<LocalInterface> &interfaces)
{
	for(const auto &iface : interfaces)
	{
		if(iface.loopback)
			continue;
		if(!consoleIp.empty() && sameSubnet(iface.address, consoleIp, iface.netmask))
			return iface.address;
	}
	for(const auto &iface : interfaces)
	{
		if(!iface.loopback)
			return iface.address;
	}
	return std::string();
}

std::string followedAddress(const std::string &serving, const std::string &best, const std::string &consoleIp,
	const std::vector<LocalInterface> &interfaces)
{
	bool there = false;
	for(const LocalInterface &iface : interfaces)
	{
		if(iface.loopback)
			continue;
		if(iface.address == best && sameSubnet(best, consoleIp, iface.netmask))
			return best;
		there = there || iface.address == serving;
	}
	return there ? serving : std::string();
}

bool tcpProbe(const std::string &host, uint16_t port, int timeoutMs, std::string *banner)
{
	initSocketsOnce();
	if(banner)
		banner->clear();

	struct addrinfo hints {};
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	struct addrinfo *info = nullptr;
	const std::string portText = std::to_string(port);
	if(getaddrinfo(host.c_str(), portText.c_str(), &hints, &info) != 0 || !info)
		return false;

	bool connected = false;
	socket_t sock = ORBISLINK_INVALID_SOCKET;
	for(struct addrinfo *it = info; it && !connected; it = it->ai_next)
	{
		sock = socket(it->ai_family, it->ai_socktype, it->ai_protocol);
		if(sock == ORBISLINK_INVALID_SOCKET)
			continue;
		setSocketNonBlocking(sock, true);
		const int rc = connect(sock, it->ai_addr, static_cast<int>(it->ai_addrlen));
		// Refused on the spot (no route): Linux then calls it writable, with no error left to read.
#ifdef _WIN32
		const bool going = rc != 0 && WSAGetLastError() == WSAEWOULDBLOCK;
#else
		const bool going = rc != 0 && (errno == EINPROGRESS || errno == EINTR);
#endif
		if(rc == 0)
			connected = true;
		else if(going)
		{
			fd_set writeSet;
			FD_ZERO(&writeSet);
			FD_SET(sock, &writeSet);
			struct timeval tv {};
			tv.tv_sec = timeoutMs / 1000;
			tv.tv_usec = (timeoutMs % 1000) * 1000;
			const int ready = select(selectNfds(sock), nullptr, &writeSet, nullptr, &tv);
			if(ready > 0)
			{
				int soError = 0;
#ifdef _WIN32
				int len = sizeof(soError);
				getsockopt(sock, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&soError), &len);
#else
				socklen_t len = sizeof(soError);
				getsockopt(sock, SOL_SOCKET, SO_ERROR, &soError, &len);
#endif
				connected = soError == 0;
			}
		}
		if(!connected)
		{
			closeSocketHandle(sock);
			sock = ORBISLINK_INVALID_SOCKET;
		}
	}
	freeaddrinfo(info);

	if(connected && banner)
	{
		fd_set readSet;
		FD_ZERO(&readSet);
		FD_SET(sock, &readSet);
		struct timeval tv {};
		tv.tv_sec = timeoutMs / 1000;
		tv.tv_usec = (timeoutMs % 1000) * 1000;
		if(select(selectNfds(sock), &readSet, nullptr, nullptr, &tv) > 0)
		{
			char buffer[256] = { 0 };
			const int received = static_cast<int>(recv(sock, buffer, sizeof(buffer) - 1, 0));
			if(received > 0)
			{
				banner->assign(buffer, static_cast<size_t>(received));
				const size_t newline = banner->find_first_of("\r\n");
				if(newline != std::string::npos)
					banner->resize(newline);
			}
		}
	}

	if(sock != ORBISLINK_INVALID_SOCKET)
		closeSocketHandle(sock);
	return connected;
}

bool findFreePort(const std::string &bindAddress, uint16_t preferred, uint16_t *outPort,
	int maxAttempts)
{
	initSocketsOnce();
	for(int attempt = 0; attempt < maxAttempts; ++attempt)
	{
		const uint16_t port = static_cast<uint16_t>(preferred + attempt);
		if(port == 0)
			continue;
		socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
		if(sock == ORBISLINK_INVALID_SOCKET)
			return false;
		int reuse = 1;
		setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse),
			sizeof(reuse));
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(port);
		if(bindAddress.empty() || bindAddress == "0.0.0.0")
			addr.sin_addr.s_addr = htonl(INADDR_ANY);
		else if(inet_pton(AF_INET, bindAddress.c_str(), &addr.sin_addr) != 1)
		{
			closeSocketHandle(sock);
			return false;
		}
		const bool ok = bind(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) == 0;
		closeSocketHandle(sock);
		if(ok)
		{
			if(outPort)
				*outPort = port;
			return true;
		}
	}
	return false;
}

std::map<std::string, std::string> parseProcNetArp(const std::string &text)
{
	// IP address  HW type  Flags  HW address  Mask  Device — the first line
	// is that header. Flags 0x2 (ATF_COM): the address answered.
	std::map<std::string, std::string> table;
	std::istringstream lines(text);
	std::string line;
	std::getline(lines, line);
	while(std::getline(lines, line))
	{
		std::istringstream fields(line);
		std::string address, type, flags, hardware;
		if(!(fields >> address >> type >> flags >> hardware))
			continue;
		const unsigned long bits = std::strtoul(flags.c_str(), nullptr, 16);
		const std::string mac = normaliseHardwareId(hardware);
		if((bits & 0x2u) && !mac.empty())
			table[address] = mac;
	}
	return table;
}

std::map<std::string, std::string> neighbourMacs()
{
	std::map<std::string, std::string> table;
#ifdef _WIN32
	ULONG size = 0;
	if(GetIpNetTable(nullptr, &size, FALSE) != ERROR_INSUFFICIENT_BUFFER || size == 0)
		return table;
	std::vector<uint8_t> buffer(size);
	auto *rows = reinterpret_cast<MIB_IPNETTABLE *>(buffer.data());
	if(GetIpNetTable(rows, &size, FALSE) != NO_ERROR)
		return table;
	for(DWORD i = 0; i < rows->dwNumEntries; ++i)
	{
		const MIB_IPNETROW &row = rows->table[i];
		// 2 is an entry that never got an answer (MIB_IPNET_TYPE_INVALID).
		if(row.dwPhysAddrLen != 6 || row.dwType == 2)
			continue;
		char hex[13] = { 0 };
		for(int b = 0; b < 6; ++b)
			std::snprintf(hex + b * 2, 3, "%02X", static_cast<unsigned>(row.bPhysAddr[b]));
		const std::string mac = normaliseHardwareId(hex);
		if(!mac.empty())
			table[ipv4ToString(row.dwAddr)] = mac;
	}
#elif defined(__linux__)
	std::ifstream file("/proc/net/arp");
	if(file)
	{
		std::stringstream text;
		text << file.rdbuf();
		table = parseProcNetArp(text.str());
	}
#endif
	return table;
}

} // namespace orbislink
