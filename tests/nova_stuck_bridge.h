// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Stands on 127.0.0.1 in front of NOVA-SDK's mock Bridge and passes
// everything on until a client asks `method`. That request is never answered:
// from there on the client gets pings without end, or nothing at all. With
// `disks`, it hangs up on each client once that many disks were answered.

#include "orbislink/net/socket_compat.h"

#include <nova/protocol/websocket.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace orbislink::test {

class StuckBridge
{
public:
	StuckBridge(int mockPort, std::string method, bool pings, int disks = 0)
		: mockPort_(static_cast<uint16_t>(mockPort)), method_(std::move(method)), pings_(pings), disks_(disks)
	{
		initSocketsOnce();
		listen_ = socket(AF_INET, SOCK_STREAM, 0);
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
		socklen_t length = sizeof(addr);
		if(bind(listen_, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0 || ::listen(listen_, 4) != 0
			|| getsockname(listen_, reinterpret_cast<struct sockaddr *>(&addr), &length) != 0)
			throw std::runtime_error("no port on 127.0.0.1");
		port_ = ntohs(addr.sin_port);
		thread_ = std::thread([this]() {
			std::vector<std::thread> clients;
			while(!stop_)
				if(readable(listen_, 20))
					clients.emplace_back(&StuckBridge::serve, this, accept(listen_, nullptr, nullptr));
			for(std::thread &client : clients)
				client.join();
		});
	}
	~StuckBridge()
	{
		stop_ = true;
		thread_.join();
		closeSocketHandle(listen_);
	}

	uint16_t port() const { return port_; }
	// Clients that asked `method` and are still connected.
	int waiting() const { return waiting_; }
	// Clients that ever asked it.
	int asked() const { return asked_; }

private:
#ifdef MSG_NOSIGNAL
	static constexpr int kSendFlags = MSG_NOSIGNAL;
#else
	static constexpr int kSendFlags = 0;
#endif

	static bool readable(socket_t sock, long ms)
	{
		fd_set set;
		FD_ZERO(&set);
		FD_SET(sock, &set);
		struct timeval wait { 0, ms * 1000 };
		return select(selectFirstArgument(sock), &set, nullptr, nullptr, &wait) > 0;
	}

	void serve(socket_t client)
	{
		const socket_t mock = connectTcp("127.0.0.1", mockPort_, 2000);
		if(relay(client, mock))
		{
			++asked_;
			++waiting_;
			hold(client);
			--waiting_;
		}
		closeSocketHandle(client);
		if(mock != ORBISLINK_INVALID_SOCKET)
			closeSocketHandle(mock);
	}

	// True once `method` is asked; false when either side is gone.
	bool relay(socket_t client, socket_t mock)
	{
		nova::protocol::ws::Decoder decoder(nova::protocol::ws::Role::Server);
		nova::protocol::ws::Message message;
		nova::protocol::ws::Decoder answers(nova::protocol::ws::Role::Client);
		std::string head, answerHead; // the upgrade request and its answer
		bool upgraded = false, answered = false;
		int disks = 0;
		char bytes[16384];
		while(!stop_ && mock != ORBISLINK_INVALID_SOCKET)
		{
			if(readable(client, 5))
			{
				const auto got = recv(client, bytes, sizeof(bytes), 0);
				if(got <= 0)
					return false;
				if(upgraded)
					decoder.feed(bytes, static_cast<size_t>(got));
				else
					// The client sends no frame before the answer to its request.
					upgraded = head.append(bytes, static_cast<size_t>(got)).find("\r\n\r\n") != std::string::npos;
				while(decoder.next(message) == nova::protocol::ws::Decoder::Status::Message)
					if(message.payload.find('"' + method_ + '"') != std::string::npos)
						return true;
				send(mock, bytes, static_cast<int>(got), kSendFlags);
			}
			if(readable(mock, 5))
			{
				const auto got = recv(mock, bytes, sizeof(bytes), 0);
				if(got <= 0)
					return false;
				if(disks_ == 0)
				{
					send(client, bytes, static_cast<int>(got), kSendFlags);
					continue;
				}
				if(answered)
					answers.feed(bytes, static_cast<size_t>(got));
				else
				{
					const size_t end = answerHead.append(bytes, static_cast<size_t>(got)).find("\r\n\r\n");
					if(end == std::string::npos)
						continue;
					answered = true;
					send(client, answerHead.data(), static_cast<int>(end + 4), kSendFlags);
					answers.feed(answerHead.data() + end + 4, answerHead.size() - end - 4);
				}
				while(answers.next(message) == nova::protocol::ws::Decoder::Status::Message)
				{
					const std::string frame = nova::protocol::ws::encode_frame(message.opcode, message.payload);
					send(client, frame.data(), static_cast<int>(frame.size()), kSendFlags);
					disks += message.payload.find("\"disk\":") != std::string::npos;
					if(disks < disks_)
						continue;
					// What it still asks is read first: hanging up on it could take the answers back.
					while(readable(client, 100) && recv(client, bytes, sizeof(bytes), 0) > 0)
						;
					return false;
				}
			}
		}
		return false;
	}

	// Until the client hangs up. There is always a ping waiting: with a gap, a client that looks at the time only
	// when nothing comes would pass. They stop after 12 s, past every wait of the tests, and are never more than
	// kAhead unanswered, so that such a client fails its test instead of hanging it.
	void hold(socket_t client)
	{
		using namespace std::chrono;
		constexpr uint64_t kAhead = 65536;
		const std::string ping = nova::protocol::ws::encode_frame(nova::protocol::ws::Opcode::Ping, "ping");
		const size_t pong = ping.size() + 4; // a client masks its frames
		std::string pings;
		for(int i = 0; i < 64; ++i)
			pings += ping;
		setSocketNonBlocking(client, true);
		uint64_t sent = 0, answered = 0; // bytes
		char bytes[16384];
		const auto quiet = steady_clock::now() + seconds(12);
		while(!stop_)
		{
			if(readable(client, 1))
			{
				const auto got = recv(client, bytes, sizeof(bytes), 0);
				if(got <= 0)
					return;
				answered += static_cast<uint64_t>(got);
			}
			if(!pings_ || steady_clock::now() > quiet || sent / ping.size() > answered / pong + kAhead)
				continue;
			const size_t from = sent % pings.size();
			const auto took = send(client, pings.data() + from, static_cast<int>(pings.size() - from), kSendFlags);
			if(took > 0)
				sent += static_cast<uint64_t>(took);
		}
	}

	const uint16_t mockPort_;
	const std::string method_;
	const bool pings_;
	const int disks_;
	uint16_t port_ = 0;
	socket_t listen_ = ORBISLINK_INVALID_SOCKET;
	std::atomic<bool> stop_ { false };
	std::atomic<int> waiting_ { 0 }, asked_ { 0 };
	std::thread thread_;
};

} // namespace orbislink::test
