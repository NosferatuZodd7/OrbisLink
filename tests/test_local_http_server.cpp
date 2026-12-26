// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/util.h"
#include "orbislink/http/local_http_server.h"
#include "orbislink/net/http_client.h"
#include "orbislink/net/socket_compat.h"
#include "orbislink/pkg/pkg_inspector.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <stdexcept>
#include <sstream>
#include <thread>
#include <vector>

using namespace orbislink;

namespace {

struct RawResponse
{
	int status = 0;
	std::string headers;
	std::string body;

	std::string header(const std::string &name) const
	{
		const std::string needle = toLower(name) + ":";
		std::istringstream stream(headers);
		std::string line;
		while(std::getline(stream, line))
		{
			if(!line.empty() && line.back() == '\r')
				line.pop_back();
			if(startsWith(toLower(line), needle))
				return trim(line.substr(needle.size()));
		}
		return std::string();
	}
};

// Raw HTTP client: Range headers need to be controlled by hand. After the
// first bytes of the answer it reads nothing for `pauseMs`.
RawResponse rawRequest(uint16_t port, const std::string &request, int pauseMs = 0)
{
	initSocketsOnce();
	RawResponse response;
	socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
	if(sock == ORBISLINK_INVALID_SOCKET)
		return response;

	struct sockaddr_in addr {};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(port);
	inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
	if(connect(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0)
	{
		closeSocketHandle(sock);
		return response;
	}
	send(sock, request.data(), static_cast<int>(request.size()), 0);

	std::string raw;
	char buffer[4096];
	for(;;)
	{
		const int received = static_cast<int>(recv(sock, buffer, sizeof(buffer), 0));
		if(received <= 0)
			break;
		if(raw.empty())
			std::this_thread::sleep_for(std::chrono::milliseconds(pauseMs));
		raw.append(buffer, static_cast<size_t>(received));
	}
	closeSocketHandle(sock);

	const size_t split = raw.find("\r\n\r\n");
	if(split == std::string::npos)
		return response;
	response.headers = raw.substr(0, split);
	response.body = raw.substr(split + 4);
	const size_t firstSpace = response.headers.find(' ');
	if(firstSpace != std::string::npos)
		response.status = std::atoi(response.headers.c_str() + firstSpace + 1);
	return response;
}

std::string writePayload(const std::string &name, const std::string &content)
{
	std::ofstream file(name, std::ios::binary | std::ios::trunc);
	file << content;
	return name;
}

struct ServerFixture
{
	LocalHttpServer server;
	std::string token;
	std::string path;
	std::string content;

	ServerFixture(const std::string &payload, bool allowLoopback = true,
		const std::string &allowedClient = std::string(), size_t chunkSize = 16) // forces several chunks
		: content(payload)
	{
		path = writePayload(".orbislink-test-http.bin", payload);
		LocalHttpServer::Config config;
		config.bindAddress = "127.0.0.1";
		config.port = 0; // port assigned by the system
		config.autoSelectPort = false;
		config.allowLoopback = allowLoopback;
		config.chunkSize = chunkSize;
		std::string error;
		if(!server.start(config, &error))
			throw std::runtime_error("server did not start: " + error);
		token = server.registerFile(path, "game test!.pkg", allowedClient);
	}

	~ServerFixture()
	{
		server.stop();
		std::remove(path.c_str());
	}

	std::string get(const std::string &target, const std::string &extraHeaders = std::string(),
		const std::string &method = "GET") const
	{
		return method + " " + target + " HTTP/1.1\r\nHost: 127.0.0.1\r\n" + extraHeaders
			+ "Connection: close\r\n\r\n";
	}
};

const std::string kPayload = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

// Megabytes in which no two places look the same.
std::string bigPayload(size_t size)
{
	std::string text;
	for(int i = 0; text.size() < size; ++i)
		text += std::to_string(i) + ' ';
	return text;
}

} // namespace

ORBISLINK_TEST(serves_complete_file)
{
	ServerFixture fixture(kPayload);
	const std::string url = "/f/" + fixture.token + "/game_test_.pkg";
	const RawResponse response = rawRequest(fixture.server.port(), fixture.get(url));
	CHECK_EQ(response.status, 200);
	CHECK_EQ(response.body, kPayload);
	CHECK_EQ(response.header("Accept-Ranges"), std::string("bytes"));
	CHECK_EQ(response.header("Content-Type"), std::string("application/octet-stream"));
	CHECK_EQ(response.header("Content-Length"), std::to_string(kPayload.size()));
}

// Windows reads a narrow path in the ANSI code page: the package would not be
// found, and what is downloaded would be saved under another name.
ORBISLINK_TEST(a_package_named_in_any_alphabet_is_read_served_and_saved)
{
	namespace fs = std::filesystem;
	const fs::path folder = fs::temp_directory_path() / fs::u8path("orbislink-Coleção-" + randomToken(6));
	const fs::path package = folder / fs::u8path("Ação 日本.pkg");
	const fs::path copy = folder / fs::u8path("cópia 日本.pkg");
	fs::create_directory(folder);
	const std::vector<uint8_t> bytes = orbislink_test::buildPkg(orbislink_test::PkgOptions());
	std::ofstream(package, std::ios::binary).write(reinterpret_cast<const char *>(bytes.data()),
		static_cast<std::streamsize>(bytes.size()));

	CHECK(PkgInspector().inspect(package.u8string()).valid);

	ServerFixture fixture(kPayload);
	const std::string url = fixture.server.urlForToken(fixture.server.registerFile(package.u8string(), "game.pkg"));
	CHECK(HttpClient().download(url, copy.u8string()).ok);
	CHECK(fs::exists(copy));
	CHECK_EQ(fs::file_size(copy), bytes.size());
	CHECK(!HttpClient().download(url.substr(0, url.find("/f/")) + "/f/none/game.pkg", copy.u8string()).ok);
	CHECK(!fs::exists(copy)); // what is not the file does not stay

	std::error_code ignored;
	fs::remove_all(folder, ignored);
}

ORBISLINK_TEST(generated_url_has_token_and_sanitised_name)
{
	ServerFixture fixture(kPayload);
	const std::string url = fixture.server.urlForToken(fixture.token);
	CHECK(url.find("/f/" + fixture.token + "/") != std::string::npos);
	CHECK(url.find(' ') == std::string::npos);
	CHECK(url.find("game_test_.pkg") != std::string::npos);
}

ORBISLINK_TEST(range_from_the_start)
{
	ServerFixture fixture(kPayload);
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	const RawResponse response = rawRequest(fixture.server.port(),
		fixture.get(url, "Range: bytes=0-9\r\n"));
	CHECK_EQ(response.status, 206);
	CHECK_EQ(response.body, kPayload.substr(0, 10));
	CHECK_EQ(response.header("Content-Range"), "bytes 0-9/" + std::to_string(kPayload.size()));
	CHECK_EQ(response.header("Content-Length"), std::string("10"));
}

ORBISLINK_TEST(range_from_the_middle)
{
	ServerFixture fixture(kPayload);
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	const RawResponse response = rawRequest(fixture.server.port(),
		fixture.get(url, "Range: bytes=20-29\r\n"));
	CHECK_EQ(response.status, 206);
	CHECK_EQ(response.body, kPayload.substr(20, 10));
}

ORBISLINK_TEST(range_open_to_the_end)
{
	ServerFixture fixture(kPayload);
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	const RawResponse response = rawRequest(fixture.server.port(),
		fixture.get(url, "Range: bytes=50-\r\n"));
	CHECK_EQ(response.status, 206);
	CHECK_EQ(response.body, kPayload.substr(50));
}

ORBISLINK_TEST(suffix_range)
{
	ServerFixture fixture(kPayload);
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	const RawResponse response = rawRequest(fixture.server.port(),
		fixture.get(url, "Range: bytes=-8\r\n"));
	CHECK_EQ(response.status, 206);
	CHECK_EQ(response.body, kPayload.substr(kPayload.size() - 8));
}

ORBISLINK_TEST(out_of_bounds_range_returns_416)
{
	ServerFixture fixture(kPayload);
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	const RawResponse response = rawRequest(fixture.server.port(),
		fixture.get(url, "Range: bytes=99999-\r\n"));
	CHECK_EQ(response.status, 416);
	CHECK_EQ(response.header("Content-Range"), "bytes */" + std::to_string(kPayload.size()));
}

ORBISLINK_TEST(head_returns_headers_without_body)
{
	ServerFixture fixture(kPayload);
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	const RawResponse response = rawRequest(fixture.server.port(),
		fixture.get(url, std::string(), "HEAD"));
	CHECK_EQ(response.status, 200);
	CHECK(response.body.empty());
	CHECK_EQ(response.header("Content-Length"), std::to_string(kPayload.size()));
}

ORBISLINK_TEST(invalid_token_returns_404)
{
	ServerFixture fixture(kPayload);
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.get("/f/token-errado/x.pkg")).status, 404);
	// No folder is exposed: any other path is 404.
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.get("/")).status, 404);
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.get("/../etc/passwd")).status, 404);
}

ORBISLINK_TEST(token_expires_when_removed)
{
	ServerFixture fixture(kPayload);
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.get(url)).status, 200);
	CHECK(fixture.server.unregisterFile(fixture.token));
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.get(url)).status, 404);
}

ORBISLINK_TEST(unauthorised_ip_returns_403)
{
	ServerFixture fixture(kPayload, /*allowLoopback=*/false, /*allowedClient=*/"192.0.2.50");
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.get(url)).status, 403);
	ServedFileStats stats;
	CHECK(fixture.server.statsForToken(fixture.token, &stats) && stats.bytesSent == 0);
	// Nor is it said who a file is for to one without its token.
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.get("/f/0123456789abcdef/x.pkg")).status, 404);

	// The same file for two consoles is two addresses, each its own console's.
	const std::string here = fixture.server.registerFile(fixture.path, "x.pkg", "127.0.0.1");
	CHECK(here != fixture.token);
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.get("/f/" + here + "/x.pkg")).status, 200);
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.get(url)).status, 403);
}

ORBISLINK_TEST(this_pc_gets_a_consoles_file_only_when_asked_for)
{
	CHECK(!LocalHttpServer::Config().allowLoopback);
	ServerFixture fixture(kPayload, /*allowLoopback=*/true, /*allowedClient=*/"192.0.2.50");
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.get("/f/" + fixture.token + "/x.pkg")).status, 200);
}

ORBISLINK_TEST(unsupported_method_returns_405)
{
	ServerFixture fixture(kPayload);
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	const RawResponse response = rawRequest(fixture.server.port(),
		fixture.get(url, std::string(), "DELETE"));
	CHECK_EQ(response.status, 405);
}

ORBISLINK_TEST(counts_served_bytes)
{
	ServerFixture fixture(kPayload);
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	rawRequest(fixture.server.port(), fixture.get(url, "Range: bytes=0-9\r\n"));
	rawRequest(fixture.server.port(), fixture.get(url, "Range: bytes=10-19\r\n"));
	ServedFileStats stats;
	CHECK(fixture.server.statsForToken(fixture.token, &stats));
	CHECK_EQ(stats.bytesSent, 20);
	CHECK_EQ(stats.bytesCovered, 20);
	CHECK_EQ(stats.size, static_cast<int64_t>(kPayload.size()));
}

ORBISLINK_TEST(parts_asked_again_are_not_counted_twice_as_covered)
{
	ServerFixture fixture(kPayload);
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	rawRequest(fixture.server.port(), fixture.get(url, "Range: bytes=0-9\r\n"));
	rawRequest(fixture.server.port(), fixture.get(url, "Range: bytes=5-14\r\n"));
	rawRequest(fixture.server.port(), fixture.get(url, "Range: bytes=0-9\r\n"));
	rawRequest(fixture.server.port(), fixture.get(url, "Range: bytes=20-24\r\n"));
	ServedFileStats stats;
	CHECK(fixture.server.statsForToken(fixture.token, &stats));
	CHECK_EQ(stats.bytesSent, 35);
	// 0–14 and 20–24.
	CHECK_EQ(stats.bytesCovered, 20);
}

ORBISLINK_TEST(a_download_cut_half_way_does_not_end_the_app)
{
	// The console gives up on the file, or the app closes, while it is being
	// sent. Without protection the next send ends the whole process (SIGPIPE).
	for(int i = 0; i < 6; ++i)
	{
		const bool closing = i % 2 != 0;
		ServerFixture fixture(std::string(8 * 1024 * 1024, 'x'));
		const std::string target = "/f/" + fixture.token + "/x.pkg";
		socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(fixture.server.port());
		inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
		CHECK_EQ(connect(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)), 0);
		const std::string request = fixture.get(target);
		send(sock, request.data(), static_cast<int>(request.size()), 0);
		char buffer[64];
		CHECK(recv(sock, buffer, sizeof(buffer), 0) > 0);
		if(closing)
			fixture.server.stop();
		else
			shutdown(sock, 1); // nothing more to send (SHUT_WR, SD_SEND), then gone
		closeSocketHandle(sock);
		if(!closing)
			CHECK_EQ(rawRequest(fixture.server.port(), fixture.get(target, "", "HEAD")).status, 200);
	}
}

ORBISLINK_TEST(several_simultaneous_connections)
{
	ServerFixture fixture(kPayload);
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	std::vector<std::thread> threads;
	std::vector<int> statuses(6, 0);
	for(size_t i = 0; i < statuses.size(); ++i)
	{
		threads.emplace_back([&, i]() {
			const RawResponse response = rawRequest(fixture.server.port(), fixture.get(url));
			statuses[i] = response.status == 200 && response.body == kPayload ? 200 : -1;
		});
	}
	for(auto &thread : threads)
		thread.join();
	for(int status : statuses)
		CHECK_EQ(status, 200);
}

// The console cancelling a download: the app lives on (on Linux, writing to
// it would otherwise end the process with SIGPIPE).
ORBISLINK_TEST(a_client_that_hangs_up_mid_file_does_not_end_the_server)
{
	ServerFixture fixture(std::string(8 * 1024 * 1024, 'x'));
	const std::string url = "/f/" + fixture.token + "/x.pkg";
	initSocketsOnce();
	socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in addr {};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(fixture.server.port());
	inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
	CHECK_EQ(connect(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)), 0);
	const std::string request = fixture.get(url);
	send(sock, request.data(), static_cast<int>(request.size()), 0);
	// Its side closed first, so the reset that follows reads as a broken
	// pipe on the server's side, not as a reset (which raises no signal).
#ifdef _WIN32
	shutdown(sock, SD_SEND);
#else
	shutdown(sock, SHUT_WR);
#endif
	char buffer[4096];
	CHECK(recv(sock, buffer, sizeof(buffer), 0) > 0);
	closeSocketHandle(sock);
	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.get(url, "Range: bytes=0-9\r\n")).status, 206);
}

ORBISLINK_TEST(a_console_that_pauses_still_gets_the_whole_file)
{
	// More than the system holds for it: the send has to wait, not give up.
	ServerFixture fixture(bigPayload(16 * 1024 * 1024), true, "", 1024 * 1024);
	const RawResponse response = rawRequest(fixture.server.port(),
		fixture.get("/f/" + fixture.token + "/x.pkg"), 1000);
	CHECK_EQ(response.status, 200);
	CHECK(response.body == fixture.content);
}

ORBISLINK_TEST(stop_does_not_wait_for_a_console_that_stopped_reading)
{
	ServerFixture fixture(bigPayload(64 * 1024 * 1024), true, "", 1024 * 1024);
	struct sockaddr_in addr {};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(fixture.server.port());
	inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
	socket_t silent = socket(AF_INET, SOCK_STREAM, 0); // never asks for anything
	CHECK_EQ(connect(silent, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)), 0);
	socket_t stuck = socket(AF_INET, SOCK_STREAM, 0);
	CHECK_EQ(connect(stuck, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)), 0);
	const std::string request = fixture.get("/f/" + fixture.token + "/x.pkg");
	send(stuck, request.data(), static_cast<int>(request.size()), 0);

	// Until nothing has moved for 3 s: before that, a waiting send on Windows
	// may still end by itself and hide the fault.
	ServedFileStats stats;
	int64_t before = -1;
	for(int still = 0; still < 30; ++still)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
		CHECK(fixture.server.statsForToken(fixture.token, &stats));
		if(stats.bytesSent != before)
			still = 0;
		before = stats.bytesSent;
	}
	CHECK(before < stats.size); // it did not all fit in the buffers

	auto stopping = std::async(std::launch::async, [&]() { fixture.server.stop(); });
	const bool prompt = stopping.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
	closeSocketHandle(stuck); // lets go a stop that does wait
	closeSocketHandle(silent);
	stopping.wait();
	CHECK(prompt);
}

ORBISLINK_TEST(starts_and_stops_while_others_use_it)
{
	// Two stops at once, others asking for its state and consoles that knock
	// and leave: nothing is closed under who still uses it, and it starts
	// again afterwards. ThreadSanitizer sees what this test does not.
	LocalHttpServer server;
	std::atomic<bool> done { false };
	std::thread watcher([&]() {
		while(!done.load())
		{
			server.running();
			server.port();
			server.urlForToken("none");
			std::this_thread::yield();
		}
	});
	std::thread knocker([&]() {
		initSocketsOnce();
		while(!done.load())
		{
			socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
			struct sockaddr_in addr {};
			addr.sin_family = AF_INET;
			addr.sin_port = htons(server.port());
			inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
			connect(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr));
			closeSocketHandle(sock);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	});
	bool started = true;
	bool stopped = true;
	for(int i = 0; i < 10; ++i)
	{
		LocalHttpServer::Config config;
		config.port = 0;
		config.autoSelectPort = false;
		started = server.start(config) && started;
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
		std::thread other([&]() { server.stop(); });
		server.stop();
		stopped = !server.running() && stopped;
		other.join();
	}
	done.store(true);
	watcher.join();
	knocker.join();
	CHECK(started);
	CHECK(stopped);
}

TEST_MAIN()
