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
#include <QUrl>
#include <QVariantMap>

#include <chrono>
#include <cstdio>
#include <functional>
#include <thread>

#ifdef ORBISLINK_HAS_NOVA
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

// Each test starts with no pairing stored.
void freshStore()
{
	std::remove(NovaCredentialStore::defaultPath().c_str());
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

	NovaController nova;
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

	NovaController nova;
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

	NovaController nova;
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

	NovaController nova;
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
	NovaController nova;
	nova.beginPairing("", "127.0.0.1", 1);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(!nova.waitingForCode());
	CHECK(nova.messageIsError());
	CHECK(nova.pairedConsoles().isEmpty());
}

ORBISLINK_TEST(connect_nova_asks_for_a_file_until_a_release_is_pinned)
{
	// No NOVA-HEN release yet: offered (experimental), but without a file
	// nothing is downloaded or sent, and it says why.
	freshStore();
	NovaController nova;
	CHECK(nova.setupAvailable(false));
	CHECK(nova.setupAvailable(true));
	CHECK(!nova.releasePinned(false));
	CHECK(!nova.releasePinned(true));
	nova.connectNova("", "127.0.0.1", true, 2121, true);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.messageIsError());
	CHECK(nova.message().contains("Choose a NOVA file first"));
	CHECK(nova.pairedConsoles().isEmpty());
	// A picked file that is not an ELF is refused before anything is sent.
	QTemporaryDir folder;
	const QString notElf = folder.filePath("nova.elf");
	QFile file(notElf);
	CHECK(file.open(QIODevice::WriteOnly));
	file.write("not an elf at all");
	file.close();
	nova.connectNova("", "127.0.0.1", true, 2121, true, QUrl::fromLocalFile(notElf).toString());
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.messageIsError());
	CHECK(nova.message().contains("not an ELF"));
	CHECK(nova.pairedConsoles().isEmpty());
	// Removing needs its confirmation first.
	nova.removeNova("", "127.0.0.1", 2121, false);
	CHECK(waitFor([&]() { return !nova.busy(); }));
	CHECK(nova.messageIsError());
	CHECK(nova.message().contains("First confirm"));
}

#else

ORBISLINK_TEST(a_build_without_nova_says_so)
{
	freshStore();
	NovaController nova;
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
	CHECK(!nova.releasePinned(true));
	nova.connectNova("", "192.0.2.10", true, 2121, true);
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
