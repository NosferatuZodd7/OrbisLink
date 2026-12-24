// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The automatic address check in the settings relies on this function.
// Here it is checked against fake servers: FTP answering with the GoldHEN
// banner and the remote installer answering HTTP, either of which may be missing.

#include "orbislink/console/console_manager.h"
#include "orbislink/net/lan_scan.h"
#include "orbislink/net/socket_compat.h"
#include "test_support.h"

#include <atomic>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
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

const char *kHttpOk = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}";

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

	// A PS5 tries 9090 as well; a PS4 never knocks on its payload loader.
	const std::vector<uint16_t> ps5 = ftpPortCandidates(1337, true);
	CHECK(ps5.size() == 4);
	CHECK(ps5[0] == 1337);
	CHECK(ps5[1] == 2121);
	CHECK(ps5[3] == 9090);

	const std::vector<uint16_t> custom = ftpPortCandidates(5000, true);
	CHECK(custom.size() == 5);
	CHECK(custom[0] == 5000);

	CHECK(knownPortUse(9090, true).find("DPI v1") != std::string::npos);
	CHECK(knownPortUse(1337, true).find("etaHEN") != std::string::npos);
	CHECK(knownPortUse(4444, true).empty());
}

ORBISLINK_TEST(a_search_asks_every_interfaces_network)
{
	std::vector<LocalInterface> interfaces;
	interfaces.push_back({ "lo", "127.0.0.1", "255.0.0.0", true });
	interfaces.push_back({ "wifi", "192.168.1.20", "255.255.255.0", false });
	// Cable and Wi-Fi on the same network: asked once.
	interfaces.push_back({ "eth", "192.168.1.21", "255.255.255.0", false });
	// A VPN's big network: its broadcast only.
	interfaces.push_back({ "vpn", "10.8.0.5", "255.255.0.0", false });
	// A public address: its broadcast, never a sweep.
	interfaces.push_back({ "pub", "203.0.113.7", "255.255.255.0", false });
	// An address the PC gave itself: nothing.
	interfaces.push_back({ "ll", "169.254.10.10", "255.255.0.0", false });
	const LanTargets targets = lanTargets(interfaces);
	CHECK_EQ(targets.broadcasts.size(), static_cast<size_t>(4));
	CHECK_EQ(targets.broadcasts[0], std::string("255.255.255.255"));
	CHECK_EQ(targets.broadcasts[1], std::string("192.168.1.255"));
	CHECK_EQ(targets.broadcasts[2], std::string("10.8.255.255"));
	CHECK_EQ(targets.broadcasts[3], std::string("203.0.113.255"));
	// 192.168.1.1 to .254 but the PC's own two.
	CHECK_EQ(targets.hosts.size(), static_cast<size_t>(252));
	CHECK_EQ(targets.hosts.front(), std::string("192.168.1.1"));
	CHECK_EQ(targets.hosts.back(), std::string("192.168.1.254"));
	for(const std::string &host : targets.hosts)
		CHECK(host != "192.168.1.20" && host != "192.168.1.21");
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

ORBISLINK_TEST(empty_address_does_not_go_to_the_network)
{
	const ProbeResult result = probeConsoleServices("   ", 2121, 12800, 1000);

	CHECK(!result.anyOk());
	CHECK(result.ftpDetail == "no console address");
	CHECK(result.installerDetail == "no console address");
}

// Every line of the table the TV app's tests hold too, byte for byte.
ORBISLINK_TEST(the_table_of_jailbreak_cases)
{
	std::ifstream in(JAILBREAK_CASES, std::ios::binary);
	std::string line;
	int cases = 0;
	while(std::getline(in, line))
	{
		if(!line.empty() && line.back() == '\r')
			line.pop_back();
		if(line.empty() || line.front() == '#' || line.rfind("case\t", 0) == 0)
			continue;
		std::vector<std::string> cell;
		std::stringstream cells(line);
		for(std::string one; std::getline(cells, one, '\t');)
			cell.push_back(one);
		CHECK_EQ(cell.size(), static_cast<size_t>(12));
		if(cell.size() != 12)
			continue;
		++cases;
		std::cout << "  " << cell[0] << "\n";
		JailbreakSigns signs;
		signs.ps5 = cell[1] == "ps5";
		signs.nexHen = cell[2] == "yes";
		signs.etaHen = cell[3] == "yes";
		signs.rpi = cell[4] == "yes";
		signs.greeting = cell[5] == "ftpsrv" ? "220-Welcome to ftpsrv.elf running on pid 77" : "220 " + cell[5] + " v2.4b18 FTP";
		signs.ftpPort = static_cast<uint16_t>(std::stoi(cell[6]));
		std::stringstream folders(cell[7]);
		for(std::string one; std::getline(folders, one, ',');)
			if(one != "none" && one != "unread")
				signs.folders.push_back(one);

		const Jailbreak found = tellJailbreak(signs);
		CHECK_EQ(found.name.empty() ? std::string("HEN") : found.name, cell[8]);
		const std::map<JailbreakBy, std::string> by { { JailbreakBy::Unknown, "unknown" }, { JailbreakBy::Api, "api" },
			{ JailbreakBy::Greeting, "greeting" }, { JailbreakBy::Port, "port" },
			{ JailbreakBy::RpiAndFolder, "rpi+folder" }, { JailbreakBy::Folder, "folder" } };
		CHECK_EQ(by.at(found.by), cell[9]);
		CHECK_EQ(found.installer.empty() ? std::string("silent") : found.installer == "goldhen" ? "rpi" : found.installer,
			cell[10]);
		CHECK_EQ(found.version, cell[5] == cell[8] ? std::string("2.4b18") : std::string());
	}
	CHECK_EQ(cases, 25);
}

// The setting is one for every console: a PS4's 9090 is a payload loader's. A
// console of unknown kind may be a PS5 with nexHEN's installer there.
ORBISLINK_TEST(a_ps4_is_never_asked_on_9090)
{
	Settings settings;
	settings.consoleAddress = "192.0.2.10";
	settings.installerPort = 9090;
	settings.consoles.resize(1);
	settings.consoles[0].address = "192.0.2.10";
	const auto port = [&settings](const std::string &type) {
		settings.consoles[0].type = type;
		return installerPortInUse(settings);
	};
	CHECK_EQ(port("ps4"), 12800);
	CHECK_EQ(port("ps5"), 9090);
	CHECK_EQ(port(""), 12800); // not known: it may be a PS4
	settings.installerPort = 12801;
	CHECK_EQ(port("ps4"), 12801);
}

// The kind of a console that never said it: the payloads and store packages
// offered go by it. When nexHEN answers, the folders in /data are not read.
ORBISLINK_TEST(nexhen_on_9090_is_a_ps5)
{
	const auto kind = [](const std::string &name, const std::string &installer, uint16_t port,
		const std::vector<std::string> &folders) {
		Jailbreak jailbreak;
		jailbreak.name = name;
		jailbreak.installer = installer;
		jailbreak.installerPort = port;
		jailbreak.folders = folders;
		return kindFromJailbreak(jailbreak);
	};
	CHECK_EQ(kind("nexHEN", "nexhen", 9090, {}), std::string("ps5"));
	CHECK_EQ(kind("nexHEN", "nexhen", 12800, {}), std::string("ps4"));
	CHECK_EQ(kind("", "", 9090, {}), std::string("ps4"));
	CHECK_EQ(kind("etaHEN", "", 12800, {}), std::string("ps5"));
	CHECK_EQ(kind("", "", 12800, { "etaHEN", "nexHEN" }), std::string("ps5"));
	CHECK_EQ(kind("GoldHEN", "goldhen", 12800, {}), std::string("ps4"));
}

// The port that answered, not the one in the settings: with 9090 set for a PS5,
// a console of unknown kind is asked on 12800, and nexHEN there is a PS4's.
ORBISLINK_TEST(the_port_nexhen_answered_on_goes_with_the_jailbreak)
{
	const std::string body = R"({"deleteAfter":false,"items":[]})";
	FakeService nexhen("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
			+ std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body,
		true);
	CHECK(nexhen.start());
	ProbeResult probe;
	findJailbreak(probe, "127.0.0.1", nexhen.port(), 1500, false);
	CHECK_EQ(probe.jailbreak.installer, std::string("nexhen"));
	CHECK_EQ(probe.jailbreak.installerPort, nexhen.port());
	CHECK_EQ(kindFromJailbreak(probe.jailbreak), std::string("ps4"));
	findJailbreak(probe, "127.0.0.1", closedPort(), 500, false);
	CHECK_EQ(probe.jailbreak.installerPort, 0);
}

// etaHEN's port and DPI v2 count only on a PS5, and the port only when an FTP
// server greets there: in rest mode it may stay open with nothing behind it.
ORBISLINK_TEST(an_open_1337_without_a_greeting_is_not_etahen)
{
	JailbreakSigns signs;
	signs.ps5 = true;
	signs.ftpPort = 1337;
	CHECK(tellJailbreak(signs).name.empty());
	signs.greeting = "220 FTP server ready";
	CHECK_EQ(tellJailbreak(signs).name, std::string("etaHEN"));
	signs.ps5 = false;
	signs.etaHen = true;
	CHECK(tellJailbreak(signs).name.empty());
	CHECK(tellJailbreak(signs).installer.empty());
}

TEST_MAIN()
