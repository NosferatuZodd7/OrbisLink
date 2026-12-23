// SPDX-License-Identifier: AGPL-3.0-or-later
// Bench only, never merged: how long the two HTTP servers take to stop while a
// client reads nothing, whether a slow reader still gets the whole file, and
// how fast the install server sends. One JSON line per run, driven by run.py.
#include "orbislink/common/util.h"
#include "orbislink/http/local_http_server.h"
#include "orbislink/http/web_remote_server.h"
#include "orbislink/net/socket_compat.h"
#include "orbislink/update/sha256.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <sys/ioctl.h>
#include <sys/resource.h>
#endif

using namespace orbislink;
using Clock = std::chrono::steady_clock;

namespace {

#ifndef BENCH_VARIANT
#define BENCH_VARIANT "ad2f2ca"
#endif

constexpr int kHangSeconds = 30;

std::map<std::string, std::string> options;

std::string option(const std::string &name, const std::string &fallback)
{
	const auto it = options.find(name);
	return it == options.end() ? fallback : it->second;
}
int64_t number(const std::string &name, int64_t fallback)
{
	const auto it = options.find(name);
	return it == options.end() ? fallback : std::stoll(it->second);
}
double secondsSince(Clock::time_point from) { return std::chrono::duration<double>(Clock::now() - from).count(); }
void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

[[noreturn]] void die(const std::string &why)
{
	std::printf("{\"error\":\"%s (%d)\"}\n", why.c_str(), lastSocketError());
	std::fflush(stdout);
	std::_Exit(2);
}

socket_t connectClient(const std::string &server, uint16_t port, const std::string &from)
{
	const socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in local {}, remote {};
	local.sin_family = remote.sin_family = AF_INET;
	inet_pton(AF_INET, from.c_str(), &local.sin_addr);
	inet_pton(AF_INET, server.c_str(), &remote.sin_addr);
	remote.sin_port = htons(port);
	if(bind(sock, reinterpret_cast<struct sockaddr *>(&local), sizeof(local)) != 0)
		die("client bind");
	if(connect(sock, reinterpret_cast<struct sockaddr *>(&remote), sizeof(remote)) != 0)
		die("client connect");
	return sock;
}

void receiveTimeout(socket_t sock, int ms)
{
#ifdef _WIN32
	const DWORD value = static_cast<DWORD>(ms);
#else
	struct timeval value {};
	value.tv_sec = ms / 1000;
#endif
	setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&value), sizeof(value));
}

void request(socket_t sock, const std::string &host, const std::string &path, const std::string &extra = std::string())
{
	const std::string text = "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\n" + extra + "Connection: close\r\n\r\n";
	if(send(sock, text.data(), static_cast<int>(text.size()), 0) != static_cast<int>(text.size()))
		die("client send");
}

// Reads the head of the answer and leaves the socket at its first body byte.
int64_t readHead(socket_t sock)
{
	std::string head;
	char c = 0;
	while(head.size() < 4096 && head.find("\r\n\r\n") == std::string::npos)
	{
		if(recv(sock, &c, 1, 0) != 1)
			die("answer head");
		head.push_back(c);
	}
	const size_t at = toLower(head).find("content-length: ");
	if(at == std::string::npos || head.compare(9, 1, "2") != 0)
		die("answer refused");
	return std::stoll(head.substr(at + 16));
}

int64_t waitingToBeRead(socket_t sock)
{
#ifdef _WIN32
	u_long bytes = 0;
	ioctlsocket(sock, FIONREAD, &bytes);
#else
	int bytes = 0;
	ioctl(sock, FIONREAD, &bytes);
#endif
	return static_cast<int64_t>(bytes);
}

double cpuSeconds()
{
#ifdef _WIN32
	FILETIME created, ended, kernel, user;
	GetProcessTimes(GetCurrentProcess(), &created, &ended, &kernel, &user);
	auto seconds = [](const FILETIME &t) {
		return static_cast<double>((static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 1e7;
	};
	return seconds(kernel) + seconds(user);
#else
	struct rusage usage {};
	getrusage(RUSAGE_SELF, &usage);
	return usage.ru_utime.tv_sec + usage.ru_stime.tv_sec + (usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1e6;
#endif
}

// A pattern in which no two 8-byte words are the same, so a byte lost, sent
// twice or out of place changes the SHA-256.
void fillPattern(std::vector<uint64_t> &words, uint64_t firstWord)
{
	for(size_t i = 0; i < words.size(); ++i)
		words[i] = (firstWord + i) * 0x9E3779B97F4A7C15ull;
}

int makeFile()
{
	std::ofstream file(option("file", ""), std::ios::binary | std::ios::trunc);
	std::vector<uint64_t> words(128 * 1024);
	const int64_t size = number("size", 0);
	for(int64_t at = 0; at < size; at += static_cast<int64_t>(words.size() * 8))
	{
		fillPattern(words, static_cast<uint64_t>(at / 8));
		file.write(reinterpret_cast<const char *>(words.data()),
			static_cast<std::streamsize>(std::min<int64_t>(size - at, static_cast<int64_t>(words.size() * 8))));
	}
	return file.good() ? 0 : 1;
}

std::string phoneAnswer()
{
	const std::string asset = option("asset", "");
	if(!asset.empty()) // one of the page's real files
	{
		std::ifstream in(asset, std::ios::binary);
		std::ostringstream text;
		text << in.rdbuf();
		return text.str();
	}
	std::vector<uint64_t> words(static_cast<size_t>(number("answer", 64 * 1024 * 1024) / 8));
	fillPattern(words, 0);
	return std::string(reinterpret_cast<const char *>(words.data()), words.size() * 8);
}

struct Served
{
	std::unique_ptr<LocalHttpServer> install;
	std::unique_ptr<WebRemoteServer> phone;
	std::string host, path, token;
	uint16_t port = 0;

	std::string addFile(const std::string &file)
	{
		token = install->registerFile(file, "game.pkg");
		if(token.empty())
			die("register file");
		return "/f/" + token + "/game.pkg";
	}
	void stop()
	{
		if(option("how", "stop") == "destructor")
		{
			install.reset();
			phone.reset();
			return;
		}
		if(install)
			install->stop();
		if(phone)
			phone->stop();
	}
};

void startServer(Served &served, const std::string &answer)
{
	const std::string address = option("server-address", "127.0.0.1");
	std::string error;
	if(option("server", "install") == "install")
	{
		LocalHttpServer::Config config;
		config.bindAddress = address;
		config.port = 0;
		config.autoSelectPort = false;
		config.chunkSize = static_cast<size_t>(number("chunk", static_cast<int64_t>(config.chunkSize)));
		served.install = std::make_unique<LocalHttpServer>();
		if(!served.install->start(config, &error))
			die("install server");
		served.port = served.install->port();
		const std::string file = option("file", "");
		if(!file.empty())
			served.path = served.addFile(file);
	}
	else
	{
		WebRemoteServer::Config config;
		config.bindAddress = address;
		config.port = 0;
		config.autoSelectPort = false;
		config.incomingDirectory = "bench-incoming";
		served.phone = std::make_unique<WebRemoteServer>();
		served.phone->setAssets({ { "/", { "application/octet-stream", answer } } });
		if(!served.phone->start(config, &error))
			die("phone server");
		served.port = served.phone->port();
		served.path = "/";
	}
	served.host = address + ":" + std::to_string(served.port);
}

// stop() while `clients` connections have stopped reading.
int stopCase()
{
	const std::string answer = option("server", "install") == "phone" ? phoneAnswer() : std::string();
	Served served;
	startServer(served, answer);
	const std::string from = option("client-address", "127.0.0.1");
	const size_t clients = static_cast<size_t>(number("clients", 1));
	const int64_t readFirst = number("read-first", 10 * 1024 * 1024);

	std::vector<socket_t> socks;
	int64_t total = 0, read = 0;
	std::vector<char> buffer(256 * 1024);
	for(size_t i = 0; i < clients; ++i)
	{
		const socket_t sock = connectClient(option("server-address", "127.0.0.1"), served.port, from);
		request(sock, served.host, served.path);
		const int64_t length = readHead(sock);
		total += length;
		int64_t left = std::min(readFirst, length);
		while(left > 0)
		{
			const int got = static_cast<int>(
				recv(sock, buffer.data(), static_cast<int>(std::min<int64_t>(left, static_cast<int64_t>(buffer.size()))), 0));
			if(got <= 0)
				die("client read");
			left -= got;
			read += got;
		}
		socks.push_back(sock);
	}

	// Full once neither the server's counter nor what waits at the client has
	// moved for three seconds.
	auto counter = [&]() {
		ServedFileStats stats;
		if(served.install)
			served.install->statsForToken(served.token, &stats);
		int64_t pending = 0;
		for(const socket_t sock : socks)
			pending += waitingToBeRead(sock);
		return std::make_pair(stats.bytesSent, pending);
	};
	const Clock::time_point filling = Clock::now();
	auto last = counter();
	Clock::time_point changed = Clock::now();
	// Or stopped after a set time, full or not, or while the clients go on
	// reading at about 1 MB/s.
	const int64_t settle = number("settle-ms", -1);
	const bool reading = option("client", "still") == "reading";
	std::vector<std::thread> readers;
	if(reading)
		for(const socket_t sock : socks)
			readers.emplace_back([sock]() {
				std::vector<char> part(64 * 1024);
				while(recv(sock, part.data(), static_cast<int>(part.size()), 0) > 0)
					sleepMs(60);
			});
	if(settle >= 0)
		sleepMs(static_cast<int>(settle));
	last = counter();
	while(settle < 0 && secondsSince(changed) < 3 && secondsSince(filling) < 20)
	{
		sleepMs(100);
		const auto now = counter();
		if(now != last)
			changed = Clock::now();
		last = now;
	}
	const double still = secondsSince(changed);

	const bool vanish = option("client", "still") == "vanish";
	if(vanish)
	{
		// run.py takes the client's address away from this machine.
		std::ofstream("vanish.now") << "x";
		const Clock::time_point asked = Clock::now();
		while(!std::filesystem::exists("vanish.done"))
		{
			if(secondsSince(asked) > 20)
				die("address not removed");
			sleepMs(20);
		}
		sleepMs(500);
	}

	const double cpuBefore = cpuSeconds();
	const Clock::time_point started = Clock::now();
	std::future<void> stopping = std::async(std::launch::async, [&]() { served.stop(); });
	const bool ended = stopping.wait_for(std::chrono::seconds(kHangSeconds)) == std::future_status::ready;
	const double took = secondsSince(started);
	const double cpu = cpuSeconds() - cpuBefore;

	// What had reached the client: less than the answer, or nothing was waiting.
	int64_t delivered = read;
	double freed = -1;
	if(ended && reading)
		for(std::thread &reader : readers)
			reader.join();
	else if(ended && !vanish)
	{
		for(const socket_t sock : socks)
		{
			receiveTimeout(sock, 3000);
			int got = 0;
			while((got = static_cast<int>(recv(sock, buffer.data(), static_cast<int>(buffer.size()), 0))) > 0)
				delivered += got;
		}
	}
	else if(!ended)
	{
		const Clock::time_point closing = Clock::now();
		for(const socket_t sock : socks)
			closeSocketHandle(sock);
		if(stopping.wait_for(std::chrono::seconds(5)) == std::future_status::ready)
			freed = secondsSince(closing);
		delivered = -1;
	}
	std::printf("{\"test\":\"stop\",\"variant\":\"%s\",\"server\":\"%s\",\"client\":\"%s\",\"how\":\"%s\",\"clients\":%zu,"
				"\"hang\":%s,\"seconds\":%.3f,\"cpu\":%.3f,\"answer_bytes\":%lld,\"counter\":%lld,\"at_client\":%lld,"
				"\"still_seconds\":%.1f,\"delivered\":%lld,\"freed_after_close\":%.3f}\n",
		BENCH_VARIANT, option("server", "install").c_str(), option("client", "still").c_str(),
		option("how", "stop").c_str(), clients, ended ? "false" : "true", took, cpu, static_cast<long long>(total),
		static_cast<long long>(last.first), static_cast<long long>(last.second), still,
		static_cast<long long>(delivered), freed);
	std::fflush(stdout);
	std::_Exit(0);
}

// One slow but honest reader: whole answer, by its SHA-256.
struct SlowResult
{
	int64_t bytes = 0;
	double seconds = 0;
	std::string sha;
};
SlowResult slowRead(const Served &served, const std::string &path, int pauseSeconds, int64_t bytesPerSecond)
{
	const socket_t sock = connectClient(option("server-address", "127.0.0.1"), served.port, "127.0.0.1");
	request(sock, served.host, path);
	const int64_t length = readHead(sock);
	std::vector<char> buffer(64 * 1024);
	Sha256 sha;
	SlowResult result;
	const Clock::time_point started = Clock::now();
	bool paused = false;
	for(;;)
	{
		const int got = static_cast<int>(recv(sock, buffer.data(), static_cast<int>(buffer.size()), 0));
		if(got <= 0)
			break;
		sha.update(buffer.data(), static_cast<size_t>(got));
		result.bytes += got;
		if(!paused && pauseSeconds > 0 && result.bytes > length / 3)
		{
			paused = true;
			std::this_thread::sleep_for(std::chrono::seconds(pauseSeconds));
		}
		if(bytesPerSecond > 0)
		{
			const double due = static_cast<double>(result.bytes) / static_cast<double>(bytesPerSecond);
			const double ahead = due - secondsSince(started);
			if(ahead > 0)
				std::this_thread::sleep_for(std::chrono::duration<double>(ahead));
		}
	}
	result.seconds = secondsSince(started);
	result.sha = sha.hex();
	closeSocketHandle(sock);
	return result;
}

int slowCase()
{
	const bool install = option("server", "install") == "install";
	const std::string answer = install ? std::string() : phoneAnswer();
	Served served;
	startServer(served, answer);
	std::string pausePath = served.path, ratePath = served.path, pauseSha, rateSha;
	if(install)
	{
		pausePath = served.addFile(option("pause-file", ""));
		ratePath = served.addFile(option("rate-file", ""));
		pauseSha = sha256File(option("pause-file", ""));
		rateSha = sha256File(option("rate-file", ""));
	}
	else
		pauseSha = rateSha = sha256Hex(answer);
	const double cpuBefore = cpuSeconds();
	auto pausing = std::async(std::launch::async, [&]() { return slowRead(served, pausePath, 45, 0); });
	auto crawling = std::async(std::launch::async, [&]() { return slowRead(served, ratePath, 0, 1024 * 1024); });
	const SlowResult a = pausing.get();
	const SlowResult b = crawling.get();
	served.stop();
	for(const auto &row : { std::make_tuple("pause 45 s", a, pauseSha), std::make_tuple("1 MB/s", b, rateSha) })
		std::printf("{\"test\":\"slow\",\"variant\":\"%s\",\"server\":\"%s\",\"client\":\"%s\",\"bytes\":%lld,"
					"\"seconds\":%.1f,\"whole\":%s,\"sha256\":\"%s\",\"process_cpu\":%.2f}\n",
			BENCH_VARIANT, install ? "install" : "phone", std::get<0>(row), static_cast<long long>(std::get<1>(row).bytes),
			std::get<1>(row).seconds, std::get<1>(row).sha == std::get<2>(row) ? "true" : "false",
			std::get<1>(row).sha.c_str(), cpuSeconds() - cpuBefore);
	return 0;
}

// The downloading side of the speed test, in a process of its own.
int fetch()
{
	const std::string server = option("server-address", "127.0.0.1");
	const uint16_t port = static_cast<uint16_t>(number("port", 0));
	const int64_t size = number("size", 0), part = number("part", 0);
	std::atomic<int64_t> next { 0 }, received { 0 };
	std::vector<std::thread> threads;
	const Clock::time_point started = Clock::now();
	for(int64_t i = 0; i < number("clients", 1); ++i)
		threads.emplace_back([&]() {
			std::vector<char> buffer(256 * 1024);
			bool once = false;
			for(;;)
			{
				std::string range;
				if(part > 0)
				{
					const int64_t at = next.fetch_add(part);
					if(at >= size)
						return;
					range = "Range: bytes=" + std::to_string(at) + "-" + std::to_string(std::min(at + part, size) - 1) + "\r\n";
				}
				else if(once)
					return;
				once = true;
				const socket_t sock = connectClient(server, port, "127.0.0.1");
				request(sock, server, option("path", ""), range);
				readHead(sock);
				int got = 0;
				while((got = static_cast<int>(recv(sock, buffer.data(), static_cast<int>(buffer.size()), 0))) > 0)
					received += got;
				closeSocketHandle(sock);
			}
		});
	for(std::thread &thread : threads)
		thread.join();
	std::ofstream(option("out", "")) << secondsSince(started) << " " << received.load();
	return 0;
}

int speedCase(const std::string &self)
{
	Served served;
	startServer(served, std::string());
	const int64_t size = fileSize(option("file", ""));
	const int64_t clients = number("clients", 1), part = number("part", 0);
	const std::string out = "bench-fetch.txt";
	std::remove(out.c_str());
	const std::string command = self + " fetch --port " + std::to_string(served.port) + " --path " + served.path + " --size "
		+ std::to_string(size) + " --clients " + std::to_string(clients) + " --part " + std::to_string(part) + " --out " + out;
	const double cpuBefore = cpuSeconds();
	if(std::system(command.c_str()) != 0)
		die("fetch");
	const double cpu = cpuSeconds() - cpuBefore;
	double seconds = 0;
	int64_t bytes = 0;
	std::ifstream(out) >> seconds >> bytes;
	const int64_t expected = part > 0 ? size : size * clients;
	std::printf("{\"test\":\"speed\",\"variant\":\"%s\",\"clients\":%lld,\"part\":%lld,\"bytes\":%lld,\"whole\":%s,"
				"\"seconds\":%.3f,\"mb_per_s\":%.0f,\"server_cpu\":%.3f}\n",
		BENCH_VARIANT, static_cast<long long>(clients), static_cast<long long>(part), static_cast<long long>(bytes),
		bytes == expected ? "true" : "false", seconds, static_cast<double>(bytes) / 1e6 / seconds, cpu);
	return 0;
}

// Plain sockets, no server class: what a pair takes before a blocking send
// waits, and what then wakes that send.
int probe()
{
	const std::string wake = option("wake", "shutdown");
	const socket_t listener = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in addr {};
	addr.sin_family = AF_INET;
	inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
	if(bind(listener, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0 || listen(listener, 1) != 0)
		die("listen");
#ifdef _WIN32
	int length = sizeof(addr);
#else
	socklen_t length = sizeof(addr);
#endif
	getsockname(listener, reinterpret_cast<struct sockaddr *>(&addr), &length);
	const socket_t client = connectClient("127.0.0.1", ntohs(addr.sin_port), "127.0.0.1");
	const socket_t server = accept(listener, nullptr, nullptr);

	std::atomic<int64_t> taken { 0 };
	std::atomic<int> error { 0 }, last { 0 };
	std::future<void> sender = std::async(std::launch::async, [&]() {
		const std::vector<char> data(64 * 1024, 'x');
#ifdef MSG_NOSIGNAL
		const int flags = MSG_NOSIGNAL;
#else
		const int flags = 0;
#endif
		int sent = 0;
		while((sent = static_cast<int>(send(server, data.data(), static_cast<int>(data.size()), flags))) > 0)
			taken += sent;
		last = sent;
		error = lastSocketError();
	});
	int64_t before = -1;
	while(before != taken.load())
	{
		before = taken.load();
		sleepMs(2000);
	}
	const Clock::time_point started = Clock::now();
#ifdef _WIN32
	const int both = SD_BOTH;
#else
	const int both = SHUT_RDWR;
#endif
	if(wake == "close")
		closeSocketHandle(server);
	else
		shutdown(server, both);
#ifdef _WIN32
	if(wake == "cancel")
		CancelIoEx(reinterpret_cast<HANDLE>(server), nullptr);
#endif
	const bool woke = sender.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
	std::printf("{\"test\":\"probe\",\"wake\":\"%s\",\"taken\":%lld,\"woke\":%s,\"seconds\":%.3f,\"send\":%d,\"error\":%d}\n",
		wake.c_str(), static_cast<long long>(before), woke ? "true" : "false", secondsSince(started), last.load(), error.load());
	std::fflush(stdout);
	std::_Exit(0);
}

} // namespace

int main(int argc, char **argv)
{
	initSocketsOnce();
	const std::string mode = argc > 1 ? argv[1] : "";
	for(int i = 2; i + 1 < argc; i += 2)
		options[std::string(argv[i]).substr(2)] = argv[i + 1];
	if(mode == "file")
		return makeFile();
	if(mode == "stop")
		return stopCase();
	if(mode == "slow")
		return slowCase();
	if(mode == "speed")
		return speedCase(argv[0]);
	if(mode == "fetch")
		return fetch();
	if(mode == "probe")
		return probe();
	std::fprintf(stderr, "bench file|stop|slow|speed|probe [--option value]...\n");
	return 1;
}
