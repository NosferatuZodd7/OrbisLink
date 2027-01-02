// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The network goes in the middle of a game: chiaki says nothing (it waits for
// ever), so the app itself has to see that no picture nor sound comes, and go
// back to the game. chiaki's session is never started: the linker gives us
// chiaki_session_start, _stop and _join (--wrap, see CMakeLists.txt). Many made
// up consoles at once, on 127.0.0.2 and up, so that the waits add up to one:
// the longest is the minute the app goes on trying.
#include "test_support.h"

#include "orbislink/qt/stream_controller.h"
#include "orbislink/settings/settings_store.h"
#include "orbislink/stream/credentials.h"

#include <chiaki/discovery.h>
#include <chiaki/session.h>

#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using namespace orbislink;

namespace {

constexpr const char *kReady = "HTTP/1.1 200 Ok";
constexpr const char *kResting = "HTTP/1.1 620 Server Standby";
constexpr int kSaysNothing = -1;

struct Console
{
	explicit Console(int last) : address("127.0.0." + std::to_string(last)) {}
	std::string hostId() const
	{
		const std::string last = address.substr(8);
		return "0011223344" + std::string(2 - last.size(), '0') + last;
	}

	std::string address;
	std::string state = kReady; // what it answers when asked how it is; empty: nothing, until it is set
	std::vector<int> later;      // the sessions after the first, one each: the reason it refuses them, or kSaysNothing
	bool alwaysInUse = false;
	uint32_t saysWhy = 0; // the reason it logs when it refuses, for those chiaki has no name for
	ChiakiQuitReason closesWith = CHIAKI_QUIT_REASON_STOPPED;
	int closesInMs = 0;
	std::atomic<int> started { 0 };
	std::atomic<int> asked { 0 };
	std::atomic<bool> open { false };
	std::atomic<ChiakiSession *> session { nullptr };
	std::unique_ptr<StreamController> controller;
	QStringList errors;
	QElapsedTimer clock;
	qint64 lostAtMs = 0; // the first time
	qint64 toldAtMs = 0; // the last error
	QStringList otherTexts; // shown while it goes back to the game, and not saying that
	std::atomic<bool> closing { false };
	std::mutex mutex; // state
	std::thread answers;

	~Console();
};

std::mutex consolesMutex;
std::map<ChiakiSession *, Console *> consoles;
Console *connecting = nullptr;

Console::~Console()
{
	controller.reset();
	closing = true;
	if(answers.joinable())
		answers.join();
	const std::lock_guard<std::mutex> lock(consolesMutex);
	consoles.erase(session);
}

Console *consoleOf(ChiakiSession *session)
{
	const std::lock_guard<std::mutex> lock(consolesMutex);
	return consoles[session];
}

void quit(ChiakiSession *session, ChiakiQuitReason reason)
{
	consoleOf(session)->open = false;
	ChiakiEvent event {};
	event.type = CHIAKI_EVENT_QUIT;
	event.quit.reason = reason;
	session->event_cb(&event, session->event_cb_user);
}

std::atomic<long> clockAhead { 0 }; // seconds, only of the clock on the wall

} // namespace

extern "C" {
// The clock on the wall, as Qt reads it: a PC that slept, or whose time was
// put right.
int clock_gettime(clockid_t id, struct timespec *out) noexcept
{
	const int result = static_cast<int>(syscall(SYS_clock_gettime, id, out));
	if(id == CLOCK_REALTIME)
		out->tv_sec += clockAhead;
	return result;
}

int gettimeofday(struct timeval *out, void *) noexcept
{
	struct timespec now {};
	clock_gettime(CLOCK_REALTIME, &now);
	out->tv_sec = now.tv_sec;
	out->tv_usec = now.tv_nsec / 1000;
	return 0;
}

ChiakiErrorCode __wrap_chiaki_session_start(ChiakiSession *session)
{
	Console *console = nullptr;
	{
		const std::lock_guard<std::mutex> lock(consolesMutex);
		console = consoles.emplace(session, connecting).first->second;
	}
	console->session = session;
	console->open = true;
	const size_t again = static_cast<size_t>(console->started++);
	if(again > 0 && (console->alwaysInUse || again <= console->later.size()))
	{
		const int answer = console->alwaysInUse ? CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE : console->later[again - 1];
		if(console->saysWhy)
			CHIAKI_LOGE(session->log, "Reported Application Reason: %#x (%s)", console->saysWhy, "made up");
		if(answer != kSaysNothing)
			quit(session, static_cast<ChiakiQuitReason>(answer));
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
	std::this_thread::sleep_for(std::chrono::milliseconds(console->closesInMs));
	if(console->open) // one refused has ended by itself
		quit(session, console->closesWith);
	return CHIAKI_ERR_SUCCESS;
}
}

namespace {

// Answers "how are you" on the PS5's discovery port, until told to close.
void answer(Console *console, int fd)
{
	const struct timeval wait { 0, 20000 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
	struct sockaddr_in from {};
	bool waiting = false; // the last question, until there is an answer
	while(!console->closing)
	{
		char asked[512];
		socklen_t size = sizeof(from);
		if(recvfrom(fd, asked, sizeof(asked), 0, reinterpret_cast<struct sockaddr *>(&from), &size) > 0)
		{
			waiting = true;
			++console->asked;
		}
		std::string said;
		{
			const std::lock_guard<std::mutex> lock(console->mutex);
			said = console->state;
		}
		if(!waiting || said.empty())
			continue;
		waiting = false;
		said += "\r\nhost-id:" + console->hostId() + "\r\nhost-type:PS5\r\nhost-name:Test\r\nhost-request-port:997\r\n"
			  "device-discovery-protocol-version:00030010\r\nsystem-version:09000000\r\n\r\n";
		sendto(fd, said.c_str(), said.size() + 1, 0, reinterpret_cast<struct sockaddr *>(&from), sizeof(from));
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

// Its picture, broken too.
void see(Console &console)
{
	uint8_t sample[64] = {};
	ChiakiSession *session = console.session;
	session->video_sample_cb(sample, sizeof(sample), 0, false, session->video_sample_cb_user);
}

const ChiakiControllerState &held(Console &console)
{
	return static_cast<ChiakiSession *>(console.session)->controller_state;
}

bool is(Console &console, const char *state) { return console.controller->sessionState() == QLatin1String(state); }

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

	const std::string id = console.hostId();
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
	console.clock.start();
	console.controller = std::make_unique<StreamController>();
	QObject::connect(console.controller.get(), &StreamController::notify, console.controller.get(),
		[&console](const QString &, const QString &text, bool error) {
			if(!error)
				return;
			console.errors << text;
			console.toldAtMs = console.clock.elapsed();
		});
	QObject::connect(console.controller.get(), &StreamController::sessionChanged, console.controller.get(), [&console]() {
		const QString text = console.controller->sessionDetail();
		if(console.controller->returning() && console.lostAtMs == 0)
			console.lostAtMs = console.clock.elapsed();
		if(console.controller->returning() && !text.startsWith(QLatin1String("The connection was lost.")))
			console.otherTexts << text;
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
	Console back(2), rests(3), cancelled(4), quiet(5), refused(6), empty(7), off(8), inUse(9), flaps(10), video(11),
		direct(12), ended(13), other(14), slow(15), seen(16), clears(17), forgotten(18), version(19);
	// The console is still closing the session that was lost, and then not ready yet.
	back.later = { CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE, CHIAKI_QUIT_REASON_CTRL_UNKNOWN };
	// Does not answer, then says its Remote Play crashed: both can pass.
	clears.later = { CHIAKI_QUIT_REASON_SESSION_REQUEST_UNKNOWN, CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_CRASH };
	// Waiting does not change these: this PC is no longer registered there, or the version.
	forgotten.saysWhy = CHIAKI_RP_APPLICATION_REASON_REGIST_FAILED;
	forgotten.later = { CHIAKI_QUIT_REASON_SESSION_REQUEST_UNKNOWN };
	version.later = { CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_VERSION_MISMATCH };
	refused.later = { kSaysNothing };
	inUse.alwaysInUse = true;
	ended.closesWith = CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_DISCONNECTED;
	slow.closesInMs = 6000;
	const std::vector<Console *> lost { &back, &rests, &cancelled, &refused, &empty, &off, &inUse, &flaps, &direct, &other, &clears,
		&forgotten, &version };
	std::vector<Console *> all { &quiet, &video, &ended, &slow, &seen }; // quiet: connected, and nothing came yet
	all.insert(all.end(), lost.begin(), lost.end());
	for(Console *console : all)
	{
		open(*console);
		console->controller->setConsoleInUse(QString::fromStdString(console->address));
	}
	// Another console chosen for the pages while this one plays: that is not leaving it.
	direct.controller->setConsoleInUse(QStringLiteral("127.0.0.2"));
	direct.controller->setDirectConsoles({ QStringLiteral("127.0.0.12") });

	// One goes on all the time, from here on with only picture; the one that
	// keeps being lost says something each time it is back.
	QTimer goingOn;
	int flapped = 1;
	QObject::connect(&goingOn, &QTimer::timeout, &goingOn, [&]() {
		if(!seen.controller->restarting())
			see(seen);
		if(flaps.controller->streaming() && !flaps.controller->restarting() && flaps.started > flapped)
		{
			flapped = flaps.started;
			hear(flaps);
		}
	});
	goingOn.start(100);

	// While something comes, the session is left alone.
	for(int i = 0; i < 20; ++i)
	{
		for(Console *console : all)
			if(console != &quiet)
				hear(*console);
		waitFor([]() { return false; }, 100);
	}
	QElapsedTimer silence;
	silence.start();
	for(Console *console : all)
		CHECK(console->controller->streaming() && !console->controller->returning());

	const auto key = [&](const char *action) { return back.controller->keyBindings().value(QLatin1String(action)).toInt(); };
	back.controller->keyPressed(key("touchpad"));
	back.controller->keyPressed(key("cross"));
	CHECK(waitFor([&]() { return held(back).buttons != 0 && held(back).touches[0].id >= 0; }, 1000));
	ChiakiSession *playing = video.session;
	playing->display_sink.cantdisplay_cb(playing->display_sink.user, true);
	say(rests, kResting);
	for(Console *console : { &cancelled, &off, &direct }) // they do not answer
		say(*console, std::string());

	// Ended by the person while nothing comes, and it takes a while to close.
	waitFor([]() { return false; }, 5000);
	slow.controller->stopStream();

	CHECK(waitFor([&]() { return back.controller->returning(); }, 9000));
	CHECK(silence.elapsed() > 7000);
	for(Console *console : lost)
		CHECK(waitFor([&]() { return console->controller->returning(); }, 3000));
	CHECK(back.controller->restarting() && !back.controller->sessionDetail().isEmpty());
	CHECK(back.controller->sessionAddress() == QLatin1String("127.0.0.2")); // nobody else takes the console meanwhile
	direct.controller->setConsoleInUse(QStringLiteral("127.0.0.2")); // another setting saved, and not a choice
	CHECK(direct.controller->returning());
	clockAhead = -3600; // the minute does not become an hour

	CHECK(waitFor([&]() { return is(other, "stopped"); }, 3000));
	other.controller->setConsoleInUse(QStringLiteral("127.0.0.14"));
	CHECK(other.controller->returning());
	other.controller->setConsoleInUse(QStringLiteral("127.0.0.2"));
	CHECK(!other.controller->returning() && other.controller->sessionAddress().isEmpty());

	// Cancelled with the question on its way: the answer comes too late.
	const int asked = cancelled.asked;
	CHECK(waitFor([&]() { return cancelled.asked > asked; }, 5000));
	CHECK(cancelled.controller->returning());
	cancelled.controller->stopStream();
	say(cancelled, kReady);
	CHECK(is(cancelled, "stopped") && !cancelled.controller->returning());

	// Cancelled with "in use" on its way, which is tried again right after a session.
	CHECK(waitFor([&]() { return refused.started == 2 && is(refused, "connecting"); }, 5000));
	quit(refused.session, CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE);
	refused.controller->stopStream();

	CHECK(waitFor([&]() { return is(rests, "failed"); }, 8000));
	CHECK(rests.controller->consoleState() == QLatin1String("standby"));

	CHECK(waitFor([&]() { return back.controller->streaming(); }, 15000));
	CHECK_EQ(back.started.load(), 4);
	CHECK(!back.controller->returning() && !back.controller->restarting() && back.controller->cameBack());
	hear(back);
	CHECK(held(back).buttons == 0 && held(back).touches[0].id < 0);
	back.controller->keyReleased(key("touchpad"));
	back.controller->keyReleased(key("cross"));
	back.controller->keyPressed(key("cross"));
	CHECK(waitFor([&]() { return held(back).buttons != 0; }, 1000));
	CHECK(held(back).touches[0].id < 0);

	CHECK(waitFor([&]() { return direct.controller->streaming(); }, 8000));
	CHECK(waitFor([&]() { return clears.controller->streaming(); }, 8000));
	hear(clears);
	for(Console *console : { &forgotten, &version })
	{
		CHECK(is(*console, "failed") && !console->controller->restarting() && !console->controller->returning());
		CHECK_EQ(console->errors.size(), qsizetype(1));
		CHECK(console->controller->sessionDetail() == console->errors.first());
	}
	CHECK(forgotten.errors.first().endsWith(QLatin1String("Register the PC again. (0x80108B09)")));
	CHECK(waitFor([&]() { return is(slow, "stopped") && is(ended, "failed"); }, 5000));

	// Back, and nothing comes: it is tried again.
	CHECK(waitFor([&]() { return empty.started == 3; }, 40000));

	// The ones that never come back: up to a minute, told once.
	for(Console *console : { &off, &inUse, &flaps })
	{
		CHECK(waitFor([&]() { return is(*console, "failed") && !console->controller->returning(); }, 90000));
		CHECK(!console->controller->restarting());
		CHECK_EQ(console->errors.size(), qsizetype(1));
		CHECK(console->controller->sessionDetail() == console->errors.first());
	}
	for(Console *console : { &off, &inUse })
	{
		const qint64 tried = console->toldAtMs - console->lostAtMs;
		CHECK_EQ(std::clamp<qint64>(tried, 60000, 75000), tried);
	}
	CHECK(off.controller->consoleState() == QLatin1String("offline"));
	CHECK_EQ(flaps.started.load(), 6);
	const int tries = inUse.started;

	waitFor([]() { return false; }, 3000);
	CHECK_EQ(inUse.started.load(), tries);
	CHECK_EQ(flaps.started.load(), 6);
	CHECK_EQ(refused.started.load(), 2);
	CHECK_EQ(forgotten.started.load(), 2);
	CHECK_EQ(version.started.load(), 2);
	for(Console *console : { &rests, &cancelled, &quiet, &off, &video, &ended, &other, &slow, &seen })
		CHECK_EQ(console->started.load(), 1);
	for(Console *console : { &cancelled, &refused, &other, &slow })
	{
		CHECK(is(*console, "stopped") && !console->controller->restarting());
		CHECK(console->errors.isEmpty());
	}
	for(Console *console : { &rests, &ended })
		CHECK_EQ(console->errors.size(), qsizetype(1));
	for(Console *console : { &quiet, &video, &seen })
		CHECK(console->controller->streaming());
	for(Console *console : all)
		CHECK(console->otherTexts.join(QLatin1Char('|')) == QString());
	goingOn.stop();
}

// A PC that sleeps in the middle of a game, or while it goes back to one:
// hours later the session does not start by itself.
ORBISLINK_TEST(a_session_does_not_come_back_after_the_pc_slept)
{
	clockAhead = 0;
	Console slept(2), sleptGoingBack(3);
	open(slept);
	open(sleptGoingBack);
	hear(sleptGoingBack);
	say(sleptGoingBack, std::string());
	CHECK(waitFor([&]() {
		hear(slept);
		return sleptGoingBack.controller->returning() && is(sleptGoingBack, "stopped");
	}, 15000));

	clockAhead = 8 * 3600;
	for(Console *console : { &slept, &sleptGoingBack })
	{
		CHECK(waitFor([&]() { return is(*console, "failed"); }, 15000));
		CHECK_EQ(console->started.load(), 1);
		CHECK_EQ(console->errors.size(), qsizetype(1));
		CHECK(console->errors.first().contains(QLatin1String("asleep")));
	}
}

// Whoever waits with the PIN has to hear of every end, once: it is wiped then.
ORBISLINK_TEST(every_way_a_registration_ends_is_told_once)
{
	const std::string account = "AQIDBAUGBwg=";
	StreamController stream;
	QStringList ends;
	QObject::connect(&stream, &StreamController::registrationEnded, &stream,
		[&](bool ok, const QString &message) { ends << (ok ? QStringLiteral("ok") : message); });
	QList<bool> toasts; // whether each was an error
	QObject::connect(&stream, &StreamController::notify, &stream,
		[&](const QString &, const QString &, bool error) { toasts << error; });
	const auto ended = [&](qsizetype count) {
		const bool all = waitFor([&]() { return ends.size() >= count; }, 20000);
		waitFor([]() { return false; }, 200);
		return all && ends.size() == count && !stream.registering();
	};
	stream.registerConsole(std::string("01234567"), account);
	CHECK(ended(1)); // no console
	stream.setAddress(QStringLiteral("127.0.0.90"));
	stream.registerConsole(std::string("01234567"), std::string("not an account"));
	CHECK(ended(2));
	stream.registerConsole(std::string("01234567"), account);
	CHECK(stream.registering());
	stream.cancelRegistration(); // before it was known what the console is
	CHECK(ended(3));
	CHECK(toasts == QList<bool>({ true, true, false })); // stopped by the person: no failure
	stream.registerConsole(std::string("01234567"), account);
	stream.setAddress(QStringLiteral("127.0.0.91")); // its PIN goes to no other console
	CHECK(ended(4));
	CHECK(ends[2] == ends[3] && !ends[2].isEmpty());
	stream.registerConsole(std::string("01234567"), account);
	CHECK(ended(5)); // nobody answers the registration itself
	// One that says its end on its own screen: no toast beside it.
	const qsizetype told = toasts.size();
	stream.registerConsole(std::string("01234567"), account, false);
	stream.cancelRegistration();
	CHECK(ended(6));
	stream.registerConsole(std::string("01234567"), account, false);
	CHECK(ended(7));
	CHECK(toasts.size() == told && !ends[6].isEmpty() && !ends[6].contains(QStringLiteral("PIN")));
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
