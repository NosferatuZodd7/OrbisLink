// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What "Prepare the console" knows and does through the app's own controllers (prepare_host.h): whether it is a PS4 or a PS5
// and who says so, where its installer may be asked, and what Remote Play is given. The console is this PC: nothing answers
// there but what a test starts.
#include "fake_ftp_server.h"
#include "fake_http_server.h"
#include "orbislink/providers/console_said.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/diagnostics.h"
#include "orbislink/qt/nova_controller.h"
#include "orbislink/qt/payloads_controller.h"
#include "orbislink/qt/prepare_host.h"
#include "orbislink/qt/stream_controller.h"
#include "orbislink/settings/settings_store.h"
#include "test_support.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QTemporaryDir>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

using namespace orbislink;

// These need the whole app: no test asks for them.
QString Diagnostics::report(AppController *) { return {}; }
QString Diagnostics::write(AppController *, const QString &, QString *, bool) { return {}; }
bool PayloadsController::fetchFromLibrary(const QString &, const std::atomic<bool> *, std::vector<uint8_t> *, QString *, QString *, bool)
{
	return false;
}

namespace {

const std::string kHost = "127.0.0.1";

bool waitFor(const std::function<bool()> &done, qint64 ms = 20000)
{
	QElapsedTimer timer;
	timer.start();
	while(!done() && timer.elapsed() < ms)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
	return done();
}

// The app as it starts with one console saved.
struct Started
{
	std::unique_ptr<AppController> app;
	std::unique_ptr<NovaController> nova;
	StreamController stream;
	PrepareController::Host host;

	explicit Started(const std::string &type, uint16_t ftpPort = orbislink::test::closedPort(),
		uint16_t installerPort = orbislink::test::closedPort(), const std::string &hostId = {})
	{
		provider::forgetConsoleSaid(kHost);
		std::error_code ignored;
		std::filesystem::remove_all(SettingsStore::defaultDirectory(), ignored);
		Settings settings;
		ConsoleEntry console;
		console.name = "Sala";
		console.address = settings.consoleAddress = kHost;
		console.type = type;
		console.hostId = hostId;
		console.ftpPort = ftpPort;
		console.installerPort = installerPort;
		settings.consoles = { console };
		settings.httpBindAddress = kHost;
		settings.checkForUpdates = false;
		SettingsStore::ensureDirectory(SettingsStore::defaultDirectory());
		SettingsStore(SettingsStore::defaultSettingsPath()).save(settings);
		app = std::make_unique<AppController>();
		nova = std::make_unique<NovaController>(NovaController::Host { [this]() -> const Settings & { return app->settings(); },
			[this](const std::function<void(Settings &)> &change) { app->updateSettings(change); }, nullptr });
		stream.at = QString::fromStdString(kHost);
		host = prepareHost(app.get(), nova.get(), &stream);
	}
	std::string type() const { return app->settings().consoles.front().type; }
	void say(bool ps5) { app->setConsoleKind(QString::fromStdString(kHost), ps5); }
	bool checked() { return waitFor([this]() { return host.facts().checked; }); }
};

} // namespace

ORBISLINK_TEST(the_answer_ps4_or_ps5_is_kept_and_can_be_changed)
{
	Started one("");
	CHECK_EQ(one.host.facts().kind, std::string());
	CHECK(!one.host.facts().kindByPerson);
	one.say(true);
	CHECK_EQ(one.type(), std::string("ps5"));
	CHECK_EQ(one.host.facts().kind, std::string("ps5"));
	CHECK(one.host.facts().kindByPerson);
	one.say(false);
	CHECK_EQ(one.type(), std::string("ps4"));
	CHECK_EQ(one.host.facts().kind, std::string("ps4"));

	// Not against the console.
	provider::consoleAnswered(kHost, false);
	one.say(true);
	CHECK_EQ(one.type(), std::string("ps4"));
	CHECK(!one.host.facts().kindByPerson);
}

ORBISLINK_TEST(port_9090_is_set_on_a_ps5_only)
{
	for(const char *type : { "", "ps4" })
	{
		Started one(type);
		const uint16_t before = one.app->activeInstallerPort();
		one.app->useInstallerPort(9090);
		CHECK_EQ(one.app->activeInstallerPort(), before);
	}
	Started ps5("ps5");
	ps5.app->useInstallerPort(9090);
	CHECK_EQ(ps5.app->activeInstallerPort(), static_cast<uint16_t>(9090));

	Started gold("ps5");
	const uint16_t before = gold.app->activeInstallerPort();
	provider::consoleHasFolders(kHost, { "GoldHEN", "nexHEN" });
	CHECK(gold.host.facts().goldHen);
	CHECK_EQ(usualInstallerPort(gold.host.facts()), static_cast<uint16_t>(12800));
	gold.app->useInstallerPort(9090);
	CHECK_EQ(gold.app->activeInstallerPort(), before);
}

// Its type came from its own answer to Remote Play, which also gave its host-id: GoldHEN's folder alone takes nothing away.
ORBISLINK_TEST(a_ps5_that_said_so_keeps_port_9090_with_goldhens_folder)
{
	const QString at = QString::fromStdString(kHost), id = QStringLiteral("1122334455BB");
	Started one("ps5", orbislink::test::closedPort(), orbislink::test::closedPort(), id.toStdString());
	provider::consoleHasFolders(kHost, { "GoldHEN", "nexHEN" });
	CHECK(!one.host.facts().goldHen);
	one.app->useInstallerPort(9090);
	CHECK_EQ(one.app->activeInstallerPort(), static_cast<uint16_t>(9090));
	// Moved: another may be there by now.
	CHECK(one.app->updateConsole(at, QStringLiteral("Sala"), QStringLiteral("127.0.0.2")));
	provider::consoleHasFolders(kHost, { "GoldHEN" });
	CHECK_EQ(provider::consoleSaid(kHost).kind, std::string("ps4"));

	Started told("ps5");
	provider::consoleHasFolders(kHost, { "GoldHEN", "nexHEN" });
	CHECK(told.host.facts().goldHen);
	told.app->rememberConsoleType(at, true, id); // it answers
	CHECK(!told.host.facts().goldHen);

	Started ps4("ps4", orbislink::test::closedPort(), orbislink::test::closedPort(), id.toStdString());
	ps4.say(true); // nobody says it for the one that said it itself
	CHECK_EQ(ps4.type(), std::string("ps4"));
}

ORBISLINK_TEST(a_ps4_saved_as_a_ps5_is_put_right)
{
	Started one("ps5");
	provider::consoleAnswered(kHost, false);
	CHECK_EQ(one.host.facts().kind, std::string("ps4")); // at once, whatever is saved
	one.app->checkServicesNow();
	CHECK(waitFor([&one]() { return one.type() == "ps4"; }));
}

// The router gave this one's address to another: it is not taken for it, by whatever it says.
ORBISLINK_TEST(another_console_at_its_address_changes_nothing_saved)
{
	const std::string id = "1122334455BB", other = "AABBCCDDEE01";
	const auto checkedOnce = [](Started &one) { // a check began and ended after what was said
		CHECK(one.checked());
		one.app->checkServicesNow();
		QElapsedTimer timer;
		timer.start();
		waitFor([&]() { return timer.elapsed() > 4000 || one.app->settings().consoles.front().type == "ps4"; });
	};
	{
		Started one("ps5", orbislink::test::closedPort(), orbislink::test::closedPort(), id);
		provider::consoleAnswered(kHost, false, other);
		checkedOnce(one);
		CHECK_EQ(one.type(), std::string("ps5"));
		CHECK_EQ(one.app->settings().consoles.front().hostId, id);
	}
	{
		Started one("ps5", orbislink::test::closedPort(), orbislink::test::closedPort(), id);
		provider::consoleGreeted(kHost, "220 GoldHEN FTP"); // and does not say who it is
		checkedOnce(one);
		CHECK_EQ(one.type(), std::string("ps5"));
	}
	Started one("ps5", orbislink::test::closedPort(), orbislink::test::closedPort(), id);
	provider::consoleAnswered(kHost, false, "11:22:33:44:55:bb"); // itself
	checkedOnce(one);
	CHECK_EQ(one.type(), std::string("ps4"));
}

// What was said at an address is of the console that was there.
ORBISLINK_TEST(a_console_that_moves_is_not_taken_for_the_one_that_was_there)
{
	const QString at = QString::fromStdString(kHost), to = QStringLiteral("127.0.0.3");
	const std::string id = "1122334455BB";
	const auto goldHenAtBoth = [&]() {
		for(const std::string &address : { kHost, to.toStdString() })
			provider::consoleGreeted(address, "220 GoldHEN FTP");
	};
	{
		Started one("ps5", orbislink::test::closedPort(), orbislink::test::closedPort(), id);
		CHECK(one.checked());
		one.app->setNetworkSearch([&]() { return std::vector<Sighting> { { to.toStdString(), id } }; });
		goldHenAtBoth();
		one.app->findMovedConsoles({ at }, true, {});
		CHECK(waitFor([&]() { return one.app->consoleAddress() == to; }));
		CHECK(provider::consoleSaid(to.toStdString()).kind.empty());
		CHECK(provider::consoleSaid(kHost).kind.empty());
		CHECK(provider::takesPs5Port(to.toStdString()));
	}
	{
		Started one("ps5"); // typed in Settings
		CHECK(one.checked());
		goldHenAtBoth();
		one.app->applySettings({ { QStringLiteral("consoleAddress"), to } });
		CHECK_EQ(one.app->consoleAddress().toStdString(), to.toStdString());
		CHECK(provider::consoleSaid(to.toStdString()).kind.empty());
	}
	provider::forgetConsoleSaid(to.toStdString());
}

ORBISLINK_TEST(the_jailbreak_says_the_kind_that_nobody_said)
{
	for(const auto &[folder, kind] : { std::pair { "GoldHEN", "ps4" }, { "etaHEN", "ps5" }, { "nexHEN", "" } })
	{
		orbislink::test::FakeFtpServer ftp; // each on another port: its folders are not read from the one before
		CHECK(ftp.start());
		ftp.makeFolder(std::string("/data/") + folder);
		Started one("", ftp.port());
		CHECK(waitFor([&one, name = folder]() { return one.host.facts().jailbreakName == name; }));
		CHECK_EQ(one.host.facts().kind, std::string(kind));
		CHECK(one.host.facts().ftp && one.host.facts().jailbreak);
	}
}

ORBISLINK_TEST(remote_play_is_given_the_pin_and_the_account_each_in_its_place)
{
	Started one("ps5");
	CHECK(one.host.registerConsole("01234567", "AAECAwQFBgc="));
	CHECK_EQ(one.stream.pin, std::string("01234567"));
	CHECK_EQ(one.stream.account, std::string("AAECAwQFBgc="));
	CHECK(!one.stream.typedByHand); // what it says of a failure is for a PIN that nobody typed
	one.host.cancelRegistering();
	CHECK_EQ(one.stream.cancelled, 1);
	one.stream.at = QStringLiteral("127.0.0.2"); // it holds another console
	CHECK(!one.host.registerConsole("01234567", "AAECAwQFBgc="));
}

ORBISLINK_TEST(what_remote_play_sees_is_the_first_line)
{
	Started one("ps5");
	CHECK(one.checked());
	using Seen = PrepareFacts::Seen;
	for(const auto &[state, seen] : { std::pair { "ready", Seen::On }, { "standby", Seen::Rest }, { "offline", Seen::Silent },
			{ "unknown", Seen::Unknown } })
	{
		one.stream.state = QString::fromLatin1(state);
		CHECK(one.host.facts().seen == seen);
	}
	CHECK(!one.host.facts().ftp && !one.host.facts().jailbreak);
}

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QTemporaryDir home;
	qputenv("HOME", home.path().toUtf8());
	qputenv("XDG_CONFIG_HOME", home.path().toUtf8());
	qputenv("APPDATA", home.path().toUtf8());
	QGuiApplication app(argc, argv);
	return orbislink_test::runAll();
}
