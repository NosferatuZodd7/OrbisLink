// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The network goes in the middle of a game: chiaki says nothing (it waits for
// ever), so the app itself has to see that no picture nor sound comes, and go
// back to the game. chiaki's session is never started: the linker gives us
// chiaki_session_start, _stop and _join (--wrap, see CMakeLists.txt). Four made
// up consoles at once, on 127.0.0.2 to 127.0.0.5, so that the waits add up to
// one.
#include "test_support.h"

#include "orbislink/qt/stream_controller.h"
#include "orbislink/settings/settings_store.h"
#include "orbislink/stream/credentials.h"

#include <chiaki/discovery.h>
#include <chiaki/session.h>

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QTimer>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using namespace orbislink;

namespace {

struct Console
{
	std::string address;
	std::string state = "HTTP/1.1 200 Ok"; // what it answers when asked how it is
	std::vector<ChiakiQuitReason> refusals;  // of the sessions after the first, one each
	std::atomic<int> started { 0 };
	std::atomic<ChiakiSession *> session { nullptr };
	std::unique_ptr<StreamController> controller;
	QStringList errors;
	std::atomic<bool> closing { false };
	std::mutex mutex; // state
	std::thread answers;

	~Console()
	{
		controller.reset();
		closing = true;
		if(answers.joinable())
			answers.join();
	}
};

std::mutex consolesMutex;
std::map<ChiakiSession *, Console *> consoles;
Console *connecting = nullptr;

Console *consoleOf(ChiakiSession *session)
{
	const std::lock_guard<std::mutex> lock(consolesMutex);
	return consoles[session];
}

void quit(ChiakiSession *session, ChiakiQuitReason reason)
{
	ChiakiEvent event {};
	event.type = CHIAKI_EVENT_QUIT;
	event.quit.reason = reason;
	session->event_cb(&event, session->event_cb_user);
}

} // namespace

extern "C" {
ChiakiErrorCode __wrap_chiaki_session_start(ChiakiSession *session)
{
	Console *console = nullptr;
	{
		const std::lock_guard<std::mutex> lock(consolesMutex);
		console = consoles.emplace(session, connecting).first->second;
	}
	console->session = session;
	const size_t again = static_cast<size_t>(console->started++);
	if(again > 0 && again <= console->refusals.size())
	{
		quit(session, console->refusals[again - 1]);
		return CHIAKI_ERR_SUCCESS;
	}
	ChiakiEvent event {};
	event.type = CHIAKI_EVENT_CONNECTED;
	session->event_cb(&event, session->event_cb_user);
	return CHIAKI_ERR_SUCCESS;
}

ChiakiErrorCode __wrap_chiaki_session_stop(ChiakiSession *) { return CHIAKI_ERR_SUCCESS; }

ChiakiErrorCode __wrap_chiaki_session_join(ChiakiSession *session)
{
	Console *console = consoleOf(session);
	const size_t last = static_cast<size_t>(console->started.load()) - 1;
	if(last == 0 || last > console->refusals.size()) // one refused has ended by itself
		quit(session, CHIAKI_QUIT_REASON_STOPPED);
	return CHIAKI_ERR_SUCCESS;
}
}

namespace {

// Answers "how are you" on the PS5's discovery port, until told to close.
void answer(Console *console, int fd)
{
	const struct timeval wait { 0, 200000 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
	while(!console->closing)
	{
		char asked[512];
		struct sockaddr_in from {};
		socklen_t size = sizeof(from);
		if(recvfrom(fd, asked, sizeof(asked), 0, reinterpret_cast<struct sockaddr *>(&from), &size) <= 0)
			continue;
		std::string said;
		{
			const std::lock_guard<std::mutex> lock(console->mutex);
			said = console->state;
		}
		if(said.empty())
			continue;
		said += "\r\nhost-id:0011223344" + console->address.substr(console->address.size() - 1)
			+ "0\r\nhost-type:PS5\r\nhost-name:Test\r\nhost-request-port:997\r\n"
			  "device-discovery-protocol-version:00030010\r\nsystem-version:09000000\r\n\r\n";
		sendto(fd, said.c_str(), said.size() + 1, 0, reinterpret_cast<struct sockaddr *>(&from), size);
	}
	close(fd);
}

void say(Console &console, const std::string &state)
{
	const std::lock_guard<std::mutex> lock(console.mutex);
	console.state = state;
}

// Sound of the console, broken: it came all the same.
void hear(Console &console)
{
	uint8_t packet[3] = { 0xff, 0xff, 0xff };
	ChiakiSession *session = console.session;
	session->audio_sink.frame_cb(packet, sizeof(packet), session->audio_sink.user);
}

bool waitFor(const std::function<bool()> &there, int ms)
{
	QElapsedTimer clock;
	clock.start();
	while(!there() && clock.elapsed() < ms)
	{
		QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return there();
}

void open(Console &console)
{
	const int fd = socket(AF_INET, SOCK_DGRAM, 0);
	struct sockaddr_in here {};
	here.sin_family = AF_INET;
	here.sin_port = htons(CHIAKI_DISCOVERY_PORT_PS5);
	inet_pton(AF_INET, console.address.c_str(), &here.sin_addr);
	CHECK_EQ(bind(fd, reinterpret_cast<struct sockaddr *>(&here), sizeof(here)), 0);
	console.answers = std::thread(answer, &console, fd);

	const std::string id = "0011223344" + console.address.substr(console.address.size() - 1) + "0";
	StreamCredentials credentials;
	credentials.hostId = id;
	credentials.nickname = "Test";
	credentials.ps5 = true;
	credentials.valid = true;
	credentials.registKey = "00000000";
	credentials.rpKeyHex = std::string(32, '0');
	credentials.accountId = "AAAAAAAAAAA=";
	CHECK(CredentialStore(CredentialStore::defaultPath()).save(credentials));

	Settings settings;
	ConsoleEntry entry;
	entry.address = console.address;
	entry.type = "ps5";
	entry.hostId = id;
	entry.accountId = credentials.accountId;
	settings.consoles.push_back(entry);
	settings.consoleAddress = console.address;
	settings.streamAccountId = credentials.accountId;
	console.controller = std::make_unique<StreamController>();
	QObject::connect(console.controller.get(), &StreamController::notify, console.controller.get(),
		[&console](const QString &, const QString &text, bool error) {
			if(error)
				console.errors << text;
		});
	console.controller->setAddress(QString::fromStdString(console.address));
	console.controller->applySettings(settings);
	connecting = &console;
	console.controller->connectOneClick();
	CHECK(waitFor([&]() { return console.controller->streaming(); }, 8000));
}

} // namespace

ORBISLINK_TEST(a_session_that_goes_silent_starts_again_by_itself)
{
	Console back, rests, cancelled, quiet;
	back.address = "127.0.0.2";
	// The console is still closing the session that was lost, and then not ready yet.
	back.refusals = { CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE, CHIAKI_QUIT_REASON_CTRL_UNKNOWN };
	rests.address = "127.0.0.3";
	cancelled.address = "127.0.0.4";
	quiet.address = "127.0.0.5"; // connected, and nothing came yet: that is no loss
	const std::vector<Console *> all { &back, &rests, &cancelled, &quiet };
	for(Console *console : all)
		open(*console);

	// While something comes, the session is left alone.
	for(int i = 0; i < 20; ++i)
	{
		for(Console *console : { &back, &rests, &cancelled })
			hear(*console);
		waitFor([]() { return false; }, 100);
	}
	for(Console *console : all)
		CHECK(console->controller->streaming() && !console->controller->returning());

	say(rests, "HTTP/1.1 620 Server Standby");
	say(cancelled, std::string()); // it does not answer: the app goes on asking
	CHECK(waitFor([&]() { return back.controller->returning() && rests.controller->returning() && cancelled.controller->returning(); }, 14000));
	CHECK(back.controller->restarting() && !back.controller->sessionDetail().isEmpty());
	CHECK(back.controller->sessionAddress() == QLatin1String("127.0.0.2")); // nobody else takes the console meanwhile

	CHECK(waitFor([&]() { return rests.controller->sessionState() == QLatin1String("failed"); }, 8000));
	CHECK_EQ(rests.errors.size(), qsizetype(1));
	waitFor([]() { return false; }, 2500);
	CHECK(cancelled.controller->returning());
	cancelled.controller->stopStream();
	CHECK(cancelled.controller->sessionState() == QLatin1String("stopped"));

	CHECK(waitFor([&]() { return back.controller->streaming(); }, 15000));
	CHECK_EQ(back.started.load(), 4);
	CHECK(!back.controller->returning() && !back.controller->restarting());
	CHECK(back.errors.isEmpty());

	waitFor([]() { return false; }, 3000);
	CHECK_EQ(rests.started.load(), 1);
	CHECK_EQ(cancelled.started.load(), 1);
	CHECK(cancelled.errors.isEmpty() && !cancelled.controller->restarting());
	CHECK_EQ(quiet.started.load(), 1);
	CHECK(quiet.controller->streaming());
}

int main(int argc, char **argv)
{
	QTemporaryDir home; // the registrations made up here are in no real folder
	qputenv("HOME", home.path().toUtf8());
	qputenv("XDG_CONFIG_HOME", home.path().toUtf8());
	qputenv("QT_QPA_PLATFORM", "offscreen");
	const QGuiApplication app(argc, argv);
	return orbislink_test::runAll();
}
