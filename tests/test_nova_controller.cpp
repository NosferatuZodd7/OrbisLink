// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The pairing as the window drives it (NovaController), against NOVA-SDK's
// mock Bridge on 127.0.0.1 when built with NOVA; without it, the controller
// must say so and never pair.

#include "orbislink/nova/nova_credentials.h"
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
#include "fake_ftp_server.h"
#include "fake_http_server.h"
#include "nova_github.h"

#include <nova/mock_bridge.hpp>
#endif

using namespace orbislink;

namespace {

// Runs the event loop until `done` or 10 s.
bool waitFor(const std::function<bool()> &done)
{
	QElapsedTimer timer;
	timer.start();
	while(!done() && timer.elapsed() < 10000)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
	return done();
}

// The app's settings, in memory; no test reaches the network.
Settings settings;

NovaController::Host host()
{
	return { []() -> const Settings & { return settings; },
		[](const std::function<void(Settings &)> &change) { change(settings); },
		[](const std::string &, size_t, const std::atomic<bool> *) { return HttpResponse(); } };
}

// Each test starts with no pairing stored.
void freshStore()
{
	std::remove(NovaCredentialStore::defaultPath().c_str());
	settings = Settings();
}

} // namespace

#ifdef ORBISLINK_HAS_NOVA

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

ORBISLINK_TEST(connect_nova_asks_once_downloads_and_keeps_the_release)
{
	freshStore();
	ConsoleEntry console;
	console.address = "127.0.0.1";
	console.type = "ps4";
	settings.consoles = { console };
	test::FakeGitHub github;
	const std::string ps4 = "\x7f" "ELF" "ps4";
	const std::string tag = github.publish("0.1.0", 1, ps4, "\x7f" "ELF" "ps5");
	NovaController::Host app = host();
	app.download = [&github](const std::string &url, size_t maxBytes, const std::atomic<bool> *) {
		return github.answer(url, maxBytes);
	};
	NovaController nova(app);
	QStringList asked;
	QObject::connect(&nova, &NovaController::releaseAsked,
		[&asked](const QString &which, const QString &origin, const QString &licence) {
			asked << which << origin << licence;
		});
	const int noFtp = test::closedPort();
	const auto connect = [&](const QString &file = QString()) {
		nova.connectNova("", "127.0.0.1", noFtp, true, file);
		CHECK(waitFor([&]() { return !nova.busy(); }));
		return nova.message();
	};
	CHECK(nova.setupAvailable(false));
	CHECK(!nova.agreed() && !nova.canReconnect("", "127.0.0.1"));

	// Asked first, about the exact release; nothing downloaded yet.
	CHECK(connect().contains("only once you agree"));
	CHECK(!nova.messageIsError());
	CHECK(asked == QStringList({ "v0.1.0-dev.1", "https://github.com/NosferatuZodd7/NOVA-HEN", "GPL-3.0-or-later" }));
	CHECK_EQ(github.elvesAsked(), 0);
	// Only that one can be agreed to.
	nova.agreeToFetch("v0.1.0-dev.2");
	CHECK(!nova.agreed());
	nova.agreeToFetch("v0.1.0-dev.1");
	CHECK(nova.agreed());
	CHECK_EQ(settings.payloadFetchAgreed["NOVA-HEN"], tag);

	// Then one click: the PS4's file, by the console's own type, its hash
	// pinned and the file kept; here the made-up console has no FTP server.
	CHECK(connect().contains("the jailbreak is not active"));
	CHECK_EQ(asked.size(), qsizetype(3));
	CHECK_EQ(github.elvesAsked(), 1);
	CHECK_EQ(settings.payloadPins["nova-hen-ps4"][tag], sha256Hex(ps4));
	CHECK_EQ(settings.payloadPins.count("nova-hen-ps5"), size_t(0));
	CHECK(nova.canReconnect("", "127.0.0.1"));
	CHECK(!nova.canReconnect("", "192.0.2.10")); // not a console it knows
	// Two entries at one address (settings edited by hand): the one of that host-id, else the first.
	ConsoleEntry ps5 = console;
	ps5.type = "ps5";
	ps5.hostId = "host-id-5";
	settings.consoles[0].hostId = "host-id-4";
	settings.consoles.push_back(ps5);
	CHECK(nova.canReconnect("host-id-4", "127.0.0.1") && nova.canReconnect("", "127.0.0.1"));
	CHECK(!nova.canReconnect("host-id-5", "127.0.0.1")); // only the PS4's file is kept
	settings.consoles = { console };

	// A newer one asks again, unless they may come by themselves.
	github.publish("0.1.0", 2, ps4 + "2", ps4 + "2");
	CHECK(connect().contains("v0.1.0-dev.2"));
	CHECK_EQ(asked.size(), qsizetype(6));
	nova.setAutoUpdate(true);
	CHECK(nova.autoUpdate());
	CHECK(connect().contains("the jailbreak is not active"));
	CHECK_EQ(github.elvesAsked(), 2);
	nova.setAutoUpdate(false);
	CHECK(!nova.autoUpdate() && settings.payloadAutoUpdate.empty());

	// Every way it can stop has its own words.
	nova.setAutoUpdate(true);
	github.publish("0.1.0", 3, ps4 + "3", ps4 + "3", "2.0");
	CHECK(connect().contains("needs a newer OrbisLink"));
	github.manifests["v0.1.0-dev.3"]["nova_sdk"]["protocol"] = "0.1";
	CHECK(connect().contains("NOVA-HEN that has to be updated"));
	github.manifests["v0.1.0-dev.3"]["nova_sdk"] = nullptr;
	CHECK(connect().contains("not as it should be"));
	github.manifests["v0.1.0-dev.3"]["nova_sdk"]["protocol"] = "1.0";
	github.files[github.address("v0.1.0-dev.3", "nova-hen-ps4.elf")] = ps4 + "x";
	CHECK(connect().contains("not the one its release describes"));
	github.releases.clear();
	github.publish("0.1.0", 2, ps4 + "again", ps4 + "again");
	CHECK(connect().contains("changed since you first downloaded it"));
	github.releases.clear();
	CHECK(connect().contains("has not published"));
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
	QTemporaryDir folder;
	const QString notElf = folder.filePath("nova.elf");
	QFile file(notElf);
	CHECK(file.open(QIODevice::WriteOnly));
	file.write("not an elf at all");
	file.close();
	CHECK(connect(QUrl::fromLocalFile(notElf).toString()).contains("not an ELF"));
	// Removing needs its confirmation first.
	nova.removeNova("", "127.0.0.1", noFtp, false);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.messageIsError());
	CHECK(nova.message().contains("First confirm"));
}

ORBISLINK_TEST(cancel_stops_the_download_and_the_console_is_never_touched)
{
	freshStore();
	ConsoleEntry console;
	console.address = "127.0.0.1";
	console.type = "ps4";
	settings.consoles = { console };
	test::FakeGitHub github;
	const std::string elf = "\x7f" "ELF" "ps4";
	settings.payloadFetchAgreed["NOVA-HEN"] = github.publish("0.1.0", 1, elf, elf);
	test::FakeFtpServer ftp;
	CHECK(ftp.start());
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
	nova.connectNova("", "127.0.0.1", ftp.port(), true);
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

	// Quitting the app is a Cancel too.
	downloading = false;
	nova.connectNova("", "127.0.0.1", ftp.port(), true);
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
		if(!nova.message().contains("goes on even if you close"))
			return;
		toldItGoesOn = !nova.cancellable();
		nova.cancelSetup();
	});
	nova.connectNova("", "127.0.0.1", ftp.port(), true, picked.fileName());
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(toldItGoesOn);
	CHECK(nova.message().contains("left as it is") && nova.messageIsError());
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
