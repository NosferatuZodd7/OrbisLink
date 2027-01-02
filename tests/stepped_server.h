// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A server on 127.0.0.1 that answers as a bad day would: each connection gets
// the next of a list of steps (the whole body, a part of it, nothing more…).
#pragma once

#include "orbislink/net/socket_compat.h"
#include "test_support.h"

#include <csignal>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace orbislink_test {

using namespace orbislink;

// Each connection gets the next of `steps`: what to do with it, once it asked.
struct Server
{
	using Step = std::function<void(socket_t client, const std::string &request)>;
	socket_t listening = ORBISLINK_INVALID_SOCKET;
	std::vector<Step> steps;
	std::vector<std::string> asked;
	std::string address;
	std::thread thread;

	explicit Server(std::vector<Step> all) : steps(std::move(all))
	{
		initSocketsOnce();
		listening = ::socket(AF_INET, SOCK_STREAM, 0);
		struct sockaddr_in at {};
		at.sin_family = AF_INET;
		at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		socklen_t length = sizeof(at);
		CHECK(::bind(listening, reinterpret_cast<struct sockaddr *>(&at), length) == 0 && ::listen(listening, 4) == 0);
		CHECK(::getsockname(listening, reinterpret_cast<struct sockaddr *>(&at), &length) == 0);
		address = "http://127.0.0.1:" + std::to_string(ntohs(at.sin_port)) + "/";
		thread = std::thread([this]() {
			for(const Step &step : steps)
			{
				const socket_t client = ::accept(listening, nullptr, nullptr);
				if(client == ORBISLINK_INVALID_SOCKET)
					return;
				// Under Wine a send may never return once who asked has gone.
#ifdef _WIN32
				const DWORD patience = 5000;
#else
				const timeval patience { 5, 0 };
#endif
				::setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&patience), sizeof(patience));
				std::string request;
				char byte;
				while(request.find("\r\n\r\n") == std::string::npos && ::recv(client, &byte, 1, 0) == 1)
					request += byte;
				asked.push_back(request);
				step(client, request);
				closeSocketHandle(client);
			}
		});
	}
	~Server()
	{
		::shutdown(listening, 2); // a step never taken is not waited for
		end();
	}
	// Once every step was taken.
	void end()
	{
		if(thread.joinable())
			thread.join();
		if(listening != ORBISLINK_INVALID_SOCKET)
			closeSocketHandle(listening);
		listening = ORBISLINK_INVALID_SOCKET;
	}
};

// Negative once who asked has gone.
inline int say(socket_t client, const std::string &text)
{
#ifndef _WIN32
	std::signal(SIGPIPE, SIG_IGN); // macOS has no MSG_NOSIGNAL
#endif
	return static_cast<int>(::send(client, text.data(), static_cast<int>(text.size()), 0));
}
inline std::string head(size_t length, const std::string &status = "200 OK", const std::string &more = {})
{
	return "HTTP/1.1 " + status + "\r\nContent-Length: " + std::to_string(length) + "\r\n" + more + "Connection: close\r\n\r\n";
}
inline Server::Step whole(const std::string &body)
{
	return [body](socket_t client, const std::string &) { say(client, head(body.size()) + body); };
}
// The start of it, then the connection dropped.
inline Server::Step cut(const std::string &body, size_t at)
{
	return [=](socket_t client, const std::string &) { say(client, head(body.size()) + body.substr(0, at)); };
}
inline void untilGone(socket_t client)
{
	char byte;
	while(::recv(client, &byte, 1, 0) > 0)
		;
}
// The start of it, then nothing more until who asked goes.
inline Server::Step held(const std::string &body, size_t at)
{
	return [=](socket_t client, const std::string &) {
		say(client, head(body.size()) + body.substr(0, at));
		untilGone(client);
	};
}
// What is missing, from where it is asked from; `silent`: promised only. No CHECK in a step: thrown on the
// server's thread, it would end the program.
inline Server::Step rest(const std::string &body, bool silent = false)
{
	return [=](socket_t client, const std::string &request) {
		const size_t range = request.find("Range: bytes=");
		if(range == std::string::npos)
		{
			say(client, head(0, "400 Bad Request"));
			return;
		}
		const size_t from = std::stoul(request.substr(range + 13));
		say(client, head(body.size() - from, "206 Partial Content", "Content-Range: bytes " + std::to_string(from) + "-"
			+ std::to_string(body.size() - 1) + "/" + std::to_string(body.size()) + "\r\n") + (silent ? "" : body.substr(from)));
		if(silent)
			untilGone(client);
	};
}

} // namespace orbislink_test
