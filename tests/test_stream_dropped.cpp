// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A console that drops Remote Play's control connection while chiaki is still
// answering it must not end the app. chiaki writes without MSG_NOSIGNAL:
// without surviveDroppedConnections() SIGPIPE does.
#include "test_support.h"

#include "orbislink/net/socket_compat.h"
#include "orbislink/stream/session.h"

#include <chiaki/common.h>

#include <arpa/inet.h>
#include <sys/wait.h>
#include <unistd.h>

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

// The app's side, in a process of its own, until `done` is closed.
int playUntil(int done)
{
	std::signal(SIGPIPE, SIG_DFL);
	StreamSession session;
	StreamSession::Config config;
	config.address = "127.0.0.1";
	config.settings.hardwareDecoder = false;
	config.credentials.valid = true;
	config.credentials.registKey = "00000000";
	config.credentials.rpKeyHex = std::string(32, '0');
	config.credentials.target = CHIAKI_TARGET_PS4_10;
	if(!session.start(config))
		return 2;
	char none;
	const ssize_t end = read(done, &none, 1);
	session.stop();
	return end == 0 ? 0 : 3;
}

// Reads one request and answers it, with `after` right behind; then hangs up.
bool answerAndHangUp(socket_t listener, const std::string &header, const std::string &after)
{
	timeval limit { 10, 0 };
	setsockopt(listener, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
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
	const std::string answer = "HTTP/1.1 200 OK\r\n" + header + "\r\n\r\n" + after;
	const bool sent = send(client, answer.data(), answer.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(answer.size());
	closeSocketHandle(client);
	return sent && !request.empty();
}

} // namespace

ORBISLINK_TEST(a_console_that_hangs_up_does_not_end_the_app)
{
	const socket_t listener = socket(AF_INET, SOCK_STREAM, 0);
	const int yes = 1;
	setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
	sockaddr_in address {};
	address.sin_family = AF_INET;
	address.sin_port = htons(9295); // Remote Play's, not ours to choose
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	CHECK(bind(listener, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0);
	CHECK(listen(listener, 4) == 0);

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

TEST_MAIN()
