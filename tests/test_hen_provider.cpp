// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The homebrew environment of the console in use, from what the service
// checks found (made-up facts here), and the NOVA Bridge's hello.

#include "orbislink/common/util.h"
#include "orbislink/console/console_manager.h"
#include "orbislink/net/socket_compat.h"
#include "orbislink/providers/hen_provider.h"
#include "orbislink/providers/nova_probe.h"
#include "test_support.h"

#include <string>
#include <thread>

using namespace orbislink;

namespace {

const char *kHello = R"({"protocol":"nova.bridge","version":"1.0","type":"event","event":"hello",)"
					 R"("event_id":"e-1","schema":"1.0","ts":"2026-12-11T10:00:00.000Z","seq":1,"source":"nova",)"
					 R"("payload":{"server_nonce":"00112233445566778899aabbccddeeff","bridge_version":"0.1.0",)"
					 R"("protocol_versions":["1.0"],"provider":"goldhen"}})";

ProviderFacts goldHenFacts()
{
	ProviderFacts facts;
	facts.ftpOk = true;
	facts.ftpPort = 2121;
	facts.ftpGreeting = "220 GoldHEN v2.4b18 FTP Server ready.";
	facts.installerOk = true;
	facts.installerPort = 12800;
	facts.installerKind = "rpi";
	return facts;
}

CapabilityStatus statusOf(const IHenProvider &provider, const std::string &id)
{
	const CapabilityManifest manifest = provider.capabilities();
	const Capability *item = manifest.find(id);
	CHECK(item != nullptr);
	return item->status;
}

// One WebSocket connection: reads the upgrade, answers with `answer` and
// then `frame` (already framed).
class FakeBridge
{
public:
	FakeBridge(std::string answer, std::string frame) : answer_(std::move(answer)), frame_(std::move(frame))
	{
		initSocketsOnce();
		listen_ = socket(AF_INET, SOCK_STREAM, 0);
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
		bind(listen_, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr));
		::listen(listen_, 1);
		socklen_t length = sizeof(addr);
		getsockname(listen_, reinterpret_cast<struct sockaddr *>(&addr), &length);
		port_ = ntohs(addr.sin_port);
		thread_ = std::thread([this]() {
			const socket_t client = accept(listen_, nullptr, nullptr);
			if(client == ORBISLINK_INVALID_SOCKET)
				return;
			std::string request;
			char buffer[1024];
			while(request.find("\r\n\r\n") == std::string::npos)
			{
				const auto n = recv(client, buffer, sizeof(buffer), 0);
				if(n <= 0)
					break;
				request.append(buffer, static_cast<size_t>(n));
			}
			request_ = request;
			const std::string reply = answer_ + frame_;
			send(client, reply.data(), static_cast<int>(reply.size()), 0);
			recv(client, buffer, sizeof(buffer), 0); // the client's close, or its going
			closeSocketHandle(client);
		});
	}
	~FakeBridge()
	{
		thread_.join();
		closeSocketHandle(listen_);
	}
	uint16_t port() const { return port_; }
	std::string request() const { return request_; }

	static std::string textFrame(const std::string &text)
	{
		std::string frame(1, '\x81');
		if(text.size() < 126)
			frame += static_cast<char>(text.size());
		else
		{
			frame += static_cast<char>(126);
			frame += static_cast<char>((text.size() >> 8) & 0xFF);
			frame += static_cast<char>(text.size() & 0xFF);
		}
		return frame + text;
	}

private:
	std::string answer_;
	std::string frame_;
	std::string request_;
	socket_t listen_ = ORBISLINK_INVALID_SOCKET;
	uint16_t port_ = 0;
	std::thread thread_;
};

const char *kUpgraded = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
						"Sec-WebSocket-Accept: x\r\n\r\n";

} // namespace

ORBISLINK_TEST(goldhen_from_its_ftp_greeting)
{
	const auto provider = detectProvider(goldHenFacts());
	const ProviderInfo info = provider->info();
	CHECK(info.id == ProviderId::GoldHen);
	CHECK_EQ(std::string(providerIdName(info.id)), std::string("goldhen"));
	CHECK_EQ(info.version, std::string("2.4b18"));
	CHECK(statusOf(*provider, "ftp") == CapabilityStatus::Available);
	CHECK(statusOf(*provider, "rpi_install") == CapabilityStatus::Available);
	CHECK(statusOf(*provider, "etahen_dpi_install") == CapabilityStatus::Unsupported);
	CHECK(statusOf(*provider, "klog") == CapabilityStatus::Unchecked);
	CHECK_EQ(provider->capabilities().find("elf_loader")->port, static_cast<uint16_t>(9090));
	// NOVA-only features: not offered, with the reason.
	CHECK(statusOf(*provider, "nova_bridge") == CapabilityStatus::Unsupported);
	const CapabilityResult pairing = provider->require("nova_pairing");
	CHECK(!pairing.ok());
	CHECK(pairing.status == CapabilityResult::Status::Unsupported);
	CHECK(!pairing.reason.empty());
	CHECK(provider->require("ftp").ok());
	CHECK(provider->require("no_such_thing").status == CapabilityResult::Status::Unsupported);
}

ORBISLINK_TEST(goldhen_from_its_folder_when_the_greeting_says_nothing)
{
	ProviderFacts facts = goldHenFacts();
	facts.ftpGreeting = "220 FTP ready";
	facts.henFolder = "GoldHEN";
	CHECK(detectProvider(facts)->info().id == ProviderId::GoldHen);
	CHECK(detectProvider(facts)->info().version.empty());
}

ORBISLINK_TEST(etahen_with_dpi_v2_and_its_own_ports)
{
	ProviderFacts facts;
	facts.ps5 = true;
	facts.ftpOk = true;
	facts.ftpPort = 1337;
	facts.ftpGreeting = "220 etaHEN 2.0b FTP";
	facts.installerOk = true;
	facts.installerPort = 12800;
	facts.installerKind = "dpi_v2";
	const auto provider = detectProvider(facts);
	CHECK(provider->info().id == ProviderId::EtaHen);
	CHECK(statusOf(*provider, "etahen_dpi_install") == CapabilityStatus::Available);
	CHECK(statusOf(*provider, "rpi_install") == CapabilityStatus::Unsupported);
	CHECK_EQ(provider->capabilities().find("klog")->port, static_cast<uint16_t>(9081));
	CHECK_EQ(provider->capabilities().find("elf_loader")->port, static_cast<uint16_t>(9021));

	facts.installerOk = false;
	facts.installerKind.clear();
	const auto withoutInstaller = detectProvider(facts);
	CHECK(withoutInstaller->info().id == ProviderId::EtaHen);
	CHECK(statusOf(*withoutInstaller, "etahen_dpi_install") == CapabilityStatus::Unavailable);
	CHECK(withoutInstaller->require("etahen_dpi_install").status == CapabilityResult::Status::Unavailable);
}

ORBISLINK_TEST(nexhen_from_its_package_server_without_the_rpi_api)
{
	ProviderFacts facts;
	facts.ftpOk = true;
	facts.ftpPort = 2121;
	facts.ftpGreeting = "220-Welcome to ftpsrv.elf running on pid 77";
	facts.installerOk = true;
	facts.installerPort = 12800;
	facts.installerKind = "nexhen";
	const auto provider = detectProvider(facts);
	CHECK(provider->info().id == ProviderId::NexHen);
	CHECK(statusOf(*provider, "rpi_install") == CapabilityStatus::Unsupported);
	CHECK(provider->require("rpi_install").reason.find("Remote Package Installer API") != std::string::npos);
	CHECK(statusOf(*provider, "nexhen_install") == CapabilityStatus::Available);
	CHECK_EQ(provider->capabilities().find("elf_loader")->port, static_cast<uint16_t>(0));
}

ORBISLINK_TEST(nothing_known_is_generic)
{
	ProviderFacts facts;
	const auto provider = detectProvider(facts);
	CHECK(provider->info().id == ProviderId::Generic);
	CHECK(statusOf(*provider, "ftp") == CapabilityStatus::Unavailable);
	CHECK(statusOf(*provider, "rpi_install") == CapabilityStatus::Unavailable);

	// ftpsrv alone does not say which enabler runs it.
	facts.ftpOk = true;
	facts.ftpGreeting = "220-Welcome to ftpsrv.elf running on pid 77";
	CHECK(detectProvider(facts)->info().id == ProviderId::Generic);
}

ORBISLINK_TEST(nova_bridge_wraps_what_it_runs_on)
{
	ProviderFacts facts = goldHenFacts();
	CHECK(parseNovaHello(kHello, &facts.nova));
	const auto provider = detectProvider(facts);
	const ProviderInfo info = provider->info();
	CHECK(info.id == ProviderId::Nova);
	CHECK_EQ(info.version, std::string("0.1.0"));
	CHECK(info.detectedBy.find("goldhen") != std::string::npos);
	CHECK(statusOf(*provider, "nova_bridge") == CapabilityStatus::Available);
	// A build without NOVA cannot pair: unavailable, never a fake success.
	CHECK(statusOf(*provider, "nova_pairing") == CapabilityStatus::Unavailable);
	CHECK(provider->capabilities().find("nova_pairing")->reason.find("no NOVA support") != std::string::npos);
	// GoldHEN's own services stay as found.
	CHECK(statusOf(*provider, "rpi_install") == CapabilityStatus::Available);
	CHECK_EQ(provider->capabilities().find("elf_loader")->port, static_cast<uint16_t>(9090));

	// Asked on another port, it reports that one, not the default.
	facts.nova.port = 17710;
	const auto moved = detectProvider(facts);
	CHECK_EQ(moved->capabilities().find("nova_bridge")->port, static_cast<uint16_t>(17710));
	CHECK(moved->info().detectedBy.find("17710") != std::string::npos);

	// Built with NOVA and a Bridge answered: pairing is offered on its port.
	facts.novaPairingBuilt = true;
	const auto pairable = detectProvider(facts);
	CHECK(statusOf(*pairable, "nova_pairing") == CapabilityStatus::Available);
	CHECK_EQ(pairable->capabilities().find("nova_pairing")->port, static_cast<uint16_t>(17710));
	// Without a Bridge, being built with NOVA offers nothing.
	facts.nova = NovaHello();
	CHECK(statusOf(*detectProvider(facts), "nova_pairing") == CapabilityStatus::Unsupported);
}

ORBISLINK_TEST(hello_must_be_the_bridge_s)
{
	NovaHello hello;
	CHECK(parseNovaHello(kHello, &hello));
	CHECK(hello.found);
	CHECK_EQ(hello.provider, std::string("goldhen"));
	CHECK_EQ(hello.version, std::string("1.0"));
	CHECK(!parseNovaHello(R"({"protocol":"nova.bridge","version":"2.0","type":"event","event":"hello"})", nullptr));
	CHECK(!parseNovaHello(R"({"protocol":"other","version":"1.0","type":"event","event":"hello"})", nullptr));
	CHECK(!parseNovaHello(R"({"protocol":"nova.bridge","version":"1.0","type":"event","event":"job.progress"})",
		nullptr));
	CHECK(!parseNovaHello("not json", nullptr));
}

ORBISLINK_TEST(probe_reads_the_hello_after_the_upgrade)
{
	FakeBridge bridge(kUpgraded, FakeBridge::textFrame(kHello));
	const NovaHello hello = probeNovaBridge("127.0.0.1", bridge.port(), 1500);
	CHECK(hello.found);
	CHECK_EQ(hello.bridgeVersion, std::string("0.1.0"));
	CHECK_EQ(hello.port, bridge.port());
	CHECK(bridge.request().find("GET /nova/v1 HTTP/1.1") == 0);
	CHECK(bridge.request().find("Upgrade: websocket") != std::string::npos);
	CHECK(bridge.request().find("Sec-WebSocket-Key: ") != std::string::npos);
}

ORBISLINK_TEST(probe_refuses_what_is_not_the_bridge)
{
	{
		FakeBridge web("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n", "");
		const NovaHello hello = probeNovaBridge("127.0.0.1", web.port(), 1500);
		CHECK(!hello.found);
		CHECK(hello.detail.find("404") != std::string::npos);
	}
	{
		FakeBridge other(kUpgraded, FakeBridge::textFrame(R"({"hello":"world"})"));
		CHECK(!probeNovaBridge("127.0.0.1", other.port(), 1500).found);
	}
	{
		// Upgraded, then silent: the time box ends it.
		FakeBridge silent(kUpgraded, "");
		const int64_t started = monotonicMillis();
		CHECK(!probeNovaBridge("127.0.0.1", silent.port(), 400).found);
		CHECK(monotonicMillis() - started < 1500);
	}
}

ORBISLINK_TEST(facts_come_from_the_console_status)
{
	ConsoleStatus status;
	status.ftp.state = ServiceState::Available;
	status.ftp.detail = "220 GoldHEN v2.4b18";
	status.ftpPort = 2121;
	status.installer.state = ServiceState::Unavailable;
	status.installerKind = "";
	const ProviderFacts facts = providerFactsFrom(status, false, 12800, "");
	CHECK(facts.ftpOk);
	CHECK_EQ(facts.ftpPort, static_cast<uint16_t>(2121));
	CHECK(!facts.installerOk);
	CHECK(detectProvider(facts)->info().id == ProviderId::GoldHen);
}

TEST_MAIN()
