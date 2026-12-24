// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Checks the format of the Remote Package Installer API requests and replies
// without needing the console: the fake server answers exactly like the
// installer's server.c (including the hexadecimal numbers).

#include "orbislink/common/json.h"
#include "orbislink/http/local_http_server.h"
#include "orbislink/installer/error_codes.h"
#include "orbislink/installer/rpi_client.h"
#include "orbislink/net/http_client.h"
#include "orbislink/net/socket_compat.h"
#include "orbislink/queue/install_queue.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace orbislink;
using namespace orbislink_test;

namespace {

// Minimal HTTP server that answers POSTs with a fixed reply and keeps the
// last request received.
class FakeInstallerServer
{
public:
	FakeInstallerServer() { initSocketsOnce(); }
	~FakeInstallerServer() { stop(); }

	bool start()
	{
		listen_ = socket(AF_INET, SOCK_STREAM, 0);
		if(listen_ == ORBISLINK_INVALID_SOCKET)
			return false;
		int reuse = 1;
		setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse),
			sizeof(reuse));
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_port = 0;
		inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
		if(bind(listen_, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0)
			return false;
		if(::listen(listen_, 8) != 0)
			return false;
		socklen_t length = sizeof(addr);
		getsockname(listen_, reinterpret_cast<struct sockaddr *>(&addr), &length);
		port_ = ntohs(addr.sin_port);
		running_.store(true);
		thread_ = std::thread(&FakeInstallerServer::loop, this);
		return true;
	}

	void stop()
	{
		if(!running_.exchange(false))
			return;
		// Wakes accept() with a connection to itself before closing.
		socket_t waker = socket(AF_INET, SOCK_STREAM, 0);
		if(waker != ORBISLINK_INVALID_SOCKET)
		{
			struct sockaddr_in addr {};
			addr.sin_family = AF_INET;
			addr.sin_port = htons(port_);
			inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
			connect(waker, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr));
			closeSocketHandle(waker);
		}
		if(thread_.joinable())
			thread_.join();
		closeSocketHandle(listen_);
		listen_ = ORBISLINK_INVALID_SOCKET;
	}

	void setResponse(std::string body) { response_ = std::move(body); }
	// Answers each request by what it asks (method, path, body): the status
	// code and the body. Set before start().
	using Handler = std::function<std::pair<int, std::string>(const std::string &, const std::string &,
		const std::string &)>;
	void setHandler(Handler handler) { handler_ = std::move(handler); }
	// Answers like etaHEN's DPI v2: its page at "/", a form POST gets the
	// reply set, and a JSON POST is dropped without a word.
	void setDpiV2(bool on) { dpiV2_.store(on); }
	uint16_t port() const { return port_; }
	std::string lastPath() const { return lastPath_; }
	std::string lastBody() const { return lastBody_; }

private:
	void loop()
	{
		while(running_.load())
		{
			socket_t client = accept(listen_, nullptr, nullptr);
			if(client == ORBISLINK_INVALID_SOCKET)
				break;
			if(!running_.load())
			{
				closeSocketHandle(client);
				break;
			}
			std::string request;
			char buffer[2048];
			size_t contentLength = 0;
			size_t headerEnd = std::string::npos;
			while(true)
			{
				const int received = static_cast<int>(recv(client, buffer, sizeof(buffer), 0));
				if(received <= 0)
					break;
				request.append(buffer, static_cast<size_t>(received));
				if(headerEnd == std::string::npos)
				{
					headerEnd = request.find("\r\n\r\n");
					if(headerEnd != std::string::npos)
					{
						const std::string headers = request.substr(0, headerEnd);
						const size_t marker = headers.find("Content-Length:");
						if(marker != std::string::npos)
							contentLength = static_cast<size_t>(
								std::atoi(headers.c_str() + marker + 15));
					}
				}
				if(headerEnd != std::string::npos && request.size() >= headerEnd + 4 + contentLength)
					break;
			}
			std::string reply = response_;
			int status = 200;
			if(headerEnd != std::string::npos)
			{
				const size_t firstSpace = request.find(' ');
				const size_t secondSpace = request.find(' ', firstSpace + 1);
				const std::string method = request.substr(0, firstSpace);
				const std::string path = request.substr(firstSpace + 1, secondSpace - firstSpace - 1);
				const std::string body = request.substr(headerEnd + 4, contentLength);
				if(dpiV2_.load())
				{
					if(method == "GET")
						reply = "<html><head><title>etaHEN DPIv2</title></head></html>";
					else if(request.find("application/x-www-form-urlencoded") == std::string::npos)
					{
						closeSocketHandle(client);
						continue;
					}
				}
				if(method == "POST")
				{
					lastPath_ = path;
					lastBody_ = body;
				}
				if(handler_)
				{
					const std::pair<int, std::string> answer = handler_(method, path, body);
					status = answer.first;
					reply = answer.second;
				}
			}
			const std::string response = "HTTP/1.1 " + std::to_string(status)
				+ (status == 200 ? " OK" : " Error") + "\r\nContent-Type: application/json\r\nContent-Length: "
				+ std::to_string(reply.size()) + "\r\nConnection: close\r\n\r\n" + reply;
			send(client, response.data(), static_cast<int>(response.size()), 0);
			closeSocketHandle(client);
		}
	}

	socket_t listen_ = ORBISLINK_INVALID_SOCKET;
	uint16_t port_ = 0;
	std::atomic<bool> running_ { false };
	std::atomic<bool> dpiV2_ { false };
	std::thread thread_;
	std::string response_ = R"({ "status": "success" })";
	Handler handler_;
	std::string lastPath_;
	std::string lastBody_;
};

RpiClient makeClient(uint16_t port)
{
	RpiClient::Config config;
	config.host = "127.0.0.1";
	config.port = port;
	config.timeoutMs = 3000;
	config.maxAttempts = 1;
	return RpiClient(config);
}

} // namespace

ORBISLINK_TEST(install_sends_the_expected_body)
{
	FakeInstallerServer server;
	CHECK(server.start());
	server.setResponse(R"({ "status": "success", "task_id": 7, "title": "Game" })");

	RpiClient client = makeClient(server.port());
	InstallTaskHandle handle;
	const InstallerResult result =
		client.installDirect({ "http://192.168.1.2:8765/f/abc/game.pkg" }, &handle);

	CHECK(result.ok);
	CHECK_EQ(handle.taskId, 7);
	CHECK_EQ(handle.title, std::string("Game"));
	CHECK_EQ(server.lastPath(), std::string("/api/install"));

	const Json sent = Json::parse(server.lastBody());
	CHECK_EQ(sent["type"].toString(), std::string("direct"));
	CHECK_EQ(sent["packages"].size(), static_cast<size_t>(1));
	CHECK_EQ(sent["packages"].at(0).toString(),
		std::string("http://192.168.1.2:8765/f/abc/game.pkg"));
	server.stop();
}

ORBISLINK_TEST(console_error_is_translated)
{
	FakeInstallerServer server;
	CHECK(server.start());
	// Real format: hexadecimal without quotes, "error_code" field.
	server.setResponse(R"({ "status": "fail", "error_code": 0x8002001C })");

	RpiClient client = makeClient(server.port());
	InstallTaskHandle handle;
	const InstallerResult result = client.installDirect({ "http://x/y.pkg" }, &handle);

	CHECK(!result.ok);
	CHECK_EQ(result.errorCode, 0x8002001Cu);
	CHECK(result.message.find("Not enough space") != std::string::npos);
	CHECK(isOutOfSpaceError(result.errorCode));
	server.stop();
}

ORBISLINK_TEST(bgft_codes_are_described)
{
	FakeInstallerServer server;
	CHECK(server.start());
	server.setResponse(R"({ "status": "fail", "error_code": 0x80990015 })");

	RpiClient client = makeClient(server.port());
	InstallTaskHandle handle;
	const InstallerResult result = client.installDirect({ "http://x/y.pkg" }, &handle);
	CHECK(!result.ok);
	CHECK_EQ(result.errorCode, kBgftTaskDuplicated);
	CHECK(result.message.find("TASK_DUPLICATED") != std::string::npos);
	CHECK(result.message.find("0x80990015") != std::string::npos);
	CHECK(!isOutOfSpaceError(result.errorCode));
	CHECK(isOutOfSpaceError(0x80990039u));
	server.stop();
}

ORBISLINK_TEST(speaks_etahen_dpi_v2_on_a_ps5)
{
	FakeInstallerServer server;
	CHECK(server.start());
	server.setDpiV2(true);
	server.setResponse("SUCCESS: Direct install console Task started for URL: /data/pkg/My Game.pkg");

	RpiClient::Config config;
	config.host = "127.0.0.1";
	config.port = server.port();
	config.timeoutMs = 2000;
	config.maxAttempts = 1;
	config.ps5 = true;
	RpiClient client(config);
	CHECK(client.installsFromConsole());

	InstallTaskHandle handle;
	const InstallerResult started = client.installDirect({ "/data/pkg/My Game.pkg" }, &handle);
	CHECK(started.ok);
	CHECK_EQ(handle.taskId, -1);
	CHECK(!client.followsTasks());
	// A form, with the path as the "url".
	CHECK_EQ(server.lastBody(), std::string("url=/data/pkg/My%20Game.pkg"));

	server.setResponse("FAILED: Install failed with error SCE_BGFT_ERROR_TASK_DUPLICATED, code -2137456619 "
		"(0x80990015) for URL: http://x/y.pkg");
	const InstallerResult refused = client.installDirect({ "http://x/y.pkg" }, &handle);
	CHECK(!refused.ok);
	CHECK_EQ(refused.errorCode, kBgftTaskDuplicated);
	CHECK(refused.message.find("TASK_DUPLICATED") != std::string::npos);

	// What it does not do is said at once, without asking it.
	bool exists = true;
	CHECK(!client.isExists("CUSA00001", &exists, nullptr).ok);
	server.stop();
}

// A port nobody listens on: opened and closed to get one the system just freed.
uint16_t closedPort()
{
	FakeInstallerServer server;
	server.start();
	const uint16_t port = server.port();
	server.stop();
	return port;
}

ORBISLINK_TEST(installs_through_prospero_manager_on_a_ps5_without_dpi)
{
	// Prospero Manager's package API: one install at a time (409 while one is
	// being handed over), then the status says "queued" or "error".
	std::mutex mutex;
	std::string phase = "idle";
	std::string error;
	int busyOnce = 1;
	int polls = 0;
	FakeInstallerServer prospero;
	prospero.setHandler([&](const std::string &method, const std::string &path, const std::string &body) {
		std::lock_guard<std::mutex> lock(mutex);
		if(method == "GET" && path == "/api/pkg/status")
		{
			// Handing it over takes a moment.
			if(phase == "installing" && ++polls >= 2)
				phase = error.empty() ? "queued" : "error";
			return std::make_pair(200, R"({"phase":")" + phase + R"(","loaded":0,"total":0,"error":")" + error + "\"}");
		}
		if(method == "POST" && path == "/api/pkg/install")
		{
			if(busyOnce-- > 0)
				return std::make_pair(409, std::string(R"({"error":"a PKG install is already in progress"})"));
			const Json request = Json::parse(body);
			if(request["path"].toString().empty() && request["url"].toString().empty())
				return std::make_pair(400, std::string(R"({"error":"missing 'path' or 'url'"})"));
			phase = "installing";
			polls = 0;
			return std::make_pair(200, std::string(R"({"ok":true,"started":true})"));
		}
		return std::make_pair(404, std::string(R"({"error":"not found"})"));
	});
	CHECK(prospero.start());

	RpiClient::Config config;
	config.host = "127.0.0.1";
	config.port = closedPort(); // no DPI v2 there
	config.prosperoPort = prospero.port();
	config.timeoutMs = 2000;
	config.maxAttempts = 1;
	config.prosperoWaitMs = 10000;
	config.ps5 = true;
	RpiClient client(config);

	std::string detail;
	CHECK(client.probe(&detail));
	CHECK(detail.find("Prospero Manager") != std::string::npos);

	InstallTaskHandle handle;
	const InstallerResult started = client.installDirect({ "/data/pkg/My Game.pkg" }, &handle);
	CHECK(started.ok);
	CHECK_EQ(handle.taskId, -1);
	CHECK(!client.followsTasks());
	CHECK_EQ(prospero.lastPath(), std::string("/api/pkg/install"));
	CHECK_EQ(Json::parse(prospero.lastBody())["path"].toString(), std::string("/data/pkg/My Game.pkg"));

	// What the console refuses comes back with its code.
	{
		std::lock_guard<std::mutex> lock(mutex);
		error = "the PKG service could not queue the install (error:install:0x80990015)";
	}
	const InstallerResult refused = client.installDirect({ "http://192.0.2.1:8765/x.pkg" }, &handle);
	CHECK(!refused.ok);
	CHECK_EQ(refused.errorCode, kBgftTaskDuplicated);
	CHECK_EQ(Json::parse(prospero.lastBody())["url"].toString(), std::string("http://192.0.2.1:8765/x.pkg"));

	// What it does not do is said at once.
	bool exists = true;
	CHECK(!client.isExists("PPSA00001", &exists, nullptr).ok);

	// Gone: said so, and looked for again next time.
	prospero.stop();
	CHECK(!client.probe(&detail));
	CHECK(!client.installDirect({ "/data/pkg/My Game.pkg" }, &handle).ok);
}

ORBISLINK_TEST(a_ps5_with_the_json_api_keeps_it)
{
	FakeInstallerServer server;
	CHECK(server.start());
	server.setResponse(R"({ "status": "success", "task_id": 0x2A, "title": "Game" })");

	RpiClient::Config config;
	config.host = "127.0.0.1";
	config.port = server.port();
	config.timeoutMs = 2000;
	config.maxAttempts = 1;
	config.ps5 = true;
	RpiClient client(config);
	InstallTaskHandle handle;
	CHECK(client.installDirect({ "/data/pkg/game.pkg" }, &handle).ok);
	CHECK_EQ(handle.taskId, 42);
	CHECK(client.followsTasks());
	CHECK_EQ(server.lastPath(), std::string("/api/install"));
	server.stop();
}

ORBISLINK_TEST(unknown_code_shows_in_hexadecimal)
{
	FakeInstallerServer server;
	CHECK(server.start());
	server.setResponse(R"({ "status": "fail", "error_code": 0x80FF1234 })");

	RpiClient client = makeClient(server.port());
	const InstallerResult result = client.uninstallGame("CUSA12345");
	CHECK(!result.ok);
	CHECK(result.message.find("0x80FF1234") != std::string::npos);
	CHECK_EQ(server.lastPath(), std::string("/api/uninstall_game"));
	server.stop();
}

ORBISLINK_TEST(is_exists_reads_boolean_text)
{
	FakeInstallerServer server;
	CHECK(server.start());
	server.setResponse(R"({ "status": "success", "exists": "true", "size": 0x1A2B3C })");

	RpiClient client = makeClient(server.port());
	bool exists = false;
	int64_t size = -1;
	const InstallerResult result = client.isExists("CUSA12345", &exists, &size);
	CHECK(result.ok);
	CHECK(exists);
	CHECK_EQ(size, 0x1A2B3C);
	CHECK_EQ(Json::parse(server.lastBody())["title_id"].toString(), std::string("CUSA12345"));
	server.stop();
}

ORBISLINK_TEST(progress_reads_hexadecimal_fields)
{
	FakeInstallerServer server;
	CHECK(server.start());
	server.setResponse(
		R"({ "status": "success", "bits": 0x1, "error": 0, "length": 0x100000, )"
		R"("transferred": 0x80000, "length_total": 0x100000, "transferred_total": 0x80000, )"
		R"("num_index": 0, "num_total": 1, "rest_sec": 30, "rest_sec_total": 30, )"
		R"("preparing_percent": 100, "local_copy_percent": 0 })");

	RpiClient client = makeClient(server.port());
	TaskProgress progress;
	const InstallerResult result = client.taskProgress(7, &progress);
	CHECK(result.ok);
	CHECK_EQ(progress.lengthTotal, 0x100000);
	CHECK_EQ(progress.transferredTotal, 0x80000);
	CHECK_EQ(progress.restSecTotal, 30u);
	CHECK(progress.percent() > 49.0 && progress.percent() < 51.0);
	CHECK(!progress.finished());
	CHECK_EQ(server.lastPath(), std::string("/api/get_task_progress"));
	CHECK_EQ(Json::parse(server.lastBody())["task_id"].toInt(), 7);
	server.stop();
}

ORBISLINK_TEST(find_task_uses_sub_type)
{
	FakeInstallerServer server;
	CHECK(server.start());
	server.setResponse(R"({ "status": "success", "task_id": 3 })");

	RpiClient client = makeClient(server.port());
	int taskId = -1;
	const InstallerResult result =
		client.findTask("UP0001-CUSA12345_00-ORBISLINKTEST001", TaskSubType::Game, &taskId);
	CHECK(result.ok);
	CHECK_EQ(taskId, 3);
	const Json sent = Json::parse(server.lastBody());
	CHECK_EQ(sent["sub_type"].toInt(), 6); // Game=6 (README do instalador)
	server.stop();
}

ORBISLINK_TEST(task_commands_use_the_right_endpoints)
{
	FakeInstallerServer server;
	CHECK(server.start());
	RpiClient client = makeClient(server.port());

	CHECK(client.pauseTask(1).ok);
	CHECK_EQ(server.lastPath(), std::string("/api/pause_task"));
	CHECK(client.resumeTask(1).ok);
	CHECK_EQ(server.lastPath(), std::string("/api/resume_task"));
	CHECK(client.stopTask(1).ok);
	CHECK_EQ(server.lastPath(), std::string("/api/stop_task"));
	CHECK(client.unregisterTask(1).ok);
	CHECK_EQ(server.lastPath(), std::string("/api/unregister_task"));
	CHECK(client.uninstallPatch("CUSA12345").ok);
	CHECK_EQ(server.lastPath(), std::string("/api/uninstall_patch"));
	CHECK(client.uninstallAdditionalContent("UP0001-CUSA12345_00-DLC0000000000001").ok);
	CHECK_EQ(server.lastPath(), std::string("/api/uninstall_ac"));
	server.stop();
}

ORBISLINK_TEST(without_server_the_message_is_the_requirement)
{
	// Closed port: must give the §7 message for port 12800.
	RpiClient::Config config;
	config.host = "127.0.0.1";
	config.port = 1; // nothing listening
	config.timeoutMs = 500;
	config.maxAttempts = 1;
	RpiClient client(config);
	const InstallerResult result = client.isExists("CUSA12345", nullptr, nullptr);
	CHECK(!result.ok);
	CHECK(result.message.find("Remote installer unavailable") != std::string::npos);
	CHECK(!client.probe(nullptr));
}

// The form of the answer names the jailbreak, and only that: whatever answers
// HTTP stays the installer.
ORBISLINK_TEST(an_answer_in_no_known_form_names_no_jailbreak)
{
	std::mutex mutex;
	std::string body;
	int status = 200;
	int waitMs = 0;
	std::vector<std::string> asked;
	FakeInstallerServer server;
	server.setHandler([&](const std::string &method, const std::string &path, const std::string &) {
		std::lock_guard<std::mutex> lock(mutex);
		std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
		asked.push_back(method + " " + path);
		return std::make_pair(status, body);
	});
	CHECK(server.start());
	const auto installer = [&](const std::string &answer, bool ps5, int code = 200, int wait = 0) {
		{
			std::lock_guard<std::mutex> lock(mutex);
			body = answer;
			status = code;
			waitMs = wait;
			asked.clear();
		}
		RpiClient::Config config;
		config.host = "127.0.0.1";
		config.port = server.port();
		config.ps5 = ps5;
		config.timeoutMs = 400;
		const RpiClient client(config);
		const InstallerForm form = client.answersAs();
		return std::string(form == InstallerForm::NexHen ? "nexhen" : form == InstallerForm::DpiV2 ? "etahen"
			: form == InstallerForm::Rpi ? "goldhen" : "");
	};
	const std::string queue = R"({"deleteAfter":false,"items":[]})";
	const std::string rpi = R"({ "status": "success", "exists": "false" })";
	const std::string dpi = "<html><head><title>etaHEN DPIv2</title></head></html>";
	const std::string padding(5u << 20, ' ');
	for(const bool ps5 : { false, true })
	{
		CHECK_EQ(installer(queue, ps5), std::string("nexhen"));
		CHECK_EQ(installer(R"({"items":[{"id":1,"state":"waiting"}]})", ps5), std::string("nexhen"));
		CHECK_EQ(installer(R"({"items":[{"id":1}]})", ps5), std::string());
		CHECK_EQ(installer(queue.substr(0, 25), ps5), std::string());
		CHECK_EQ(installer(queue, ps5, 404), std::string());
		CHECK_EQ(installer(padding + queue, ps5), std::string());
		CHECK_EQ(installer(R"({"items":{}})", ps5), std::string());
	}
	CHECK_EQ(installer(rpi, false), std::string("goldhen"));
	// Only readings: nothing is installed, changed or removed to find out.
	CHECK_EQ(asked.size(), static_cast<size_t>(2));
	CHECK_EQ(asked.front(), std::string("GET /state"));
	CHECK_EQ(asked.back(), std::string("POST /api/is_exists"));
	CHECK_EQ(installer(R"({ "status": "fail", "error_code": 0x80020016 })", false), std::string("goldhen"));
	CHECK_EQ(installer(rpi.substr(0, 30), false), std::string());
	CHECK_EQ(installer(padding + rpi, false), std::string());
	CHECK_EQ(installer(R"({ "status": "success" })", false), std::string());
	CHECK_EQ(installer(dpi, true), std::string("etahen"));
	CHECK_EQ(installer(dpi, false), std::string());
	CHECK_EQ(installer(dpi, true, 404), std::string());
	CHECK_EQ(installer("<html></html>", true), std::string());
	RpiClient::Config config;
	config.host = "127.0.0.1";
	config.port = server.port();
	CHECK(RpiClient(config).probe(nullptr));
	// Too late. Last: the server is still busy with these questions after it.
	CHECK_EQ(installer(queue, false, 200, 700), std::string());
}

// Like nexHEN's package server on its port: POST /api/install takes the first
// address of "packages" only and gives no task id, an unknown POST is 404 in
// plain text, and one worker installs one package at a time, read in parts.
class FakeNexHen
{
public:
	struct Item
	{
		std::string target;
		bool done = false;
		int64_t read = 0;
	};

	bool start()
	{
		server_.setHandler([this](const std::string &method, const std::string &path, const std::string &body) {
			return answer(method, path, body);
		});
		worker_ = std::thread([this]() { work(); });
		return server_.start();
	}
	~FakeNexHen()
	{
		stopping_.store(true);
		worker_.join();
		server_.stop();
	}
	uint16_t port() const { return server_.port(); }
	std::vector<Item> items()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return items_;
	}
	// How many addresses each install asked for had.
	std::vector<size_t> asked()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return asked_;
	}

	static constexpr int64_t kPart = 1024;
	std::atomic<bool> refuse { false };
	std::atomic<bool> hold { false }; // the console takes its time with the install under way

private:
	std::pair<int, std::string> answer(const std::string &method, const std::string &path, const std::string &body)
	{
		if(method != "POST")
			return { 405, R"({"status":"fail","error":"This request must be a POST"})" };
		if(path != "/api/install")
			return { 404, "not found" };
		if(refuse.load())
			return { 400, R"({"status":"fail","error":"Expected an absolute .pkg path or an http(s) link"})" };
		const std::vector<Json> packages = Json::parse(body)["packages"].items();
		std::lock_guard<std::mutex> lock(mutex_);
		asked_.push_back(packages.size());
		if(!packages.empty())
			items_.push_back({ packages.front().toString() });
		return { 200, R"({"status":"success","message":"Queued","already_queued":false})" };
	}

	void work()
	{
		for(size_t next = 0; !stopping_.load(); std::this_thread::sleep_for(std::chrono::milliseconds(10)))
		{
			const std::vector<Item> known = items();
			if(next >= known.size())
				continue;
			// Longer than the three answers the queue used to wait for.
			for(int64_t from = 0;; from += kPart)
			{
				HttpClient::FetchOptions part;
				part.headers = { "Range: bytes=" + std::to_string(from) + "-" + std::to_string(from + kPart - 1) };
				const HttpResponse got = HttpClient(4000).fetch(known[next].target, part);
				if(!got.transportOk || got.status != 206)
					break;
				std::this_thread::sleep_for(std::chrono::milliseconds(60));
				std::lock_guard<std::mutex> lock(mutex_);
				items_[next].read += static_cast<int64_t>(got.body.size());
			}
			while(hold.load() && !stopping_.load())
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			std::lock_guard<std::mutex> lock(mutex_);
			items_[next++].done = true;
		}
	}

	FakeInstallerServer server_;
	std::mutex mutex_;
	std::vector<Item> items_;
	std::vector<size_t> asked_;
	std::atomic<bool> stopping_ { false };
	std::thread worker_;
};

ORBISLINK_TEST(nexhen_gets_every_package_whole_one_at_a_time)
{
	FakeNexHen nexHen;
	CHECK(nexHen.start());
	RpiClient::Config config;
	config.host = "127.0.0.1";
	config.port = nexHen.port();
	config.timeoutMs = 3000;
	RpiClient client(config);
	CHECK(client.probe(nullptr));

	LocalHttpServer server;
	LocalHttpServer::Config serving;
	serving.bindAddress = "127.0.0.1";
	serving.port = 0;
	serving.autoSelectPort = false;
	CHECK(server.start(serving, nullptr));
	PkgOptions options;
	options.contentId = "UP0001-CUSA00000_00-ORBISLINKTEST001";
	options.sfoEntries = { { "CATEGORY", "gd" }, { "TITLE", "Jogo de Exemplo" }, { "TITLE_ID", "CUSA00000" },
		{ "APP_VER", "01.00" } };
	std::vector<uint8_t> bytes = buildPkg(options);
	bytes.resize(bytes.size() + 5 * FakeNexHen::kPart);
	const std::string game = writeTempFile("nexhen-game.pkg", bytes);
	options.contentFlags = 0x00100000;
	options.sfoEntries[0].second = "gp";
	bytes = buildPkg(options);
	bytes.resize(bytes.size() + 5 * FakeNexHen::kPart);
	const std::string update = writeTempFile("nexhen-update.pkg", bytes);
	const int64_t size = static_cast<int64_t>(bytes.size());

	InstallQueue::Dependencies deps;
	deps.httpServer = &server;
	deps.installer = &client;
	InstallQueue::Tuning tuning;
	tuning.progressPollMs = 20;
	tuning.stallTimeoutMs = 400;
	InstallQueue queue(deps, Settings(), tuning);
	queue.start();
	const auto until = [](const std::function<bool()> &reached) {
		for(int i = 0; i < 500 && !reached(); ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		return reached();
	};
	const auto finished = [&](const std::string &id) {
		QueueTask task;
		until([&]() { return queue.task(id, &task) && task.isTerminal(); });
		return task;
	};

	// One package: read whole, and only then is the card done.
	const QueueTask one = finished(queue.enqueueOne(game, TransferMode::DirectInstall));
	CHECK(one.state == TaskState::Completed);
	CHECK_EQ(one.message, std::string("Sent: the console finishes installing it (see its notifications)."));
	CHECK(until([&]() { return nexHen.items().size() == 1 && nexHen.items()[0].done; }));
	CHECK_EQ(nexHen.items()[0].read, size);

	// A game and its update: the update waits there while the game installs, longer
	// than the console may take to ask for a package. It is not said to be
	// installed, nor the firewall blamed, and nexHEN still finds it in its turn.
	nexHen.hold.store(true);
	const std::vector<std::string> ids = queue.enqueue({ update, game }, TransferMode::DirectInstall);
	CHECK_EQ(ids.size(), static_cast<size_t>(2));
	std::vector<QueueTask> cards;
	for(const std::string &id : ids)
		cards.push_back(finished(id));
	if(cards.at(0).category != PkgCategory::Game)
		std::swap(cards[0], cards[1]);
	CHECK(cards.at(0).state == TaskState::Completed);
	CHECK(cards.at(1).state == TaskState::Error);
	CHECK_EQ(cards.at(1).message.find("The console's installer took the package but has not asked"), static_cast<size_t>(0));
	CHECK_EQ(nexHen.items().at(2).read, static_cast<int64_t>(0));
	nexHen.hold.store(false);
	CHECK(until([&]() { return nexHen.items().at(2).done; }));
	CHECK_EQ(nexHen.items().at(1).read, size);
	CHECK_EQ(nexHen.items().at(2).read, size);
	// It reads one address of each request: each package has its own.
	CHECK(nexHen.asked() == std::vector<size_t>(3, 1));

	nexHen.refuse.store(true);
	const QueueTask refused = finished(queue.enqueueOne(game, TransferMode::DirectInstall));
	CHECK(refused.state == TaskState::Error);
	CHECK_EQ(refused.message, std::string("Expected an absolute .pkg path or an http(s) link"));

	queue.stop();
	server.stop();
	removeTempFile(game);
	removeTempFile(update);
}

TEST_MAIN()
