// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What NOVA's page does to the console (NovaConsoleController): its queue of installs, and turning it off or restarting it,
// against NOVA-SDK's mock Bridge on 127.0.0.1. What the network shows of the console is the test's own.

#include "orbislink/nova/nova_credentials.h"
#include "orbislink/nova/nova_link.h"
#include "orbislink/qt/nova_console_controller.h"
#include "test_support.h"

#include <nova/mock_bridge.hpp>
#include <nlohmann/json.hpp>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>

using namespace orbislink;

namespace {

const char *kConsole = "127.0.0.1";
const char *kHostId = "test-host-a";

// Runs the event loop until `done` or `ms`.
bool waitFor(const std::function<bool()> &done, qint64 ms = 10000)
{
	QElapsedTimer timer;
	timer.start();
	while(!done() && timer.elapsed() < ms)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
	return done();
}

// A console whose NOVA lets this PC turn it off and use its queue of installs.
struct OpenConsole
{
	std::atomic<int> restarts { 0 }, offs { 0 };
	std::unique_ptr<nova::mock::MockBridge> bridge;
	int port = 0;

	OpenConsole()
	{
		nova::mock::MockBridgeConfig config;
		config.fixtures_dir = NOVA_SDK_FIXTURES;
		config.rate_limits = false;
		config.job_step_interval = std::chrono::milliseconds(20);
		config.on_power = [this](const std::string &method) { ++(method == "power.restart" ? restarts : offs); };
		bridge = std::make_unique<nova::mock::MockBridge>(config);
		port = bridge->listen(kConsole, 0).value();
		pair(true);
	}
	void pair(bool control)
	{
		nova::ScopeSet scopes = nova::protocol::default_scopes(nova::ClientKind::Desktop);
		if(control)
		{
			scopes.add(nova::Scope::ManagePower);
			scopes.add(nova::Scope::ManageInstalls);
		}
		const nova::DeviceCredentials made = bridge->add_device("OrbisLink", nova::ClientKind::Desktop, scopes);
		NovaDeviceCredential credential;
		credential.consoleId = kHostId;
		credential.address = kConsole;
		credential.deviceId = made.device_id;
		credential.deviceSecret = made.device_secret;
		credential.clientName = "OrbisLink";
		credential.grantedScopes = scopes.to_strings();
		CHECK(NovaCredentialStore(NovaCredentialStore::defaultPath()).save(credential));
	}
};

NovaConsoleController::Host quickHost()
{
	NovaConsoleController::Host host;
	host.installsEveryMs = host.lookEveryMs = 50;
	host.offWithinMs = host.backWithinMs = 500;
	return host;
}

} // namespace

// The console's own queue, as the page shows it and changes it for every device.
ORBISLINK_TEST(the_consoles_queue_is_read_while_its_page_is_open_and_changed_from_it)
{
	OpenConsole console;
	NovaDeviceCredential saved = NovaCredentialStore(NovaCredentialStore::defaultPath()).load(kHostId, kConsole);
	nova::Capability queue;
	queue.id = "installs.queue";
	queue.supported = queue.available = true;
	queue.permission_required = nova::Scope::ManageInstalls;
	console.bridge->set_capability(queue);
	NovaLink link;
	NovaConsoleController page(quickHost());
	const auto row = [&page](const QString &id) {
		for(const QVariant &entry : page.installs())
			if(entry.toMap().value("id") == id)
				return entry.toMap();
		return QVariantMap();
	};
	page.queueAction("pause"); // not on the screen: nothing is asked
	CHECK(!page.installsBusy());
	page.watchInstalls(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return page.installsKnown(); }));
	page.queueAction("pause");
	CHECK(page.installsBusy());
	CHECK(waitFor([&]() { return page.installsPaused() && !page.installsBusy(); }));

	NovaInstall package;
	package.place = "pkg";
	package.path = "example-update.pkg";
	package.title = "Example";
	std::string id;
	const nlohmann::json files = { { { "place", "pkg" }, { "path", package.path }, { "size", 2000 },
		{ "content_id", "UP0000-PPSA00000_00-0000000000000000" }, { "title", "Example" } } };
	package.size = 2000;
	package.contentId = files[0]["content_id"];
	console.bridge->set_install_files(files);
	const NovaLinkResult added = link.addInstall(kConsole, static_cast<uint16_t>(console.port), saved, {}, package, &id);
	CHECK(added.ok);
	const QString entry = QString::fromStdString(id);
	CHECK(waitFor([&]() { return row(entry).value("state") == "waiting"; }));
	CHECK(row(entry).value("title") == "Example" && row(entry).value("size").toInt() == 2000 && row(entry).value("by") == "OrbisLink");
	// Two presses one after the other: both are done.
	page.queueAction("cancel", entry);
	page.queueAction("resume");
	CHECK(waitFor([&]() { return !page.installsBusy(); }));
	CHECK(row(entry).value("state") == "cancelled" && !page.installsPaused() && page.installsNote().isEmpty());
	page.queueAction("cancel", entry); // over already
	CHECK(waitFor([&]() { return !page.installsBusy(); }));
	page.queueAction("clear");
	CHECK(waitFor([&]() { return page.installs().isEmpty(); }));

	// Three readings that do not come, and the list is old; the page hidden, nothing is asked any more.
	console.bridge->stop();
	CHECK(waitFor([&]() { return !page.installsKnown(); }));
	page.stopInstalls();
	CHECK(waitFor([&]() { return console.bridge->connection_count() == 0; }));
}

// Asked only once nothing is in the way, and said only as the network shows it.
ORBISLINK_TEST(turning_off_and_restarting_say_what_was_seen)
{
	OpenConsole console;
	std::atomic<bool> on { true };
	std::atomic<int> looks { 0 };
	std::atomic<int> backAfter { -1 }; // so many looks after it stopped answering; -1: never
	QString rest;
	QStringList ended;
	QString busy;
	NovaConsoleController::Host host = quickHost();
	host.endStreams = [&](const QString &address) { ended << address; };
	host.atWork = [&](const QString &, QString *installing) { *installing = "Example"; return busy; };
	host.answers = [&](const std::string &, int) { return on.load(); };
	host.state = [&](const std::string &) {
		if(on)
			return QStringLiteral("ready");
		++looks;
		return backAfter >= 0 && looks > backAfter ? QStringLiteral("ready") : rest;
	};
	NovaConsoleController page(host);
	QStringList said;
	QObject::connect(&page, &NovaConsoleController::powerChanged, [&]() {
		if(said.isEmpty() || said.last() != page.powerMessage())
			said << page.powerMessage();
	});
	int taken = 0;
	const auto press = [&](bool restart) {
		CHECK(waitFor([&]() { return console.offs + console.restarts == taken; })); // the one before is over for NOVA too
		said.clear();
		looks = 0;
		page.power(kHostId, kConsole, console.port, restart);
		CHECK(waitFor([&]() { return !page.powerBusy(); }));
		taken += said.size() > 1 && !page.powerMessage().contains("refused") && !page.powerMessage().contains("not known");
		return page.powerMessage();
	};
	CHECK(page.beforePower(kConsole)["installing"] == "Example" && page.beforePower(kConsole)["blocked"] == "");
	busy = "The TV is working on it";
	CHECK(press(false) == busy && page.powerFailed() && ended.isEmpty());
	CHECK_EQ(console.offs.load(), 0);

	// Said yes to, and still there.
	busy.clear();
	CHECK(press(false).contains("still answers") && page.powerFailed());
	CHECK(ended == QStringList(kConsole) && page.powerAddress() == kConsole);
	QTimer::singleShot(150, [&]() { on = false; });
	CHECK(press(false).contains("no longer answers") && !page.powerFailed());
	rest = "standby";
	CHECK(press(false).contains("rest mode"));
	rest.clear();
	on = true;
	QTimer::singleShot(150, [&]() { on = false; });
	CHECK(press(true).contains("not seen coming back"));
	on = true;
	backAfter = 5;
	QTimer::singleShot(150, [&]() { on = false; });
	CHECK(press(true).contains("back on") && !page.powerFailed());
	CHECK_EQ(said.size(), 4);

	CHECK(waitFor([&]() { return console.offs == 3 && console.restarts == 2; }));

	// Not allowed: in its own words, and nothing is waited for.
	console.pair(false);
	CHECK(press(false).contains("refused") && page.powerFailed());
	console.bridge->stop();
	CHECK(press(false).contains("not known"));
}

int main(int argc, char **argv)
{
	// The pairing store lives in a folder of its own, not the user's.
	QTemporaryDir home;
	qputenv("XDG_CONFIG_HOME", home.path().toUtf8());
	qputenv("APPDATA", home.path().toUtf8());
	QCoreApplication app(argc, argv);
	return orbislink_test::runAll();
}
