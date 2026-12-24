// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Pairing and login through NOVA-SDK, against the SDK's mock Bridge on a real
// WebSocket (127.0.0.1). Not a console: the mock is fixtures, nothing more.

#include "nova_stuck_bridge.h"
#include "orbislink/nova/nova_link.h"
#include "test_support.h"

#include <nova/mock_bridge.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>

using namespace orbislink;

namespace {

struct Bridge
{
	std::mutex mutex;
	std::vector<std::string> notices;
	std::atomic<int> logins { 0 };
	nova::mock::MockBridge bridge;
	uint16_t port = 0;

	Bridge() : bridge(config())
	{
		const nova::Result<std::uint16_t> bound = bridge.listen("127.0.0.1", 0);
		CHECK(bound.ok());
		port = bound.value();
	}

	NovaDeviceCredential device(nova::ScopeSet scopes)
	{
		const nova::DeviceCredentials made = bridge.add_device("OrbisLink", nova::ClientKind::Desktop, scopes);
		NovaDeviceCredential credential;
		credential.address = "127.0.0.1";
		credential.deviceId = made.device_id;
		credential.deviceSecret = made.device_secret;
		credential.clientName = "OrbisLink";
		return credential;
	}
	void turnOff(const std::string &id)
	{
		nova::Capability capability;
		capability.id = id;
		bridge.set_capability(capability);
	}
	std::vector<std::string> shown()
	{
		std::lock_guard<std::mutex> lock(mutex);
		return notices;
	}

	nova::mock::MockBridgeConfig config()
	{
		nova::mock::MockBridgeConfig config;
		config.on_notice = [this](const std::string &text) {
			std::lock_guard<std::mutex> lock(mutex);
			notices.push_back(text);
		};
		config.log = [this](const std::string &line) { logins += line.rfind("login ok", 0) == 0; };
		config.fixtures_dir = NOVA_SDK_FIXTURES;
		config.pairing_code = "246810";
		config.rate_limits = false;
		return config;
	}
};

bool has(const std::vector<std::string> &list, const std::string &item)
{
	return std::find(list.begin(), list.end(), item) != list.end();
}

} // namespace

ORBISLINK_TEST(pairs_with_the_code_then_logs_in_and_reads_the_manifest)
{
	Bridge mock;
	NovaLink link;
	const NovaLinkResult begun = link.beginPairing("127.0.0.1", mock.port, "OrbisLink test");
	CHECK(begun.ok);
	CHECK(link.pairing());
	CHECK(!link.codeOnScreen()); // in the output of the tool that loaded it

	NovaDeviceCredential credential;
	const NovaLinkResult paired = link.completePairing("246810", &credential);
	CHECK(paired.ok);
	CHECK(credential.valid());
	CHECK_EQ(credential.address, std::string("127.0.0.1"));
	CHECK(has(credential.grantedScopes, "READ_SYSTEM"));
	CHECK(!link.pairing());

	NovaSessionInfo session;
	const NovaLinkResult logged = link.login("127.0.0.1", mock.port, credential, &session);
	CHECK(logged.ok);
	CHECK(!session.capabilities.empty());
	CHECK(has(session.grantedScopes, "MANAGE_JOBS")); // desktop default grant
	CHECK(!has(session.grantedScopes, "ADMIN_OPERATIONS")); // never by default
	// Who answered (PROVIDER.md §6.5): the hello's provider, and
	// system.getInfo's, which this pairing may call (READ_SYSTEM).
	CHECK_EQ(session.identity.helloProvider, std::string("mock"));
	CHECK_EQ(session.identity.infoProvider, std::string("mock"));
	CHECK_EQ(session.identity.protocolMajor, 1);
	// The manifest says supported, available and granted apart: at least one
	// capability is usable, and none is called usable without all three.
	bool anyUsable = false;
	for(const NovaCapability &capability : session.capabilities)
	{
		anyUsable = anyUsable || capability.usable();
		if(capability.usable())
			CHECK(capability.supported && capability.available && capability.granted);
	}
	CHECK(anyUsable);
}

ORBISLINK_TEST(a_wrong_code_is_refused_and_the_pairing_stays_open)
{
	Bridge mock;
	NovaLink link;
	CHECK(link.beginPairing("127.0.0.1", mock.port, "OrbisLink test").ok);
	NovaDeviceCredential credential;
	const NovaLinkResult wrong = link.completePairing("000000", &credential);
	CHECK(!wrong.ok);
	CHECK_EQ(wrong.code, std::string("UNAUTHENTICATED"));
	CHECK(!credential.valid());
	CHECK(link.pairing());
	CHECK(link.completePairing("246810", &credential).ok);
	CHECK(credential.valid());
}

ORBISLINK_TEST(a_credential_the_bridge_does_not_know_is_refused)
{
	Bridge mock;
	NovaDeviceCredential stranger;
	stranger.address = "127.0.0.1";
	stranger.deviceId = "dev-unknown";
	stranger.deviceSecret = std::string(64, 'c');
	NovaLink link;
	NovaSessionInfo session;
	const NovaLinkResult result = link.login("127.0.0.1", mock.port, stranger, &session);
	CHECK(!result.ok);
	CHECK_EQ(result.code, std::string("UNAUTHENTICATED"));
	CHECK(result.kind == provider::ErrorKind::AuthRequired); // PROVIDER.md §6.4
	CHECK(session.capabilities.empty());
}

ORBISLINK_TEST(no_bridge_is_a_transport_error)
{
	NovaLink link;
	const NovaLinkResult result = link.beginPairing("127.0.0.1", 1, "OrbisLink test", 1000);
	CHECK(!result.ok);
	CHECK_EQ(result.code, std::string("TRANSPORT_ERROR"));
	CHECK(result.kind == provider::ErrorKind::Unreachable);
	CHECK(!link.pairing());
	NovaDeviceCredential credential;
	CHECK(!link.completePairing("246810", &credential).ok);
}

ORBISLINK_TEST(free_space_is_read_disk_by_disk_and_an_absent_or_failed_one_has_no_number)
{
	Bridge mock;
	const NovaDeviceCredential credential = mock.device(nova::protocol::default_scopes(nova::ClientKind::Desktop));
	NovaLink link;
	std::vector<NovaDisk> disks;
	CHECK(link.readDisks("127.0.0.1", mock.port, credential, {}, &disks).ok);
	CHECK_EQ(disks.size(), size_t(10));
	CHECK_EQ(disks[0].name, std::string("internal"));
	CHECK(disks[0].state == NovaDisk::State::Space);
	CHECK_EQ(disks[0].freeBytes, int64_t(123456789012));
	CHECK_EQ(disks[0].totalBytes, int64_t(987654321098));
	// Full is not absent, and over 4 GiB is not cut.
	CHECK_EQ(disks[1].name, std::string("external"));
	CHECK(disks[1].state == NovaDisk::State::Space);
	CHECK_EQ(disks[1].freeBytes, int64_t(0));
	CHECK_EQ(disks[1].totalBytes, int64_t(18000207937536));
	CHECK(disks[2].state == NovaDisk::State::Space);
	CHECK(disks[3].state == NovaDisk::State::Failed);
	CHECK_EQ(disks[9].name, std::string("usb7"));
	CHECK(disks[9].state == NovaDisk::State::Absent);
	CHECK(!disks[3].error.empty() && disks[9].error.empty());

	// Read again over the same connection: one login. Lost, or its session over, it logs in again.
	CHECK_EQ(mock.logins.load(), 1);
	CHECK(link.readDisks("127.0.0.1", mock.port, credential, {}, &disks).ok);
	CHECK(disks.size() == 10 && disks[0].state == NovaDisk::State::Space);
	CHECK_EQ(mock.logins.load(), 1);
	CHECK_EQ(mock.bridge.connection_count(), size_t(1));
	mock.bridge.drop_connections();
	bool again = false; // the client may only see it as it asks
	for(int i = 0; i < 3 && !again; ++i)
		again = link.readDisks("127.0.0.1", mock.port, credential, {}, &disks).ok && mock.logins == 2;
	CHECK(again && disks[0].state == NovaDisk::State::Space);

	// Another provider than the one known: nothing is asked of it.
	link.close();
	provider::NovaIdentity known;
	known.helloProvider = "another";
	CHECK_EQ(link.readDisks("127.0.0.1", mock.port, credential, known, &disks).code, std::string("PROTOCOL_ERROR"));
	CHECK(disks.empty());

	// Turned off on the console: not asked either.
	mock.turnOff("storage.space");
	CHECK_EQ(link.readDisks("127.0.0.1", mock.port, credential, {}, &disks).code,
		std::string("CAPABILITY_UNSUPPORTED"));
	CHECK(disks.empty());
}

ORBISLINK_TEST(novas_own_log_ends_with_its_last_lines)
{
	Bridge mock;
	const NovaDeviceCredential credential = mock.device(nova::protocol::default_scopes(nova::ClientKind::Desktop));
	NovaLink link;
	std::vector<NovaLogLine> lines;
	CHECK(link.readLog("127.0.0.1", mock.port, credential, {}, 200, &lines).ok);
	CHECK(lines.size() > 2 && lines[0].message == "bridge started");
	CHECK(lines[0].level == "info" && lines[0].source == "mock" && !lines[0].time.empty());
	const std::string last = lines.back().message;
	CHECK(link.readLog("127.0.0.1", mock.port, credential, {}, 2, &lines).ok);
	CHECK(lines.size() == 2 && lines[1].message == last);
	mock.turnOff("diagnostics");
	CHECK_EQ(link.readLog("127.0.0.1", mock.port, credential, {}, 2, &lines).code, std::string("CAPABILITY_UNSUPPORTED"));
	CHECK(lines.empty());
}

ORBISLINK_TEST(asking_for_the_notices_keeps_the_whole_default_set)
{
	Bridge mock;
	NovaLink link;
	CHECK(link.beginPairing("127.0.0.1", mock.port, "OrbisLink", 5000, true).ok);
	NovaDeviceCredential credential;
	CHECK(link.completePairing("246810", &credential).ok);
	nova::ScopeSet wanted = nova::protocol::default_scopes(nova::ClientKind::Desktop);
	CHECK(!wanted.has(nova::Scope::NotifyConsole));
	wanted.add(nova::Scope::NotifyConsole);
	CHECK(credential.grantedScopes == wanted.to_strings());
}

ORBISLINK_TEST(only_the_fixed_sentences_reach_the_console)
{
	Bridge mock;
	nova::ScopeSet scopes = nova::protocol::default_scopes(nova::ClientKind::Desktop);
	NovaLink link;
	// Not granted: not asked.
	CHECK_EQ(link.sendNotice("127.0.0.1", mock.port, mock.device(scopes), {}, NovaNotice::Test, false).code,
		std::string("CAPABILITY_UNSUPPORTED"));
	CHECK(mock.shown().empty());

	scopes.add(nova::Scope::NotifyConsole);
	const NovaDeviceCredential credential = mock.device(scopes);
	for(const bool portuguese : { false, true })
		// The last is no notice at all: it cannot become another text either.
		for(const NovaNotice notice : { NovaNotice::TransferFinished, NovaNotice::InstallFinished, NovaNotice::Test,
				static_cast<NovaNotice>(99) })
			CHECK(link.sendNotice("127.0.0.1", mock.port, credential, {}, notice, portuguese).ok);
	CHECK(mock.shown() == std::vector<std::string>({ "NOVA (OrbisLink): Transfer finished.",
		"NOVA (OrbisLink): Install finished.", "NOVA (OrbisLink): Test notice.", "NOVA (OrbisLink): Test notice.",
		"NOVA (OrbisLink): Transferência terminada.", "NOVA (OrbisLink): Instalação terminada.",
		"NOVA (OrbisLink): Aviso de teste.", "NOVA (OrbisLink): Aviso de teste." }));
}

ORBISLINK_TEST(pings_without_end_end_every_call_in_its_time_as_silence_does)
{
	Bridge mock;
	nova::ScopeSet scopes = nova::protocol::default_scopes(nova::ClientKind::Desktop);
	scopes.add(nova::Scope::NotifyConsole);
	const NovaDeviceCredential credential = mock.device(scopes);
	const int limit = 500;
	std::vector<NovaDisk> disks;
	NovaSessionInfo session;
	NovaDeviceCredential paired;
	struct Case
	{
		const char *method; // the request left without an answer
		std::function<NovaLinkResult(NovaLink &, uint16_t)> call;
	};
	const auto login = [&](NovaLink &link, uint16_t port) {
		return link.login("127.0.0.1", port, credential, &session, limit);
	};
	const std::vector<Case> cases = {
		{ "auth.login", login },
		{ "system.getInfo", login },
		{ "storage.getSpace",
			[&](NovaLink &link, uint16_t port) {
				return link.readDisks("127.0.0.1", port, credential, {}, &disks, limit);
			} },
		{ "console.notify",
			[&](NovaLink &link, uint16_t port) {
				return link.sendNotice("127.0.0.1", port, credential, {}, NovaNotice::Test, false, limit);
			} },
		{ "auth.pair.begin",
			[&](NovaLink &link, uint16_t port) { return link.beginPairing("127.0.0.1", port, "OrbisLink", limit); } },
		{ "auth.pair.complete",
			[&](NovaLink &link, uint16_t port) {
				CHECK(link.beginPairing("127.0.0.1", port, "OrbisLink", limit).ok);
				return link.completePairing("246810", &paired);
			} },
	};
	for(const Case &one : cases)
	{
		const auto run = [&](bool pings) {
			test::StuckBridge bridge(mock.port, one.method, pings);
			NovaLinkResult result;
			const auto start = std::chrono::steady_clock::now();
			{
				NovaLink link;
				result = one.call(link, bridge.port());
			}
			// The login, who answered and the request, half a second each, and a busy machine.
			CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
			CHECK_EQ(bridge.asked(), 1);
			return result;
		};
		const NovaLinkResult silent = run(false);
		const NovaLinkResult pinged = run(true);
		CHECK_EQ(pinged.code, silent.code);
		CHECK_EQ(pinged.message, silent.message);
		CHECK_EQ(pinged.code, std::string("DEADLINE_EXCEEDED"));
	}
	CHECK(disks.empty());
	CHECK(mock.shown().empty() && !paired.valid());
}

TEST_MAIN()
