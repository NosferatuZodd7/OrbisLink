// SPDX-License-Identifier: AGPL-3.0-or-later
// The client for requests to the console: a reply has a size cap, a request
// can be cancelled, a redirect is never followed, and neither credentials
// nor the console's address leak into headers or the log.
#include "fake_http_server.h"
#include "test_support.h"

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/net/curl_global.h"
#include "orbislink/net/http_client.h"

#include <chrono>
#include <filesystem>
#include <thread>

using namespace orbislink;
using orbislink::test::FakeHttpServer;

ORBISLINK_TEST(reply_over_the_cap_is_cut_off)
{
	FakeHttpServer server;
	server.setHandler([](const std::string &, const std::string &, const std::string &) {
		FakeHttpServer::Answer answer;
		answer.body = std::string(64 * 1024, 'x');
		return answer;
	});
	CHECK(server.start());
	HttpClient::RequestOptions options;
	options.maxBytes = 1024;
	const HttpResponse response = HttpClient(3000).post(
		"http://127.0.0.1:" + std::to_string(server.port()) + "/api", "{}", "application/json", options);
	CHECK(!response.transportOk);
	CHECK(response.tooLarge);
	CHECK(response.body.size() <= 1024);
	// Under the cap it arrives whole.
	options.maxBytes = 128 * 1024;
	const HttpResponse whole = HttpClient(3000).post(
		"http://127.0.0.1:" + std::to_string(server.port()) + "/api", "{}", "application/json", options);
	CHECK(whole.transportOk);
	CHECK_EQ(whole.body.size(), static_cast<size_t>(64 * 1024));
}

// A worker that is to end does not wait for a console that does not take its request. One that took it is heard: it may be
// doing what it was asked.
ORBISLINK_TEST(work_that_is_over_waits_only_for_a_request_that_was_taken)
{
	FakeHttpServer server;
	server.setHandler([](const std::string &, const std::string &, const std::string &) {
		std::this_thread::sleep_for(std::chrono::milliseconds(3500));
		FakeHttpServer::Answer answer;
		answer.body = "done";
		return answer;
	});
	CHECK(server.start());
	// As a console at rest: with its line of two full, whoever asks next is left waiting (on Windows, turned away).
	const socket_t deaf = ::socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in at {};
	at.sin_family = AF_INET;
	at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	socklen_t length = sizeof(at);
	CHECK(::bind(deaf, reinterpret_cast<struct sockaddr *>(&at), length) == 0 && ::listen(deaf, 1) == 0);
	CHECK(::getsockname(deaf, reinterpret_cast<struct sockaddr *>(&at), &length) == 0);
	const socket_t inLine[] = { ::socket(AF_INET, SOCK_STREAM, 0), ::socket(AF_INET, SOCK_STREAM, 0) };
	for(const socket_t client : inLine)
		::connect(client, reinterpret_cast<struct sockaddr *>(&at), length);

	const std::atomic<bool> over { true };
	endThisThreadsWorkWhen(&over);
	const HttpResponse taken = HttpClient(10000).post("http://127.0.0.1:" + std::to_string(server.port()) + "/api", "{}");
	const int64_t before = monotonicMillis();
	const HttpResponse silent = HttpClient(10000).post("http://127.0.0.1:" + std::to_string(ntohs(at.sin_port)) + "/api", "{}");
	const int64_t took = monotonicMillis() - before;
	endThisThreadsWorkWhen(nullptr);
	for(const socket_t client : inLine)
		closeSocketHandle(client);
	closeSocketHandle(deaf);
	CHECK_EQ(taken.body, std::string("done"));
	CHECK(!silent.transportOk);
	CHECK(took < 6000);
}

// NOVA's downloads (nova/nova_release.h).
ORBISLINK_TEST(a_fetch_can_be_capped_kept_on_https_and_says_when_nobody_answers)
{
	FakeHttpServer server;
	server.setHandler([&server](const std::string &, const std::string &path, const std::string &) {
		FakeHttpServer::Answer answer;
		answer.body = std::string(4096, 'x');
		if(path == "/moved")
		{
			answer.status = 302;
			answer.headers = { "Location: http://127.0.0.1:" + std::to_string(server.port()) + "/file" };
		}
		return answer;
	});
	CHECK(server.start());
	const std::string base = "http://127.0.0.1:" + std::to_string(server.port());

	HttpClient::FetchOptions options;
	CHECK_EQ(HttpClient(3000).fetch(base + "/moved", options).body.size(), size_t(4096));
	CHECK_EQ(server.hits("/file"), 1);
	options.httpsRedirectsOnly = true;
	const HttpResponse refused = HttpClient(3000).fetch(base + "/moved", options);
	CHECK(!refused.transportOk);
	CHECK(!refused.unreachable); // refused, not "no internet"
	CHECK_EQ(server.hits("/file"), 1);

	options.maxBytes = 4095;
	const HttpResponse longer = HttpClient(3000).fetch(base + "/file", options);
	CHECK(!longer.transportOk && longer.tooLarge && !longer.unreachable);
	CHECK(longer.body.size() <= 4095);
	options.maxBytes = 4096;
	CHECK(HttpClient(3000).fetch(base + "/file", options).transportOk);

	const HttpResponse nobody =
		HttpClient(3000).fetch("http://127.0.0.1:" + std::to_string(orbislink::test::closedPort()) + "/", options);
	CHECK(!nobody.transportOk && nobody.unreachable);
}

// On Windows such a folder needs the wide calls, to write and to delete.
ORBISLINK_TEST(a_refused_download_leaves_nothing_in_a_folder_with_accents)
{
	const std::filesystem::path dir = std::filesystem::temp_directory_path() / std::filesystem::u8path("orbislink-test-ação");
	std::filesystem::remove_all(dir);
	std::filesystem::create_directories(dir);
	FakeHttpServer server;
	server.setHandler([](const std::string &, const std::string &path, const std::string &) {
		FakeHttpServer::Answer answer;
		answer.status = path == "/there" ? 200 : 404;
		answer.body = "some bytes";
		return answer;
	});
	CHECK(server.start());
	const std::string base = "http://127.0.0.1:" + std::to_string(server.port());
	const std::filesystem::path file = dir / "file.bin";
	CHECK(HttpClient(5000).download(base + "/there", file.u8string(), {}).ok);
	CHECK_EQ(std::filesystem::file_size(file), uintmax_t(10));
	CHECK(!HttpClient(5000).download(base + "/gone", file.u8string(), {}).ok);
	CHECK(!std::filesystem::exists(file));
	std::filesystem::remove_all(dir);
}

ORBISLINK_TEST(a_silent_server_is_given_up_and_a_slow_one_is_not)
{
	const socket_t server = ::socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in at {};
	at.sin_family = AF_INET;
	at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	socklen_t length = sizeof(at);
	CHECK(::bind(server, reinterpret_cast<struct sockaddr *>(&at), length) == 0 && ::listen(server, 2) == 0);
	CHECK(::getsockname(server, reinterpret_cast<struct sockaddr *>(&at), &length) == 0);
	const std::string url = "http://127.0.0.1:" + std::to_string(ntohs(at.sin_port)) + "/";
	std::thread serving([server] {
		const socket_t slow = ::accept(server, nullptr, nullptr);
		// Closed with the request unread, Windows resets the connection and the last of the answer is lost.
		char asked[4096];
		::recv(slow, asked, sizeof(asked), 0);
		const std::string head = "HTTP/1.1 200 OK\r\nContent-Length: 8\r\nConnection: close\r\n\r\n";
		::send(slow, head.data(), static_cast<int>(head.size()), 0);
		for(int i = 0; i < 8; ++i)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(300));
			::send(slow, "x", 1, 0);
		}
		closeSocketHandle(slow);
		const socket_t silent = ::accept(server, nullptr, nullptr);
		char byte;
		while(::recv(silent, &byte, 1, 0) > 0)
			;
		closeSocketHandle(silent);
	});
	HttpClient::FetchOptions options;
	options.silenceSeconds = 2;
	const HttpResponse slow = HttpClient(1000).fetch(url, options); // past the time of a whole request
	const auto start = std::chrono::steady_clock::now();
	const HttpResponse silent = HttpClient(60000).fetch(url, options);
	const auto took = std::chrono::steady_clock::now() - start;
	serving.join(); // before any check: one that fails would leave the thread running, and end the program
	closeSocketHandle(server);
	CHECK_EQ(slow.error, std::string());
	CHECK_EQ(slow.body, std::string("xxxxxxxx"));
	CHECK(!silent.transportOk && took < std::chrono::seconds(10));
}

ORBISLINK_TEST(cancel_stops_a_slow_reply)
{
	FakeHttpServer server;
	server.setHandler([](const std::string &, const std::string &, const std::string &) {
		std::this_thread::sleep_for(std::chrono::seconds(4));
		return FakeHttpServer::Answer();
	});
	CHECK(server.start());
	std::atomic<bool> cancel { false };
	std::thread later([&cancel]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		cancel = true;
	});
	HttpClient::RequestOptions options;
	options.cancel = &cancel;
	const int64_t started = monotonicMillis();
	const HttpResponse response = HttpClient(10000).post(
		"http://127.0.0.1:" + std::to_string(server.port()) + "/api", "{}", "application/json", options);
	const int64_t took = monotonicMillis() - started;
	later.join();
	CHECK(!response.transportOk);
	CHECK(response.cancelled);
	CHECK(took < 2500);
}

ORBISLINK_TEST(redirect_is_not_followed_and_nothing_secret_is_sent)
{
	FakeHttpServer elsewhere;
	CHECK(elsewhere.start());
	FakeHttpServer console;
	const std::string target = "http://127.0.0.1:" + std::to_string(elsewhere.port()) + "/x";
	console.setHandler([target](const std::string &, const std::string &, const std::string &) {
		FakeHttpServer::Answer answer;
		answer.status = 302;
		answer.headers = { "Location: " + target };
		return answer;
	});
	CHECK(console.start());
	const HttpResponse posted = HttpClient(3000).post(
		"http://127.0.0.1:" + std::to_string(console.port()) + "/api", "{}");
	CHECK(posted.transportOk);
	CHECK_EQ(posted.status, 302L);
	const HttpResponse got = HttpClient(3000).get("http://127.0.0.1:" + std::to_string(console.port()) + "/api");
	CHECK_EQ(got.status, 302L);
	CHECK_EQ(elsewhere.requests(), 0);
	const std::string headers = toLower(console.lastHeaders());
	CHECK(headers.find("authorization:") == std::string::npos);
	CHECK(headers.find("cookie:") == std::string::npos);
}

ORBISLINK_TEST(debug_log_names_the_route_only)
{
	FakeHttpServer server;
	CHECK(server.start());
	Logger::instance().setLevel(LogLevel::Debug);
	Logger::instance().setConsoleOutput(false);
	HttpClient(3000).post("http://127.0.0.1:" + std::to_string(server.port()) + "/api/v1/games/uninstall",
		"{\"title_id\":\"PPSA00000\"}");
	bool routeSeen = false;
	for(const std::string &line : Logger::instance().recent())
	{
		if(line.find("/api/v1/games/uninstall") != std::string::npos)
			routeSeen = true;
		CHECK(line.find("127.0.0.1") == std::string::npos);
		CHECK(line.find("PPSA00000") == std::string::npos);
	}
	Logger::instance().setLevel(LogLevel::Off);
	CHECK(routeSeen);
}

TEST_MAIN()
