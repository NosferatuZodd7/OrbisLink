// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The NOVA Bridge's hello, read without pairing (nova_probe), and the NOVA
// provider built from it (made-up hello here, no real console).

#include "orbislink/common/util.h"
#include "orbislink/net/socket_compat.h"
#include "orbislink/providers/console_provider.h"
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

ORBISLINK_TEST(nova_adapter_reads_the_hello_only)
{
	using namespace orbislink::provider;
	auto nova = makeNovaProvider(ProviderTarget());
	ProviderFacts facts;
	CHECK(!nova->detect(facts).present);

	CHECK(parseNovaHello(kHello, &facts.nova));
	facts.nova.port = 17710;
	const ProviderReport report = nova->detect(facts);
	CHECK(report.present);
	CHECK_EQ(report.version, std::string("0.1.0"));
	CHECK(report.detectedBy.find("17710") != std::string::npos);
	CHECK(report.detectedBy.find("goldhen") != std::string::npos);
	// Status and events are the Bridge's manifest's to say, at login
	// (PROVIDER.md §6.2): not claimed from the hello.
	CHECK(!report.capabilitiesUnknown.empty());
	CHECK(report.info(Capability::Status).support == Support::Unsupported);
	// NOVA v1 has no package install: never offered, and why.
	CHECK(!report.offers(Capability::Install));
	CHECK(report.info(Capability::Install).note.find("no package-install method") != std::string::npos);
	CHECK(nova->installer() == nullptr);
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

TEST_MAIN()
