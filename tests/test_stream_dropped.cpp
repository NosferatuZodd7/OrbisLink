// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A console that drops Remote Play's control connection while chiaki is still
// answering it must not end the app. chiaki writes without MSG_NOSIGNAL:
// without surviveDroppedConnections() SIGPIPE does.
//
// And one that does not answer, or refuses: chiaki ends both the same way, and
// what is said has to tell them apart, for each attempt going on at the time.
#include "test_support.h"

#include "orbislink/net/socket_compat.h"
#include "orbislink/stream/registration.h"
#include "orbislink/stream/session.h"

#include <chiaki/common.h>

#include <arpa/inet.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <thread>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 // macOS has none
#endif

using namespace orbislink;

namespace {

// Made up: sixteen zeros in base64.
const std::string kZeros = "AAAAAAAAAAAAAAAAAAAAAA==";

bool startSession(StreamSession &session, const char *address = "127.0.0.1")
{
	StreamSession::Config config;
	config.address = address;
	config.settings.hardwareDecoder = false;
	config.credentials.valid = true;
	config.credentials.registKey = "00000000";
	config.credentials.rpKeyHex = std::string(32, '0');
	config.credentials.target = CHIAKI_TARGET_PS4_10;
	return session.start(config);
}

// The app's side, in a process of its own, until `done` is closed.
int playUntil(int done)
{
	std::signal(SIGPIPE, SIG_DFL);
	StreamSession session;
	if(!startSession(session))
		return 2;
	char none;
	const ssize_t end = read(done, &none, 1);
	session.stop();
	return end == 0 ? 0 : 3;
}

// On Remote Play's port, not ours to choose.
socket_t openPort(int kind, uint32_t host = INADDR_LOOPBACK, int backlog = 4)
{
	const socket_t opened = socket(AF_INET, kind, 0);
	const int yes = 1;
	setsockopt(opened, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
	const timeval limit { 10, 0 };
	setsockopt(opened, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
	sockaddr_in address {};
	address.sin_family = AF_INET;
	address.sin_port = htons(9295);
	address.sin_addr.s_addr = htonl(host);
	CHECK(bind(opened, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0);
	CHECK(kind != SOCK_STREAM || listen(opened, backlog) == 0);
	return opened;
}

// Reads one request and answers it, with `after` right behind; then hangs up.
bool answerAndHangUp(socket_t listener, const std::string &header, const std::string &after,
	const std::string &status = "200 OK")
{
	const timeval limit { 10, 0 };
	const socket_t client = accept(listener, nullptr, nullptr);
	if(client == ORBISLINK_INVALID_SOCKET)
		return false;
	setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
	std::string request;
	char buffer[1024];
	while(request.find("\r\n\r\n") == std::string::npos)
	{
		const ssize_t got = recv(client, buffer, sizeof(buffer), 0);
		if(got <= 0)
			break;
		request.append(buffer, static_cast<size_t>(got));
	}
	const std::string answer = "HTTP/1.1 " + status + "\r\n" + header + "\r\n\r\n" + after;
	const bool sent = send(client, answer.data(), answer.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(answer.size());
	closeSocketHandle(client);
	return sent && !request.empty();
}

const std::string kRefused = "403 Forbidden";

struct Attempt
{
	std::string said;
	std::atomic<bool> over { false };

	void waitUntilOver()
	{
		for(int i = 0; i < 1000 && !over; ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		CHECK(over);
	}
	bool saidThat(const char *start) const { return said.rfind(start, 0) == 0; }
};

struct Session : Attempt
{
	StreamSession session; // stopped first
	explicit Session(const char *address = "127.0.0.1")
	{
		session.setStateCallback([this](SessionState state, const std::string &detail) {
			if(state != SessionState::Failed)
				return;
			said = detail;
			over = true;
		});
		CHECK(startSession(session, address));
	}
};

struct Registration : Attempt
{
	StreamRegistration registration;
	std::weak_ptr<int> kept; // what its answer holds: on the app's side, the account id
	explicit Registration(bool typed = true)
	{
		const auto held = std::make_shared<int>();
		kept = held;
		StreamRegistration::Request request;
		request.address = "127.0.0.1";
		request.accountIdBase64 = "AAAAAAAAAAA=";
		request.pin = 12345678;
		request.typed = typed;
		request.target = CHIAKI_TARGET_PS4_10;
		CHECK(registration.start(request, [this, held](bool ok, StreamCredentials, std::string error) {
			said = ok ? "registered" : error;
			over = true;
		}));
	}
};

// To the registration's search, as a PS4 with the PIN on screen.
void answerSearch(socket_t search)
{
	char asked[16];
	sockaddr_in from {};
	socklen_t size = sizeof(from);
	CHECK(recvfrom(search, asked, sizeof(asked), 0, reinterpret_cast<sockaddr *>(&from), &size) > 0);
	CHECK(sendto(search, "RES2", 5, 0, reinterpret_cast<sockaddr *>(&from), size) == 5);
}

} // namespace

ORBISLINK_TEST(a_console_that_hangs_up_does_not_end_the_app)
{
	const socket_t listener = openPort(SOCK_STREAM);

	int done[2];
	CHECK(pipe(done) == 0);
	const pid_t app = fork();
	if(app == 0)
	{
		close(done[1]);
		closeSocketHandle(listener);
		_exit(playUntil(done[0]));
	}
	close(done[0]);
	// Twenty "are you there?" in one go: the first answer finds the
	// connection closed and the next ones are written to a broken one.
	std::string heartbeats;
	for(int i = 0; i < 20; ++i)
		heartbeats.append("\0\0\0\0\0\xfe\0\0", 8);
	const bool session = answerAndHangUp(listener, "RP-Version: 10.0\r\nRP-Nonce: " + kZeros, "");
	const bool control = answerAndHangUp(listener, "RP-Server-Type: " + kZeros, heartbeats);
	std::this_thread::sleep_for(std::chrono::milliseconds(500)); // for its answers
	close(done[1]);
	int status = 0;
	CHECK_EQ(waitpid(app, &status, 0), app);
	closeSocketHandle(listener);
	CHECK(session);
	CHECK(control);
	CHECK_EQ(WIFSIGNALED(status) ? WTERMSIG(status) : 0, 0);
	CHECK_EQ(WEXITSTATUS(status), 0);
}

ORBISLINK_TEST(silence_is_told_from_a_refusal)
{
	const socket_t listener = openPort(SOCK_STREAM);
	{
		Registration notWaiting; // the port is closed: its screen is not open
		notWaiting.waitUntilOver();
		CHECK(notWaiting.saidThat("The console is not waiting for a registration."));
		CHECK(!notWaiting.kept.expired());
		notWaiting.registration.forget();
		CHECK(notWaiting.kept.expired());
		// With NOVA's PIN nobody has a screen to open or a PIN to type.
		Registration novas(false);
		novas.waitUntilOver();
		CHECK(novas.saidThat("The console was not waiting for a registration.") && novas.said.find("Link Device") == std::string::npos);
	}
	const socket_t search = openPort(SOCK_DGRAM);
	{
		// Room for one, and taken: whoever comes next hears nothing, as from a console that is off.
		const uint32_t offHost = INADDR_LOOPBACK + 1;
		const socket_t off = openPort(SOCK_STREAM, offHost, 0);
		const socket_t taken = socket(AF_INET, SOCK_STREAM, 0);
		sockaddr_in offAddress {};
		offAddress.sin_family = AF_INET;
		offAddress.sin_port = htons(9295);
		offAddress.sin_addr.s_addr = htonl(offHost);
		CHECK(connect(taken, reinterpret_cast<sockaddr *>(&offAddress), sizeof(offAddress)) == 0);
		Session silent("127.0.0.2");

		// Two that nobody answers, and meanwhile others that are refused.
		Registration unheard;
		Session mute;
		const socket_t held = accept(listener, nullptr, nullptr);
		CHECK(held != ORBISLINK_INVALID_SOCKET);

		const auto refusal = [&](const std::string &header) {
			Session refused;
			CHECK(answerAndHangUp(listener, header, "", kRefused));
			refused.waitUntilOver();
			return std::make_pair(refused.said, refused.session.lastRefusalWasForGood());
		};
		const auto inUse = refusal("RP-Application-Reason: 80108b10");
		CHECK(inUse.first.find("already being used") != std::string::npos && !inUse.second);
		const auto forgotten = refusal("RP-Application-Reason: 80108b09");
		CHECK(forgotten.first.find("does not accept this PC's registration") != std::string::npos && forgotten.second);
		const auto unknown = refusal("RP-Application-Reason: 80108b12");
		CHECK_EQ(unknown.first, std::string("The console answered, but did not start the session. (0x80108B12)"));
		CHECK(!unknown.second);
		{
			Session dropped;
			closeSocketHandle(accept(listener, nullptr, nullptr));
			dropped.waitUntilOver();
			CHECK(dropped.saidThat("The console accepted the connection, but did not give a complete answer."));
		}
		const auto noReason = refusal("Content-Length: 0");
		CHECK_EQ(noReason.first, std::string("The console answered, but did not start the session."));

		unheard.waitUntilOver();
		CHECK(unheard.saidThat("The console did not answer."));
		char left[16];
		CHECK(recv(search, left, sizeof(left), 0) > 0); // what it asked

		// Answered at first and then no more, while the other one gives up.
		CHECK(!mute.over);
		Registration halfway;
		answerSearch(search);
		const socket_t heldToo = accept(listener, nullptr, nullptr);
		CHECK(heldToo != ORBISLINK_INVALID_SOCKET);
		mute.waitUntilOver();
		CHECK(mute.saidThat("The console accepted the connection, but") && !mute.session.lastRefusalWasForGood());
		halfway.waitUntilOver();
		CHECK(halfway.saidThat("The console answered, but did not complete the registration."));
		silent.waitUntilOver();
		CHECK(silent.saidThat("The console did not answer.") && !silent.session.lastRefusalWasForGood());
		closeSocketHandle(taken);
		closeSocketHandle(off);
		closeSocketHandle(heldToo);
		closeSocketHandle(held);
	}
	for(const char *header : { "Content-Length: 0", "RP-Application-Reason: 80108b12", "RP-Application-Reason: 80108b09" })
	{
		Registration refused;
		answerSearch(search);
		CHECK(answerAndHangUp(listener, header, "", kRefused));
		refused.waitUntilOver();
		const std::string what = header;
		CHECK(refused.saidThat(what.back() == '9' ? "The console rejected the PIN." : "The console answered, but did not"));
		CHECK((refused.said.find("(0x80108B12)") != std::string::npos) == (what.back() == '2'));
	}
	closeSocketHandle(search);
	closeSocketHandle(listener);
}

TEST_MAIN()
