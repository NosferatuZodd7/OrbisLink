// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The pairing as the window drives it (NovaController), against NOVA-SDK's
// mock Bridge on 127.0.0.1 when built with NOVA; without it, the controller
// must say so and never pair.

#include "orbislink/common/log.h"
#include "orbislink/nova/nova_credentials.h"
#include "orbislink/nova/nova_link.h"
#include "orbislink/providers/console_provider.h"
#include "orbislink/providers/console_said.h"
#include "orbislink/providers/nova_probe.h"
#include "orbislink/qt/nova_controller.h"
#include "test_support.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <thread>

#ifdef ORBISLINK_HAS_NOVA
#include "orbislink/nova/nova_release.h"
#include "fake_ftp_server.h"
#include "fake_http_server.h"
#include "nova_github.h"
#include "nova_stuck_bridge.h"

#include <nova/mock_bridge.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#endif

using namespace orbislink;

namespace {

// Runs the event loop until `done` or `ms`.
bool waitFor(const std::function<bool()> &done, qint64 ms = 10000)
{
	QElapsedTimer timer;
	timer.start();
	while(!done() && timer.elapsed() < ms)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
	return done();
}

// The app's settings, in memory; no test reaches the network.
Settings settings;

// The clock of the free space's readings: it stands still until a test moves it.
qint64 clockMs = 1000000;

NovaController::Host host()
{
	return { []() -> const Settings & { return settings; },
		[](const std::function<void(Settings &)> &change) { change(settings); },
		[](const std::string &, size_t, const std::atomic<bool> *) { return HttpResponse(); },
		[]() { return clockMs; } };
}

// Each test starts with no pairing stored.
void freshStore()
{
	std::remove(NovaCredentialStore::defaultPath().c_str());
	settings = Settings();
}

} // namespace

#ifdef ORBISLINK_HAS_NOVA

namespace {

// Takes every connection and says nothing: on the ELF loader's port a loader that starts nothing, on NOVA's own port
// something this app cannot tell.
struct SilentPort
{
	socket_t sock;
	SilentPort(const char *address, uint16_t port)
	{
		initSocketsOnce();
		sock = socket(AF_INET, SOCK_STREAM, 0);
		int yes = 1;
		setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof(yes));
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(port);
		inet_pton(AF_INET, address, &addr.sin_addr);
		CHECK(bind(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) == 0 && ::listen(sock, 64) == 0);
	}
	~SilentPort() { closeSocketHandle(sock); }
	SilentPort(const SilentPort &) = delete;
};

ConsoleEntry consoleAt(const char *address, const char *type)
{
	ConsoleEntry console;
	console.address = address;
	console.type = type;
	return console;
}

} // namespace

ORBISLINK_TEST(pairs_logs_in_and_forgets)
{
	freshStore();
	nova::mock::MockBridgeConfig config;
	config.fixtures_dir = NOVA_SDK_FIXTURES;
	config.pairing_code = "246810";
	config.rate_limits = false;
	nova::mock::MockBridge bridge(config);
	const nova::Result<std::uint16_t> bound = bridge.listen("127.0.0.1", 0);
	CHECK(bound.ok());
	const int port = bound.value();

	NovaController nova(host());
	CHECK(NovaController::built());
	CHECK(nova.pairedConsoles().isEmpty());

	nova.beginPairing("test-host-a", "127.0.0.1", port);
	CHECK(nova.busy());
	CHECK(waitFor([&]() { return nova.waitingForCode(); }));
	// Any NOVA can answer so once after that tool has gone: asking again comes first, the restart last.
	CHECK(nova.message().contains("output of the tool") && nova.message().contains("restart the console"));
	CHECK(nova.message().contains("ask once more"));
	CHECK(nova.message().indexOf("ask once more") < nova.message().indexOf("restart the console"));
	CHECK(!nova.message().contains("screen"));

	// Not six digits: refused here, the console's three tries stay.
	nova.completePairing("12345");
	CHECK(nova.messageIsError());
	CHECK(!nova.busy());

	nova.completePairing("000000");
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.messageIsError());
	CHECK(nova.waitingForCode());

	nova.completePairing("246810");
	CHECK(waitFor([&]() { return nova.sessionAddress() == "127.0.0.1" && !nova.busy(); }));
	CHECK(nova.pairedConsoles().contains("127.0.0.1"));
	CHECK(!nova.messageIsError());
	CHECK(nova.grantedScopes().contains("MANAGE_JOBS"));
	CHECK(!nova.grantedScopes().contains("ADMIN_OPERATIONS"));
	CHECK(!nova.capabilities().isEmpty());
	CHECK(nova.capabilities().first().toMap().contains("usable"));
	CHECK(NovaCredentialStore(NovaCredentialStore::defaultPath()).load("test-host-a", "127.0.0.1").valid());
	// The console is its host-id: at another address, still this pairing.
	CHECK(nova.pairedWith("test-host-a", "192.0.2.50"));
	CHECK(!nova.pairedWith("test-host-b", "127.0.0.1"));

	// Kept at an old address: the next login brings it up to date.
	{
		NovaCredentialStore store(NovaCredentialStore::defaultPath());
		NovaDeviceCredential kept = store.load("test-host-a", "127.0.0.1");
		kept.address = "192.0.2.50";
		CHECK(store.save(kept));
	}
	nova.refresh("test-host-a", "127.0.0.1", port);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK_EQ(NovaCredentialStore(NovaCredentialStore::defaultPath()).load("test-host-a", "").address,
		std::string("127.0.0.1"));
	CHECK_EQ(NovaCredentialStore(NovaCredentialStore::defaultPath()).all().size(), static_cast<size_t>(1));

	// The Bridge stops answering: what it granted is no longer shown; it
	// answers again: one login.
	nova.noticeBridge("test-host-a", "127.0.0.1", 0);
	CHECK(nova.sessionAddress().isEmpty());
	nova.noticeBridge("test-host-a", "127.0.0.1", port);
	CHECK(nova.busy());
	CHECK(waitFor([&]() { return nova.sessionAddress() == "127.0.0.1" && !nova.busy(); }));
	// Seen again on the same port: no second login.
	nova.noticeBridge("test-host-a", "127.0.0.1", port);
	CHECK(!nova.busy());

	nova.forget("test-host-a", "127.0.0.1");
	CHECK(nova.pairedConsoles().isEmpty());
	CHECK(nova.sessionAddress().isEmpty());
	CHECK(!NovaCredentialStore(NovaCredentialStore::defaultPath()).load("test-host-a", "127.0.0.1").valid());
	// Not paired: nothing to log in with.
	nova.noticeBridge("test-host-a", "127.0.0.1", port);
	CHECK(!nova.busy());
}

ORBISLINK_TEST(three_wrong_codes_end_the_pairing)
{
	freshStore();
	nova::mock::MockBridgeConfig config;
	config.fixtures_dir = NOVA_SDK_FIXTURES;
	config.pairing_code = "246810";
	config.rate_limits = false;
	nova::mock::MockBridge bridge(config);
	const nova::Result<std::uint16_t> bound = bridge.listen("127.0.0.1", 0);
	CHECK(bound.ok());

	NovaController nova(host());
	nova.beginPairing("", "127.0.0.1", bound.value());
	CHECK(waitFor([&]() { return nova.waitingForCode(); }));
	for(int i = 0; i < 3; ++i)
	{
		nova.completePairing("000000");
		CHECK(waitFor([&]() { return !nova.busy(); }));
	}
	CHECK(!nova.waitingForCode());
	CHECK(nova.messageIsError());
	CHECK(nova.message().contains("three wrong codes"));
	CHECK(nova.pairedConsoles().isEmpty());
}

ORBISLINK_TEST(an_expired_pairing_asks_for_a_new_code)
{
	freshStore();
	nova::mock::MockBridgeConfig config;
	config.fixtures_dir = NOVA_SDK_FIXTURES;
	config.pairing_code = "246810";
	config.pairing_ttl = std::chrono::milliseconds(200);
	config.rate_limits = false;
	nova::mock::MockBridge bridge(config);
	const nova::Result<std::uint16_t> bound = bridge.listen("127.0.0.1", 0);
	CHECK(bound.ok());

	NovaController nova(host());
	nova.beginPairing("", "127.0.0.1", bound.value());
	CHECK(waitFor([&]() { return nova.waitingForCode(); }));
	std::this_thread::sleep_for(std::chrono::milliseconds(400)); // past the console's time
	nova.completePairing("246810");
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(!nova.waitingForCode());
	CHECK(nova.message().contains("expired"));
	CHECK(nova.pairedConsoles().isEmpty());
}

// One NOVA for every app (PROTOCOL.md §10.7): loaded by another one, it shows this PC's code on the console's screen.
ORBISLINK_TEST(a_nova_that_already_runs_pairs_by_the_code_on_the_screen_beside_another_app)
{
	freshStore();
	std::mutex mutex;
	std::string screen, names;
	nova::mock::MockBridgeConfig config;
	config.fixtures_dir = NOVA_SDK_FIXTURES;
	config.output_closed = true;
	config.on_screen_code = [&](const std::string &code, const std::string &client, const std::vector<std::string> &scopes) {
		std::lock_guard<std::mutex> lock(mutex);
		screen = code;
		names += client + (scopes.empty() ? ";" : "!");
	};
	nova::mock::MockBridge bridge(config);
	const nova::Result<std::uint16_t> bound = bridge.listen("127.0.0.1", 0);
	CHECK(bound.ok());
	const auto shown = [&]() {
		std::lock_guard<std::mutex> lock(mutex);
		return screen;
	};
	const auto ask = [&](NovaController &nova) {
		nova.beginPairing("", "127.0.0.1", bound.value());
		CHECK(waitFor([&]() { return !nova.busy(); }));
	};

	// The TV is at it: this PC waits its turn, and nothing more goes to the screen.
	NovaLink tv;
	CHECK(tv.beginPairing("127.0.0.1", bound.value(), "OrbisLink TV").ok);
	CHECK(tv.codeOnScreen());
	NovaController nova(host());
	ask(nova);
	CHECK(!nova.waitingForCode() && nova.messageIsError());
	CHECK(nova.message().startsWith("Another app is pairing"));
	NovaDeviceCredential tvDevice;
	CHECK(tv.completePairing(shown(), &tvDevice).ok);
	std::vector<NovaDisk> disks;
	CHECK(tv.readDisks("127.0.0.1", bound.value(), tvDevice, {}, &disks).ok); // stays connected

	ask(nova);
	CHECK(nova.waitingForCode() && !nova.messageIsError());
	CHECK(nova.message().contains("on the console's screen"));
	CHECK(!nova.message().contains(QString::fromStdString(shown())));
	nova.completePairing(QString::fromStdString(shown()));
	CHECK(waitFor([&]() { return nova.sessionAddress() == "127.0.0.1" && !nova.busy(); }));
	CHECK(!nova.grantedScopes().contains("ADMIN_OPERATIONS"));
	CHECK(tv.readDisks("127.0.0.1", bound.value(), tvDevice, {}, &disks).ok);
	// Forgetting it here is not forgetting it there.
	nova.forget("", "127.0.0.1");
	CHECK(tv.readDisks("127.0.0.1", bound.value(), tvDevice, {}, &disks).ok);

	// Three codes a minute from one address, then a wait.
	ask(nova);
	CHECK(nova.waitingForCode());
	nova.cancelPairing();
	CHECK(waitFor([&]() { return !bridge.pending_pairing_code(); }));
	ask(nova);
	CHECK(!nova.waitingForCode() && nova.messageIsError());
	CHECK(nova.message().startsWith("The console showed too many codes"));
	std::lock_guard<std::mutex> lock(mutex);
	CHECK_EQ(names, std::string("OrbisLink TV;OrbisLink;OrbisLink;"));
}

// Connect NOVA that finds one running: nothing is sent, and the page asks for the code, once.
ORBISLINK_TEST(connect_nova_that_finds_one_running_goes_on_to_the_code)
{
	freshStore();
	ConsoleEntry console;
	settings.checkForUpdates = false; // else it asks GitHub for the newest, to say whether there is one to update to
	console.address = "127.0.0.2"; // NOVA's own port: test_nova_gui has it on 127.0.0.1
	console.type = "ps4";
	settings.consoles = { console };
	std::mutex mutex;
	std::vector<std::string> screen;
	nova::mock::MockBridgeConfig config;
	config.fixtures_dir = NOVA_SDK_FIXTURES;
	config.output_closed = true;
	config.on_screen_code = [&](const std::string &code, const std::string &, const std::vector<std::string> &) {
		std::lock_guard<std::mutex> lock(mutex);
		screen.push_back(code);
	};
	nova::mock::MockBridge bridge(config);
	CHECK(bridge.listen("127.0.0.2", kNovaBridgePort).ok());
	const auto codes = [&]() {
		std::lock_guard<std::mutex> lock(mutex);
		return screen;
	};
	NovaController::Host app = host();
	std::atomic<int> downloads { 0 };
	app.download = [&downloads](const std::string &, size_t, const std::atomic<bool> *) {
		++downloads;
		return HttpResponse();
	};
	NovaController nova(app);
	QStringList said;
	QObject::connect(&nova, &NovaController::changed, [&]() { said << nova.message(); });
	const int noFtp = test::closedPort();
	const auto connectNova = [&](bool notices) {
		nova.connectNova("", "127.0.0.2", noFtp, true, "", notices);
		CHECK(waitFor([&]() { return !nova.busy(); }));
	};

	// Nobody takes it (the window was closed): said, and no code is asked for.
	QStringList ended;
	QObject::connect(&nova, &NovaController::setupEnded, [&](const QString &how, bool error) { ended << (error ? "error: " : "") + how; });
	connectNova(false);
	CHECK(ended == QStringList("error: " + nova.message()));
	CHECK(nova.messageIsError() && nova.message().contains("NOVA 0.1.0-mock is already running"));
	CHECK(nova.message().contains("\"Send NOVA-HEN\" again")); // the button there until the next status check
	CHECK(nova.message().contains("\"Pair\"")); // and after it
	CHECK(!nova.message().contains("console's screen")); // no code was asked for
	CHECK(nova.panel("", "127.0.0.2", 0, "", "")["action"] == "connect");
	CHECK(nova.panel("", "127.0.0.2", kNovaBridgePort, "", "")["action"] == "pair");
	CHECK(codes().empty());

	QObject::connect(&nova, &NovaController::runsAlready,
		[&nova](int port, bool notices) { nova.beginPairing("", "127.0.0.2", port, notices); });
	said.clear();
	connectNova(false);
	CHECK(nova.waitingForCode() && !nova.messageIsError());
	CHECK(nova.message().contains("on the console's screen"));
	CHECK_EQ(codes().size(), size_t(1));
	CHECK(!said.join(' ').contains("already running")); // not said for a moment either
	nova.completePairing(QString::fromStdString(codes().back()));
	CHECK(waitFor([&]() { return nova.sessionAddress() == "127.0.0.2" && !nova.busy(); }));

	// Paired: the notices' permission needs a new pairing, on the same NOVA; without them it only logs in.
	connectNova(true);
	CHECK(nova.waitingForCode());
	CHECK_EQ(codes().size(), size_t(2));
	nova.completePairing(QString::fromStdString(codes().back()));
	CHECK(waitFor([&]() { return nova.sessionAddress() == "127.0.0.2" && !nova.busy(); }));
	CHECK(nova.noticesGranted("", "127.0.0.2") && nova.noticesOn("", "127.0.0.2"));
	ended.clear();
	connectNova(false);
	CHECK(!nova.messageIsError() && !nova.waitingForCode());
	CHECK(ended.size() == 1 && ended[0].contains("connected")); // that it went well is said too
	CHECK_EQ(codes().size(), size_t(2));
	CHECK_EQ(downloads.load(), 0);
	// With looking for updates on, one that runs already has the newest asked for, to say whether there is a newer one.
	settings.checkForUpdates = true;
	for(const bool paired : { true, false })
	{
		NovaController other(app);
		if(!paired)
			other.forget("", "127.0.0.2");
		other.connectNova("", "127.0.0.2", noFtp, true);
		CHECK(waitFor([&]() { return !other.busy() && downloads > 0; }));
		CHECK_EQ(other.messageIsError(), !paired);
		downloads = 0;
	}
	settings.consoles.clear();
}

// The loader hung up before the code: it is on the screen, and one of the buttons named is on the page:
// "Send NOVA-HEN" until the status check finds the Bridge, "Pair" after it, paired before (for the notices) or not.
ORBISLINK_TEST(connect_nova_without_a_code_points_to_what_is_on_the_page)
{
	freshStore();
	initSocketsOnce();
	test::FakeFtpServer ftp;
	CHECK(ftp.start("127.0.0.2"));
	ftp.makeFolder("/data");
	nova::mock::MockBridgeConfig config;
	config.fixtures_dir = NOVA_SDK_FIXTURES;
	config.output_closed = true;
	config.on_screen_code = [](const std::string &, const std::string &, const std::vector<std::string> &) {};
	nova::mock::MockBridge bridge(config);
	const SilentPort loader("127.0.0.2", 9021);
	QTemporaryDir folder;
	QFile elf(folder.filePath("nova.elf"));
	CHECK(elf.open(QIODevice::WriteOnly) && elf.write("\x7f" "ELF") == 4);
	elf.close();
	for(const bool again : { false, true })
	{
		if(again)
		{
			ConsoleEntry entry;
			entry.address = "127.0.0.2";
			entry.novaNoticesAsked = true;
			settings.consoles = { entry };
			NovaDeviceCredential credential;
			credential.address = entry.address;
			credential.deviceId = "dev_test";
			credential.deviceSecret = std::string(64, 'a');
			CHECK(NovaCredentialStore(NovaCredentialStore::defaultPath()).save(credential));
		}
		NovaController nova(host());
		std::thread console([&]() {
			for(bool sent = false; !sent;) // one that sends nothing only looks whether a loader is there
			{
				const socket_t client = accept(loader.sock, nullptr, nullptr);
				char bytes[16];
				sent = recv(client, bytes, sizeof(bytes), 0) > 0;
				if(sent)
					bridge.listen("127.0.0.2", kNovaBridgePort);
				closeSocketHandle(client);
			}
		});
		nova.connectNova("", "127.0.0.2", ftp.port(), true, elf.fileName(), true);
		const bool ended = waitFor([&]() { return !nova.busy(); });
		const QString said = nova.message();
		if(!said.contains("pairing code")) // it may have sent nothing: let the thread end
		{
			const socket_t end = connectTcp("127.0.0.2", 9021, 1000);
			::send(end, "end", 3, 0);
			closeSocketHandle(end);
		}
		console.join();
		bridge.stop();
		CHECK(ended && nova.messageIsError() && said.contains("did not hand this app a pairing code"));
		CHECK(said.contains("\"Send NOVA-HEN\" again") && said.contains("\"Pair\""));
		CHECK(!said.contains("console's screen") && !said.contains("lose this window")); // it stays on the page
		CHECK_EQ(said.contains("current pairing"), again);
		CHECK(nova.panel("", "127.0.0.2", 0, "", "")["action"] == "connect");
		// NOVA may say which jailbreak runs, from the same write as its LAN access.
		const nlohmann::json config = nlohmann::json::parse(ftp.file("/data/nova/config.json"), nullptr, false);
		CHECK(config["features"]["enablers"] == true && config["bridge"]["lan_enabled"] == true);
	}
	settings.consoles.clear();
}

ORBISLINK_TEST(a_nova_that_cannot_show_a_code_says_what_to_do)
{
	// NOVA v0.1.0-dev.2 and before answer so too, once the loader's connection is closed.
	freshStore();
	nova::mock::MockBridgeConfig config;
	config.fixtures_dir = NOVA_SDK_FIXTURES;
	config.output_closed = true;
	nova::mock::MockBridge bridge(config);
	const nova::Result<std::uint16_t> bound = bridge.listen("127.0.0.1", 0);
	CHECK(bound.ok());
	NovaController nova(host());
	for(bool notices : { false, true })
	{
		nova.beginPairing("", "127.0.0.1", bound.value(), notices);
		CHECK(waitFor([&]() { return !nova.busy(); }));
		CHECK(!nova.waitingForCode() && nova.messageIsError());
		CHECK(nova.message().contains("restart the console"));
		CHECK(!nova.message().contains("close this window")); // it stays on the page
		CHECK(!nova.message().contains("current pairing")); // there is none
	}
}

ORBISLINK_TEST(too_many_tries_show_the_wait)
{
	freshStore();
	nova::mock::MockBridgeConfig config;
	config.fixtures_dir = NOVA_SDK_FIXTURES;
	config.pairing_code = "246810";
	config.rate_limits = true; // 5 failed attempts a minute, logins and codes together
	nova::mock::MockBridge bridge(config);
	const nova::Result<std::uint16_t> bound = bridge.listen("127.0.0.1", 0);
	CHECK(bound.ok());

	NovaController nova(host());
	for(int pairing = 0; pairing < 2; ++pairing)
	{
		nova.beginPairing("", "127.0.0.1", bound.value());
		CHECK(waitFor([&]() { return nova.waitingForCode(); }));
		for(int i = 0; i < (pairing == 0 ? 3 : 2); ++i)
		{
			nova.completePairing("000000");
			CHECK(waitFor([&]() { return !nova.busy(); }));
		}
	}
	// The sixth failure in a minute: asked to wait, and the pairing stays.
	nova.completePairing("246810");
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.messageIsError());
	CHECK(nova.message().contains("wait 60 second"));
	CHECK(nova.waitingForCode());
	CHECK(nova.pairedConsoles().isEmpty());
}

ORBISLINK_TEST(no_bridge_is_an_error_not_a_pairing)
{
	freshStore();
	NovaController nova(host());
	nova.beginPairing("", "127.0.0.1", 1);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(!nova.waitingForCode());
	CHECK(nova.messageIsError());
	CHECK(nova.pairedConsoles().isEmpty());
}

ORBISLINK_TEST(one_yes_per_console_then_each_press_sends_the_newest)
{
	freshStore();
	settings.consoles = { consoleAt("127.0.0.2", "ps4"), consoleAt("127.0.0.3", "ps5") };
	const SilentPort loader("127.0.0.2", 9021), another("127.0.0.3", 9021);
	test::FakeGitHub github;
	const std::string ps4 = "\x7f" "ELF" "ps4";
	const std::string tag = github.publish("0.1.0", 1, ps4, "\x7f" "ELF" "ps5");
	NovaController::Host app = host();
	app.download = [&github](const std::string &url, size_t maxBytes, const std::atomic<bool> *) {
		return github.answer(url, maxBytes);
	};
	NovaController nova(app);
	const int noFtp = test::closedPort();
	const auto press = [&](const char *address, bool yes, const QString &file = QString()) {
		nova.connectNova("", address, noFtp, yes, file);
		CHECK(waitFor([&]() { return !nova.busy(); }));
		return nova.message();
	};
	const auto connect = [&](const QString &file = QString()) { return press("127.0.0.2", false, file); };
	CHECK(nova.setupAvailable(false));
	// What the one window says.
	CHECK(nova.origin() == "https://github.com/NosferatuZodd7/NOVA-HEN" && nova.licence() == "GPL-3.0-or-later");
	CHECK(!nova.sendAgreed("", "127.0.0.2") && !nova.canReconnect("", "127.0.0.2"));

	// Not said yet: nothing is asked of GitHub. A file's window says something else, so its yes is for that file only.
	CHECK(connect().contains("say yes first"));
	QTemporaryDir folder;
	const QString notElf = folder.filePath("nova.elf");
	QFile file(notElf);
	CHECK(file.open(QIODevice::WriteOnly));
	file.write("not an elf at all");
	file.close();
	CHECK(press("127.0.0.2", true, QUrl::fromLocalFile(notElf).toString()).contains("not an ELF"));
	CHECK(!nova.sendAgreed("", "127.0.0.2") && github.asked.empty());
	// Said in the window, for this console alone, and kept with the settings.
	press("127.0.0.2", true);
	CHECK(nova.sendAgreed("", "127.0.0.2") && !nova.sendAgreed("", "127.0.0.3"));
	CHECK(nova.panel("", "127.0.0.2", 0, "", "")["agreed"].toBool());
	CHECK(press("127.0.0.3", false).contains("say yes first"));
	settings = Settings::fromJson(settings.toJson());
	CHECK(nova.sendAgreed("", "127.0.0.2") && !nova.sendAgreed("", "127.0.0.3"));

	const ConsoleEntry console = settings.consoles[0];
	// From then on a press is the yes: the PS4's file, by the console's own type, its hash
	// pinned and the file kept; here the made-up console has no FTP server.
	CHECK(connect().contains("the jailbreak is not active"));
	CHECK_EQ(github.elvesAsked(), 2); // the yes, and this press
	CHECK_EQ(settings.payloadPins["nova-hen-ps4"][tag], sha256Hex(ps4));
	CHECK_EQ(settings.payloadPins.count("nova-hen-ps5"), size_t(0));
	CHECK(nova.canReconnect("", "127.0.0.2"));
	CHECK(!nova.canReconnect("", "192.0.2.10")); // not a console it knows
	// Two entries at one address (settings edited by hand): the one of that host-id, else the first.
	ConsoleEntry ps5 = console;
	ps5.type = "ps5";
	ps5.hostId = "host-id-5";
	settings.consoles[0].hostId = "host-id-4";
	settings.consoles.push_back(ps5);
	CHECK(nova.canReconnect("host-id-4", "127.0.0.2") && nova.canReconnect("", "127.0.0.2"));
	CHECK(!nova.canReconnect("host-id-5", "127.0.0.2")); // only the PS4's file is kept
	settings.consoles = { console };

	// A newer one too.
	github.publish("0.1.0", 2, ps4 + "2", ps4 + "2");
	CHECK(connect().contains("the jailbreak is not active"));
	CHECK_EQ(github.elvesAsked(), 3);
	CHECK_EQ(settings.payloadPins["nova-hen-ps4"].count("v0.1.0-dev.2"), size_t(1));

	// Every way it can stop has its own words.
	github.publish("0.1.0", 3, ps4 + "3", ps4 + "3", "2.0");
	CHECK(connect().contains("needs a newer OrbisLink"));
	github.manifests["v0.1.0-dev.3"]["nova_sdk"]["protocol"] = "0.1";
	CHECK(connect().contains("NOVA that has to be updated"));
	github.manifests["v0.1.0-dev.3"]["nova_sdk"] = nullptr;
	CHECK(connect().contains("not as it should be"));
	github.manifests["v0.1.0-dev.3"]["nova_sdk"]["protocol"] = "1.0";
	github.files[github.address("v0.1.0-dev.3", "nova-hen-ps4.elf")] = ps4 + "x";
	CHECK(connect().contains("not the one its release describes"));
	github.releases.clear();
	github.publish("0.1.0", 2, ps4 + "again", ps4 + "again");
	CHECK(connect().contains("changed since you first downloaded it"));
	github.releases.clear();
	CHECK(connect().contains("no test version of NOVA"));
	github.listStatus = 403;
	CHECK(connect().contains("rate limit"));
	github.listStatus = 500;
	CHECK(connect().contains("could not be downloaded"));
	CHECK(nova.messageIsError());
	settings.consoles[0].type = "ps5"; // nothing kept for one
	github.offline = true;
	CHECK(connect().contains("GitHub could not be reached"));
	settings.consoles[0].type.clear();
	CHECK(connect().contains("a PS4 or a PS5"));
	CHECK(nova.pairedConsoles().isEmpty());

	// A picked file needs none of that, and is refused when it is not an ELF.
	CHECK(connect(QUrl::fromLocalFile(notElf).toString()).contains("not an ELF"));
	// Removing needs its confirmation first.
	nova.removeNova("", "127.0.0.2", noFtp, false);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.messageIsError());
	CHECK(nova.message().contains("First confirm"));
	CHECK(nova.sendAgreed("", "127.0.0.2"));
}

// The kept file is for every console of its type, the yes for one: Reconnect sends nothing to another.
ORBISLINK_TEST(reconnect_needs_that_consoles_own_yes)
{
	freshStore();
	settings.consoles = { consoleAt("127.0.0.2", "ps5"), consoleAt("127.0.0.3", "ps5") };
	const SilentPort loader("127.0.0.2", 9021);
	test::FakeGitHub github;
	const std::string elf = "\x7f" "ELF" "ps5";
	github.publish("0.1.0", 1, elf, elf);
	NovaController::Host app = host();
	app.download = [&github](const std::string &url, size_t maxBytes, const std::atomic<bool> *) {
		return github.answer(url, maxBytes);
	};
	NovaDeviceCredential credential; // paired by the code on its screen, with a NOVA another app sent
	credential.address = "127.0.0.3";
	credential.deviceId = "dev_test";
	credential.deviceSecret = std::string(64, 'a');
	CHECK(NovaCredentialStore(NovaCredentialStore::defaultPath()).save(credential));
	NovaController nova(app);
	const int noFtp = test::closedPort();
	nova.connectNova("", "127.0.0.2", noFtp, true);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.canReconnect("", "127.0.0.3"));
	const auto offered = [&]() { return nova.panel("", "127.0.0.3", 0, "", "")["orReconnect"].toBool(); };
	const auto reconnect = [&]() {
		nova.reconnectNova("", "127.0.0.3", noFtp);
		CHECK(waitFor([&]() { return !nova.busy(); }));
		return nova.message();
	};
	CHECK(!offered() && reconnect().contains("say yes first"));
	settings.consoles[1].novaAgreed = true;
	CHECK(offered() && !reconnect().contains("say yes first"));
}

// The jailbreak is off: that is said before anything is downloaded, on either console.
ORBISLINK_TEST(with_the_jailbreak_off_nothing_is_downloaded)
{
	freshStore();
	settings.consoles = { consoleAt("127.0.0.2", "ps4"), consoleAt("127.0.0.3", "ps5") };
	NovaController::Host app = host();
	int downloads = 0;
	app.download = [&downloads](const std::string &, size_t, const std::atomic<bool> *) {
		++downloads;
		return HttpResponse();
	};
	NovaController nova(app);
	for(const char *address : { "127.0.0.2", "127.0.0.3" })
	{
		nova.connectNova("", address, test::closedPort(), true);
		CHECK(waitFor([&]() { return !nova.busy(); }));
		CHECK(nova.messageIsError() && nova.message().contains("The jailbreak is off"));
	}
	CHECK_EQ(downloads, 0);
}

// Something answers in NOVA's place: said so, and "Check again" looks, and never sends.
ORBISLINK_TEST(when_it_cannot_be_told_whether_nova_runs_check_again_looks)
{
	freshStore();
	settings.consoles = { consoleAt("127.0.0.2", "ps5") };
	const SilentPort loader("127.0.0.2", 9021);
	NovaController::Host app = host();
	int downloads = 0;
	app.download = [&downloads](const std::string &, size_t, const std::atomic<bool> *) {
		++downloads;
		return HttpResponse();
	};
	NovaController nova(app);
	const auto action = [&]() { return nova.panel("", "127.0.0.2", 0, "", "")["action"]; };
	const auto lookAgain = [&]() {
		nova.refresh("", "127.0.0.2", 0);
		CHECK(nova.busy());
		CHECK(waitFor([&]() { return !nova.busy(); }));
	};
	{
		const SilentPort strange("127.0.0.2", kNovaBridgePort);
		nova.connectNova("", "127.0.0.2", test::closedPort(), true);
		CHECK(waitFor([&]() { return !nova.busy(); }));
		CHECK(nova.messageIsError() && nova.message().contains("cannot be told") && nova.message().contains("\"Check again\""));
		CHECK(action() == "check");
		lookAgain();
		CHECK(nova.messageIsError() && nova.message().contains("cannot be told") && action() == "check");
		CHECK(nova.message().contains("restart the console")); // what to do when it goes on so
		// The status check finds one meanwhile: it is over, on a PC that is not paired too.
		NovaController found(app);
		found.connectNova("", "127.0.0.2", test::closedPort(), false);
		CHECK(waitFor([&]() { return !found.busy(); }, 20000) && found.messageIsError());
		found.noticeBridge("", "127.0.0.2", kNovaBridgePort);
		CHECK(found.message().isEmpty() && !found.messageIsError());
		const QVariantMap panel = found.panel("", "127.0.0.2", kNovaBridgePort, "", "0.1.0");
		CHECK(panel["action"] == "pair" && panel["state"] == "off");
	}
	lookAgain();
	CHECK(!nova.messageIsError() && nova.message().contains("No NOVA is running") && action() == "connect");
	// Only after such a try: with none, looking again at a console with no NOVA stays what it was.
	nova.refresh("", "127.0.0.2", 0);
	CHECK(!nova.busy());
	CHECK_EQ(downloads, 0);
}

// Sent, and no answer: with the console's system version when it is known, and what to try. (It waits 20 s.)
ORBISLINK_TEST(sent_and_no_answer_names_the_system_version)
{
	freshStore();
	settings.consoles = { consoleAt("127.0.0.2", "ps4"), consoleAt("127.0.0.3", "ps5") };
	settings.consoles[1].firmware = 0x1020;
	test::FakeGitHub github;
	github.publish("0.1.0", 1, "\x7f" "ELF" "ps4", "\x7f" "ELF" "ps5");
	NovaController::Host app = host();
	app.download = [&github](const std::string &url, size_t maxBytes, const std::atomic<bool> *) {
		return github.answer(url, maxBytes);
	};
	const SilentPort first("127.0.0.2", 9021), second("127.0.0.3", 9021);
	test::FakeFtpServer ftp4, ftp5;
	CHECK(ftp4.start("127.0.0.2") && ftp5.start("127.0.0.3"));
	ftp4.makeFolder("/data");
	ftp5.makeFolder("/data");
	NovaController ps4(app);
	ps4.connectNova("", "127.0.0.2", ftp4.port(), true);
	CHECK(waitFor([&]() { return ps4.message().contains("Keep OrbisLink open"); }));
	NovaController ps5(app);
	ps5.connectNova("", "127.0.0.3", ftp5.port(), true, "", false, "", true);
	CHECK(waitFor([&]() { return !ps4.busy() && !ps5.busy(); }, 60000));
	for(const NovaController *nova : { &ps4, &ps5 })
		CHECK(nova->messageIsError() && nova->message().contains("was sent, but it did not answer") && nova->message().contains("Restart the console"));
	CHECK(!ps4.message().contains("has system version"));
	CHECK(ps5.message().contains("has system version 10.20"));
	// Said yes to in a window that names Remote Play: its two settings went too, and wait for a NOVA that starts with them.
	const auto features = [](const test::FakeFtpServer &ftp) {
		return nlohmann::json::parse(ftp.file("/data/nova/config.json")).value("features", nlohmann::json::object());
	};
	CHECK(features(ftp5) == nlohmann::json::parse(R"({"enablers":true,"screen_approval":true,"remote_play":true})"));
	CHECK(features(ftp4) == nlohmann::json::parse(R"({"enablers":true})") && !ps4.registerWaits("", "127.0.0.2"));
	CHECK(ps5.registerWaits("", "127.0.0.3"));
	ps5.forget("", "127.0.0.3");
	CHECK(!ps5.registerWaits("", "127.0.0.3") && !ps5.functionsWait("", "127.0.0.3"));
}

// The address is another console's by now: said so, and nothing is sent.
ORBISLINK_TEST(another_console_at_the_address_is_sent_nothing)
{
	freshStore();
	settings.consoles = { consoleAt("127.0.0.2", "ps5") };
	NovaController::Host app = host();
	app.mayChangeAt = [](const std::string &) {
		return [](std::string *why) { return why && (*why = "Another console answers at this address now.", false); };
	};
	NovaController nova(app);
	nova.connectNova("", "127.0.0.2", test::closedPort(), true);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.messageIsError() && nova.message().contains("Another console answers"));
}

ORBISLINK_TEST(cancel_stops_the_download_and_the_console_is_never_touched)
{
	freshStore();
	ConsoleEntry console;
	console.address = "127.0.0.2";
	console.type = "ps4";
	settings.consoles = { console };
	test::FakeGitHub github;
	const std::string elf = "\x7f" "ELF" "ps4";
	github.publish("0.1.0", 1, elf, elf);
	test::FakeFtpServer ftp;
	CHECK(ftp.start("127.0.0.2"));
	const SilentPort loader("127.0.0.2", 9021);
	std::atomic<bool> downloading { false };
	NovaController::Host app = host();
	// The ELF never comes: only stopping the request ends it.
	app.download = [&](const std::string &url, size_t maxBytes, const std::atomic<bool> *cancel) {
		if(url.find(".elf") == std::string::npos)
			return github.answer(url, maxBytes);
		downloading = true;
		for(int i = 0; i < 500 && !*cancel; ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		HttpResponse reply;
		reply.error = *cancel ? "cancelled" : "never stopped";
		return reply;
	};
	NovaController nova(app);
	nova.connectNova("", "127.0.0.2", ftp.port(), true, "", false, "", true);
	CHECK(waitFor([&]() { return downloading && nova.message().contains("Downloading"); }));
	CHECK(nova.cancellable());
	// The other dialog closing is not this one's Cancel.
	nova.cancelPairing();
	CHECK(nova.busy() && nova.cancellable());
	QElapsedTimer timer;
	timer.start();
	nova.cancelSetup();
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(timer.elapsed() < 3000);
	CHECK(nova.message().isEmpty() && !nova.messageIsError() && !nova.cancellable());
	CHECK_EQ(ftp.count("USER"), 0);
	CHECK(settings.payloadPins.empty() && nova.pairedConsoles().isEmpty());
	// Remote Play's two settings are not left to be written at a later login.
	CHECK(!nova.registerWaits("", "127.0.0.2") && !nova.functionsWait("", "127.0.0.2"));

	// Quitting the app is a Cancel too.
	downloading = false;
	nova.connectNova("", "127.0.0.2", ftp.port(), true);
	CHECK(waitFor([&]() { return downloading.load(); }));
	timer.restart();
	QTimer::singleShot(0, qApp, &QCoreApplication::quit);
	QCoreApplication::exec();
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(timer.elapsed() < 3000);
	CHECK_EQ(ftp.count("USER"), 0);

	// Once the console is being changed it says that it goes on, and then how it went.
	ftp.makeFolder("/data/nova");
	ftp.putFile("/data/nova/config.json", "not JSON");
	QTemporaryDir folder;
	QFile picked(folder.filePath("nova.elf"));
	CHECK(picked.open(QIODevice::WriteOnly) && picked.write(elf.data(), elf.size()) > 0);
	picked.close();
	bool toldItGoesOn = false;
	QObject::connect(&nova, &NovaController::changed, [&]() {
		if(!nova.message().contains("Keep OrbisLink open"))
			return;
		toldItGoesOn = !nova.cancellable();
		nova.cancelSetup();
	});
	nova.connectNova("", "127.0.0.2", ftp.port(), true, picked.fileName());
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(toldItGoesOn);
	CHECK(nova.message().contains("left as it is") && nova.messageIsError());
}

namespace {

const char *kConsole = "127.0.0.1";
const char *kHostId = "test-host-a";

// A console with NOVA that this PC is paired with the way it always was: the
// default permissions, so without the notices'.
struct PairedConsole
{
	std::mutex mutex;
	std::vector<std::string> shown;
	std::atomic<int> lines { 0 }; // each login, pairing and notice writes one
	std::atomic<int> logins { 0 };
	std::unique_ptr<nova::mock::MockBridge> bridge;
	int port = 0;

	explicit PairedConsole(const std::string &fixtures = NOVA_SDK_FIXTURES, bool limits = false,
		std::chrono::milliseconds session = std::chrono::hours(1))
	{
		freshStore();
		ConsoleEntry console;
		console.name = "Living room";
		console.address = kConsole;
		console.hostId = kHostId;
		settings.consoles = { console };
		nova::mock::MockBridgeConfig config;
		config.fixtures_dir = fixtures;
		config.pairing_code = "246810";
		config.rate_limits = limits;
		config.session_ttl = session;
		config.log = [this](const std::string &line) {
			++lines;
			logins += line.rfind("login ok", 0) == 0;
		};
		config.on_notice = [this](const std::string &text) {
			std::lock_guard<std::mutex> lock(mutex);
			shown.push_back(text);
		};
		bridge = std::make_unique<nova::mock::MockBridge>(config);
		port = bridge->listen(kConsole, 0).value();
		pair(nova::protocol::default_scopes(nova::ClientKind::Desktop));
	}
	void pair(nova::ScopeSet scopes)
	{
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
	void pairWithNotices()
	{
		nova::ScopeSet scopes = nova::protocol::default_scopes(nova::ClientKind::Desktop);
		scopes.add(nova::Scope::NotifyConsole);
		pair(scopes);
	}
	void login(NovaController &nova)
	{
		nova.refresh(kHostId, kConsole, port);
		CHECK(waitFor([&]() { return !nova.busy(); }));
		CHECK(nova.sessionAddress() == kConsole);
	}
	void turnOff(const char *id)
	{
		nova::Capability capability;
		capability.id = id;
		bridge->set_capability(capability);
	}
	std::vector<std::string> notices()
	{
		std::lock_guard<std::mutex> lock(mutex);
		return shown;
	}
	// The card on the screen, once it has read.
	void watch(NovaController &nova)
	{
		nova.watchDisks(kHostId, kConsole, port);
		nova.tickDisks();
		CHECK(waitFor([&]() { return !nova.readingDisks(); }));
	}
	size_t connections() const { return bridge->connection_count(); }
	static std::string device()
	{
		return NovaCredentialStore(NovaCredentialStore::defaultPath()).load(kHostId, kConsole).deviceId;
	}
};

// A disk as the card has it: its state and, with "space", its free bytes. "" when it has none.
QString disk(const NovaController &nova, const char *name)
{
	for(const QVariant &entry : nova.disks())
	{
		const QVariantMap row = entry.toMap();
		if(row.value("disk") == QLatin1String(name))
			return row.value("state").toString() + ":"
				+ (row.contains("free") ? QString::number(row.value("free").toLongLong()) : QString("-"));
	}
	return QString();
}

// `ms` later: what is due then, done. Whether a reading was.
bool later(NovaController &nova, qint64 ms)
{
	clockMs += ms;
	nova.tickDisks();
	const bool read = nova.readingDisks();
	CHECK(waitFor([&]() { return !nova.readingDisks(); }));
	return read;
}

int logged(const char *text)
{
	int count = 0;
	for(const std::string &line : Logger::instance().recent())
		count += line.find(text) != std::string::npos;
	return count;
}

} // namespace

// Which jailbreak runs, for the whole app: read on the login's own connection, and forgotten with it.
ORBISLINK_TEST(what_runs_is_asked_while_logged_in_to_the_console_on_the_page)
{
	using Names = std::vector<std::string>;
	const auto runs = []() { return provider::enablersThatRun(kConsole); };
	PairedConsole console;
	NovaController nova(host());
	const auto read = [&nova]() { CHECK(waitFor([&]() { return !nova.readingEnablers(); })); };
	CHECK(runs().empty());
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.busy() && nova.sessionAddress() == kConsole; }));
	read();
	CHECK(runs() == Names { "nexHEN" });
	CHECK_EQ(console.logins.load(), 1);

	console.bridge->set_enablers({ { "running", { { "nexhen", "no" }, { "etahen", "yes" } } } });
	nova.tickEnablers();
	CHECK(nova.readingEnablers());
	read();
	CHECK(runs() == Names { "etaHEN" });
	CHECK_EQ(console.logins.load(), 1);

	// Logged in again from the page: what was known stays until it is read again.
	nova.refresh(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { CHECK(runs() == Names { "etaHEN" }); return !nova.busy(); }));
	read();
	CHECK(runs() == Names { "etaHEN" });

	// Another console on the page: this one is not asked, and is again once it is back.
	nova.noticeBridge("test-host-b", "192.0.2.8", 0);
	CHECK(runs().empty());
	nova.tickEnablers();
	CHECK(!nova.readingEnablers());
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.busy() && !nova.readingEnablers() && !runs().empty(); }));
	nova.noticeBridge("test-host-b", "192.0.2.8", console.port); // with a NOVA this PC is not paired with
	CHECK(runs().empty());
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.busy() && !nova.readingEnablers() && !runs().empty(); }));

	// It went away, and came back with the function turned off.
	nova.noticeBridge(kHostId, kConsole, 0);
	CHECK(runs().empty());
	console.turnOff("system.enablers");
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.busy() && nova.sessionAddress() == kConsole; }));
	nova.tickEnablers();
	CHECK(!nova.readingEnablers() && runs().empty());
	CHECK(waitFor([&]() { return console.connections() == 0; }));
}

// Each login makes NOVA write to the console's disk: with no answer it is asked less and less, and a refusal is not asked again.
ORBISLINK_TEST(a_nova_that_does_not_say_what_runs_is_left_alone)
{
	const auto runs = []() { return provider::enablersThatRun(kConsole); };
	Logger::instance().setLevel(LogLevel::Info); // off in the tests
	Logger::instance().setConsoleOutput(false);
	const char *line = "which jailbreak runs: ";
	PairedConsole console;
	NovaController nova(host());
	const auto asksAgainIn = [&nova]() {
		for(const QTimer *timer : nova.findChildren<QTimer *>())
			if(timer->isActive() && timer->interval() >= 30000)
				return timer->interval() / 1000;
		return 0;
	};
	const auto ask = [&nova]() {
		nova.tickEnablers();
		CHECK(waitFor([&]() { return !nova.readingEnablers(); }));
	};
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.busy() && !nova.readingEnablers() && !runs().empty(); }));
	CHECK_EQ(asksAgainIn(), 30);

	const int before = logged(line);
	console.bridge->stop();
	for(const int seconds : { 30, 60, 120, 240, 480, 480 })
	{
		ask();
		CHECK_EQ(asksAgainIn(), seconds);
		CHECK(runs().empty());
	}
	CHECK_EQ(logged(line), before + 1);
	CHECK(console.bridge->listen(kConsole, static_cast<uint16_t>(console.port)).ok());
	ask();
	CHECK(!runs().empty());
	CHECK_EQ(asksAgainIn(), 30);

	const int logins = console.logins;
	console.turnOff("system.enablers");
	ask();
	CHECK(runs().empty());
	CHECK_EQ(asksAgainIn(), 0);
	CHECK_EQ(logged(line), before + 2);
	ask();
	CHECK_EQ(console.logins.load(), logins);
	CHECK(waitFor([&]() { return console.connections() == 0; }));
	Logger::instance().setLevel(LogLevel::Off); // the tests after this one count lines of their own
}

// The page went to another console before the login was answered: that one alone is asked, and this one again once it is back.
ORBISLINK_TEST(a_console_left_while_it_logged_in_is_not_asked_what_runs)
{
	const auto runs = []() { return provider::enablersThatRun(kConsole); };
	PairedConsole console;
	NovaController nova(host());
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(nova.busy());
	nova.noticeBridge("test-host-b", "192.0.2.8", 0);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	nova.tickEnablers();
	CHECK(!nova.readingEnablers() && runs().empty());
	CHECK(waitFor([&]() { return console.connections() == 0; }));
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.busy() && !nova.readingEnablers() && !runs().empty(); }));
}

ORBISLINK_TEST(the_free_space_is_read_every_5_s_with_one_login)
{
	PairedConsole console;
	console.turnOff("system.enablers"); // it keeps a connection of its own
	NovaController nova(host());
	int changed = 0, disksChanged = 0;
	QObject::connect(&nova, &NovaController::changed, [&changed]() { ++changed; });
	QObject::connect(&nova, &NovaController::disksChanged, [&disksChanged]() { ++disksChanged; });
	// Not logged in: not asked.
	nova.watchDisks(kHostId, kConsole, console.port);
	CHECK(!nova.readingDisks() && nova.spaceState().isEmpty() && nova.spaceNote().isEmpty());

	console.login(nova);
	CHECK(nova.spaceState() == "ready" && nova.spaceNote().isEmpty());
	CHECK_EQ(console.logins.load(), 1);
	changed = 0;
	console.watch(nova);
	CHECK(disk(nova, "internal") == "space:123456789012" && disk(nova, "external") == "space:0");
	CHECK(disk(nova, "usb0") == "space:1048576" && disk(nova, "usb1") == "failed:-" && disk(nova, "usb2") == "absent:-");
	CHECK_EQ(disksChanged, 1);

	for(int i = 0; i < 10; ++i)
	{
		CHECK(!later(nova, 4500));
		CHECK(later(nova, 500));
	}
	CHECK_EQ(console.logins.load(), 2);
	CHECK_EQ(console.connections(), size_t(1));
	// The same numbers: nothing is told to the window; other ones: only the disks are.
	CHECK_EQ(disksChanged, 1);
	console.bridge->set_disks({ { "internal", { { "free_bytes", 5 }, { "total_bytes", 10 } } } });
	CHECK(later(nova, 5000));
	CHECK(disk(nova, "internal") == "space:5" && disk(nova, "external") == "absent:-" && disk(nova, "usb0") == "absent:-");
	CHECK_EQ(disksChanged, 2);
	CHECK_EQ(changed, 0);
	// "Check again" reads at once, over the same connection.
	console.login(nova);
	CHECK(waitFor([&]() { return !nova.readingDisks(); }));
	CHECK(!later(nova, 4500));
	CHECK_EQ(console.logins.load(), 3);
	CHECK(waitFor([&]() { return console.connections() == 1; }));
}

// Read with the disks, over their connection, and with a life as short.
ORBISLINK_TEST(the_consoles_temperatures_come_with_the_free_space)
{
	QTemporaryDir fixtures;
	const std::filesystem::path folder = fixtures.path().toStdString();
	std::filesystem::copy(NOVA_SDK_FIXTURES, folder,
		std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
	std::ofstream(folder / "telemetry.json") << R"({"metrics":[{"id":"cpu.temperature","value":54,"unit":"celsius","quality":"measured"}]})";
	PairedConsole console(folder.string());
	console.turnOff("system.enablers"); // it keeps a connection of its own
	NovaController nova(host());
	int told = 0;
	QObject::connect(&nova, &NovaController::sensorsChanged, [&told]() { ++told; });
	console.login(nova);
	CHECK(nova.sensors().isEmpty());
	console.watch(nova);
	const QVariantMap warm { { "cpu.temperature", 54.0 } };
	CHECK(nova.sensors() == warm && told == 1);
	CHECK(later(nova, 5000) && later(nova, 5000));
	CHECK(nova.sensors() == warm && told == 1); // the same number: nothing is told to the window
	CHECK_EQ(console.logins.load(), 2);
	CHECK_EQ(console.connections(), size_t(1));
	// Not offered any more: the disks go on, and the last number has its 15 s.
	console.turnOff("telemetry.metrics");
	CHECK(later(nova, 5000) && nova.sensors() == warm);
	CHECK(later(nova, 5000) && nova.sensors() == warm);
	CHECK(later(nova, 5000) && nova.sensors().isEmpty() && told == 2);
	CHECK(disk(nova, "internal") == "space:123456789012");
	CHECK_EQ(console.logins.load(), 2);
	// And without the free space they come all the same, each reading told even with the same numbers.
	PairedConsole other(folder.string());
	other.turnOff("system.enablers");
	other.turnOff("storage.space");
	NovaController alone(host());
	int read = 0;
	QObject::connect(&alone, &NovaController::sensorsRead, [&read]() { ++read; });
	other.login(alone);
	other.watch(alone);
	CHECK(alone.sensors() == warm && alone.disks().isEmpty());
	CHECK(later(alone, 5000) && read == 2);
}

ORBISLINK_TEST(the_connection_is_closed_with_the_card_and_with_the_session)
{
	PairedConsole console;
	console.turnOff("system.enablers"); // it keeps a connection of its own
	const auto closed = [&]() { return waitFor([&]() { return console.connections() == 0; }); };
	{
		NovaController nova(host());
		console.login(nova);
		console.watch(nova);
		CHECK_EQ(console.connections(), size_t(1));
		// Hidden: closed, and nothing is asked.
		nova.stopDisks();
		CHECK(closed());
		CHECK(!later(nova, 5000));
		CHECK_EQ(console.logins.load(), 2);
		// Shown again soon: the numbers at once, and at most one login every 5 s.
		console.watch(nova);
		nova.stopDisks();
		clockMs += 1000;
		nova.watchDisks(kHostId, kConsole, console.port);
		nova.tickDisks();
		CHECK(!nova.readingDisks() && disk(nova, "internal") == "space:123456789012");
		CHECK_EQ(console.logins.load(), 3);
		nova.stopDisks();
		// Later: none, until they are read.
		clockMs += 15000;
		nova.watchDisks(kHostId, kConsole, console.port);
		nova.tickDisks();
		CHECK(nova.readingDisks() && nova.disks().isEmpty());
		CHECK(waitFor([&]() { return !nova.readingDisks(); }));
		CHECK(waitFor([&]() { return console.connections() == 1; })); // the one before may still be closing

		// Another console being put in use, its id first: that one is never logged in to here.
		NovaDeviceCredential other = NovaCredentialStore(NovaCredentialStore::defaultPath()).load(kHostId, kConsole);
		other.consoleId = "test-host-b";
		other.address = "localhost";
		CHECK(NovaCredentialStore(NovaCredentialStore::defaultPath()).save(other));
		clockMs += 5000;
		const int logins = console.logins;
		nova.watchDisks("test-host-b", kConsole, console.port);
		nova.stopDisks();
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		CHECK(closed());
		CHECK_EQ(console.logins.load(), logins);
		console.watch(nova);

		// The Bridge went away; another console; the pairing forgotten.
		nova.noticeBridge(kHostId, kConsole, 0);
		CHECK(closed() && nova.disks().isEmpty() && !later(nova, 5000));
		console.login(nova);
		console.watch(nova);
		{
			NovaController both(host());
			console.login(both);
			console.watch(both);
			both.refresh("test-host-b", "localhost", console.port);
			CHECK(waitFor([&]() { return !both.busy(); }));
			CHECK(both.sessionAddress() == "localhost" && both.disks().isEmpty() && !later(both, 5000));
			CHECK(waitFor([&]() { return console.connections() == 1; }));
			// Still watching as it goes: the app closing.
			both.watchDisks("test-host-b", "localhost", console.port);
			both.tickDisks();
			CHECK(waitFor([&]() { return !both.readingDisks(); }));
			CHECK_EQ(console.connections(), size_t(2));
		}
		CHECK(waitFor([&]() { return console.connections() == 1; }));
		nova.forget(kHostId, kConsole);
		CHECK(closed() && nova.disks().isEmpty() && !later(nova, 5000));
	}
}

ORBISLINK_TEST(a_lost_connection_and_an_ended_session_log_in_again)
{
	PairedConsole console(NOVA_SDK_FIXTURES, false, std::chrono::milliseconds(1500));
	NovaController nova(host());
	console.login(nova);
	console.watch(nova);
	const int before = console.logins;
	const auto again = [&](int logins) {
		CHECK(waitFor([&]() { return console.connections() == 0; }));
		std::this_thread::sleep_for(std::chrono::milliseconds(300)); // the client sees it too
		clockMs += 60000; // none of the numbers before is left
		CHECK(later(nova, 0));
		CHECK(disk(nova, "internal") == "space:123456789012");
		CHECK_EQ(console.logins.load(), logins);
	};
	console.bridge->drop_connections();
	again(before + 1);
	again(before + 2); // NOVA ends the session by itself
}

ORBISLINK_TEST(while_it_fails_the_pause_grows_and_the_log_says_it_once)
{
	Logger::instance().setLevel(LogLevel::Info); // off in the tests
	Logger::instance().setConsoleOutput(false);
	PairedConsole console;
	NovaController nova(host());
	console.login(nova);
	console.watch(nova);
	const char *starts = "NOVA Bridge: free space: ", *ends = "NOVA Bridge: free space is read again.";
	CHECK_EQ(logged("free space of usb1"), 1);
	console.bridge->stop();
	const auto pauses = [&](int count) {
		std::vector<int> found;
		for(int waited = 1; static_cast<int>(found.size()) < count && waited < 1000; ++waited)
			if(later(nova, 500))
			{
				found.push_back(waited / 2);
				waited = 0;
			}
		return found;
	};
	CHECK(pauses(7) == std::vector<int>({ 5, 5, 10, 20, 40, 60, 60 }));
	CHECK_EQ(logged(starts), 1);
	CHECK(disk(nova, "internal") == "failed:-");
	// Shown again, it does not wait that long.
	nova.stopDisks();
	console.watch(nova);
	CHECK(pauses(1) == std::vector<int>({ 5 }));

	CHECK(console.bridge->listen(kConsole, static_cast<uint16_t>(console.port)).ok());
	CHECK(later(nova, 60000));
	CHECK(disk(nova, "internal") == "space:123456789012");
	CHECK(pauses(2) == std::vector<int>({ 5, 5 }));
	CHECK_EQ(logged(starts), 1);
	CHECK_EQ(logged(ends), 1);
	// A drive that fails is in the log once too, however often it is read.
	CHECK_EQ(logged("free space of usb1"), 1);
	console.bridge->set_disks({ { "internal", { { "free_bytes", 5 }, { "total_bytes", 10 } } } });
	CHECK(later(nova, 5000) && later(nova, 5000));
	CHECK_EQ(logged("free space of usb1 is read again."), 1);

	// Refused: it is not asked again in seconds.
	NovaCredentialStore store(NovaCredentialStore::defaultPath());
	NovaDeviceCredential stranger = store.load(kHostId, kConsole);
	stranger.deviceSecret = std::string(64, 'c');
	CHECK(store.save(stranger));
	console.bridge->drop_connections();
	CHECK(waitFor([&]() { return console.connections() == 0; }));
	for(int i = 0; i < 2 && logged("UNAUTHENTICATED") == 0; ++i)
		CHECK(later(nova, 5000));
	CHECK(pauses(1) == std::vector<int>({ 60 }));
}

ORBISLINK_TEST(no_number_is_older_than_15_s_and_one_failure_changes_nothing)
{
	PairedConsole console;
	const nlohmann::json space = { { "free_bytes", 5 }, { "total_bytes", 10 } };
	console.bridge->set_disks({ { "internal", space }, { "external", space }, { "usb0", space } });
	NovaController nova(host());
	int disksChanged = 0;
	QObject::connect(&nova, &NovaController::disksChanged, [&disksChanged]() { ++disksChanged; });
	console.login(nova);
	console.watch(nova);
	CHECK_EQ(disksChanged, 1);

	// One disk that fails keeps its number for its 15 s; one that is not there goes at once.
	console.bridge->set_disks({ { "internal", space }, { "usb0", { { "fails", true } } } });
	CHECK(later(nova, 5000));
	CHECK(disk(nova, "internal") == "space:5" && disk(nova, "external") == "absent:-" && disk(nova, "usb0") == "space:5");
	CHECK(later(nova, 5000));
	CHECK(disk(nova, "usb0") == "space:5");
	CHECK(later(nova, 5000));
	CHECK(disk(nova, "usb0") == "failed:-" && disk(nova, "internal") == "space:5");

	// So does all of it when the console goes away.
	console.bridge->stop();
	disksChanged = 0;
	CHECK(later(nova, 5000));
	later(nova, 9000);
	CHECK_EQ(disksChanged, 0);
	CHECK(disk(nova, "internal") == "space:5");
	later(nova, 1000); // 15 s
	CHECK(disk(nova, "internal") == "failed:-" && disk(nova, "external") == "failed:-");
	CHECK(disk(nova, "usb1") == "absent:-"); // an empty USB place: still nothing to say

	// The PC's clock set back: nothing is held, and nothing is taken for new.
	CHECK(console.bridge->listen(kConsole, static_cast<uint16_t>(console.port)).ok());
	CHECK(later(nova, 60000));
	CHECK(disk(nova, "internal") == "space:5");
	console.bridge->stop();
	CHECK(later(nova, -3600000));
	CHECK(disk(nova, "internal") == "failed:-");
}

ORBISLINK_TEST(not_there_turned_off_and_not_allowed_are_told_apart)
{
	{
		// An older NOVA: neither is in its manifest.
		QTemporaryDir fixtures;
		const std::filesystem::path folder = fixtures.path().toStdString();
		std::filesystem::copy(NOVA_SDK_FIXTURES, folder,
			std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
		std::ifstream in(folder / "capabilities.json");
		nlohmann::json manifest = nlohmann::json::parse(in);
		in.close();
		nlohmann::json kept = nlohmann::json::array();
		for(const nlohmann::json &capability : manifest["capabilities"])
			if(capability["id"] != "storage.space" && capability["id"] != "console.notify")
				kept.push_back(capability);
		CHECK_EQ(kept.size() + 2, manifest["capabilities"].size());
		manifest["capabilities"] = kept;
		std::ofstream(folder / "capabilities.json") << manifest.dump();
		PairedConsole console(folder.string());
		console.pairWithNotices();
		NovaController nova(host());
		console.login(nova);
		CHECK(!nova.messageIsError());
		CHECK(nova.spaceState() == "missing" && nova.noticeState() == "missing");
		CHECK(nova.spaceNote().contains("does not have this function"));
		CHECK(nova.noticeNote().contains("does not have this function"));
		// Nothing is asked of it, and the switch stays off.
		const int before = console.lines;
		nova.watchDisks(kHostId, kConsole, console.port);
		CHECK(!nova.readingDisks());
		nova.setNotices(kHostId, kConsole, true);
		CHECK(!nova.noticesOn(kHostId, kConsole));
		nova.sendTestNotice(kHostId, kConsole, console.port);
		CHECK(!nova.sendingNotice());
		CHECK_EQ(console.lines.load(), before);
	}
	{
		PairedConsole console;
		console.turnOff("storage.space");
		console.turnOff("console.notify");
		NovaController nova(host());
		console.login(nova);
		CHECK(nova.spaceState() == "off" && nova.noticeState() == "off");
		CHECK(nova.spaceNote().contains("\"disk_space\"") && nova.spaceNote().contains("/data/nova/config.json"));
		CHECK(nova.noticeNote().contains("\"notify\"") && nova.noticeNote().contains("turned off on the console"));
	}
	{
		PairedConsole console;
		console.pair(nova::ScopeSet({ nova::Scope::ReadSystem }));
		NovaController nova(host());
		console.login(nova);
		CHECK(nova.spaceState() == "refused" && nova.noticeState() == "refused");
		CHECK(nova.spaceNote().contains("READ_TELEMETRY"));
		CHECK(nova.noticeNote().contains("NOTIFY_CONSOLE") && nova.noticeNote().contains("pair again"));
	}
}

// The panel's two switches: written on the console, waiting until NOVA started with them, and this PC's own once it did.
ORBISLINK_TEST(the_panels_switches_are_saved_on_the_console_and_wait_for_nova_to_start_again)
{
	PairedConsole console;
	console.pairWithNotices();
	console.turnOff("storage.space");
	console.turnOff("console.notify");
	test::FakeFtpServer ftp;
	CHECK(ftp.start());
	const std::string before = "{\"schema_version\":2,\"bridge\":{\"lan_enabled\":true},\"features\":{\"files\":false}}";
	ftp.makeFolder("/data/nova");
	ftp.putFile("/data/nova/config.json", before);
	const auto features = [&ftp]() { return nlohmann::json::parse(ftp.file("/data/nova/config.json"))["features"]; };
	NovaController nova(host());
	const auto choose = [&](bool space, bool notices) {
		nova.chooseFunctions(kHostId, kConsole, ftp.port(), console.port, space, notices);
		CHECK(waitFor([&]() { return !nova.busy(); }));
	};
	const auto on = [&](bool space, bool notices) {
		return nova.functionOn(kHostId, kConsole, false) == space && nova.functionOn(kHostId, kConsole, true) == notices;
	};
	const auto waits = [&]() { return nova.functionsWait(kHostId, kConsole); };
	const auto state = [&](int port) { return nova.panel(kHostId, kConsole, port, "0.1.0-dev.3", "0.1.0")["state"].toString(); };
	CHECK(state(console.port) == "off"); // not logged in, and nothing is about to
	console.login(nova);
	CHECK(state(console.port) == "on");
	CHECK(on(false, false) && !waits());

	// On and off again before the first is written: the last one counts.
	nova.chooseFunctions(kHostId, kConsole, ftp.port(), console.port, true, false);
	CHECK(nova.busy() && state(console.port) == "busy");
	choose(false, false);
	CHECK(on(false, false) && !waits() && nova.message().isEmpty());
	ftp.putFile("/data/nova/config.json", before);
	// Chosen while something else runs: written once that ends.
	nova.refresh(kHostId, kConsole, console.port);
	nova.chooseFunctions(kHostId, kConsole, ftp.port(), console.port, true, false);
	CHECK(on(true, false));
	CHECK(waitFor([&]() { return !nova.busy() && nova.message().contains("Saved on the console"); }));
	CHECK(features()["disk_space"] == true);
	// Another app had it on: nothing is written, and that is what is said.
	const int sent = ftp.count("STOR");
	choose(true, false);
	CHECK(!nova.messageIsError() && nova.message().contains("had it on already"));
	CHECK_EQ(ftp.count("STOR"), sent);
	choose(false, false);
	ftp.putFile("/data/nova/config.json", before);

	// The console does not take it: said, still wanted, and done by the next press.
	test::FakeFtpServer::Faults faults;
	faults.fullAfter = 5;
	ftp.setFaults(faults);
	choose(true, true);
	CHECK(nova.messageIsError() && on(true, true) && waits());
	CHECK_EQ(ftp.file("/data/nova/config.json"), before);
	ftp.setFaults({});
	choose(true, true);
	CHECK(!nova.messageIsError() && nova.message().contains("Saved on the console"));
	CHECK(nova.sessionAddress() == kConsole); // NOVA goes on
	CHECK(features() == nlohmann::json::parse(R"({"files":false,"disk_space":true,"temperatures":true,"notify":true})"));
	CHECK_EQ(ftp.file("/data/nova/config.json.orbislink-backup"), before);
	CHECK(on(true, true) && waits());
	CHECK(!nova.noticesOn(kHostId, kConsole)); // nothing is sent yet
	console.login(nova); // the same NOVA: still waiting
	CHECK(on(true, true) && waits());

	// Off is this PC's own, before and after it runs: another app may have it on.
	const int uploads = ftp.count("STOR");
	choose(false, true);
	CHECK(on(false, true));
	choose(false, false);
	CHECK(on(false, false) && !waits());
	CHECK_EQ(ftp.count("STOR"), uploads);
	choose(true, true);
	CHECK(waits());

	// NOVA started with them.
	const auto turnOn = [&](const char *id, nova::Scope scope, bool has = true) {
		nova::Capability capability;
		capability.id = id;
		capability.supported = capability.available = has;
		capability.permission_required = scope;
		console.bridge->set_capability(capability);
	};
	turnOn("storage.space", nova::Scope::ReadTelemetry);
	turnOn("console.notify", nova::Scope::NotifyConsole);
	console.login(nova);
	CHECK(on(true, true) && !waits() && nova.noticesOn(kHostId, kConsole));
	choose(false, false);
	CHECK(on(false, false) && !waits() && !nova.noticesOn(kHostId, kConsole));
	console.login(nova);
	CHECK(on(false, false)); // and stays so
	turnOn("storage.space", nova::Scope::ReadTelemetry, false); // also after a NOVA without it
	console.login(nova);
	turnOn("storage.space", nova::Scope::ReadTelemetry);
	console.login(nova);
	CHECK(on(false, false));
	choose(true, true);
	CHECK(on(true, true) && nova.noticesOn(kHostId, kConsole));
	CHECK_EQ(ftp.count("STOR"), uploads);

	// Chosen with no NOVA there, and another app loaded one with them off: written after the login, and no longer said once
	// a NOVA runs with them.
	choose(false, false);
	console.turnOff("storage.space");
	nova.noticeBridge(kHostId, kConsole, 0);
	ftp.putFile("/data/nova/config.json", before);
	nova.chooseFunctions(kHostId, kConsole, ftp.port(), 0, true, false);
	CHECK(!nova.busy() && nova.message().isEmpty());
	nova.noticeBridge(kHostId, kConsole, console.port, ftp.port());
	CHECK(waitFor([&]() { return !nova.busy() && nova.message().contains("Saved on the console"); }));
	CHECK(features()["disk_space"] == true && waits());
	choose(false, false); // turned off again: no restart to wait for
	CHECK(nova.message().isEmpty());
	choose(true, false);
	// One it can never write is said, though nobody asked just now.
	ftp.putFile("/data/nova/config.json", "{not json");
	nova.refresh(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.busy() && nova.messageIsError(); }));
	CHECK(nova.message().contains("left as it is"));
	ftp.putFile("/data/nova/config.json", R"({"schema_version":2,"bridge":{"lan_enabled":true},"features":{"files":false,"disk_space":true}})");
	choose(true, false);
	// Not the settings last saved: asked, after the login too, and written as the person says.
	int asked = 0;
	const auto count = QObject::connect(&nova, &NovaController::settingsAsked, [&](bool functions) { asked += functions; });
	const std::string other = R"({"schema_version":2,"bridge":{"lan_enabled":true,"port":7711}})";
	ftp.putFile("/data/nova/config.json", other);
	choose(true, false);
	CHECK(asked == 1 && nova.messageIsError() && nova.message().contains("choose which ones stay"));
	nova.refresh(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.busy() && asked == 2; }));
	CHECK_EQ(ftp.file("/data/nova/config.json"), other);
	nova.chooseFunctions(kHostId, kConsole, ftp.port(), console.port, true, false, "keep");
	CHECK(waitFor([&]() { return !nova.busy() && nova.message().contains("Saved on the console"); }));
	CHECK(asked == 2 && features()["disk_space"] == true);
	CHECK_EQ(ftp.file("/data/nova/config.json.orbislink-backup"), other);
	QObject::disconnect(count);
	const int saved = ftp.count("STOR");
	nova.refresh(kHostId, kConsole, console.port); // still waiting: it is there, so nothing is written nor said again
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(!waitFor([&]() { return ftp.count("STOR") != saved; }, 300));
	CHECK(waits() && !nova.busy() && !nova.message().isEmpty());
	turnOn("storage.space", nova::Scope::ReadTelemetry);
	nova.refresh(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.busy() && !waits(); }));
	CHECK(nova.message().isEmpty());
	choose(true, true);

	// Turned off on the console since: wanted here, so both wait to be written again.
	console.turnOff("storage.space");
	console.turnOff("console.notify");
	console.login(nova);
	CHECK(on(true, true) && waits() && !nova.noticesOn(kHostId, kConsole));
	nova.noticeBridge(kHostId, kConsole, 0);
	CHECK(state(0) == "silent" && on(true, true) && waits());
	nova.forget(kHostId, kConsole);
	CHECK(on(false, false) && !waits());
	CHECK(state(0) == "off");
}

// Registering for Remote Play with no PIN typed: the two settings on the console, then the permission by a code on its screen.
ORBISLINK_TEST(remote_play_is_allowed_on_the_console_and_then_by_a_code_on_its_screen)
{
	freshStore();
	std::mutex mutex;
	std::string screen;
	nova::mock::MockBridgeConfig config;
	config.fixtures_dir = NOVA_SDK_FIXTURES;
	config.rate_limits = false;
	config.output_closed = true;
	config.on_screen_code = [&](const std::string &code, const std::string &, const std::vector<std::string> &) {
		std::lock_guard<std::mutex> lock(mutex);
		screen = code;
	};
	const auto bridge = [&](bool approval) {
		config.screen_approval = approval;
		return std::make_unique<nova::mock::MockBridge>(config);
	};
	auto mock = bridge(false);
	const int port = mock->listen("127.0.0.1", 0).value();
	nova::Capability off;
	off.id = "remoteplay.register";
	mock->set_capability(off);
	test::FakeFtpServer ftp;
	CHECK(ftp.start());
	ftp.makeFolder("/data/nova");
	ftp.putFile("/data/nova/config.json", R"({"schema_version":2,"features":{"files":false}})");
	NovaController nova(host());
	const auto idle = [&]() { return waitFor([&]() { return !nova.busy(); }); };
	const auto pair = [&](int at, bool notices, bool remotePlay) {
		nova.beginPairing("host-a", "127.0.0.1", at, notices, remotePlay);
		CHECK(waitFor([&]() { return nova.waitingForCode(); }));
		std::string code;
		{
			std::lock_guard<std::mutex> lock(mutex);
			code = screen;
		}
		nova.completePairing(QString::fromStdString(code));
		CHECK(waitFor([&]() { return nova.sessionAddress() == "127.0.0.1" && !nova.busy() && !nova.waitingForCode(); }));
	};
	const auto waits = [&]() { return nova.registerWaits("host-a", "127.0.0.1"); };
	const auto refused = [&]() { return nova.registerRefused("host-a", "127.0.0.1"); };
	CHECK(nova.registerState().isEmpty());
	pair(port, true, false);
	CHECK(nova.registerState() == "off" && !waits());

	// The settings: both, the rest as it was. They are there for the next NOVA, not for this one.
	nova.allowRegister("host-a", "127.0.0.1", ftp.port());
	CHECK(waitFor([&]() { return !nova.busy() && nova.message().contains("Saved on the console"); }));
	CHECK(nlohmann::json::parse(ftp.file("/data/nova/config.json"))["features"]
		== nlohmann::json::parse(R"({"files":false,"screen_approval":true,"remote_play":true})"));
	CHECK(waits());
	nova.refresh("host-a", "127.0.0.1", port);
	CHECK(idle() && waits());
	// One that could not be written does not wait for anything.
	ftp.putFile("/data/nova/config.json", "{not json");
	nova.allowRegister("host-a", "127.0.0.1", ftp.port());
	CHECK(waitFor([&]() { return !nova.busy() && nova.messageIsError(); }));
	CHECK(!waits());

	// On by hand without the other one: the permission does not come, and that is said.
	off.supported = off.available = true;
	off.permission_required = nova::Scope::PairRemotePlay;
	mock->set_capability(off);
	pair(port, false, true);
	CHECK(!nova.messageIsError() && nova.message().contains("did not give the permission"));
	CHECK(nova.registerState() == "refused" && refused());
	nova.noticeBridge("host-a", "127.0.0.1", 0); // the console restarts
	CHECK(!refused());

	// A NOVA that started with both: a code on the screen gives it, and the permissions there were stay.
	auto next = bridge(true);
	const int again = next->listen("127.0.0.1", 0).value();
	next->set_capability(off);
	nova.forget("host-a", "127.0.0.1");
	pair(again, true, false);
	CHECK(nova.registerState() == "refused" && !refused());
	pair(again, false, true);
	CHECK(nova.registerState() == "ready" && !nova.messageIsError());
	CHECK(nova.grantedScopes().contains("PAIR_REMOTE_PLAY") && nova.grantedScopes().contains("NOTIFY_CONSOLE"));
	pair(again, true, false);
	CHECK(nova.grantedScopes().contains("PAIR_REMOTE_PLAY"));
	CHECK(!nova.identityOf("host-a", "127.0.0.1").helloProvider.empty());
}

// Turning it off, restarting it and its queue of installs, in one choice: allowed on the console, then by a code on its screen.
ORBISLINK_TEST(control_is_allowed_on_the_console_and_then_by_a_code_on_its_screen)
{
	freshStore();
	std::mutex mutex;
	std::string screen;
	nova::mock::MockBridgeConfig config;
	config.fixtures_dir = NOVA_SDK_FIXTURES;
	config.rate_limits = false;
	config.output_closed = config.screen_approval = true;
	config.on_screen_code = [&](const std::string &code, const std::string &, const std::vector<std::string> &) {
		std::lock_guard<std::mutex> lock(mutex);
		screen = code;
	};
	nova::mock::MockBridge mock(config);
	const int port = mock.listen("127.0.0.1", 0).value();
	nova::Capability off;
	for(const char *id : { "power.off", "installs.queue" })
	{
		off.id = id;
		mock.set_capability(off);
	}
	test::FakeFtpServer ftp;
	CHECK(ftp.start());
	ftp.makeFolder("/data/nova");
	ftp.putFile("/data/nova/config.json", R"({"schema_version":2,"features":{"files":false}})");
	NovaController nova(host());
	const auto pair = [&](bool remotePlay, bool control) {
		nova.beginPairing("host-a", "127.0.0.1", port, false, remotePlay, control);
		CHECK(waitFor([&]() { return nova.waitingForCode(); }));
		std::string code;
		{
			std::lock_guard<std::mutex> lock(mutex);
			code = screen;
		}
		nova.completePairing(QString::fromStdString(code));
		CHECK(waitFor([&]() { return nova.sessionAddress() == "127.0.0.1" && !nova.busy() && !nova.waitingForCode(); }));
	};
	const auto queue = []() { return provider::novaInstaller("127.0.0.1"); };
	pair(true, false);
	CHECK(nova.powerState() == "off" && nova.installsState() == "off" && !nova.controlWaits("host-a", "127.0.0.1"));
	nova.allowControl("host-a", "127.0.0.1", ftp.port());
	CHECK(waitFor([&]() { return !nova.busy() && nova.message().contains("Saved on the console"); }));
	CHECK(nlohmann::json::parse(ftp.file("/data/nova/config.json"))["features"]
		== nlohmann::json::parse(R"({"files":false,"screen_approval":true,"power":true,"installs":true})"));
	CHECK(nova.controlWaits("host-a", "127.0.0.1") && !nova.registerWaits("host-a", "127.0.0.1"));

	// As the next NOVA has them: not given by the old pairing, and given by a new one, with what this PC had.
	off.supported = off.available = true;
	off.permission_required = nova::Scope::ManagePower;
	off.id = "power.off";
	mock.set_capability(off);
	off.permission_required = nova::Scope::ManageInstalls;
	off.id = "installs.queue";
	mock.set_capability(off);
	nova.refresh("host-a", "127.0.0.1", port);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.powerState() == "refused" && nova.installsState() == "refused" && !nova.controlWaits("host-a", "127.0.0.1"));
	CHECK(!queue());
	pair(false, true);
	CHECK(nova.powerState() == "ready" && nova.installsState() == "ready" && !nova.controlRefused("host-a", "127.0.0.1"));
	CHECK(nova.grantedScopes().contains("PAIR_REMOTE_PLAY"));
	CHECK(queue()); // one of the app's installers from now on
	pair(true, false);
	CHECK(nova.powerState() == "ready");
	// The toolbox ended: no longer.
	off.available = false;
	mock.set_capability(off);
	nova.refresh("host-a", "127.0.0.1", port);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.installsState() == "unavailable" && !queue());
	off.available = true;
	mock.set_capability(off);
	nova.refresh("host-a", "127.0.0.1", port);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(queue());
	nova.forget("host-a", "127.0.0.1");
	CHECK(!queue());
}

namespace {

// An ELF loader that hands back one line for what it is sent.
struct AnsweringLoader
{
	socket_t sock;
	std::atomic<int> taken { 0 };
	std::function<void()> onLoad;
	std::thread thread;
	explicit AnsweringLoader(const char *address, std::string line)
	{
		initSocketsOnce();
		sock = socket(AF_INET, SOCK_STREAM, 0);
		int yes = 1;
		setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof(yes));
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(9021);
		inet_pton(AF_INET, address, &addr.sin_addr);
		CHECK(bind(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) == 0 && ::listen(sock, 8) == 0);
		thread = std::thread([this, line = std::move(line)]() {
			for(socket_t client; (client = ::accept(sock, nullptr, nullptr)) >= 0; closeSocketHandle(client))
			{
				char buffer[256];
				if(::recv(client, buffer, sizeof(buffer), 0) <= 0)
					continue; // it only looked whether one is here
				++taken;
				if(onLoad)
					onLoad();
				::send(client, line.data(), line.size(), 0);
			}
		});
	}
	~AnsweringLoader()
	{
		::shutdown(sock, SHUT_RDWR);
		closeSocketHandle(sock);
		thread.join();
	}
};

} // namespace

// On a PS5 it goes by itself once NOVA is connected, which went well whatever comes of it; and by its button.
ORBISLINK_TEST(the_toolbox_goes_after_nova_and_never_beside_another)
{
	const char *at = "127.0.0.5";
	freshStore();
	settings.consoles = { consoleAt(at, "ps5") };
	nova::mock::MockBridgeConfig config;
	config.fixtures_dir = NOVA_SDK_FIXTURES;
	config.rate_limits = false;
	nova::mock::MockBridge bridge(config);
	CHECK(bridge.listen(at, kNovaBridgePort).ok());
	nova::ScopeSet scopes = nova::protocol::default_scopes(nova::ClientKind::Desktop);
	scopes.add(nova::Scope::ManageInstalls);
	const nova::DeviceCredentials made = bridge.add_device("OrbisLink", nova::ClientKind::Desktop, scopes);
	NovaDeviceCredential credential;
	credential.address = at;
	credential.deviceId = made.device_id;
	credential.deviceSecret = made.device_secret;
	credential.clientName = "OrbisLink";
	credential.grantedScopes = scopes.to_strings();
	CHECK(NovaCredentialStore(NovaCredentialStore::defaultPath()).save(credential));
	const auto runs = [&bridge](const char *nexhen, const char *ours) {
		bridge.set_enablers({ { "running", { { "nexhen", nexhen }, { "etahen", "no" }, { "onionhen", "no" } } },
			{ "kstuff", "unknown" }, { "toolbox", ours } });
		nova::Capability queue;
		queue.id = "installs.queue";
		queue.supported = true;
		queue.available = std::string(ours) == "yes";
		queue.permission_required = nova::Scope::ManageInstalls;
		bridge.set_capability(queue);
	};
	AnsweringLoader loader(at, "NOVA toolbox 0.1.0: started. The PC can be turned off now.\n");
	loader.onLoad = [&]() { runs("no", "yes"); };
	test::FakeGitHub github;
	NovaController::Host app = host();
	app.download = [&github](const std::string &url, size_t maxBytes, const std::atomic<bool> *) { return github.answer(url, maxBytes); };
	NovaController nova(app);
	nova.noticeBridge("", at, kNovaBridgePort);
	const auto idle = [&]() { CHECK(waitFor([&]() { return !nova.busy() && nova.sessionAddress() == at; }, 20000)); };
	idle();
	const auto connect = [&](bool toolbox) {
		nova.connectNova("", at, test::closedPort(), true, QString(), false, QString(), false, false, false, toolbox);
		idle();
	};
	runs("no", "no");
	connect(false);
	CHECK(!nova.toolboxWanted("", at) && nova.message().contains("connected"));
	// A release from before it: nothing is said, and NOVA is connected.
	connect(true);
	CHECK(nova.toolboxWanted("", at) && !nova.messageIsError() && !nova.message().contains("toolbox"));
	nova.sendToolbox("", at);
	idle();
	CHECK(nova.messageIsError() && nova.message().contains("no test version of NOVA's toolbox"));
	github.publish("0.1.0", 5, "\x7f" "ELF" "ps4", "\x7f" "ELF" "ps5", "1.0", "\x7f" "ELF" "toolbox");
	// Beside nexHEN it stays out, and that is no failure of what was asked.
	runs("yes", "no");
	connect(true);
	CHECK(!nova.messageIsError() && nova.message().contains("connected") && nova.message().contains("nexHEN is running"));
	// Not known: asked only after a press.
	QStringList asked;
	QObject::connect(&nova, &NovaController::toolboxAsked, [&]() { asked << nova.message(); });
	runs("unknown", "no");
	connect(true);
	CHECK(asked.isEmpty());
	nova.sendToolbox("", at);
	idle();
	CHECK(asked.size() == 1 && !nova.messageIsError());
	CHECK_EQ(loader.taken.load(), 0);

	runs("no", "no");
	connect(true);
	CHECK(waitFor([&]() { return !nova.busy() && nova.installsState() == "ready"; }, 20000));
	CHECK_EQ(loader.taken.load(), 1);
	CHECK(nova.message().contains("connected") && nova.message().contains("toolbox runs on the console"));
	CHECK(provider::novaInstaller(at));
	nova.forget("", at);
	settings.consoles.clear();
}

// One thing at a time on the console's loader: while a payload is on its way NOVA is not sent, and the turn is given back.
ORBISLINK_TEST(nova_waits_its_turn_for_the_loader)
{
	freshStore();
	NovaController::Host app = host();
	bool taken = true;
	QStringList turns;
	app.loaderTurn = [&](bool take) {
		turns << (take ? "take" : "free");
		return !taken;
	};
	NovaController nova(app);
	nova.connectNova("", "127.0.0.2", test::closedPort(), true);
	CHECK(!nova.busy() && nova.messageIsError() && nova.message().contains("still running"));
	taken = false;
	nova.connectNova("", "127.0.0.2", test::closedPort(), true);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(turns == QStringList({ "take", "take", "free" }));
}

// Paired the usual way, so without the notices' permission: the choice is kept, and the button gets it.
ORBISLINK_TEST(notices_turned_on_without_their_permission_lead_to_pairing_again)
{
	PairedConsole console;
	NovaController nova(host());
	const auto panel = [&](int port) { return nova.panel(kHostId, kConsole, port, "0.1.0-dev.3", "0.1.0"); };
	console.login(nova);
	CHECK(nova.noticeState() == "refused");
	CHECK(panel(console.port)["action"] == "check");
	nova.chooseFunctions(kHostId, kConsole, test::closedPort(), console.port, true, true);
	CHECK(!nova.busy()); // on there already: nothing to write, and no restart to wait for
	CHECK(nova.functionOn(kHostId, kConsole, true) && !nova.functionsWait(kHostId, kConsole));
	CHECK(!nova.noticesOn(kHostId, kConsole));
	CHECK(panel(console.port)["state"] == "on" && panel(console.port)["action"] == "pair");
	console.login(nova);
	CHECK(panel(console.port)["action"] == "pair");
	nova.noticeBridge(kHostId, kConsole, 0);
	CHECK(panel(0)["action"] == "connect"); // Reconnect would not ask for it

	nova.beginPairing(kHostId, kConsole, console.port, nova.functionOn(kHostId, kConsole, true));
	CHECK(waitFor([&]() { return nova.waitingForCode(); }));
	nova.completePairing("246810");
	CHECK(waitFor([&]() { return !nova.busy() && nova.sessionAddress() == kConsole; }));
	CHECK(nova.noticesOn(kHostId, kConsole) && panel(console.port)["action"] == "check");
}

// The window closed as the console was about to say yes: the session gets what the new pairing brings.
ORBISLINK_TEST(a_pairing_stored_after_its_window_closed_is_logged_in_with)
{
	PairedConsole console;
	NovaController nova(host());
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return nova.sessionAddress() == kConsole; }));
	CHECK(nova.noticeState() == "refused");
	nova.beginPairing(kHostId, kConsole, console.port, true);
	CHECK(waitFor([&]() { return nova.waitingForCode(); }));
	nova.completePairing("246810");
	nova.cancelPairing();
	CHECK(waitFor([&]() { return !nova.busy() && nova.noticeState() == "ready"; }));
}

// NOVA's own port, as Connect NOVA looks there first.
ORBISLINK_TEST(what_connect_says_to_do_next_outlives_a_login_with_the_old_pairing)
{
	PairedConsole console;
	console.bridge->stop();
	console.port = console.bridge->listen(kConsole, kNovaBridgePort).value();
	const auto panel = [&](NovaController &nova, int port) { return nova.panel(kHostId, kConsole, port, "", "")["action"]; };
	for(const bool shows : { true, false })
	{
		if(!shows)
			console.turnOff("console.notify");
		NovaController nova(host());
		nova.chooseFunctions(kHostId, kConsole, 0, 0, false, true);
		nova.connectNova(kHostId, kConsole, test::closedPort(), true, "", true);
		CHECK(waitFor([&]() { return !nova.busy(); }));
		const QString said = nova.message();
		CHECK(nova.messageIsError() && said.contains("no other was started") && said.contains("current pairing"));
		CHECK(said.contains("\"Send NOVA-HEN\" again") && panel(nova, 0) == "connect");
		nova.noticeBridge(kHostId, kConsole, console.port);
		CHECK(waitFor([&]() { return !nova.busy() && nova.sessionAddress() == kConsole; }));
		// Turned off there: the console has to restart first, and "Pair" is not on the page.
		CHECK(nova.message() == (shows ? said : QString()));
		CHECK(panel(nova, console.port) == (shows ? "pair" : "check"));
		// Not wanted any more: nor is what it said to do.
		nova.chooseFunctions(kHostId, kConsole, 0, console.port, false, false);
		CHECK(nova.message().isEmpty());
	}
}

// A paired console on the page is logged in to whatever ran when it was seen, so the panel never waits with no button.
ORBISLINK_TEST(a_login_that_could_not_start_is_made_when_what_ran_ends)
{
	PairedConsole console;
	NovaController nova(host());
	const auto panel = [&]() { return nova.panel(kHostId, kConsole, console.port, "0.1.0-dev.3", "0.1.0"); };
	const auto connected = [&]() { return waitFor([&]() { return !nova.busy() && nova.sessionAddress() == kConsole; }); };
	// The code window was open as it was seen.
	nova.beginPairing(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return nova.waitingForCode(); }));
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(nova.waitingForCode());
	nova.cancelPairing();
	CHECK(panel()["state"] == "busy");
	CHECK(connected() && panel()["state"] == "on");
	// A login, and the status check that has not seen it yet.
	CHECK(nova.panel(kHostId, kConsole, 0, "", "")["state"] == "on");

	// A Remove that failed logs in again, and what failed stays said.
	nova.removeNova(kHostId, kConsole, test::closedPort(), true);
	CHECK(waitFor([&]() { return nova.messageIsError(); }));
	CHECK(connected() && nova.messageIsError());
	nova.refresh(kHostId, kConsole, console.port);
	CHECK(connected() && !nova.messageIsError());

	// The page went to another console while something ran for this one, and came back.
	nova.refresh(kHostId, kConsole, console.port);
	nova.noticeBridge("another", "192.0.2.10", 0);
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(connected());

	// A Connect that failed is no longer said once NOVA is there after all.
	nova.noticeBridge(kHostId, kConsole, 0);
	nova.reconnectNova(kHostId, kConsole, test::closedPort());
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.messageIsError() && nova.panel(kHostId, kConsole, 0, "", "")["state"] == "error");
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(connected() && nova.message().isEmpty() && panel()["state"] == "on");

	// Left for another console, this one is not logged in to again.
	nova.noticeBridge("another", "192.0.2.10", 0);
	const int logins = console.logins;
	nova.removeNova(kHostId, kConsole, test::closedPort(), true);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(!waitFor([&]() { return nova.busy() || console.logins != logins; }, 300));
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(connected() && waitFor([&]() { return !nova.readingEnablers(); })); // it reads the pairing that changes now

	// One the console refuses is not asked again and again.
	{
		NovaCredentialStore store(NovaCredentialStore::defaultPath());
		NovaDeviceCredential gone = store.load(kHostId, kConsole);
		gone.deviceId = "a-device-it-forgot";
		CHECK(store.save(gone));
	}
	nova.refresh(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.busy() && nova.messageIsError(); }));
	const int lines = console.lines;
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(!waitFor([&]() { return nova.busy() || console.lines != lines; }, 300));
	CHECK(panel()["state"] == "error" && panel()["action"] == "pair");
	// Paired again, with the window closed before the answer came.
	nova.beginPairing(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return nova.waitingForCode(); }));
	nova.completePairing("246810");
	nova.cancelPairing();
	CHECK(connected() && panel()["state"] == "on");
}

ORBISLINK_TEST(what_runs_for_one_console_is_not_shown_as_another_ones)
{
	PairedConsole console;
	const char *otherId = "FFEEDDCCBBAA", *otherAddress = "192.0.2.24";
	ConsoleEntry other;
	other.name = "Bedroom";
	other.address = otherAddress;
	other.hostId = otherId;
	settings.consoles.push_back(other);
	NovaController nova(host());
	const auto here = [&]() { return nova.panel(kHostId, kConsole, 0, "", ""); };
	const auto there = [&]() { return nova.panel(otherId, otherAddress, 0, "", ""); };

	// The failure and its reason are there at once: no page says "not connected" over the reason.
	QString stateWithReason;
	const auto look = QObject::connect(&nova, &NovaController::changed, [&]() {
		if(nova.messageIsError() && stateWithReason.isEmpty())
			stateWithReason = here()["state"].toString();
	});
	nova.reconnectNova(kHostId, kConsole, test::closedPort());
	CHECK(here()["state"] == "busy" && here()["workingOn"] == "");
	CHECK(there()["state"] == "off" && there()["workingOn"] == "Living room");
	// Its host-id may not be known yet.
	CHECK(nova.panel("", kConsole, 0, "", "")["state"] == "busy");
	CHECK(waitFor([&]() { return !nova.busy(); }));
	QObject::disconnect(look);
	CHECK(stateWithReason == "error");
	CHECK(nova.messageIsError() && nova.saidOf(kHostId, kConsole) && !nova.saidOf(otherId, otherAddress));
	CHECK(there()["state"] == "off" && there()["workingOn"] == "");

	// Looking at the other one again takes nothing from the first one's page.
	nova.refresh(otherId, otherAddress, 0);
	CHECK(nova.messageIsError() && nova.saidOf(kHostId, kConsole));
}

// What stops before the older NOVA is replaced leaves it, this PC's login and the page as they were, and says why. Remote Play on
// with that console is asked about first.
ORBISLINK_TEST(a_nova_that_was_not_replaced_goes_on_being_used)
{
	freshStore();
	const QString at = "127.0.0.4", id = "test-host-b";
	settings.consoles = { consoleAt("127.0.0.4", "ps5") };
	settings.consoles[0].hostId = "test-host-b";
	QTemporaryDir folder;
	const std::string fixtures = folder.filePath("fixtures").toStdString();
	std::filesystem::copy(NOVA_SDK_FIXTURES, fixtures);
	const auto announce = [&fixtures](bool replaceable) {
		std::ifstream in(std::string(NOVA_SDK_FIXTURES) + "/system.json");
		nlohmann::json system = nlohmann::json::parse(in);
		system["bridge_release"] = "0.1.0-dev.4";
		system["replaceable"] = replaceable;
		std::ofstream(fixtures + "/system.json") << system.dump();
	};
	test::FakeGitHub github;
	const std::string elf = "\x7f" "ELF" "ps5";
	github.publish("0.1.0", 5, elf, elf);
	bool plays = false;
	NovaController::Host app = host();
	app.download = [&github](const std::string &url, size_t maxBytes, const std::atomic<bool> *) { return github.answer(url, maxBytes); };
	app.inUse = [&plays](const QString &address) { return plays && address == "127.0.0.4"; };
	const SilentPort loader("127.0.0.4", 9021);
	for(const bool replaceable : { false, true })
	{
		announce(replaceable);
		nova::mock::MockBridgeConfig config;
		config.fixtures_dir = fixtures;
		config.rate_limits = false;
		nova::mock::MockBridge bridge(config);
		CHECK(bridge.listen("127.0.0.4", kNovaBridgePort).ok());
		const nova::DeviceCredentials made =
			bridge.add_device("OrbisLink", nova::ClientKind::Desktop, nova::protocol::default_scopes(nova::ClientKind::Desktop));
		NovaDeviceCredential credential;
		credential.consoleId = "test-host-b";
		credential.address = "127.0.0.4";
		credential.deviceId = made.device_id;
		credential.deviceSecret = made.device_secret;
		CHECK(NovaCredentialStore(NovaCredentialStore::defaultPath()).save(credential));
		NovaController nova(app);
		int questions = 0;
		QObject::connect(&nova, &NovaController::replaceAsked, [&questions]() { ++questions; });
		const auto panel = [&]() { return nova.panel(id, at, kNovaBridgePort, "0.1.0-dev.4", "0.1.0", replaceable); };
		const auto send = [&](bool whileInUse) {
			nova.connectNova(id, at, test::closedPort(), true, QString(), false, QString(), false, whileInUse);
			CHECK(nova.busy());
			CHECK(waitFor([&]() { return !nova.busy(); }, 30000));
		};
		nova.checkNewest(id, at);
		// Not logged in yet, and not because of a failure: it logs in by itself, and what was said stands.
		plays = replaceable;
		send(false);
		CHECK_EQ(questions, replaceable ? 1 : 0);
		CHECK(nova.messageIsError() && nova.message().contains(replaceable ? "Remote Play is on" : "this once, restart the console"));
		const QString said = nova.message();
		CHECK(panel()["state"] != "error");
		nova.noticeBridge(id, at, kNovaBridgePort);
		CHECK(waitFor([&]() { return !nova.busy() && nova.sessionAddress() == at; }));
		CHECK(nova.message() == said);
		CHECK(panel()["state"] == "on" && panel()["action"] == "update");
		CHECK_EQ(panel()["restartFirst"].toBool(), !replaceable);
		// Logged in: that login is the one that goes on.
		int logins = 0;
		QObject::connect(&nova, &NovaController::loggedIn, [&logins]() { ++logins; });
		send(replaceable);
		CHECK(!waitFor([&]() { return logins > 0; }, 500));
		CHECK(nova.messageIsError() && nova.sessionAddress() == at);
		CHECK_EQ(questions, replaceable ? 1 : 0); // said yes to
		CHECK_EQ(nova.message().contains("Remote Play is on"), false); // further: the console's files do not answer
		CHECK(panel()["state"] == "on" && panel()["action"] == "update");
	}
}

ORBISLINK_TEST(pairing_with_no_port_known_uses_the_sessions_or_says_what_is_missing)
{
	PairedConsole console;
	NovaController nova(host());
	nova.beginPairing(kHostId, kConsole, 0);
	CHECK(!nova.busy() && nova.messageIsError() && !nova.message().isEmpty());
	// Logged in, and the status check has not looked again: the port of that login.
	console.login(nova);
	nova.beginPairing(kHostId, kConsole, 0);
	CHECK(waitFor([&]() { return nova.waitingForCode(); }));
	nova.cancelPairing();
}

ORBISLINK_TEST(the_panel_says_what_failed_the_newest_release_and_novas_log)
{
	PairedConsole console;
	settings.consoles[0].type = "ps5";
	test::FakeGitHub github;
	const std::string elf = "\x7f" "ELF" "ps5";
	github.publish("0.1.0", 4, elf, elf);
	NovaController::Host app = host();
	app.download = [&github](const std::string &url, size_t maxBytes, const std::atomic<bool> *) {
		return github.answer(url, maxBytes);
	};
	NovaController nova(app);
	const auto panel = [&](int port, const char *release) { return nova.panel(kHostId, kConsole, port, release, "0.1.0"); };
	console.login(nova);
	CHECK(panel(console.port, "0.1.0-dev.3")["action"] == "check");
	nova.checkNewest(kHostId, kConsole);
	CHECK(waitFor([&]() { return panel(console.port, "0.1.0-dev.3")["action"] == "update"; }));
	CHECK(panel(console.port, "0.1.0-dev.3")["newest"] == "v0.1.0-dev.4");
	CHECK(panel(console.port, "0.1.0-dev.3")["restartFirst"].toBool());
	CHECK_EQ(github.elvesAsked(), 0);
	CHECK(panel(console.port, "0.1.0-dev.4")["action"] == "check");
	CHECK(panel(console.port, "0.1.0-dev.4")["version"] == "0.1.0-dev.4");
	CHECK(panel(console.port, "")["action"] == "install");
	CHECK(panel(console.port, "")["version"] == "0.1.0, dev.2 or earlier");
	// Once an hour, or when asked.
	const size_t asked = github.asked.size();
	nova.checkNewest(kHostId, kConsole);
	CHECK_EQ(github.asked.size(), asked);
	github.publish("0.1.0", 5, elf, elf);
	nova.checkNewest(kHostId, kConsole, true);
	CHECK(waitFor([&]() { return panel(console.port, "0.1.0-dev.4")["action"] == "update"; }));

	nova.readLog(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return nova.logNote().isEmpty(); }));
	CHECK(nova.log().size() > 2 && nova.log().first().toMap()["message"] == "bridge started");
	console.turnOff("diagnostics");
	nova.readLog(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return nova.log().isEmpty(); }));
	CHECK(!nova.logNote().isEmpty());

	// The console no longer knows this PC: an error, until its NOVA goes away.
	{
		NovaCredentialStore store(NovaCredentialStore::defaultPath());
		NovaDeviceCredential gone = store.load(kHostId, kConsole);
		gone.deviceId = "a-device-it-forgot";
		CHECK(store.save(gone));
	}
	nova.refresh(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(panel(console.port, "0.1.0-dev.4")["state"] == "error");
	CHECK(panel(console.port, "0.1.0-dev.4")["action"] == "pair");
	// Saving a choice on the console changes nothing of that, whether it works or not.
	console.turnOff("storage.space");
	nova.chooseFunctions(kHostId, kConsole, test::closedPort(), console.port, true, false);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(panel(console.port, "0.1.0-dev.4")["state"] == "error");
	nova.noticeBridge(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	nova.noticeBridge(kHostId, kConsole, 0);
	CHECK(panel(0, "")["state"] == "silent");
	// No loader: Connect fails, and says so until the next try.
	CHECK(panel(0, "")["action"] == "connect");
	nova.connectNova(kHostId, kConsole, test::closedPort(), true);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	nova.noticeBridge(kHostId, kConsole, 0);
	CHECK(panel(0, "")["state"] == "error" && panel(0, "")["action"] == "connect");
	// The file kept here is the other way.
	NovaReleaseDeps release;
	release.download = [&github](const std::string &url, size_t maxBytes) { return github.answer(url, maxBytes); };
	release.keptFolder = defaultNovaKeptFolder();
	release.keepPin = [](const payloads::CatalogPayload &payload) { payloads::pinOnFirstUse(&settings.payloadPins, payload); };
	std::string bytes;
	CHECK(newestNovaElf("ps5", release, &bytes).ok());
	CHECK(panel(0, "")["action"] == "connect" && panel(0, "")["orReconnect"].toBool());
	// Its LAN access was turned off since: nothing is written, not even what was chosen, and the way on is Connect.
	test::FakeFtpServer ftp;
	CHECK(ftp.start());
	ftp.makeFolder("/data/nova");
	const std::string off = R"({"schema_version":2,"bridge":{"lan_enabled":false}})";
	ftp.putFile("/data/nova/config.json", off);
	settings.consoles[0].novaDiskSpaceRuns = false;
	CHECK(nova.functionsWait(kHostId, kConsole));
	nova.reconnectNova(kHostId, kConsole, ftp.port());
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.messageIsError() && nova.message().contains("turned off on the console, so nothing was sent"));
	CHECK_EQ(ftp.file("/data/nova/config.json"), off);
	nova.noticeBridge(kHostId, kConsole, 0);
	CHECK(panel(0, "")["state"] == "error" && panel(0, "")["action"] == "connect");
}

ORBISLINK_TEST(giving_up_the_new_pairing_leaves_the_one_there_is_and_the_switch_off)
{
	PairedConsole console;
	console.turnOff("system.enablers"); // it keeps a connection of its own
	const std::string first = PairedConsole::device();
	NovaController nova(host());
	console.login(nova);
	nova.setNotices(kHostId, kConsole, true); // not granted: only a new pairing turns it on
	CHECK(!nova.noticesOn(kHostId, kConsole));

	const auto ask = [&]() {
		nova.beginPairing(kHostId, kConsole, console.port, true);
		CHECK(waitFor([&]() { return nova.waitingForCode(); }));
	};
	const auto code = [&](const char *digits) {
		nova.completePairing(digits);
		CHECK(waitFor([&]() { return !nova.busy(); }));
	};
	const auto untouched = [&]() {
		CHECK(!nova.noticesOn(kHostId, kConsole));
		CHECK_EQ(PairedConsole::device(), first);
		CHECK(nova.sessionAddress() == kConsole && nova.noticeState() == "refused");
		console.login(nova);
		console.watch(nova);
		CHECK(disk(nova, "internal") == "space:123456789012");
		nova.stopDisks();
	};
	// Cancelled or closed.
	ask();
	nova.cancelPairing();
	untouched();
	// Three wrong codes.
	waitFor([&]() { return console.bridge->pending_pairing_code() == std::nullopt; });
	ask();
	for(int i = 0; i < 3; ++i)
		code("000000");
	CHECK(nova.messageIsError() && !nova.waitingForCode());
	untouched();
	// The network goes.
	ask();
	console.bridge->drop_connections();
	code("246810");
	CHECK(nova.messageIsError());
	untouched();

	// Carried through: the default permissions and this one, kept instead of the old pairing.
	clockMs += 5000;
	console.watch(nova);
	ask();
	const int logins = console.logins;
	code("246810");
	CHECK(waitFor([&]() { return nova.noticeState() == "ready"; }));
	// The card on the screen reads with it too, not over the old one's connection.
	CHECK(waitFor([&]() { return !nova.readingDisks() && console.logins == logins + 2; }));
	CHECK(waitFor([&]() { return console.connections() == 1; }));
	CHECK(nova.noticesOn(kHostId, kConsole) && nova.noticesGranted(kHostId, kConsole));
	CHECK(PairedConsole::device() != first);
	CHECK_EQ(NovaCredentialStore(NovaCredentialStore::defaultPath()).all().size(), size_t(1));
	CHECK(nova.grantedScopes().contains("MANAGE_JOBS") && nova.grantedScopes().contains("READ_TELEMETRY"));
	// Forgotten with the pairing.
	nova.forget(kHostId, kConsole);
	CHECK(!nova.noticesOn(kHostId, kConsole));
}

ORBISLINK_TEST(notices_go_out_only_while_the_switch_is_on)
{
	PairedConsole console;
	console.pairWithNotices();
	NovaController nova(host());
	console.login(nova);
	CHECK(nova.noticeState() == "ready");
	const int before = console.lines;
	const auto everything = [&]() {
		nova.jobEnded(kConsole, false, console.port);
		waitFor([&]() { return !nova.sendingNotice(); });
		nova.jobEnded(kConsole, true, console.port);
		waitFor([&]() { return !nova.sendingNotice(); });
		nova.sendTestNotice(kHostId, kConsole, console.port);
		waitFor([&]() { return !nova.sendingNotice(); });
	};
	// Off, as it starts: NOVA is not even logged in to.
	everything();
	CHECK_EQ(console.lines.load(), before);
	CHECK(console.notices().empty() && nova.noticeMessage().isEmpty());

	nova.setNotices(kHostId, kConsole, true);
	CHECK(nova.noticesOn(kHostId, kConsole) && settings.consoles[0].novaNotices);
	everything();
	const std::vector<std::string> english = { "NOVA (OrbisLink): Transfer finished.",
		"NOVA (OrbisLink): Install finished.", "NOVA (OrbisLink): Test notice." };
	CHECK(console.notices() == english);
	CHECK(!nova.noticeMessageIsError());
	CHECK(nova.noticeMessage().startsWith("Sent.") && !nova.noticeMessage().contains("seen"));
	// Another console's transfer is not this one's.
	nova.jobEnded("192.0.2.50", false, console.port);
	CHECK(!nova.sendingNotice());

	// In the interface's language.
	settings.language = "pt_PT";
	nova.jobEnded(kConsole, true, console.port);
	CHECK(waitFor([&]() { return !nova.sendingNotice(); }));
	const std::vector<std::string> sent = console.notices();
	CHECK_EQ(sent.back(), std::string("NOVA (OrbisLink): Instalação terminada."));

	nova.setNotices(kHostId, kConsole, false);
	everything();
	CHECK_EQ(console.notices().size(), size_t(4));
}

ORBISLINK_TEST(too_many_notices_are_said_on_the_button_and_nowhere_else)
{
	PairedConsole console(NOVA_SDK_FIXTURES, true);
	console.pairWithNotices();
	NovaController nova(host());
	console.login(nova);
	nova.setNotices(kHostId, kConsole, true);
	const auto job = [&]() {
		nova.jobEnded(kConsole, false, console.port);
		CHECK(waitFor([&]() { return !nova.sendingNotice(); }));
	};
	for(int i = 0; i < 4; ++i)
		job();
	CHECK_EQ(console.notices().size(), size_t(3));
	CHECK(nova.noticeMessage().isEmpty() && nova.message().isEmpty() && !nova.messageIsError());
	// Told to wait: the next ones do not even ask.
	const int before = console.lines;
	job();
	CHECK_EQ(console.lines.load(), before);
	nova.sendTestNotice(kHostId, kConsole, console.port);
	CHECK(waitFor([&]() { return !nova.sendingNotice(); }));
	CHECK(nova.noticeMessageIsError());
	CHECK(nova.noticeMessage().contains("only a few notices a minute") && nova.noticeMessage().contains("second(s)"));
	CHECK_EQ(console.notices().size(), size_t(3));
}

namespace {

// Each request at a console that stops answering at it, all under way at once.
struct StuckRequests
{
	struct Windows
	{
		NovaController panel { host() }, checking { host() }, asking { host() }, typing { host() };
	};
	test::StuckBridge login, space, notice, begin, complete;
	std::unique_ptr<Windows> windows = std::make_unique<Windows>(); // gone before the consoles

	StuckRequests(PairedConsole &console, bool pings)
		: login(console.port, "auth.login", pings), space(console.port, "storage.getSpace", pings),
		  notice(console.port, "console.notify", pings), begin(console.port, "auth.pair.begin", pings),
		  complete(console.port, "auth.pair.complete", pings)
	{
		console.login(windows->panel);
		console.login(windows->checking);
		windows->panel.setNotices(kHostId, kConsole, true);
		windows->typing.beginPairing(kHostId, kConsole, complete.port());
		CHECK(waitFor([&]() { return windows->typing.waitingForCode(); }));

		windows->panel.watchDisks(kHostId, kConsole, space.port());
		windows->panel.sendTestNotice(kHostId, kConsole, notice.port());
		windows->checking.refresh(kHostId, kConsole, login.port());
		windows->asking.beginPairing(kHostId, kConsole, begin.port());
		windows->typing.completePairing("246810");
		CHECK(waitFor([&]() { return waiting() == 5; }));
		CHECK(windows->panel.readingDisks() && windows->panel.sendingNotice() && windows->checking.busy()
			&& windows->asking.busy() && windows->typing.busy());
	}
	int waiting() const
	{
		return login.waiting() + space.waiting() + notice.waiting() + begin.waiting() + complete.waiting();
	}
};

} // namespace

ORBISLINK_TEST(a_console_that_only_pings_is_one_that_does_not_answer)
{
	PairedConsole console;
	console.pairWithNotices();
	// A second console, that answers.
	NovaDeviceCredential other = NovaCredentialStore(NovaCredentialStore::defaultPath()).load(kHostId, kConsole);
	other.consoleId = "test-host-b";
	other.address = "localhost";
	CHECK(NovaCredentialStore(NovaCredentialStore::defaultPath()).save(other));
	ConsoleEntry second;
	second.address = other.address;
	second.hostId = other.consoleId;
	second.novaNotices = true;
	settings.consoles.push_back(second);

	const auto told = [&](bool pings) {
		StuckRequests stuck(console, pings);
		NovaController &panel = stuck.windows->panel;
		NovaController &checking = stuck.windows->checking;
		NovaController &asking = stuck.windows->asking;
		NovaController &typing = stuck.windows->typing;
		// 5 s each; waitFor() gives them 10.
		CHECK(waitFor([&]() {
			return !panel.readingDisks() && !panel.sendingNotice() && !checking.busy() && !asking.busy() && !typing.busy();
		}));
		CHECK(checking.sessionAddress().isEmpty() && !asking.waitingForCode() && !typing.waitingForCode());
		QStringList texts = { checking.message(), asking.message(), typing.message(), panel.noticeMessage() };
		CHECK(checking.messageIsError() && asking.messageIsError() && typing.messageIsError()
			&& panel.noticeMessageIsError());
		CHECK(disk(panel, "internal") == "failed:-" && disk(panel, "external") == "failed:-");
		CHECK_EQ(panel.disks().size(), qsizetype(2)); // no line for every USB place there could be

		// Nothing is left busy: the next ones go out.
		const size_t before = console.notices().size();
		panel.sendTestNotice("test-host-b", "localhost", console.port);
		CHECK(waitFor([&]() { return !panel.sendingNotice(); }));
		CHECK_EQ(console.notices().size(), before + 1);
		clockMs += 5000;
		console.watch(panel);
		CHECK(disk(panel, "internal") == "space:123456789012");
		console.login(checking);
		return texts;
	};
	const QStringList silent = told(false);
	CHECK(waitFor([&]() { return console.bridge->pending_pairing_code() == std::nullopt; }));
	const QStringList pinged = told(true);
	CHECK(pinged == silent);
	for(int i = 0; i < 3; ++i)
		CHECK(pinged[i].contains("NOVA did not answer"));
	CHECK(pinged[3].contains("The notice was not sent"));
}

ORBISLINK_TEST(readings_do_not_pile_up_behind_one_that_waits)
{
	PairedConsole console;
	test::StuckBridge silent(console.port, "auth.login", true);
	NovaController nova(host());
	console.login(nova);
	nova.watchDisks(kHostId, kConsole, silent.port());
	nova.tickDisks();
	CHECK(waitFor([&]() { return silent.asked() == 1; }));
	for(int i = 0; i < 4; ++i)
	{
		clockMs += 5000;
		nova.tickDisks();
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(500)); // less than the reading's own time limit
	CHECK(nova.readingDisks());
	CHECK_EQ(silent.asked(), 1);
}

ORBISLINK_TEST(a_card_hidden_and_shown_while_it_first_reads_does_not_log_in_each_time)
{
	PairedConsole console;
	test::StuckBridge silent(console.port, "auth.login", false);
	NovaController nova(host());
	console.login(nova);
	for(int i = 0; i < 5; ++i)
	{
		nova.watchDisks(kHostId, kConsole, silent.port());
		nova.tickDisks();
		CHECK_EQ(nova.readingDisks(), i == 0);
		CHECK(waitFor([&]() { return silent.asked() == 1; }));
		nova.stopDisks();
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	CHECK_EQ(silent.asked(), 1);
	// It is read at the next one's time.
	nova.watchDisks(kHostId, kConsole, console.port);
	CHECK(later(nova, 5000));
	CHECK(disk(nova, "internal") == "space:123456789012");
}

ORBISLINK_TEST(an_answer_that_comes_after_the_session_ended_is_dropped)
{
	PairedConsole console;
	console.turnOff("system.enablers"); // it keeps a connection of its own
	console.bridge->set_method_delay("storage.getSpace", std::chrono::milliseconds(300));
	NovaController nova(host());
	const std::function<void()> ends[] = { [&]() { nova.noticeBridge(kHostId, kConsole, 0); },
		[&]() { nova.stopDisks(); }, [&]() { nova.forget(kHostId, kConsole); } };
	for(const std::function<void()> &end : ends)
	{
		console.login(nova);
		CHECK(waitFor([&]() { return console.connections() == 0; }));
		clockMs += 5000;
		nova.watchDisks(kHostId, kConsole, console.port);
		nova.tickDisks();
		CHECK(nova.readingDisks());
		CHECK(waitFor([&]() { return console.connections() == 1; }));
		end();
		// The reading keeps its connection until it is answered.
		CHECK(waitFor([&]() { return console.connections() == 0; }));
		for(int i = 0; i < 20; ++i)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
			QCoreApplication::processEvents();
		}
		CHECK(nova.disks().isEmpty() && !nova.readingDisks());
	}
}

ORBISLINK_TEST(a_connection_lost_midway_is_one_failure_in_the_log)
{
	Logger::instance().setLevel(LogLevel::Info); // off in the tests
	Logger::instance().setConsoleOutput(false);
	PairedConsole console;
	// The first three, internal, external and usb0, are answered each time.
	test::StuckBridge halfway(console.port, "none", false, 3);
	NovaController nova(host());
	console.login(nova);
	const int whole = logged("free space: "), disks = logged("free space of ");
	const int again = logged("free space is read again.");
	nova.watchDisks(kHostId, kConsole, halfway.port());
	CHECK(later(nova, 5000));
	CHECK(disk(nova, "internal") == "space:123456789012" && disk(nova, "usb0") == "space:1048576");
	CHECK_EQ(nova.disks().size(), qsizetype(3)); // no line for the USB places nothing was said of
	CHECK(later(nova, 5000));
	CHECK(!later(nova, 5000)); // the pause grows as for any lost connection
	CHECK(later(nova, 5000));
	CHECK_EQ(logged("free space: "), whole + 1);
	CHECK_EQ(logged("free space of "), disks);

	// Read whole again: said once, and usb1's own failure is its own.
	nova.watchDisks(kHostId, kConsole, console.port);
	CHECK(later(nova, 60000));
	CHECK_EQ(logged("free space is read again."), again + 1);
	CHECK_EQ(logged("free space of "), disks + 1);
	CHECK(disk(nova, "usb1") == "failed:-" && disk(nova, "usb2") == "absent:-");
	// An empty USB place stays one, however long ago it was read.
	nova.watchDisks(kHostId, kConsole, halfway.port());
	CHECK(later(nova, 60000));
	CHECK(disk(nova, "internal") == "space:123456789012" && disk(nova, "usb2") == "absent:-");
	CHECK_EQ(logged("free space of "), disks + 1);
}

ORBISLINK_TEST(the_app_closes_while_a_console_only_pings)
{
	PairedConsole console;
	console.pairWithNotices();
	StuckRequests stuck(console, true);
	QElapsedTimer timer;
	timer.start();
	stuck.windows.reset();
	CHECK(timer.elapsed() < 1000);
	// What was under way ends by itself too, and hangs up.
	CHECK(waitFor([&]() { return stuck.waiting() == 0; }));
}

#else

ORBISLINK_TEST(a_build_without_nova_says_so)
{
	freshStore();
	NovaController nova(host());
	CHECK(!NovaController::built());
	nova.beginPairing("", "192.0.2.10", 7710);
	CHECK(!nova.busy());
	CHECK(!nova.waitingForCode());
	CHECK(nova.messageIsError());
	CHECK(nova.message().contains("no NOVA support"));
	nova.noticeBridge("", "192.0.2.10", 7710);
	CHECK(!nova.busy());
	CHECK(nova.sessionAddress().isEmpty());
	// Connect NOVA is not there at all.
	CHECK(!nova.setupAvailable(true));
	CHECK(!nova.canReconnect("", "192.0.2.10"));
	nova.connectNova("", "192.0.2.10", 2121, true);
	CHECK(!nova.busy());
	CHECK(nova.message().contains("no NOVA support"));
	// Nor the free space and the notices, whatever a testing build saved.
	ConsoleEntry console;
	console.address = "192.0.2.10";
	console.novaNotices = true;
	settings.consoles = { console };
	CHECK(!nova.noticesOn("", "192.0.2.10"));
	nova.jobEnded("192.0.2.10", true);
	nova.sendTestNotice("", "192.0.2.10", 7710);
	nova.watchDisks("", "192.0.2.10", 7710);
	CHECK(!nova.sendingNotice() && !nova.readingDisks());
	CHECK(nova.spaceState().isEmpty() && nova.noticeNote().isEmpty());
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
