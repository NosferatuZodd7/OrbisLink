// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/net/socket_compat.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace orbislink {

// State of a file exposed to the console.
struct ServedFileStats
{
	std::string token;
	std::string name;    // sanitised name that appears in the URL
	std::string path;    // real local path (never exposed)
	std::string client;  // the only address it is for; empty = any
	int64_t size = 0;
	int64_t bytesSent = 0;
	// The bytes of the file sent at least once: the console asks for some
	// parts more than once, so bytesSent can pass the size before it has
	// the whole file.
	int64_t bytesCovered = 0;
	int64_t lastAskedMs = 0; // monotonicMillis(): when it was last read, or else registered
};

// Local HTTP server that serves the pkg files to the console (§5.3).
//
// Rules implemented: mandatory Range/206 support, GET and HEAD, files > 4 GB
// (int64 everywhere), reading in blocks, several simultaneous connections,
// binding to a specific interface, URLs with a random token, and each file for
// the address of its own console.
class LocalHttpServer
{
public:
	struct Config
	{
		std::string bindAddress;       // empty = 127.0.0.1 (never 0.0.0.0 by default)
		uint16_t port = 8765;
		bool autoSelectPort = true;    // se a porta estiver ocupada, procura outra
		bool allowLoopback = false;    // this same PC too, for a file of a console's
		size_t chunkSize = 1024 * 1024; // 1 MB
		int backlog = 16;
	};

	LocalHttpServer();
	~LocalHttpServer();
	LocalHttpServer(const LocalHttpServer &) = delete;
	LocalHttpServer &operator=(const LocalHttpServer &) = delete;

	bool start(const Config &config, std::string *error = nullptr);
	void stop();
	bool running() const { return running_.load(); }

	uint16_t port() const;
	std::string bindAddress() const;

	// Registers a file and returns the token; an empty string if the file does
	// not exist. The token stops being valid at unregisterFile(). Another
	// address than `client`, when there is one, does not get it.
	std::string registerFile(const std::string &path, const std::string &displayName = std::string(),
		const std::string &client = std::string());
	bool unregisterFile(const std::string &token);

	// http://<ip>:<porta>/f/<token>/<nome>.pkg
	std::string urlForToken(const std::string &token) const;
	bool statsForToken(const std::string &token, ServedFileStats *out) const;
	std::vector<ServedFileStats> allStats() const;

private:
	void acceptLoop(socket_t listener);
	void handleConnection(socket_t client, const std::string &peerAddress);

	Config config_;
	std::atomic<bool> running_ { false };
	std::atomic<bool> stopping_ { false };
	socket_t listenSocket_ = ORBISLINK_INVALID_SOCKET;
	std::atomic<uint16_t> boundPort_ { 0 };
	std::thread acceptThread_;
	// Held by start() and stop() from beginning to end: one of them at a time.
	std::mutex startStopMutex_;

	mutable std::mutex mutex_;
	mutable std::condition_variable workersDone_;
	std::map<std::string, ServedFileStats> files_;
	// Each file's parts sent (start → end, not overlapping), for bytesCovered.
	std::map<std::string, std::map<int64_t, int64_t>> covered_;
	std::set<socket_t> clients_;
	int activeWorkers_ = 0;
};

} // namespace orbislink
