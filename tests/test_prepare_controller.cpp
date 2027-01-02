// SPDX-License-Identifier: AGPL-3.0-or-later
//
// "Prepare the console" as its screen drives it: the lines in words, and registering for Remote Play through NOVA-SDK's mock
// Bridge with no PIN typed. Remote Play's own registration is played by the test.
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/nova/nova_credentials.h"
#include "orbislink/nova/nova_link.h"
#include "orbislink/qt/prepare_controller.h"
#include "orbislink/qt/prepare_secrets.h"
#include "test_support.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QVariantMap>

#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#ifdef ORBISLINK_HAS_NOVA
#include <nova/mock_bridge.hpp>
#endif

using namespace orbislink;

namespace {

bool waitFor(const std::function<bool()> &done, qint64 ms = 10000)
{
	QElapsedTimer timer;
	timer.start();
	while(!done() && timer.elapsed() < ms)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
	return done();
}

// The app around the screen.
struct App
{
	PrepareFacts facts;
	PrepareController::Console console;
	std::vector<std::pair<std::string, std::string>> registrations; // what Remote Play was given
	int cancelled = 0;
	bool takes = true;

	App()
	{
		facts.chosen = facts.checked = facts.novaBuilt = facts.streamBuilt = facts.jailbreak = facts.ftp = facts.installs = true;
		facts.kind = "ps5";
		facts.jailbreakName = "nexHEN";
		facts.installerPort = 9090;
		facts.novaState = "on";
		facts.registerState = "ready";
		console.id = "test-host-a";
		console.address = "127.0.0.1";
		console.name = "Living room";
	}
	PrepareController::Host host()
	{
		PrepareController::Host host;
		host.facts = [this]() { return facts; };
		host.console = [this]() { return console; };
		host.ways = [](bool installer) { return QString(installer ? "installer ways" : "ftp ways"); };
		host.identity = []() { return provider::NovaIdentity(); };
		host.registerConsole = [this](const std::string &pin, const std::string &account) {
			registrations.emplace_back(pin, account);
			return takes;
		};
		host.cancelRegistering = [this]() { ++cancelled; };
		return host;
	}
};

QVariantMap line(const PrepareController &prepare, const char *id)
{
	for(const QVariant &one : prepare.lines())
		if(one.toMap().value("id") == QLatin1String(id))
			return one.toMap();
	return {};
}

} // namespace

ORBISLINK_TEST(a_secret_is_written_over_before_it_is_emptied)
{
	std::string pin = "01234567";
	const char *at = pin.data();
	wipeText(&pin);
	CHECK(pin.empty() && pin.data() == at);
	for(int i = 0; i < 8; ++i)
		CHECK_EQ(static_cast<int>(at[i]), 0);
}

ORBISLINK_TEST(the_account_ids_and_the_pin_are_written_over_together)
{
	PrepareController::Secrets secrets;
	secrets.users.resize(2);
	std::vector<std::string *> all { &secrets.pin.pin };
	for(NovaRemotePlayUser &user : secrets.users)
		all.push_back(&user.accountId);
	std::vector<const char *> at;
	for(std::string *one : all)
	{
		*one = "01234567";
		at.push_back(one->data());
	}
	secrets.wipe();
	for(size_t i = 0; i < all.size(); ++i)
	{
		CHECK(all[i]->empty() && all[i]->data() == at[i]);
		for(int byte = 0; byte < 8; ++byte)
			CHECK_EQ(static_cast<int>(at[i][byte]), 0);
	}
}

ORBISLINK_TEST(each_line_has_a_sentence_and_changes_are_told_once)
{
	App app;
	PrepareController prepare(app.host());
	int told = 0;
	QObject::connect(&prepare, &PrepareController::changed, [&told]() { ++told; });
	CHECK_EQ(prepare.lines().size(), 6);
	CHECK(line(prepare, "remoteplay")["action"] == "register");
	prepare.refresh();
	CHECK_EQ(told, 0);

	// Whatever there is to say, no line is left without its words.
	for(const char *kind : { "", "ps4", "ps5" })
		for(int i = 0; i < 1 << 9; ++i)
		{
			const auto bit = [i](int n) { return (i >> n & 1) != 0; };
			app.facts = PrepareFacts();
			app.facts.kind = kind;
			app.facts.chosen = bit(0);
			app.facts.checked = bit(1);
			app.facts.jailbreak = app.facts.ftp = bit(2);
			app.facts.installs = bit(3);
			app.facts.installerPort = bit(4) ? 12800 : 9999;
			app.facts.novaBuilt = app.facts.streamBuilt = bit(5);
			app.facts.seen = bit(6) ? PrepareFacts::Seen::Rest : bit(7) ? PrepareFacts::Seen::On : PrepareFacts::Seen::Silent;
			app.facts.novaState = bit(8) ? "error" : "off";
			app.facts.novaAction = "connect";
			app.facts.nexHenFolder = bit(3);
			prepare.refresh();
			for(const QVariant &one : prepare.lines())
			{
				const QVariantMap row = one.toMap();
				CHECK(!row["title"].toString().isEmpty() && !row["text"].toString().isEmpty() && !row["stateText"].toString().isEmpty());
				CHECK_EQ(row["action"].toString().isEmpty(), row["actionText"].toString().isEmpty());
			}
		}
	CHECK(told > 0);
	app.facts = App().facts;
	for(const char *state : { "off", "refused", "missing", "unavailable", "" })
	{
		app.facts.registerState = state;
		prepare.refresh();
		CHECK(!line(prepare, "remoteplay")["text"].toString().isEmpty() && !line(prepare, "remoteplay")["actionText"].toString().isEmpty());
	}
}

#ifdef ORBISLINK_HAS_NOVA

namespace {

const char *const kOne = R"({"registered": true, "users": [
	{"user_id": 1, "name": "Player One", "account_id": "AQIDBAUGBwg=", "foreground": true}]})";
const char *const kThree = R"({"registered": true, "users": [
	{"user_id": 1, "name": "Player One", "account_id": "AQIDBAUGBwg=", "foreground": false},
	{"user_id": 2, "name": "Player Two", "account_id": "AgIDBAUGBwg=", "foreground": true},
	{"user_id": 3, "name": "Guest", "account_id": null, "foreground": false}]})";

struct Console
{
	std::mutex mutex;
	int notices = 0;
	std::unique_ptr<nova::mock::MockBridge> bridge;
	App app;

	explicit Console(const char *users)
	{
		nova::mock::MockBridgeConfig config;
		config.fixtures_dir = NOVA_SDK_FIXTURES;
		config.rate_limits = false;
		config.on_notice = [this](const std::string &) {
			std::lock_guard<std::mutex> lock(mutex);
			++notices;
		};
		bridge = std::make_unique<nova::mock::MockBridge>(config);
		app.console.novaPort = bridge->listen("127.0.0.1", 0).value();
		bridge->set_remoteplay(nlohmann::json::parse(users));
		nova::ScopeSet scopes = nova::protocol::default_scopes(nova::ClientKind::Desktop);
		scopes.add(nova::Scope::PairRemotePlay);
		const nova::DeviceCredentials made = bridge->add_device("OrbisLink", nova::ClientKind::Desktop, scopes);
		NovaDeviceCredential credential;
		credential.consoleId = "test-host-a";
		credential.address = "127.0.0.1";
		credential.deviceId = made.device_id;
		credential.deviceSecret = made.device_secret;
		credential.clientName = "OrbisLink";
		std::remove(NovaCredentialStore::defaultPath().c_str());
		CHECK(NovaCredentialStore(NovaCredentialStore::defaultPath()).save(credential));
	}
	int shown()
	{
		std::lock_guard<std::mutex> lock(mutex);
		return notices;
	}
	// Every connection closed: the PIN ended there too.
	bool closed() { return waitFor([this]() { return bridge->connection_count() == 0; }); }
};

} // namespace

ORBISLINK_TEST(one_user_registers_with_two_presses_and_nothing_typed)
{
	Console console(kOne);
	std::mutex mutex;
	std::string log;
	Logger::instance().setSink([&](LogLevel, const std::string &text) {
		std::lock_guard<std::mutex> lock(mutex);
		log += text + "\n";
	});
	PrepareController prepare(console.app.host());
	prepare.startRegistering();
	// The warning is on the screen: the console was asked for nothing, not even who is signed in.
	CHECK(prepare.step() == "warn");
	waitFor([]() { return false; }, 200);
	CHECK(prepare.step() == "warn" && console.bridge->connection_count() == 0 && prepare.users().isEmpty());

	prepare.registerNow();
	prepare.registerNow(); // pressed twice
	CHECK(prepare.step() == "asking");
	CHECK(waitFor([&]() { return !console.app.registrations.empty(); }));
	CHECK_EQ(console.shown(), 1);
	CHECK_EQ(console.app.registrations.size(), size_t(1));
	const auto given = console.app.registrations.front();
	CHECK(given.first.size() == 8 && given.second == "AQIDBAUGBwg=");
	CHECK(prepare.step() == "registering");
	prepare.registrationEnded(true, {});
	CHECK(prepare.step() == "done" && prepare.users().isEmpty() && prepare.user() == -1);
	CHECK(console.closed());
	prepare.giveUp();
	CHECK(prepare.step().isEmpty() && console.app.cancelled == 0);
	Logger::instance().setSink(nullptr);
	CHECK(log.find(given.first) == std::string::npos && log.find("AQIDBAUGBwg") == std::string::npos
		&& log.find("Player One") == std::string::npos);
}

ORBISLINK_TEST(with_several_users_the_one_in_front_is_proposed_and_one_with_no_account_is_not_taken)
{
	Console console(kThree);
	PrepareController prepare(console.app.host());
	prepare.startRegistering();
	prepare.registerNow();
	CHECK(waitFor([&]() { return prepare.step() == "confirm"; }));
	CHECK(console.shown() == 0 && console.app.registrations.empty());
	CHECK_EQ(prepare.users().size(), 3);
	CHECK_EQ(prepare.user(), 1);
	CHECK(!prepare.users().first().toMap().contains("accountId"));
	CHECK(!prepare.users().last().toMap()["usable"].toBool());
	CHECK(prepare.users().last().toMap()["none"].toBool()); // said so: it has no account
	prepare.chooseUser(2);
	prepare.chooseUser(7);
	CHECK_EQ(prepare.user(), 1);
	prepare.chooseUser(0);
	prepare.registerNow();
	CHECK(waitFor([&]() { return !console.app.registrations.empty(); }));
	CHECK_EQ(console.app.registrations.front().second, std::string("AQIDBAUGBwg="));
	// Refused by the console: said, and tried again only by a press, with a PIN of its own.
	prepare.registrationEnded(false, "The console said no.");
	CHECK(prepare.step() == "failed" && prepare.next() == "again" && prepare.message() == "The console said no.");
	CHECK(console.closed());
	CHECK_EQ(console.shown(), 1);
	prepare.startRegistering();
	prepare.registerNow();
	CHECK(waitFor([&]() { return prepare.step() == "confirm"; }));
	CHECK_EQ(console.shown(), 1);
	prepare.registerNow();
	CHECK(waitFor([&]() { return console.app.registrations.size() == 2; }));
	// Remote Play is busy with something else.
	prepare.registrationEnded(false, "The console said no.");
	console.app.takes = false;
	prepare.startRegistering();
	prepare.registerNow();
	CHECK(waitFor([&]() { return prepare.step() == "confirm"; }));
	prepare.registerNow();
	CHECK(waitFor([&]() { return prepare.step() == "failed"; }));
	CHECK(prepare.message().contains("another console"));
	CHECK(console.closed());
}

ORBISLINK_TEST(nobody_signed_in_or_no_account_says_what_to_do)
{
	const struct { const char *users, *said; } cases[] = {
		{ R"({"registered": null, "users": []})", "No one is signed in" },
		{ R"({"registered": null, "users": [{"user_id": 1, "name": "Guest", "account_id": null, "foreground": true}]})", "no PSN account" },
		{ R"({"registered": null, "users": [{"user_id": 1, "name": "Guest", "foreground": true}]})", "did not say which" },
	};
	for(const auto &one : cases)
	{
		Console console(one.users);
		PrepareController prepare(console.app.host());
		prepare.startRegistering();
		prepare.registerNow();
		CHECK(waitFor([&]() { return prepare.step() == "failed"; }));
		CHECK(prepare.message().contains(one.said));
		CHECK(console.closed());
	}
}

ORBISLINK_TEST(closing_or_another_console_gives_the_pin_up_at_every_step)
{
	for(const bool another : { false, true })
		for(const char *until : { "warn", "asking", "confirm", "begin", "registering" })
		{
			Console console(kThree);
			PrepareController prepare(console.app.host());
			const std::string at = until;
			prepare.startRegistering();
			if(at != "warn")
				prepare.registerNow();
			if(at != "warn" && at != "asking")
			{
				CHECK(waitFor([&]() { return prepare.step() == "confirm"; }));
				if(at != "confirm")
					prepare.registerNow();
				if(at == "registering")
					CHECK(waitFor([&]() { return !console.app.registrations.empty(); }));
			}
			if(another)
			{
				console.app.console.address = "192.0.2.60";
				prepare.refresh();
			}
			else
				prepare.giveUp();
			CHECK(prepare.step().isEmpty() && prepare.users().isEmpty());
			CHECK(console.closed());
			waitFor([]() { return false; }, 50); // what was on its way is dropped
			CHECK(prepare.step().isEmpty());
			CHECK_EQ(console.app.registrations.size(), size_t(at == "registering"));
			CHECK_EQ(console.app.cancelled, at == "registering" ? 1 : 0);
			if(at != "registering" || another)
				continue;
			// The end of the one given up is not taken for the next one's.
			prepare.startRegistering();
			prepare.registerNow();
			CHECK(waitFor([&]() { return prepare.step() == "confirm"; }));
			prepare.registerNow();
			CHECK(waitFor([&]() { return console.app.registrations.size() == 2; }));
			prepare.registrationEnded(false, "The console said no.");
			CHECK(prepare.step() == "registering");
			prepare.registrationEnded(true, {});
			CHECK(prepare.step() == "done");
		}
}

// One made by hand ends too, and is none of this screen's.
ORBISLINK_TEST(a_registration_made_by_hand_changes_nothing_here)
{
	Console console(kThree);
	PrepareController prepare(console.app.host());
	prepare.registrationEnded(true, {});
	CHECK(prepare.step().isEmpty());
	prepare.startRegistering();
	prepare.registerNow();
	CHECK(waitFor([&]() { return prepare.step() == "confirm"; }));
	prepare.registrationEnded(false, "The console said no.");
	CHECK(prepare.step() == "confirm");
}

ORBISLINK_TEST(every_outcome_has_words_and_a_way_on)
{
	const struct { const char *code, *next; } cases[] = {
		{ "METHOD_NOT_FOUND", "" }, { "CAPABILITY_UNSUPPORTED", "allow" }, { "PERMISSION_DENIED", "pair" },
		{ "UNAUTHENTICATED", "pair" }, { "CAPABILITY_UNAVAILABLE", "again" }, { "CONFLICT", "again" },
		{ "RATE_LIMITED", "again" }, { "BACKEND_ERROR", "again" }, { "NOT_FOUND", "again" },
		{ "TRANSPORT_ERROR", "again" }, { "INTERNAL", "again" },
	};
	QStringList said;
	for(const auto &one : cases)
	{
		NovaLinkResult result;
		result.code = one.code;
		result.retryAfterMs = 4200;
		result.message = "<b>from the network</b>";
		const auto [text, next] = PrepareController::explain(result);
		CHECK(!text.isEmpty() && !text.contains("<b>") && !said.contains(text));
		CHECK_EQ(next.toStdString(), std::string(one.next));
		said << text;
	}
	CHECK(said[5].contains("5 second") && said[6].contains("5 second"));
}

#endif

int main(int argc, char **argv)
{
	// The pairing store lives in a folder of its own, not the user's.
	QTemporaryDir home;
	qputenv("XDG_CONFIG_HOME", home.path().toUtf8());
	qputenv("APPDATA", home.path().toUtf8());
	QCoreApplication app(argc, argv);
	return orbislink_test::runAll();
}
