// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/net/socket_compat.h"

#include <chrono>
#include <cstring>
#include <mutex>

namespace orbislink {

void initSocketsOnce()
{
#ifdef _WIN32
	static std::once_flag flag;
	std::call_once(flag, []() {
		WSADATA data;
		WSAStartup(MAKEWORD(2, 2), &data);
	});
#endif
}

void closeSocketHandle(socket_t sock)
{
	if(sock == ORBISLINK_INVALID_SOCKET)
		return;
#ifdef _WIN32
	closesocket(sock);
#else
	::close(sock);
#endif
}

bool setSocketNonBlocking(socket_t sock, bool nonBlocking)
{
#ifdef _WIN32
	u_long mode = nonBlocking ? 1 : 0;
	return ioctlsocket(sock, FIONBIO, &mode) == 0;
#else
	int flags = fcntl(sock, F_GETFL, 0);
	if(flags < 0)
		return false;
	flags = nonBlocking ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
	return fcntl(sock, F_SETFL, flags) == 0;
#endif
}

int lastSocketError()
{
#ifdef _WIN32
	return WSAGetLastError();
#else
	return errno;
#endif
}

std::string socketErrorString(int error)
{
#ifdef _WIN32
	char *buffer = nullptr;
	FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM
			| FORMAT_MESSAGE_IGNORE_INSERTS,
		nullptr, static_cast<DWORD>(error), 0, reinterpret_cast<LPSTR>(&buffer), 0, nullptr);
	std::string message = buffer ? buffer : "unknown error";
	if(buffer)
		LocalFree(buffer);
	while(!message.empty() && (message.back() == '\n' || message.back() == '\r'))
		message.pop_back();
	return message;
#else
	return std::strerror(error);
#endif
}

socket_t connectTcp(const std::string &host, uint16_t port, int timeoutMs, const std::atomic<bool> *cancel, bool *refused)
{
#ifdef _WIN32
	const int refusal = WSAECONNREFUSED;
#else
	const int refusal = ECONNREFUSED;
#endif
	if(refused)
		*refused = false;
	initSocketsOnce();
	if(cancel && cancel->load())
		return ORBISLINK_INVALID_SOCKET;
	struct addrinfo hints {};
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	struct addrinfo *info = nullptr;
	const std::string portText = std::to_string(port);
	if(getaddrinfo(host.c_str(), portText.c_str(), &hints, &info) != 0 || !info)
		return ORBISLINK_INVALID_SOCKET;

	socket_t connected = ORBISLINK_INVALID_SOCKET;
	for(struct addrinfo *it = info; it && connected == ORBISLINK_INVALID_SOCKET; it = it->ai_next)
	{
		socket_t sock = socket(it->ai_family, it->ai_socktype, it->ai_protocol);
		if(sock == ORBISLINK_INVALID_SOCKET)
			continue;
		setSocketNonBlocking(sock, true);
		bool ok = connect(sock, it->ai_addr, static_cast<int>(it->ai_addrlen)) == 0;
		if(!ok)
		{
			// With a cancel flag the wait goes in 100 ms slices, so that it is seen.
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
			int ready = 0;
			while(ready == 0 && !(cancel && cancel->load()))
			{
				const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
					deadline - std::chrono::steady_clock::now()).count();
				if(left <= 0)
					break;
				const long slice = static_cast<long>(cancel && left > 100 ? 100 : left);
				fd_set writeSet, errorSet; // Windows reports a refused connection in the second one only
				FD_ZERO(&writeSet);
				FD_ZERO(&errorSet);
				FD_SET(sock, &writeSet);
				FD_SET(sock, &errorSet);
				struct timeval tv {};
				tv.tv_sec = slice / 1000;
				tv.tv_usec = (slice % 1000) * 1000;
				ready = select(selectFirstArgument(sock), nullptr, &writeSet, &errorSet, &tv);
			}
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
				ok = soError == 0;
				if(refused)
					*refused = soError == refusal;
			}
		}
		if(ok)
		{
			setSocketNonBlocking(sock, false);
			connected = sock;
		}
		else
			closeSocketHandle(sock);
	}
	freeaddrinfo(info);
	return connected;
}

} // namespace orbislink
