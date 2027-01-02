// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Pairing and login through NOVA-SDK, against the SDK's mock Bridge on a real
// WebSocket (127.0.0.1). Not a console: the mock is fixtures, nothing more.

#include "nova_stuck_bridge.h"
#include "orbislink/common/log.h"
#include "orbislink/nova/nova_installer.h"
#include "orbislink/nova/nova_link.h"
#include "test_support.h"

#include <nova/mock_bridge.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

using namespace orbislink;

namespace {

struct Bridge
{
	std::mutex mutex;
	std::vector<std::string> notices, asked; // asked: of the console itself (power.*)
	std::atomic<int> logins { 0 };
	nova::mock::MockBridge bridge;
	uint16_t port = 0;

	explicit Bridge(bool screenApproval = false, bool rateLimits = false, const std::string &fixtures = NOVA_SDK_FIXTURES)
		: bridge(config(screenApproval, rateLimits, fixtures))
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

	nova::mock::MockBridgeConfig config(bool screenApproval, bool rateLimits, const std::string &fixtures)
	{
		nova::mock::MockBridgeConfig config;
		config.on_notice = [this](const std::string &text) {
			std::lock_guard<std::mutex> lock(mutex);
			notices.push_back(text);
		};
		config.log = [this](const std::string &line) { logins += line.rfind("login ok", 0) == 0; };
		config.on_power = [this](const std::string &method) {
			std::lock_guard<std::mutex> lock(mutex);
			asked.push_back(method);
		};
		config.job_step_interval = std::chrono::milliseconds(20);
		config.fixtures_dir = fixtures;
		config.pairing_code = "246810";
		config.rate_limits = rateLimits;
		config.screen_approval = screenApproval;
		config.on_screen_code = [](const std::string &, const std::string &, const std::vector<std::string> &) {};
		return config;
	}
};

bool has(const std::vector<std::string> &list, const std::string &item)
{
	return std::find(list.begin(), list.end(), item) != list.end();
}

nova::ScopeSet remotePlayScopes()
{
	nova::ScopeSet scopes = nova::protocol::default_scopes(nova::ClientKind::Desktop);
	scopes.add(nova::Scope::PairRemotePlay);
	return scopes;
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

ORBISLINK_TEST(only_what_a_sensor_of_the_console_says_is_a_reading)
{
	const std::filesystem::path folder = std::filesystem::temp_directory_path()
		/ ("orbislink-sensors-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::copy(NOVA_SDK_FIXTURES, folder, std::filesystem::copy_options::recursive);
	const auto says = [&](const char *metrics) {
		std::ofstream(folder / "telemetry.json") << "{\"metrics\":" << metrics << "}";
		return std::make_unique<Bridge>(false, false, folder.string());
	};
	const auto read = [](Bridge &mock, NovaReadings *out) {
		NovaLink link;
		return link.readSensors("127.0.0.1", mock.port, mock.device(nova::protocol::default_scopes(nova::ClientKind::Desktop)), {}, out);
	};
	NovaReadings told;
	CHECK(read(*says(R"([{"id":"cpu.temperature","value":54,"unit":"celsius","quality":"measured"},
		{"id":"soc.temperature","value":61,"unit":"celsius","quality":"measured"},
		{"id":"nova.uptime_ms","value":5,"unit":"ms","quality":"measured"}])"), &told).ok);
	CHECK(told == (NovaReadings { { "cpu.temperature", 54 }, { "soc.temperature", 61 } }));
	CHECK(read(*says(R"([{"id":"cpu.load","value":0.25,"unit":"ratio","quality":"measured"},
		{"id":"fan.duty","value":1,"unit":"ratio","quality":"measured"},
		{"id":"memory.used","value":5368709120,"unit":"bytes","quality":"measured"},
		{"id":"memory.total","value":13421772800,"unit":"bytes","quality":"measured"},
		{"id":"system.uptime","value":7384,"unit":"seconds","quality":"measured"}])"), &told).ok);
	CHECK(told == (NovaReadings { { "cpu.load", 0.25 }, { "fan.duty", 1 }, { "memory.used", 5368709120. },
		{ "memory.total", 13421772800. }, { "system.uptime", 7384 } }));
	CHECK(read(*says(R"([{"id":"cpu.load","value":1.5,"unit":"ratio","quality":"measured"},
		{"id":"fan.duty","value":-0.1,"unit":"ratio","quality":"measured"},
		{"id":"memory.used","value":null,"unit":"bytes","quality":"unavailable"}])"), &told).ok && told.empty());
	// Guessed, in another unit, none now, or no temperature a console can have.
	for(const char *none : { R"([{"id":"cpu.temperature","value":54,"unit":"celsius","quality":"estimated"}])",
			R"([{"id":"cpu.temperature","value":129,"unit":"fahrenheit","quality":"measured"}])",
			R"([{"id":"cpu.temperature","value":null,"unit":"celsius","quality":"unavailable"}])",
			R"([{"id":"cpu.temperature","value":0,"unit":"celsius","quality":"measured"},{"id":"soc.temperature","value":126,"unit":"celsius","quality":"measured"}])", "[]" })
		CHECK(read(*says(none), &told).ok && told.empty());

	// Refused: the disks go on being read on the same connection, with no login more.
	Bridge mock;
	const NovaDeviceCredential credential = mock.device(nova::protocol::default_scopes(nova::ClientKind::Desktop));
	NovaLink link;
	std::vector<NovaDisk> disks;
	CHECK(link.readDisks("127.0.0.1", mock.port, credential, {}, &disks).ok);
	mock.turnOff("telemetry.metrics");
	CHECK(!link.readSensors("127.0.0.1", mock.port, credential, {}, &told).ok && told.empty());
	CHECK(link.readDisks("127.0.0.1", mock.port, credential, {}, &disks).ok);
	CHECK_EQ(mock.logins.load(), 1);
	std::filesystem::remove_all(folder);
}

nova::ScopeSet controlScopes()
{
	nova::ScopeSet scopes = nova::protocol::default_scopes(nova::ClientKind::Desktop);
	scopes.add(nova::Scope::ManagePower);
	scopes.add(nova::Scope::ManageInstalls);
	return scopes;
}

ORBISLINK_TEST(the_console_is_turned_off_only_by_who_may_and_as_it_was_asked)
{
	Bridge mock;
	NovaLink link;
	const NovaDeviceCredential stranger = mock.device(nova::protocol::default_scopes(nova::ClientKind::Desktop));
	CHECK(!link.power("127.0.0.1", mock.port, stranger, {}, NovaPower::TurnOff).ok);
	const NovaDeviceCredential credential = mock.device(controlScopes());
	CHECK(link.power("127.0.0.1", mock.port, credential, {}, NovaPower::Restart).ok);
	for(int i = 0; i < 100; ++i)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		std::lock_guard<std::mutex> lock(mock.mutex);
		if(!mock.asked.empty())
			break;
	}
	{
		std::lock_guard<std::mutex> lock(mock.mutex);
		CHECK(mock.asked == std::vector<std::string> { "power.restart" });
	}
	mock.turnOff("power.off");
	CHECK_EQ(link.power("127.0.0.1", mock.port, credential, {}, NovaPower::TurnOff).code, std::string("CAPABILITY_UNSUPPORTED"));
}

ORBISLINK_TEST(a_path_is_in_one_of_the_two_places_or_in_none)
{
	std::string place, under;
	CHECK(novaPlaceOf("/data/pkg/a/b.pkg", &place, &under) && place == "pkg" && under == "a/b.pkg");
	CHECK(novaPlaceOf("/user/data/orbislink/staging/x/c.pkg", &place, &under) && place == "orbislink" && under == "x/c.pkg");
	for(const char *none : { "/data/pkg/", "/data/pkg", "/data/other/a.pkg", "http://192.0.2.10/data/pkg/a.pkg", "/data/pkg/../a.pkg",
			"/mnt/usb0/data/pkg/a.pkg", "" })
		CHECK(!novaPlaceOf(none, &place, &under));
}

ORBISLINK_TEST(the_consoles_queue_installs_as_any_other_installer)
{
	Bridge mock;
	const NovaDeviceCredential credential = mock.device(controlScopes());
	const auto installer = makeNovaInstaller("127.0.0.1", mock.port, [credential] { return credential; }, {});
	std::string why;
	CHECK(installer->probe(&why));
	CHECK(installer->onlyFromConsole() && installer->installsFromConsole());

	InstallTaskHandle handle;
	CHECK(!installer->installDirect({ "http://192.0.2.10/a.pkg" }, &handle).ok); // not on the console
	CHECK(!installer->installDirect({ "/data/pkg/none.pkg" }, &handle).ok);      // not there
	CHECK_EQ(handle.taskId, -1);
	const auto ends = [&](const char *path, int64_t size, const char *contentId) {
		InstallTaskHandle one;
		one.size = size;
		one.contentId = contentId;
		one.name = "Jogo de Exemplo";
		CHECK(installer->installDirect({ path }, &one).ok);
		CHECK(one.taskId >= 0);
		CHECK(installer->followAgain(one.taskId, path).ok);
		CHECK(!installer->followAgain(one.taskId, "/data/pkg/another.pkg").ok);
		TaskProgress progress;
		for(int i = 0; i < 100; ++i)
		{
			progress = TaskProgress();
			CHECK(installer->taskProgress(one.taskId, &progress).ok);
			if(progress.finished() || progress.handedOver || !progress.errorText.empty())
				break;
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		}
		return progress;
	};
	CHECK(ends("/data/pkg/sample-game.pkg", 1048576, "XX0000-TEST00001_00-0000000000000000").finished());
	const TaskProgress handed = ends("/data/orbislink/staging/tv/1/sample-unreadable.pkg", 262144, "XX0000-TEST00002_00-0000000000000000");
	CHECK(handed.handedOver && !handed.finished());
	const TaskProgress refused = ends("/data/pkg/sample-refused.pkg", 4096, "XX0000-TEST00003_00-0000000000000000");
	CHECK(!refused.finished() && !refused.errorText.empty());
	CHECK_EQ(static_cast<uint32_t>(refused.errorResult), 0x80990001u);

	// What is in the list, and taking one that waits off it.
	NovaLink link;
	NovaInstalls queue;
	const auto act = [&](NovaQueueAction action, const std::string &id = {}) {
		return link.installs("127.0.0.1", mock.port, credential, {}, action, id, &queue);
	};
	CHECK(act(NovaQueueAction::Pause).ok && queue.paused);
	CHECK_EQ(queue.rows.size(), static_cast<size_t>(3));
	InstallTaskHandle waits;
	waits.size = 1048576;
	waits.contentId = "XX0000-TEST00001_00-0000000000000000";
	CHECK(installer->installDirect({ "/data/pkg/sample-game.pkg" }, &waits).ok);
	TaskProgress progress;
	CHECK(installer->taskProgress(waits.taskId, &progress).ok && progress.waiting);
	CHECK(act(NovaQueueAction::List).ok);
	CHECK_EQ(queue.rows.front().title, std::string("sample-game.pkg")); // no name: its file's
	CHECK_EQ(queue.rows.front().addedBy, std::string("OrbisLink"));
	CHECK(installer->atWorkOn() == std::vector<std::string> { "/data/pkg/sample-game.pkg" }); // not those that ended
	CHECK(installer->stopTask(waits.taskId).ok);
	progress = TaskProgress();
	CHECK(installer->taskProgress(waits.taskId, &progress).ok && !progress.errorText.empty());
	CHECK(act(NovaQueueAction::Clear).ok && queue.rows.empty());
	CHECK(act(NovaQueueAction::Resume).ok && !queue.paused);

	// The part that installs is not there: as an installer that does not answer, which the app's queue waits for.
	mock.turnOff("installs.queue");
	const auto later = makeNovaInstaller("127.0.0.1", mock.port, [credential] { return credential; }, {});
	CHECK(!later->probe(&why) && !why.empty() && later->atWorkOn().empty());
	CHECK(later->installDirect({ "/data/pkg/sample-game.pkg" }, &waits).unavailable());
}

ORBISLINK_TEST(which_enablers_run_is_asked_on_the_connection_the_login_left_open)
{
	using Runs = NovaEnablers::Runs;
	Bridge mock;
	const NovaDeviceCredential credential = mock.device(nova::protocol::default_scopes(nova::ClientKind::Desktop));
	NovaLink link;
	NovaSessionInfo session;
	CHECK(link.login("127.0.0.1", mock.port, credential, &session, 5000, true).ok);
	NovaEnablers told;
	CHECK(link.readEnablers("127.0.0.1", mock.port, credential, session.identity, &told).ok);
	CHECK_EQ(mock.logins.load(), 1);
	CHECK(told.running() == std::vector<std::string> { "nexHEN" });
	CHECK(told.enablers.size() == 5 && told.enablers["etaHEN"] == Runs::No && told.enablers["GoldHEN"] == Runs::Unknown);
	CHECK(told.kstuff == Runs::Yes && told.toolbox == Runs::No);

	// Asked again it says what runs by then; another word than yes and no is no answer.
	mock.bridge.set_enablers({ { "running", { { "etahen", "yes" }, { "onionhen", "yes" } } }, { "kstuff", "unknown" }, { "toolbox", "yes" } });
	CHECK(link.readEnablers("127.0.0.1", mock.port, credential, {}, &told).ok);
	CHECK(told.running() == (std::vector<std::string> { "OnionHEN", "etaHEN" }));
	CHECK(told.enablers["nexHEN"] == Runs::Unknown && told.kstuff == Runs::Unknown && told.toolbox == Runs::Yes);

	// Gone: nobody runs, for all it knows. A login that closes leaves nothing open.
	mock.turnOff("system.enablers");
	link.close();
	CHECK_EQ(link.readEnablers("127.0.0.1", mock.port, credential, {}, &told).code, std::string("CAPABILITY_UNSUPPORTED"));
	CHECK(told.running().empty() && told.enablers.empty());
	CHECK(link.login("127.0.0.1", mock.port, credential, &session).ok);
	for(int i = 0; i < 100 && mock.bridge.connection_count() != 0; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	CHECK_EQ(mock.bridge.connection_count(), size_t(0));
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

ORBISLINK_TEST(the_remote_play_permission_is_asked_for_only_when_wanted_and_given_only_by_the_code_on_the_screen)
{
	for(const bool screen : { false, true })
		for(const bool wanted : { false, true })
		{
			Bridge mock(screen);
			NovaLink link;
			CHECK(link.beginPairing("127.0.0.1", mock.port, "OrbisLink", 5000, false, wanted).ok);
			CHECK_EQ(link.codeOnScreen(), screen && wanted);
			NovaDeviceCredential credential;
			CHECK(link.completePairing("246810", &credential).ok);
			CHECK(credential.grantedScopes
				== (screen && wanted ? remotePlayScopes() : nova::protocol::default_scopes(nova::ClientKind::Desktop)).to_strings());
		}
}

ORBISLINK_TEST(the_signed_in_users_say_apart_no_account_and_not_said)
{
	Bridge mock;
	mock.bridge.set_remoteplay(nlohmann::json::parse(R"({"registered": null, "users": [
		{"user_id": 268435457, "name": "Player\u202e One", "account_id": "AQIDBAUGBwg=", "foreground": true},
		{"user_id": 268435458, "name": "", "account_id": null, "foreground": false},
		{"user_id": 268435459, "name": "Guest", "foreground": false}]})"));
	NovaLink link;
	std::vector<NovaRemotePlayUser> users;
	const NovaLinkResult read = link.remotePlayUsers("127.0.0.1", mock.port, mock.device(remotePlayScopes()), {}, &users);
	CHECK(novaRemotePlayOutcome(read) == NovaRemotePlayOutcome::Done);
	CHECK_EQ(users.size(), size_t(3));
	CHECK_EQ(users[0].userId, 268435457);
	CHECK_EQ(users[0].name, std::string("Player One")); // what turns text around is taken out
	CHECK(users[0].account == NovaRemotePlayUser::Account::Known && users[0].foreground);
	CHECK_EQ(users[0].accountId, std::string("AQIDBAUGBwg="));
	CHECK(users[1].account == NovaRemotePlayUser::Account::None && users[1].accountId.empty());
	CHECK(users[2].account == NovaRemotePlayUser::Account::NotSaid && users[2].accountId.empty() && !users[2].foreground);
}

ORBISLINK_TEST(a_registration_takes_one_login_and_leaves_no_pin_nor_account_in_the_log)
{
	Bridge mock;
	std::mutex mutex;
	std::string log;
	Logger::instance().setSink([&](LogLevel, const std::string &line) {
		std::lock_guard<std::mutex> lock(mutex);
		log += line + "\n";
	});
	const NovaDeviceCredential credential = mock.device(remotePlayScopes());
	const std::optional<bool> answers[] = { true, false, std::nullopt };
	std::vector<std::string> pins;
	for(const std::optional<bool> &answer : answers)
	{
		nlohmann::json console = { { "registered", nullptr },
			{ "users",
				{ { { "user_id", 1 }, { "name", "Player One" }, { "account_id", "AQIDBAUGBwg=" }, { "foreground", true } } } } };
		if(answer)
			console["registered"] = *answer;
		mock.bridge.set_remoteplay(console);
		mock.logins = 0;
		NovaLink link;
		std::vector<NovaRemotePlayUser> users;
		NovaRegistrationPin pin;
		std::optional<bool> registered = !answer.value_or(false);
		CHECK(link.remotePlayUsers("127.0.0.1", mock.port, credential, {}, &users).ok);
		CHECK(link.beginRegistration("127.0.0.1", mock.port, credential, {}, &pin).ok);
		CHECK(pin.pin.size() == 8 && pin.expiresInS == 120);
		pins.push_back(pin.pin);
		CHECK(link.endRegistration(&registered).ok);
		CHECK(registered == answer);
		CHECK_EQ(mock.logins.load(), 1);
		// Ended: closed, and there is nothing more to end.
		CHECK(novaRemotePlayOutcome(link.endRegistration(&registered)) == NovaRemotePlayOutcome::Network);
	}
	Logger::instance().setSink(nullptr);
	CHECK(mock.shown() == std::vector<std::string>(3, "NOVA (OrbisLink): Remote Play registration started"));
	for(const std::string &secret : pins)
		CHECK(log.find(secret) == std::string::npos);
	CHECK(log.find("AQIDBAUGBwg") == std::string::npos && log.find("Player One") == std::string::npos);
}

ORBISLINK_TEST(one_registration_at_a_time_and_closing_the_link_gives_it_up)
{
	Bridge mock;
	const NovaDeviceCredential mine = mock.device(remotePlayScopes());
	const NovaDeviceCredential another = mock.device(remotePlayScopes());
	NovaRegistrationPin pin, other;
	{
		NovaLink link;
		CHECK(link.beginRegistration("127.0.0.1", mock.port, mine, {}, &pin).ok);
		const NovaLinkResult busy = NovaLink().beginRegistration("127.0.0.1", mock.port, another, {}, &other);
		CHECK(novaRemotePlayOutcome(busy) == NovaRemotePlayOutcome::Busy);
		CHECK(busy.retryAfterMs > 0 && busy.retryAfterMs <= 120000);
		CHECK(other.pin.empty());
		CHECK(link.beginRegistration("127.0.0.1", mock.port, mine, {}, &pin).ok); // a new one of its own
	}
	bool freed = false; // the Bridge sees the connection end a moment later
	NovaLink link;
	for(int i = 0; i < 50 && !freed; ++i)
	{
		freed = link.beginRegistration("127.0.0.1", mock.port, another, {}, &other).ok;
		if(!freed)
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
	}
	CHECK(freed);
	// Lost with a PIN alive: nothing is asked again, it ended with the connection.
	mock.bridge.drop_connections();
	std::optional<bool> registered = true;
	CHECK(novaRemotePlayOutcome(link.endRegistration(&registered)) == NovaRemotePlayOutcome::Network);
	CHECK(!registered);
}

ORBISLINK_TEST(a_link_open_to_one_console_never_answers_for_another)
{
	Bridge one, two;
	const NovaDeviceCredential first = one.device(remotePlayScopes()), second = two.device(remotePlayScopes());
	two.bridge.set_remoteplay(nlohmann::json::parse(
		R"({"registered": false, "users": [{"user_id": 7, "name": "Second", "account_id": "AQAAAAAAAAA=", "foreground": true}]})"));
	NovaLink link;
	std::vector<NovaRemotePlayUser> users;
	NovaRegistrationPin pin;
	std::vector<NovaDisk> disks;
	CHECK(link.remotePlayUsers("127.0.0.1", one.port, first, {}, &users).ok);
	CHECK(link.remotePlayUsers("127.0.0.1", two.port, second, {}, &users).ok);
	CHECK(users.size() == 1 && users[0].name == "Second");
	CHECK(link.remotePlayUsers("127.0.0.1", one.port, first, {}, &users).ok);
	CHECK(link.beginRegistration("127.0.0.1", two.port, second, {}, &pin).ok);
	CHECK(one.shown().empty());
	CHECK_EQ(two.shown().size(), size_t(1));
	CHECK(link.readDisks("127.0.0.1", one.port, first, {}, &disks).ok);
	CHECK_EQ(one.logins.load(), 3);
	CHECK_EQ(two.logins.load(), 2);
	// Another device of the same console is another login too.
	CHECK(link.remotePlayUsers("127.0.0.1", one.port, one.device(remotePlayScopes()), {}, &users).ok);
	CHECK_EQ(one.logins.load(), 4);
}

ORBISLINK_TEST(each_way_a_registration_does_not_start_is_told_apart)
{
	Bridge mock(false, true);
	const NovaDeviceCredential credential = mock.device(remotePlayScopes());
	NovaRegistrationPin pin;
	NovaLinkResult result;
	const auto begin = [&](const NovaDeviceCredential &with, const provider::NovaIdentity &known = {}) {
		result = NovaLink().beginRegistration("127.0.0.1", mock.port, with, known, &pin);
		CHECK(result.ok != pin.pin.empty());
		return novaRemotePlayOutcome(result);
	};
	CHECK(begin(mock.device(nova::protocol::default_scopes(nova::ClientKind::Desktop))) == NovaRemotePlayOutcome::NotAllowed);
	NovaDeviceCredential stranger = credential;
	stranger.deviceId = "dev-unknown";
	CHECK(begin(stranger) == NovaRemotePlayOutcome::NotPaired);
	provider::NovaIdentity known;
	known.helloProvider = "another";
	CHECK(begin(credential, known) == NovaRemotePlayOutcome::Failed);
	CHECK(mock.shown().empty());

	mock.bridge.set_remoteplay(nlohmann::json::parse(R"({"users": [], "registered": false, "refuses": "0x80FC0000"})"));
	CHECK(begin(credential) == NovaRemotePlayOutcome::Refused);
	CHECK_EQ(result.consoleCode, std::string("0x80FC0000"));
	mock.bridge.set_remoteplay(nlohmann::json::parse(R"({"users": [], "registered": false, "refuses": "<b>not a code</b>"})"));
	CHECK(begin(credential) == NovaRemotePlayOutcome::Refused);
	CHECK(result.consoleCode.empty());
	CHECK(begin(credential) == NovaRemotePlayOutcome::Refused);
	CHECK(begin(credential) == NovaRemotePlayOutcome::Wait); // 3 a minute
	CHECK(result.retryAfterMs > 0);

	// Alive but never asked for: not of this device, as after it expired.
	NovaLink link;
	std::vector<NovaRemotePlayUser> users;
	std::optional<bool> registered;
	CHECK(link.remotePlayUsers("127.0.0.1", mock.port, credential, {}, &users).ok);
	CHECK(users.empty());
	CHECK(novaRemotePlayOutcome(link.endRegistration(&registered)) == NovaRemotePlayOutcome::Ended);

	nova::Capability capability;
	capability.id = "remoteplay.register";
	capability.supported = true;
	mock.bridge.set_capability(capability);
	CHECK(begin(credential) == NovaRemotePlayOutcome::Unavailable);
	mock.turnOff("remoteplay.register");
	CHECK(begin(credential) == NovaRemotePlayOutcome::Off);
	// A NOVA from before the function.
	result = NovaLinkResult();
	result.code = "METHOD_NOT_FOUND";
	CHECK(novaRemotePlayOutcome(result) == NovaRemotePlayOutcome::Missing);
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
	scopes.add(nova::Scope::PairRemotePlay);
	const NovaDeviceCredential credential = mock.device(scopes);
	const int limit = 500;
	std::vector<NovaDisk> disks;
	NovaSessionInfo session;
	NovaDeviceCredential paired;
	std::vector<NovaRemotePlayUser> users;
	NovaRegistrationPin pin;
	std::optional<bool> registered;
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
		{ "remoteplay.users",
			[&](NovaLink &link, uint16_t port) {
				return link.remotePlayUsers("127.0.0.1", port, credential, {}, &users, limit);
			} },
		{ "remoteplay.register.begin",
			[&](NovaLink &link, uint16_t port) {
				return link.beginRegistration("127.0.0.1", port, credential, {}, &pin, limit);
			} },
		{ "remoteplay.register.end",
			[&](NovaLink &link, uint16_t port) {
				CHECK(link.remotePlayUsers("127.0.0.1", port, credential, {}, &users, limit).ok);
				return link.endRegistration(&registered, limit);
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
	CHECK(mock.shown().empty() && !paired.valid() && pin.pin.empty() && !registered);
}

TEST_MAIN()
