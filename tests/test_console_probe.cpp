// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The automatic address check in the settings relies on this function.
// Here it is checked against fake servers: FTP answering with the GoldHEN
// banner and the remote installer answering HTTP, either of which may be missing.

#include "orbislink/console/console_manager.h"
#include "orbislink/net/lan_scan.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/net/socket_compat.h"
#include "orbislink/providers/console_said.h"
#include "fake_ftp_server.h"
#include "fake_http_server.h"
#include "test_support.h"

#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace orbislink;

namespace {

// Minimal TCP server: accepts a connection, sends `greeting` and closes. FTP
// greets first; the installer only answers after reading the HTTP request.
class FakeService
{
public:
	explicit FakeService(std::string greeting, bool waitForRequest = false)
		: greeting_(std::move(greeting)), waitForRequest_(waitForRequest)
	{
		initSocketsOnce();
	}
	~FakeService() { stop(); }

	bool start()
	{
		listen_ = socket(AF_INET, SOCK_STREAM, 0);
		if(listen_ == ORBISLINK_INVALID_SOCKET)
			return false;
		int reuse = 1;
		setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse),
			sizeof(reuse));
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_port = 0;
		inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
		if(bind(listen_, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0)
			return false;
		if(::listen(listen_, 4) != 0)
			return false;
		socklen_t length = sizeof(addr);
		getsockname(listen_, reinterpret_cast<struct sockaddr *>(&addr), &length);
		port_ = ntohs(addr.sin_port);
		running_.store(true);
		thread_ = std::thread(&FakeService::loop, this);
		return true;
	}

	void stop()
	{
		if(!running_.exchange(false))
			return;
		socket_t waker = socket(AF_INET, SOCK_STREAM, 0);
		if(waker != ORBISLINK_INVALID_SOCKET)
		{
			struct sockaddr_in addr {};
			addr.sin_family = AF_INET;
			addr.sin_port = htons(port_);
			inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
			connect(waker, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr));
			closeSocketHandle(waker);
		}
		if(thread_.joinable())
			thread_.join();
		closeSocketHandle(listen_);
		listen_ = ORBISLINK_INVALID_SOCKET;
	}

	uint16_t port() const { return port_; }

private:
	void loop()
	{
		while(running_.load())
		{
			socket_t client = accept(listen_, nullptr, nullptr);
			if(client == ORBISLINK_INVALID_SOCKET)
				continue;
			if(!running_.load())
			{
				closeSocketHandle(client);
				break;
			}
			if(!greeting_.empty())
			{
				if(waitForRequest_)
				{
					char scratch[2048];
					recv(client, scratch, sizeof(scratch), 0);
				}
				send(client, greeting_.c_str(), static_cast<int>(greeting_.size()), 0);
			}
			closeSocketHandle(client);
		}
	}

	std::string greeting_;
	bool waitForRequest_ = false;
	socket_t listen_ = ORBISLINK_INVALID_SOCKET;
	uint16_t port_ = 0;
	std::atomic<bool> running_ { false };
	std::thread thread_;
};

// A port nobody is listening on: a socket is opened and closed to get
// a number the system has just released.
uint16_t closedPort()
{
	FakeService service("");
	service.start();
	const uint16_t port = service.port();
	service.stop();
	return port;
}

// The Remote Package Installer's answer to its probe (POST /api/is_exists).
const char *kHttpOk = "HTTP/1.1 200 OK\r\nContent-Length: 37\r\n\r\n{\"status\":\"success\",\"exists\":\"false\"}";

} // namespace

ORBISLINK_TEST(returns_both_services_when_both_answer)
{
	FakeService ftp("220 GoldHEN FTP Server\r\n");
	FakeService installer(kHttpOk, true);
	CHECK(ftp.start());
	CHECK(installer.start());

	const ProbeResult result =
		probeConsoleServices("127.0.0.1", ftp.port(), installer.port(), 1500);

	CHECK(result.ftpOk);
	CHECK(result.installerOk);
	CHECK(result.allOk());
	CHECK(result.ftpDetail.find("220") != std::string::npos);
}

ORBISLINK_TEST(a_provider_chosen_for_the_console_is_the_only_one_asked_to_install)
{
	FakeService ftp("220 GoldHEN FTP Server\r\n");
	FakeService installer(kHttpOk, true);
	CHECK(ftp.start());
	CHECK(installer.start());
	ProbeResult chosen = probeFtp("127.0.0.1", ftp.port(), 1500);
	detectProviders(chosen, "127.0.0.1", installer.port(), 1500, false, {}, "goldhen");
	CHECK(chosen.installerOk);
	// nexHEN is not there: the Remote Package Installer that is goes unused.
	ProbeResult other = probeFtp("127.0.0.1", ftp.port(), 1500);
	detectProviders(other, "127.0.0.1", installer.port(), 1500, false, {}, "nexhen");
	CHECK(!other.installerOk);
	CHECK(other.installerDetail.find("Chosen for this console") != std::string::npos);
}

ORBISLINK_TEST(tells_apart_only_one_service_answering)
{
	FakeService ftp("220 GoldHEN FTP Server\r\n");
	CHECK(ftp.start());
	const uint16_t dead = closedPort();

	const ProbeResult result = probeConsoleServices("127.0.0.1", ftp.port(), dead, 1500);

	CHECK(result.ftpOk);
	CHECK(!result.installerOk);
	CHECK(result.anyOk());
	CHECK(!result.allOk());
}

ORBISLINK_TEST(fails_with_nobody_on_the_other_side)
{
	const uint16_t deadFtp = closedPort();
	const uint16_t deadInstaller = closedPort();

	const ProbeResult result =
		probeConsoleServices("127.0.0.1", deadFtp, deadInstaller, 1000);

	CHECK(!result.ftpOk);
	CHECK(!result.installerOk);
	CHECK(!result.anyOk());
}

ORBISLINK_TEST(an_address_with_no_way_to_it_is_not_open)
{
	CHECK(!tcpProbe("224.0.0.1", 2121, 300)); // no connection goes to many at once: refused without a packet
}

ORBISLINK_TEST(finds_ftp_on_another_port_when_the_set_one_is_closed)
{
	FakeService ftp("220 etaHEN FTP\r\n");
	CHECK(ftp.start());
	const uint16_t dead = closedPort();

	const ProbeResult result = probeConsoleServices("127.0.0.1", dead, closedPort(), 1500, { ftp.port() });

	CHECK(result.ftpOk);
	CHECK(result.ftpPort == ftp.port());
	CHECK(result.ftpDetail == "220 etaHEN FTP");
	CHECK(result.ftpPorts.size() == 2);
	CHECK(result.ftpPorts[0].port == dead);
	CHECK(!result.ftpPorts[0].open);
}

ORBISLINK_TEST(a_silent_port_is_not_taken_for_ftp_unless_it_is_the_set_one)
{
	// Takes the connection and says nothing, as etaHEN's DPI v1 does.
	FakeService silent("");
	CHECK(silent.start());

	const ProbeResult elsewhere = probeConsoleServices("127.0.0.1", closedPort(), closedPort(), 1000, { silent.port() });
	CHECK(!elsewhere.ftpOk);
	CHECK(elsewhere.ftpPort == 0);
	CHECK(elsewhere.ftpPorts.size() == 2);
	CHECK(elsewhere.ftpPorts[1].open);
	CHECK(!elsewhere.ftpPorts[1].ftp());

	// On the set port it may be a server busy with a transfer: still FTP.
	const ProbeResult set = probeConsoleServices("127.0.0.1", silent.port(), closedPort(), 1000);
	CHECK(set.ftpOk);
	CHECK(set.ftpPort == silent.port());
	CHECK(set.ftpDetail == "connected, no banner");
}

ORBISLINK_TEST(a_port_that_greets_as_something_else_is_not_ftp)
{
	FakeService other("HTTP/1.1 400 Bad Request\r\n\r\n");
	FakeService ftp("220 GoldHEN FTP Server\r\n");
	CHECK(other.start());
	CHECK(ftp.start());

	const ProbeResult alone = probeConsoleServices("127.0.0.1", other.port(), closedPort(), 1000);
	CHECK(!alone.ftpOk);
	CHECK(alone.ftpDetail == "HTTP/1.1 400 Bad Request");

	const ProbeResult found = probeConsoleServices("127.0.0.1", other.port(), closedPort(), 1000, { ftp.port() });
	CHECK(found.ftpOk);
	CHECK(found.ftpPort == ftp.port());
}

ORBISLINK_TEST(the_set_port_wins_when_several_greet)
{
	FakeService set("220 one\r\n");
	FakeService other("220 two\r\n");
	CHECK(set.start());
	CHECK(other.start());

	const ProbeResult result = probeConsoleServices("127.0.0.1", set.port(), closedPort(), 1000, { other.port() });
	CHECK(result.ftpOk);
	CHECK(result.ftpPort == set.port());
	CHECK(result.ftpDetail == "220 one");
}

ORBISLINK_TEST(ftp_port_candidates_start_with_the_set_port)
{
	const std::vector<uint16_t> ps4 = ftpPortCandidates(2121, false);
	CHECK(ps4.size() == 3);
	CHECK(ps4[0] == 2121);
	CHECK(ps4[1] == 1337);
	CHECK(ps4[2] == 21);

	// A PS5 tries zftpd's 2120 as well. 9090 is never tried: it is an installer, or a PS4's payload loader.
	const std::vector<uint16_t> ps5 = ftpPortCandidates(1337, true);
	CHECK(ps5 == (std::vector<uint16_t> { 1337, 2121, 21, 2120 }));

	const std::vector<uint16_t> custom = ftpPortCandidates(5000, true);
	CHECK(custom.size() == 5);
	CHECK(custom[0] == 5000);

	CHECK(knownPortUse(9090, true).find("DPI v1") != std::string::npos);
	CHECK(knownPortUse(9090, true).find("nexHEN") != std::string::npos);
	CHECK(knownPortUse(1337, true).find("etaHEN") != std::string::npos);
	CHECK(knownPortUse(1337, true).find("OnionHEN") != std::string::npos);
	// 2.5B's toolbox and 3.0's have the same Services; their config.ini do not have the same keys.
	CHECK(knownPortUse(1337, true).find("under Services") != std::string::npos);
	CHECK(knownPortUse(2121, true).find("nexHEN") != std::string::npos);
	CHECK(knownPortUse(12800, true).find("etaHEN") != std::string::npos);
	CHECK(knownPortUse(2120, true).find("zftpd") != std::string::npos);
	CHECK(knownPortUse(2120, false).empty());
	CHECK(knownPortUse(4444, true).empty());
}

ORBISLINK_TEST(a_search_asks_every_interfaces_network)
{
	std::vector<LocalInterface> interfaces;
	interfaces.push_back({ "lo", "127.0.0.1", "255.0.0.0", true });
	interfaces.push_back({ "wifi", "10.0.0.20", "255.255.255.0", false });
	// Cable and Wi-Fi on the same network: asked once.
	interfaces.push_back({ "eth", "10.0.0.21", "255.255.255.0", false });
	// A VPN's big network: its broadcast only.
	interfaces.push_back({ "vpn", "10.8.0.5", "255.255.0.0", false });
	// A public address: its broadcast, never a sweep.
	interfaces.push_back({ "pub", "203.0.113.7", "255.255.255.0", false });
	// An address the PC gave itself: nothing.
	interfaces.push_back({ "ll", "169.254.10.10", "255.255.0.0", false });
	const LanTargets targets = lanTargets(interfaces);
	CHECK_EQ(targets.broadcasts.size(), static_cast<size_t>(4));
	CHECK_EQ(targets.broadcasts[0], std::string("255.255.255.255"));
	CHECK_EQ(targets.broadcasts[1], std::string("10.0.0.255"));
	CHECK_EQ(targets.broadcasts[2], std::string("10.8.255.255"));
	CHECK_EQ(targets.broadcasts[3], std::string("203.0.113.255"));
	// 10.0.0.1 to .254 but the PC's own two.
	CHECK_EQ(targets.hosts.size(), static_cast<size_t>(252));
	CHECK_EQ(targets.hosts.front(), std::string("10.0.0.1"));
	CHECK_EQ(targets.hosts.back(), std::string("10.0.0.254"));
	for(const std::string &host : targets.hosts)
		CHECK(host != "10.0.0.20" && host != "10.0.0.21");
	CHECK_EQ(lanTargets(interfaces, 10).hosts.size(), static_cast<size_t>(10));
	CHECK(privateIPv4(0xAC1F0001)); // 172.31.0.1
	CHECK(!privateIPv4(0xAC200001)); // 172.32.0.1
}

ORBISLINK_TEST(finds_the_hosts_with_a_port_open)
{
	FakeService ftp("220 FTP ready\r\n");
	CHECK(ftp.start());
	// 127.0.0.2 is this machine too, on another address: nothing listens there.
	const std::vector<std::string> open = hostsWithPort({ "127.0.0.1", "127.0.0.2", "not an address" }, ftp.port(), 800);
	CHECK_EQ(open.size(), static_cast<size_t>(1));
	CHECK_EQ(open.front(), std::string("127.0.0.1"));
	CHECK(hostsWithPort({ "127.0.0.1" }, closedPort(), 500).empty());
}

ORBISLINK_TEST(reads_the_jailbreak_version_from_a_greeting_that_gives_it)
{
	CHECK_EQ(henVersionInGreeting("220 GoldHEN v2.4b18.3 FTP Server", "GoldHEN"), std::string("2.4b18.3"));
	CHECK_EQ(henVersionInGreeting("220 goldhen_V2.4b17. ready", "GoldHEN"), std::string("2.4b17"));
	CHECK_EQ(henVersionInGreeting("220 etaHEN 2.5B by LM", "etaHEN"), std::string("2.5B"));
	// No version, another name, or a number that is not a version.
	CHECK(henVersionInGreeting("220 GoldHEN FTP Server", "GoldHEN").empty());
	CHECK(henVersionInGreeting("220 FTP server 1.0A for PS5 by LM.", "etaHEN").empty());
	CHECK(henVersionInGreeting("220 GoldHEN 2121", "GoldHEN").empty());
	CHECK(henVersionInGreeting("220 GoldHEN v2.4", "").empty());
}

ORBISLINK_TEST(names_the_ftp_server_from_its_greeting)
{
	// ftpsrv's first line (ps5-payload-dev/ftpsrv, srv.c): the version is on
	// the next one, which is not read.
	FtpServerInfo info = ftpServerFromGreeting("220-Welcome to ftpsrv.elf running on pid 87");
	CHECK_EQ(info.name, std::string("ftpsrv"));
	CHECK(info.version.empty());
	info = ftpServerFromGreeting("220 GoldHEN v2.4b18.3 FTP Server");
	CHECK_EQ(info.name, std::string("GoldHEN"));
	CHECK_EQ(info.version, std::string("2.4b18.3"));
	info = ftpServerFromGreeting("220 etaHEN 2.5B by LM");
	CHECK_EQ(info.name, std::string("etaHEN"));
	CHECK_EQ(info.version, std::string("2.5B"));
	CHECK(ftpServerFromGreeting("220 GoldHEN FTP Server").version.empty());
	// Nothing named, or not a greeting at all: nothing made up.
	CHECK(ftpServerFromGreeting("220 FTP server 1.0A for PS5 by LM.").name.empty());
	CHECK(ftpServerFromGreeting("220 Service is ready").name.empty());
	CHECK(ftpServerFromGreeting("").name.empty());
	CHECK(ftpServerFromGreeting("connected, no banner").name.empty());
	CHECK(ftpServerFromGreeting("530 GoldHEN says no").name.empty());
	CHECK(ftpServerFromGreeting("220 MyGoldHENx").name.empty());
	CHECK(ftpServerFromGreeting("220 ftpsrv").name.empty()); // not its words
}

ORBISLINK_TEST(empty_address_does_not_go_to_the_network)
{
	const ProbeResult result = probeConsoleServices("   ", 2121, 12800, 1000);

	CHECK(!result.anyOk());
	CHECK(result.ftpDetail == "no console address");
	CHECK(result.installerDetail == "no console address");
}

ORBISLINK_TEST(reads_the_counters_of_the_interface_towards_an_address)
{
	// Any address of this PC's own networks stands for the console.
	std::string address;
	for(const LocalInterface &iface : localInterfaces())
		if(!iface.loopback)
		{
			address = iface.address;
			break;
		}
	if(address.empty())
		return;
	const LinkCounters first = linkCountersForConsole(address);
#if defined(__linux__) || defined(_WIN32)
	CHECK(first.ok);
	CHECK(!first.name.empty());
#endif
	if(!first.ok)
		return;
	// Counters only go up.
	const LinkCounters second = linkCountersForConsole(address);
	CHECK(second.ok);
	CHECK(second.received >= first.received);
	CHECK(second.sent >= first.sent);
	// An address on no network of this PC has no interface.
	CHECK(!linkCountersForConsole("203.0.113.7").ok);
}

// What the ports said while there was no FTP would call closed one that answers now.
ORBISLINK_TEST(a_search_for_ftp_is_forgotten_once_it_answers)
{
	orbislink::test::FakeFtpServer ftp;
	CHECK(ftp.start());
	Settings settings;
	settings.consoleAddress = "127.0.0.1";
	settings.ftpPort = settings.installerPort = orbislink::test::closedPort();
	ConsoleManager manager(settings);
	manager.setNovaPort(0);
	CHECK(!manager.checkNow().ftpSearch.empty());
	settings.ftpPort = ftp.port();
	manager.setSettings(settings);
	const ConsoleStatus status = manager.checkNow();
	CHECK(status.canUseFtp());
	CHECK(status.ftpSearch.empty());
}

// The PC got another address (a new lease, another network): files are served there, but never in the middle of a
// download that still works.
ORBISLINK_TEST(files_are_served_where_the_pc_is_now)
{
	const auto with = [](const std::vector<std::string> &addresses) {
		std::vector<LocalInterface> interfaces(1);
		interfaces[0].address = "127.0.0.1";
		interfaces[0].netmask = "255.0.0.0";
		interfaces[0].loopback = true;
		for(const std::string &address : addresses)
		{
			interfaces.emplace_back();
			interfaces.back().address = address;
			interfaces.back().netmask = "255.255.255.0";
		}
		return interfaces;
	};
	const std::string console = "192.0.2.30", old = "192.0.2.10", now = "192.0.2.11", elsewhere = "198.51.100.5", other = "198.51.100.30";
	using To = std::vector<std::string>;
	for(const To &offered : { To {}, To { console } })
	{
		const bool free = offered.empty();
		CHECK(serveMove(old, console, offered, with({ old, elsewhere })) == ServeMove::Stay);
		CHECK(serveMove(old, console, offered, with({ elsewhere, old })) == ServeMove::Stay);
		CHECK(serveMove(old, console, offered, with({ now })) == ServeMove::Now);
		CHECK(serveMove("127.0.0.1", console, offered, with({ now })) == ServeMove::Now); // it was opened with no network
		CHECK(serveMove(old, console, offered, with({})) == ServeMove::Stay);             // nowhere to go yet
		CHECK(serveMove("", console, offered, with({})) == ServeMove::Now);               // it did not start: tried again
		CHECK(serveMove("", console, offered, with({ old })) == ServeMove::Now);
		// On one the console does not reach, it goes back as soon as it can.
		CHECK(serveMove(elsewhere, console, offered, with({ elsewhere, now })) == (free ? ServeMove::WhenFree : ServeMove::Now));
	}
	// Another console's download goes on, whichever is in use; also while its network is out for a moment.
	CHECK(serveMove(elsewhere, console, { other }, with({ elsewhere, now })) == ServeMove::Stay);
	CHECK(serveMove(elsewhere, console, { console, other }, with({ elsewhere, now })) == ServeMove::Stay);
	CHECK(serveMove(elsewhere, console, { other }, with({ now })) == ServeMove::Stay);
	// The address is gone and only the console not in use is downloading: it goes where that one finds it.
	CHECK(serveMove(old, console, { "192.0.2.31" }, with({ now })) == ServeMove::Now);
	// A console behind a router is on no network of this PC: any address left will do.
	CHECK(serveMove(elsewhere, console, {}, with({ "203.0.113.5" })) == ServeMove::Now);
}

// The cable is out for some seconds, on a PC with a virtual network that never is: the console asks again at the same
// address, and finds its package.
ORBISLINK_TEST(a_download_survives_a_network_that_comes_back)
{
	const std::string console = "192.0.2.30", mine = "192.0.2.10", virtualOne = "198.51.100.5";
	const auto address = [](const std::string &at) {
		LocalInterface one;
		one.address = at;
		one.netmask = "255.255.255.0";
		return one;
	};
	const std::vector<LocalInterface> both { address(mine), address(virtualOne) }, out { address(virtualOne) };
	for(const bool offered : { true, false })
	{
		std::string serving = mine;
		for(const auto *now : { &both, &out, &out, &both, &both })
		{
			const std::vector<std::string> to = offered ? std::vector<std::string> { console } : std::vector<std::string> {};
			if(serveMove(serving, console, to, *now) != ServeMove::Stay)
				serving = localAddressForConsole(console, *now);
			CHECK_EQ(serving, mine); // also with nothing offered: the next install would be given an address the console cannot reach
		}
	}
}

// The setting is one for every console: a PS4's 9090 is a payload loader's, and
// a console of unknown kind may be a PS4.
ORBISLINK_TEST(only_a_ps5_is_asked_on_9090)
{
	provider::ProviderTarget target;
	target.installerPort = 9090;
	CHECK_EQ(target.askedPort(), 12800);
	target.ps5 = true;
	target.host = "192.0.2.9";
	provider::consoleGreeted(target.host, ""); // looked at, and nothing says it is a PS4 (test_console_said)
	CHECK_EQ(target.askedPort(), 9090);
	target.ps5 = false;
	target.installerPort = 12801;
	CHECK_EQ(target.askedPort(), 12801);
}

// On a PS5 nexHEN installs on 9090: found there when nothing answers on the set port. A PS4 takes payloads on
// that port, so there, and on a console not known to be a PS5, nobody knocks.
ORBISLINK_TEST(nexhen_is_found_on_its_ps5_port_and_no_other_console_is_asked_there)
{
	using orbislink::test::FakeHttpServer;
	orbislink::test::FakeFtpServer ftp, both;
	CHECK(ftp.start() && both.start());
	ftp.makeFolder("/data/nexHEN");
	both.makeFolder("/data/nexHEN");
	both.makeFolder("/data/etaHEN");
	FakeHttpServer packages, other;
	std::atomic<int> knocks { 0 }, others { 0 };
	packages.setHandler([&](const std::string &, const std::string &path, const std::string &) {
		++knocks;
		FakeHttpServer::Answer answer;
		answer.body = path == "/state" ? R"({"deleteAfter":false,"items":[]})" : "{}";
		return answer;
	});
	other.setHandler([&](const std::string &, const std::string &, const std::string &) {
		++others;
		return FakeHttpServer::Answer();
	});
	CHECK(packages.start() && other.start());
	const uint16_t silent = orbislink::test::closedPort();
	const auto manager = [&](const std::string &type, uint16_t ftpPort, uint16_t installerPort, uint16_t nexHenPort) {
		Settings settings;
		ConsoleEntry console;
		console.address = settings.consoleAddress = "127.0.0.1";
		console.type = type;
		settings.ftpPort = ftpPort;
		settings.installerPort = installerPort;
		settings.consoles = { console };
		auto made = std::make_unique<ConsoleManager>(settings);
		made->setNovaPort(0);
		made->setNexHenPort(nexHenPort, 0);
		return made;
	};
	for(const char *type : { "ps4", "" })
	{
		const ConsoleStatus status = manager(type, ftp.port(), silent, packages.port())->checkNow();
		CHECK_EQ(status.jailbreak.name, std::string("nexHEN"));
		CHECK(!status.canInstallDirectly());
		CHECK_EQ(status.nexHenPort, static_cast<uint16_t>(0));
	}
	// etaHEN's folder beside it: it is not known whose port that would be.
	CHECK_EQ(manager("ps5", both.port(), silent, packages.port())->checkNow().nexHenPort, static_cast<uint16_t>(0));
	CHECK_EQ(knocks.load(), 0);

	const auto ps5 = manager("ps5", ftp.port(), silent, packages.port());
	const ConsoleStatus found = ps5->checkNow();
	CHECK(found.canInstallDirectly());
	CHECK_EQ(found.nexHenPort, packages.port());
	CHECK_EQ(found.jailbreak.installer, std::string("nexhen"));
	CHECK_EQ(ps5->settings().installerPort, packages.port());
	CHECK(ps5->checkNow().canInstallDirectly());

	// What is there and is not nexHEN is asked once; nothing is when the set port answers.
	const auto wrong = manager("ps5", ftp.port(), silent, other.port());
	CHECK_EQ(wrong->checkNow().nexHenPort, static_cast<uint16_t>(0));
	const int once = others.load();
	CHECK(once > 0);
	wrong->checkNow();
	CHECK(manager("ps5", ftp.port(), packages.port(), other.port())->checkNow().canInstallDirectly());
	CHECK_EQ(others.load(), once);
	CHECK_EQ(wrong->settings().installerPort, silent);

	// Found on another day, it is the set port: asked while nexHEN may run, and not while etaHEN does.
	CHECK(manager("ps5", both.port(), packages.port(), packages.port())->checkNow().canInstallDirectly());
	FakeService etaHen("220 etaHEN FTP\r\n");
	orbislink::test::FakeFtpServer etaHenAlone;
	CHECK(etaHen.start() && etaHenAlone.start());
	etaHenAlone.makeFolder("/data/etaHEN");
	const int before = packages.connections();
	for(const uint16_t ftpPort : { etaHen.port(), etaHenAlone.port() })
		CHECK_EQ(manager("ps5", ftpPort, packages.port(), packages.port())->checkNow().jailbreak.name, std::string("etaHEN"));
	// Nor on a PS4 that was saved as a PS5: GoldHEN is its jailbreak, and takes payloads there.
	FakeService goldHen("220 GoldHEN FTP Server v1.3\r\n");
	CHECK(goldHen.start());
	CHECK_EQ(manager("ps5", goldHen.port(), packages.port(), packages.port())->checkNow().jailbreak.name, std::string("GoldHEN"));
	// What NOVA sees takes the greeting's name away, and not what it says of that port.
	for(const auto &[ftpPort, runs] : std::map<uint16_t, std::vector<std::string>> {
			{ etaHen.port(), { "nexHEN" } }, { ftp.port(), { "etaHEN", "OnionHEN" } }, { goldHen.port(), { "nexHEN" } } })
		for(const uint16_t set : { packages.port(), silent })
		{
			provider::consoleRuns("127.0.0.1", runs);
			CHECK(!manager("ps5", ftpPort, set, packages.port())->checkNow().canInstallDirectly());
		}
	provider::consoleRuns("127.0.0.1", {});
	CHECK_EQ(packages.connections(), before);
	// Nor where another console has that PS5's address by now.
	for(const uint16_t set : { silent, packages.port() })
	{
		const auto moved = manager("ps5", ftp.port(), set, packages.port());
		moved->setMayAskNexHen([]() { return false; });
		CHECK(!moved->checkNow().canInstallDirectly());
	}
	CHECK_EQ(packages.connections(), before);
}

// Busy for a moment is not something else on that port.
ORBISLINK_TEST(a_nexhen_slow_to_answer_is_asked_again)
{
	orbislink::test::FakeFtpServer ftp;
	CHECK(ftp.start());
	ftp.makeFolder("/data/nexHEN");
	orbislink::test::FakeHttpServer packages;
	std::atomic<bool> slow { true };
	packages.setHandler([&slow](const std::string &, const std::string &, const std::string &) {
		if(slow)
			std::this_thread::sleep_for(std::chrono::milliseconds(3500));
		orbislink::test::FakeHttpServer::Answer answer;
		answer.body = R"({"deleteAfter":false,"items":[]})";
		return answer;
	});
	CHECK(packages.start());
	Settings settings;
	ConsoleEntry console;
	console.address = settings.consoleAddress = "127.0.0.1";
	console.type = "ps5";
	settings.ftpPort = ftp.port();
	settings.installerPort = orbislink::test::closedPort();
	settings.consoles = { console };
	ConsoleManager later(settings), soon(settings);
	for(ConsoleManager *const manager : { &later, &soon })
	{
		manager->setNovaPort(0);
		manager->setNexHenPort(packages.port(), manager == &soon ? 60 * 1000 : 0);
		slow = true;
		CHECK(!manager->checkNow().canInstallDirectly());
		slow = false;
		const int asked = packages.connections();
		CHECK_EQ(manager->checkNow().canInstallDirectly(), manager == &later);
		CHECK_EQ(packages.connections() > asked, manager == &later); // it may be another's, which shows each connection on the television
	}
}

TEST_MAIN()
