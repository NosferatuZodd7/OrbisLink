// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Checks the format of the Remote Package Installer API requests and replies
// without needing the console: the fake server answers exactly like the
// installer's server.c (including the hexadecimal numbers).

#include "orbislink/common/json.h"
#include "orbislink/installer/error_codes.h"
#include "orbislink/installer/rpi_client.h"
#include "orbislink/net/socket_compat.h"
#include "test_support.h"

#include <atomic>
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

namespace {

// Answers like nexHEN's package server (pkg_server.cpp): its page at "/",
// its queue at /state, 405 for any other GET, 404 "not found" for an unknown
// POST, and POST /api/install with {"target"} queues the install.
struct FakeNexHen
{
	std::mutex mutex;
	std::string state = "waiting";
	int64_t sent = 0;
	std::string message;
	std::string target;
	bool listsQueue = true;

	FakeInstallerServer::Handler handler()
	{
		return [this](const std::string &method, const std::string &path, const std::string &body) {
			std::lock_guard<std::mutex> lock(mutex);
			if(path == "/state" && listsQueue)
			{
				std::string items;
				if(!target.empty())
					items = R"({"id":1,"label":"game.pkg","target":")" + target + R"(","state":")" + state
						+ R"(","sent":)" + std::to_string(sent) + R"(,"size":100,"pct":0.5,"msg":")" + message + R"("})";
				return std::make_pair(200, R"({"deleteAfter":false,"items":[)" + items + "]}");
			}
			if(method != "POST")
				return std::make_pair(path == "/" ? 200 : 405, std::string(path == "/" ? "<html></html>"
																		: "This request must be a POST"));
			if(path == "/api/install")
			{
				const std::string wanted = Json::parse(body)["target"].toString();
				if(wanted.empty())
					return std::make_pair(400, std::string("missing target"));
				target = wanted;
				return std::make_pair(200,
					std::string(R"({"status":"success","message":"Queued","already_queued":false})"));
			}
			return std::make_pair(404, std::string("not found"));
		};
	}
};

} // namespace

ORBISLINK_TEST(nexhen_is_told_apart_and_installs_by_target)
{
	FakeNexHen nexHen;
	FakeInstallerServer server;
	server.setHandler(nexHen.handler());
	CHECK(server.start());

	RpiClient probing = makeClient(server.port());
	std::string detail;
	CHECK(probing.probe(&detail));
	CHECK(detail.find("nexHEN") != std::string::npos);
	CHECK_EQ(probing.kindName(), std::string("nexhen"));

	RpiClient client = makeClient(server.port());
	InstallTaskHandle handle;
	const InstallerResult started = client.installDirect({ "http://192.0.2.10:8765/f/abc/game.pkg" }, &handle);
	CHECK(started.ok);
	CHECK_EQ(handle.taskId, -1);
	CHECK_EQ(client.kindName(), std::string("nexhen"));
	CHECK_EQ(server.lastPath(), std::string("/api/install"));
	CHECK_EQ(Json::parse(server.lastBody())["target"].toString(), std::string("http://192.0.2.10:8765/f/abc/game.pkg"));
	CHECK(client.followsTasks());

	// Followed through /state, by its target.
	{
		std::lock_guard<std::mutex> lock(nexHen.mutex);
		nexHen.state = "uploading";
		nexHen.sent = 40;
	}
	TaskProgress progress;
	CHECK(client.taskProgress(-1, &progress).ok);
	CHECK_EQ(progress.transferredTotal, static_cast<int64_t>(40));
	CHECK_EQ(progress.lengthTotal, static_cast<int64_t>(100));
	CHECK(!progress.finished());
	{
		std::lock_guard<std::mutex> lock(nexHen.mutex);
		nexHen.state = "done";
	}
	progress = TaskProgress();
	CHECK(client.taskProgress(-1, &progress).ok);
	CHECK(progress.finished());
	CHECK(progress.errorText.empty());
	{
		std::lock_guard<std::mutex> lock(nexHen.mutex);
		nexHen.state = "error";
		nexHen.message = "install failed 0x80990085";
	}
	progress = TaskProgress();
	CHECK(client.taskProgress(-1, &progress).ok);
	CHECK(progress.errorText.find("install failed 0x80990085") != std::string::npos);

	// The Remote Package Installer's own calls: said plainly, not a parse error.
	const InstallerResult exists = client.isExists("CUSA12345", nullptr, nullptr);
	CHECK(!exists.ok);
	CHECK(exists.message.find("nexHEN does not offer the Remote Package Installer API") != std::string::npos);
	server.stop();
}

ORBISLINK_TEST(nexhen_refusals_are_its_own_words)
{
	FakeNexHen nexHen;
	FakeInstallerServer server;
	server.setHandler(nexHen.handler());
	CHECK(server.start());
	RpiClient client = makeClient(server.port());
	InstallTaskHandle handle;
	const InstallerResult refused = client.installDirect({ "" }, &handle);
	CHECK(!refused.ok);
	CHECK(refused.message.find("nexHEN refused the install: missing target") == 0);
	server.stop();
}

ORBISLINK_TEST(a_reply_that_is_not_the_api_is_explained_not_parsed)
{
	// The A5 report: a payload whose installer answers 405/404 in plain text
	// gave "Unexpected response from the remote installer (invalid literal
	// (position 0))". Without nexHEN's queue it is not told apart, and the
	// message says what to do instead.
	FakeNexHen other;
	other.listsQueue = false;
	FakeInstallerServer server;
	server.setHandler(other.handler());
	CHECK(server.start());
	RpiClient client = makeClient(server.port());
	CHECK_EQ(client.kindName(), std::string());
	bool exists = true;
	const InstallerResult result = client.isExists("CUSA12345", &exists, nullptr);
	CHECK(!result.ok);
	CHECK(result.message.find("invalid literal") == std::string::npos);
	CHECK(result.message.find("does not offer the Remote Package Installer API") != std::string::npos);
	CHECK(result.message.find("(HTTP 404)") != std::string::npos);
	TaskProgress progress;
	const InstallerResult polled = client.taskProgress(3, &progress);
	CHECK(!polled.ok);
	CHECK(polled.message.find("position 0") == std::string::npos);
	server.stop();
}

TEST_MAIN()
