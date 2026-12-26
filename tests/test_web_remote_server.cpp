// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/json.h"
#include "orbislink/common/util.h"
#include "orbislink/http/web_remote_server.h"
#include "orbislink/library/shared_folders.h"
#include "orbislink/settings/settings_store.h"
#include "orbislink/update/sha256.h"
#include "raw_http.h"
#include "test_support.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace orbislink;
using namespace orbislink::test;
namespace fs = std::filesystem;

namespace {

// A connection from another loopback address (127.0.0.2…), to stand for a
// second device. Invalid where the system does not route the whole of
// 127/8 to itself (macOS by default): the tests then skip that part.
socket_t connectFrom(uint16_t port, const std::string &source)
{
	initSocketsOnce();
	socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
	if(sock == ORBISLINK_INVALID_SOCKET)
		return sock;
	struct sockaddr_in local {};
	local.sin_family = AF_INET;
	inet_pton(AF_INET, source.c_str(), &local.sin_addr);
	struct sockaddr_in addr {};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(port);
	inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
	if(bind(sock, reinterpret_cast<struct sockaddr *>(&local), sizeof(local)) != 0
		|| connect(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0)
	{
		closeSocketHandle(sock);
		return ORBISLINK_INVALID_SOCKET;
	}
	setReceiveTimeout(sock, 10000);
	return sock;
}

// Sends `size` bytes of body and stops at the first that is not taken; how
// many were.
int64_t sendBody(socket_t sock, int64_t size)
{
#ifdef MSG_NOSIGNAL
	const int flags = MSG_NOSIGNAL;
#else
	const int flags = 0;
#endif
	const std::string piece(256 * 1024, 'b');
	int64_t sent = 0;
	while(sent < size)
	{
		const int n = static_cast<int>(send(sock, piece.data(),
			static_cast<int>(std::min<int64_t>(size - sent, static_cast<int64_t>(piece.size()))), flags));
		if(n <= 0)
			break;
		sent += n;
	}
	return sent;
}

// Sends a byte every `intervalMs` until the server answers (or `limitMs`
// passes), as a client holding a connection open on purpose would. Never
// sends after the answer has come.
RawResponse trickle(socket_t sock, int intervalMs, int limitMs)
{
	const auto started = std::chrono::steady_clock::now();
	setReceiveTimeout(sock, intervalMs);
	while(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(limitMs))
	{
		char peek = 0;
		const int seen = static_cast<int>(recv(sock, &peek, 1, MSG_PEEK));
		if(seen >= 0)
			break; // an answer, or closed
		if(!sendRaw(sock, "x"))
			break;
	}
	setReceiveTimeout(sock, 10000);
	return readResponse(sock);
}

int64_t millisSince(std::chrono::steady_clock::time_point started)
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
}

std::string testDirectory(const std::string &name)
{
	const fs::path path = fs::temp_directory_path() / ("orbislink-web-test-" + name + "-" + randomToken(4));
	fs::remove_all(path);
	return path.u8string();
}

struct Fixture
{
	WebRemoteServer server;
	std::string incoming;
	std::string cookie;
	std::string csrf;
	std::mutex lock;
	std::vector<std::string> actions;
	std::vector<std::string> sent;

	explicit Fixture(const std::string &name, WebRemoteServer::Config config = WebRemoteServer::Config())
	{
		incoming = testDirectory(name);
		config.bindAddress = "127.0.0.1";
		config.port = 0;
		config.autoSelectPort = false;
		config.incomingDirectory = incoming;
		if(config.lockoutMs == WebRemoteServer::Config().lockoutMs)
			config.lockoutMs = 200;
		if(config.keepFreeBytes == WebRemoteServer::Config().keepFreeBytes)
			config.keepFreeBytes = 0;
		WebRemoteServer::Backend backend;
		backend.state = []() {
			Json value = Json::makeObject();
			value.set("consoleName", Json::fromString("Test PS4"));
			return value;
		};
		backend.queueAction = [this](const std::string &action, const std::vector<std::string> &ids,
								  const std::string &console, std::string *) {
			std::lock_guard<std::mutex> guard(lock);
			std::string text = (console.empty() ? "" : console + " ") + action + ":";
			for(const std::string &id : ids)
				text += (text.back() == ':' ? "" : ",") + id;
			actions.push_back(text);
			return true;
		};
		backend.send = [this](const std::string &console, const std::vector<std::string> &paths, bool install,
						   const std::string &directory) {
			using Answer = WebRemoteServer::LibraryAnswer;
			return Answer { Answer::Result::Accepted, "", "", -1, [=]() {
				std::lock_guard<std::mutex> guard(lock);
				for(const std::string &path : paths)
					sent.push_back(console + (install ? " install:" : " ftp:") + directory + ":" + path);
			} };
		};
		server.setBackend(backend);
		server.setAssets({ { "/", { "text/html; charset=utf-8", "<!doctype html><title>t</title>" } } });
		std::string error;
		if(!server.start(config, &error))
			throw std::runtime_error("server did not start: " + error);
	}
	~Fixture()
	{
		server.stop();
		std::error_code ec;
		fs::remove_all(fs::u8path(incoming), ec);
	}

	std::string host() const { return "127.0.0.1:" + std::to_string(server.port()); }

	std::string request(const std::string &method, const std::string &target, const std::string &headers,
		const std::string &body = std::string(), bool withLength = true) const
	{
		std::string text = method + " " + target + " HTTP/1.1\r\nHost: " + host() + "\r\n" + headers;
		if(withLength && (method == "POST" || !body.empty()))
			text += "Content-Length: " + std::to_string(body.size()) + "\r\n";
		return text + "Connection: close\r\n\r\n" + body;
	}

	RawResponse login(const std::string &code)
	{
		return rawRequest(server.port(),
			request("POST", "/api/login", "Content-Type: application/json\r\nX-OrbisLink-Request: 1\r\n",
				"{\"code\":\"" + code + "\"}"));
	}

	// The same from another loopback address; status 0 when that address
	// cannot be used here.
	RawResponse loginFrom(const std::string &source, const std::string &code)
	{
		socket_t sock = connectFrom(server.port(), source);
		if(sock == ORBISLINK_INVALID_SOCKET)
			return RawResponse();
		sendRaw(sock, request("POST", "/api/login", "Content-Type: application/json\r\nX-OrbisLink-Request: 1\r\n",
						  "{\"code\":\"" + code + "\"}"));
		RawResponse response = readResponse(sock);
		closeSocketHandle(sock);
		return response;
	}

	void pair()
	{
		const RawResponse response = login(server.pairingCode());
		if(response.status != 200)
			throw std::runtime_error("pairing failed: " + std::to_string(response.status));
		const std::string setCookie = response.header("Set-Cookie");
		cookie = setCookie.substr(0, setCookie.find(';'));
		csrf = response.json()["csrf"].toString();
	}

	std::string authHeaders() const
	{
		return "Cookie: " + cookie + "\r\nX-OrbisLink-CSRF: " + csrf + "\r\n";
	}

	RawResponse getState() const
	{
		return rawRequest(server.port(), request("GET", "/api/state", "Cookie: " + cookie + "\r\n"));
	}

	RawResponse post(const std::string &path, const std::string &json) const
	{
		return rawRequest(server.port(),
			request("POST", path, authHeaders() + "Content-Type: application/json\r\n", json));
	}

	RawResponse upload(const std::string &path, const std::string &data, const std::string &batch = std::string(),
		bool hash = false) const
	{
		std::string target = "/api/upload?path=" + urlEncodePath(path);
		if(!batch.empty())
			target += "&batch=" + batch;
		if(hash)
			target += "&sha256=1";
		return rawRequest(server.port(),
			request("POST", target, authHeaders() + "Content-Type: application/octet-stream\r\n", data));
	}

	std::vector<std::string> filesOnDisk() const
	{
		std::vector<std::string> files;
		std::error_code ec;
		for(const auto &entry : fs::recursive_directory_iterator(fs::u8path(incoming), ec))
			if(entry.is_regular_file())
				files.push_back(fs::relative(entry.path(), fs::u8path(incoming)).generic_u8string());
		std::sort(files.begin(), files.end());
		return files;
	}
};

std::string readFile(const std::string &path)
{
	std::ifstream in(fs::u8path(path), std::ios::binary);
	std::ostringstream os;
	os << in.rdbuf();
	return os.str();
}

} // namespace

ORBISLINK_TEST(off_by_default_and_never_every_interface)
{
	// The setting starts off: nothing listens until it is turned on.
	CHECK(!Settings().webRemoteEnabled);
	CHECK_EQ(Settings().webRemotePort, 8800);

	WebRemoteServer server;
	WebRemoteServer::Config config;
	config.port = 0;
	config.autoSelectPort = false;
	config.bindAddress = "0.0.0.0";
	CHECK(!server.start(config));
	config.bindAddress = "8.8.8.8"; // not a local network address
	CHECK(!server.start(config));
	CHECK(!server.running());
}

ORBISLINK_TEST(lan_filter_accepts_only_local_networks)
{
	CHECK(WebRemoteServer::isLanClient("10.0.0.20"));
	CHECK(WebRemoteServer::isLanClient("10.0.0.5"));
	CHECK(WebRemoteServer::isLanClient("172.16.0.1"));
	CHECK(WebRemoteServer::isLanClient("172.31.255.254"));
	CHECK(WebRemoteServer::isLanClient("169.254.10.10"));
	CHECK(WebRemoteServer::isLanClient("127.0.0.1"));
	CHECK(!WebRemoteServer::isLanClient("172.32.0.1"));
	CHECK(!WebRemoteServer::isLanClient("172.15.255.255"));
	CHECK(!WebRemoteServer::isLanClient("100.64.0.1")); // carrier NAT
	CHECK(!WebRemoteServer::isLanClient("8.8.8.8"));
	CHECK(!WebRemoteServer::isLanClient("192.169.0.1"));
	CHECK(!WebRemoteServer::isLanClient("0.0.0.0"));
	CHECK(!WebRemoteServer::isLanClient("255.255.255.255"));
	CHECK(!WebRemoteServer::isLanClient("224.0.0.1"));
	CHECK(!WebRemoteServer::isLanClient("169.254.0.1"));
	CHECK(!WebRemoteServer::isLanClient("::1"));
	CHECK(!WebRemoteServer::isLanClient("not an ip"));
}

ORBISLINK_TEST(host_header_must_name_this_server)
{
	CHECK(WebRemoteServer::hostMatches("192.0.2.10:8800", "192.0.2.10", 8800));
	CHECK(!WebRemoteServer::hostMatches("192.0.2.10:8801", "192.0.2.10", 8800));
	CHECK(!WebRemoteServer::hostMatches("192.0.2.10", "192.0.2.10", 8800));
	CHECK(!WebRemoteServer::hostMatches("attacker.example:8800", "192.0.2.10", 8800));
	CHECK(!WebRemoteServer::hostMatches("localhost:8800", "192.0.2.10", 8800));
	CHECK(WebRemoteServer::hostMatches("localhost:8800", "127.0.0.1", 8800));
	CHECK(!WebRemoteServer::hostMatches("", "192.0.2.10", 8800));
	CHECK(!WebRemoteServer::hostMatches("[::1]:8800", "192.0.2.10", 8800));

	Fixture fixture("host");
	fixture.pair();
	// DNS rebinding: the right address, under another name.
	RawResponse response = rawRequest(fixture.server.port(),
		"GET /api/state HTTP/1.1\r\nHost: rebind.example:" + std::to_string(fixture.server.port())
			+ "\r\nCookie: " + fixture.cookie + "\r\n\r\n");
	CHECK_EQ(response.status, 421);
	response = rawRequest(fixture.server.port(), "GET / HTTP/1.1\r\nConnection: close\r\n\r\n");
	CHECK_EQ(response.status, 421);
	CHECK_EQ(fixture.getState().status, 200);
}

ORBISLINK_TEST(pairing_gives_an_httponly_strict_session)
{
	Fixture fixture("pairing");
	const std::string code = fixture.server.pairingCode();
	CHECK_EQ(code.size(), size_t(6));
	for(char c : code)
		CHECK(c >= '0' && c <= '9');

	// The page itself is public (it holds no data); its data is not.
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.request("GET", "/", "")).status, 200);
	CHECK_EQ(fixture.getState().status, 401);
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.request("GET", "/api/session", "")).status, 401);

	const RawResponse response = fixture.login(code);
	CHECK_EQ(response.status, 200);
	const std::string setCookie = response.header("Set-Cookie");
	CHECK(setCookie.find("HttpOnly") != std::string::npos);
	CHECK(setCookie.find("SameSite=Strict") != std::string::npos);
	CHECK(setCookie.find("Max-Age=") != std::string::npos);
	const std::string token = setCookie.substr(setCookie.find('=') + 1, setCookie.find(';') - setCookie.find('=') - 1);
	CHECK_EQ(token.size(), size_t(64)); // 256 bits in hex
	CHECK_EQ(response.json()["csrf"].toString().size(), size_t(64));
	CHECK(response.header("Cache-Control") == "no-store");
	CHECK(response.header("Content-Security-Policy").find("frame-ancestors 'none'") != std::string::npos);

	fixture.cookie = setCookie.substr(0, setCookie.find(';'));
	fixture.csrf = response.json()["csrf"].toString();
	RawResponse state = fixture.getState();
	CHECK_EQ(state.status, 200);
	CHECK_EQ(state.json()["app"]["consoleName"].toString(), std::string("Test PS4"));
	CHECK_EQ(fixture.server.sessionCount(), 1);

	// A made-up token of the right shape is not a session.
	RawResponse forged = rawRequest(fixture.server.port(),
		fixture.request("GET", "/api/state", "Cookie: orbislink_session=" + std::string(64, 'a') + "\r\n"));
	CHECK_EQ(forged.status, 401);

	// "Disconnect devices" on the PC.
	fixture.server.revokeAllSessions();
	CHECK_EQ(fixture.getState().status, 401);
	CHECK_EQ(fixture.server.sessionCount(), 0);

	// Rotating the code: the old one no longer pairs.
	const std::string old = fixture.server.pairingCode();
	std::string fresh = fixture.server.rotatePairingCode();
	while(fresh == old)
		fresh = fixture.server.rotatePairingCode();
	CHECK_EQ(fixture.login(old).status, 401);
	CHECK_EQ(fixture.login(fresh).status, 200);
}

ORBISLINK_TEST(sessions_expire)
{
	WebRemoteServer::Config config;
	config.sessionLifetimeSeconds = 1;
	Fixture fixture("expiry", config);
	fixture.pair();
	CHECK_EQ(fixture.getState().status, 200);
	std::this_thread::sleep_for(std::chrono::milliseconds(1200));
	CHECK_EQ(fixture.getState().status, 401);
}

ORBISLINK_TEST(login_is_strict_about_its_request)
{
	Fixture fixture("loginstrict");
	const std::string body = "{\"code\":\"" + fixture.server.pairingCode() + "\"}";
	// Without the page's header: a plain cross-site form cannot add it.
	CHECK_EQ(rawRequest(fixture.server.port(),
				 fixture.request("POST", "/api/login", "Content-Type: application/json\r\n", body))
				 .status,
		403);
	// A form's content type.
	CHECK_EQ(rawRequest(fixture.server.port(),
				 fixture.request("POST", "/api/login",
					 "Content-Type: application/x-www-form-urlencoded\r\nX-OrbisLink-Request: 1\r\n", body))
				 .status,
		415);
	// From another origin.
	CHECK_EQ(rawRequest(fixture.server.port(),
				 fixture.request("POST", "/api/login",
					 "Origin: http://evil.example\r\nContent-Type: application/json\r\nX-OrbisLink-Request: 1\r\n",
					 body))
				 .status,
		403);
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.request("GET", "/api/login", "")).status, 405);
	CHECK_EQ(fixture.server.sessionCount(), 0);
}

ORBISLINK_TEST(wrong_codes_lock_the_pairing)
{
	Fixture fixture("lockout");
	const std::string code = fixture.server.pairingCode();
	const std::string wrong = code == "000000" ? "111111" : "000000";
	// Refused for `ms` from the wrong code that locked it, sent after `since`;
	// a machine too busy to ask within that time proves nothing.
	auto since = std::chrono::steady_clock::now();
	const auto refusedFor = [&](int ms) {
		const int status = fixture.login(code).status;
		CHECK(status == 429 || (status == 200 && millisSince(since) >= ms));
	};
	for(int i = 0; i < 4; ++i)
	{
		const RawResponse response = fixture.login(wrong);
		CHECK_EQ(response.status, 401);
		CHECK_EQ(response.json()["attemptsLeft"].toInt(), int64_t(4 - i));
	}
	since = std::chrono::steady_clock::now();
	RawResponse locked = fixture.login(wrong);
	CHECK_EQ(locked.status, 429);
	CHECK(!locked.header("Retry-After").empty());
	// While locked, even the right code is refused.
	refusedFor(200);
	std::this_thread::sleep_for(std::chrono::milliseconds(250));
	CHECK_EQ(fixture.login(code).status, 200);

	// A success resets it; a second run of wrong codes locks again.
	since = std::chrono::steady_clock::now();
	for(int i = 0; i < 5; ++i)
		fixture.login(wrong);
	refusedFor(200);
	std::this_thread::sleep_for(std::chrono::milliseconds(250));
	CHECK_EQ(fixture.login(code).status, 200);
	// Without a success in between, each lockout lasts twice as long.
	for(int i = 0; i < 5; ++i)
		fixture.login(wrong);
	std::this_thread::sleep_for(std::chrono::milliseconds(250));
	since = std::chrono::steady_clock::now();
	for(int i = 0; i < 5; ++i)
		fixture.login(wrong);
	std::this_thread::sleep_for(std::chrono::milliseconds(250));
	refusedFor(400); // twice as long this time
	std::this_thread::sleep_for(std::chrono::milliseconds(250));
	CHECK_EQ(fixture.login(code).status, 200);
}

ORBISLINK_TEST(changes_need_post_csrf_and_json)
{
	Fixture fixture("csrf");
	fixture.pair();
	const std::string json = "{\"action\":\"cancel\",\"id\":\"task-1\"}";
	const uint16_t port = fixture.server.port();
	// No CSRF token, a wrong one, a cookie only.
	CHECK_EQ(rawRequest(port, fixture.request("POST", "/api/queue",
								   "Cookie: " + fixture.cookie + "\r\nContent-Type: application/json\r\n", json))
				 .status,
		403);
	CHECK_EQ(rawRequest(port, fixture.request("POST", "/api/queue",
								   "Cookie: " + fixture.cookie + "\r\nX-OrbisLink-CSRF: " + std::string(64, '0')
									   + "\r\nContent-Type: application/json\r\n",
								   json))
				 .status,
		403);
	// The right token without a session is still nothing.
	CHECK_EQ(rawRequest(port, fixture.request("POST", "/api/queue",
								   "X-OrbisLink-CSRF: " + fixture.csrf + "\r\nContent-Type: application/json\r\n", json))
				 .status,
		401);
	// GET on a change.
	CHECK_EQ(rawRequest(port, fixture.request("GET", "/api/queue", fixture.authHeaders())).status, 405);
	// A form's content type.
	CHECK_EQ(rawRequest(port, fixture.request("POST", "/api/queue", fixture.authHeaders() + "Content-Type: text/plain\r\n",
								   json))
				 .status,
		415);
	// Another origin with everything else right.
	CHECK_EQ(rawRequest(port, fixture.request("POST", "/api/queue",
								   fixture.authHeaders() + "Origin: http://evil.example\r\nContent-Type: application/json\r\n",
								   json))
				 .status,
		403);
	CHECK_EQ(rawRequest(port, fixture.request("POST", "/api/queue",
								   fixture.authHeaders() + "Sec-Fetch-Site: cross-site\r\nContent-Type: application/json\r\n",
								   json))
				 .status,
		403);
	CHECK(fixture.actions.empty());

	// Done right.
	RawResponse ok = rawRequest(port, fixture.request("POST", "/api/queue",
										  fixture.authHeaders() + "Origin: http://" + fixture.host()
											  + "\r\nContent-Type: application/json; charset=utf-8\r\n",
										  json));
	CHECK_EQ(ok.status, 202);
	CHECK_EQ(fixture.actions.size(), size_t(1));
	CHECK_EQ(fixture.actions[0], std::string("cancel:task-1"));
	CHECK_EQ(fixture.post("/api/queue", R"({"action":"clear","ids":["t1"]})").status, 202); // all that ended: none is named
	CHECK_EQ(fixture.actions.back(), std::string("clear:"));
	CHECK_EQ(fixture.post("/api/queue", "{\"action\":\"pause\"}").status, 202);
	// Only the queue's own actions; nothing of the admin's.
	CHECK_EQ(fixture.post("/api/queue", "{\"action\":\"delete\",\"id\":\"x\"}").status, 400);
	// Those of a game together, each one asked for; none, or one that is no identifier, and nothing is.
	CHECK_EQ(fixture.post("/api/queue", "{\"action\":\"cancel\",\"ids\":[\"t1\",\"t2\"]}").status, 202);
	CHECK_EQ(fixture.actions.back(), std::string("cancel:t1,t2"));
	CHECK_EQ(fixture.post("/api/queue", "{\"action\":\"cancel\",\"ids\":[]}").status, 400);
	CHECK_EQ(fixture.post("/api/queue", "{\"action\":\"cancel\",\"ids\":[\"t1\",7]}").status, 400);
	CHECK_EQ(fixture.post("/api/queue", "{\"action\":\"cancel\",\"ids\":[\"t1\",\"../x\"]}").status, 400);
	CHECK_EQ(fixture.post("/api/queue", "{\"action\":\"cancel\",\"id\":\"../x\"}").status, 400);
	CHECK_EQ(fixture.post("/api/queue", "not json").status, 400);
	CHECK_EQ(fixture.post("/api/settings", "{}").status, 404);
	CHECK_EQ(fixture.post("/api/payload", "{}").status, 404);
}

ORBISLINK_TEST(traversal_names_are_refused)
{
	std::vector<std::string> parts;
	const char *bad[] = { "", "../x.pkg", "a/../../x", "..", "./x", "/etc/passwd", "C:/Windows/x", "C:x", "a\\b.pkg",
		"..\\x", "a//b", "a/", "x\x01y", "a/./b", "...", "a/ . /b" };
	for(const char *name : bad)
	{
		if(WebRemoteServer::sanitizeRelativePath(name, &parts))
			orbislink_test::failCheck(std::string("refused: ") + name, __FILE__, __LINE__, "");
	}
	CHECK(!WebRemoteServer::sanitizeRelativePath(std::string("a\0b", 3), &parts));
	CHECK(!WebRemoteServer::sanitizeRelativePath(std::string(300, 'a'), &parts));

	CHECK(WebRemoteServer::sanitizeRelativePath("Game/sub dir/x.pkg", &parts));
	CHECK_EQ(parts.size(), size_t(3));
	CHECK_EQ(parts[1], std::string("sub dir"));
	CHECK(WebRemoteServer::sanitizeRelativePath("what?.pkg", &parts));
	CHECK_EQ(parts[0], std::string("what_.pkg"));
	CHECK(WebRemoteServer::sanitizeRelativePath("CON.txt", &parts));
	CHECK_EQ(parts[0], std::string("_CON.txt"));
	CHECK(WebRemoteServer::sanitizeRelativePath("name. ", &parts));
	CHECK_EQ(parts[0], std::string("name"));
	CHECK(WebRemoteServer::sanitizeRelativePath("Jogo \xC3\xA9.pkg", &parts)); // UTF-8 stays

	// And over the wire, encoded every way a client might try.
	Fixture fixture("traversal");
	fixture.pair();
	const char *wire[] = { "..%2Fescape.pkg", "%2E%2E/escape.pkg", "%2Fetc%2Fescape", "a%5C..%5Cescape.pkg",
		"C%3A%5Cescape.pkg", "x%00.pkg", "" };
	for(const char *name : wire)
	{
		const RawResponse response = rawRequest(fixture.server.port(),
			fixture.request("POST", std::string("/api/upload?path=") + name,
				fixture.authHeaders() + "Content-Type: application/octet-stream\r\n", "data"));
		if(response.status != 400)
			orbislink_test::failCheck(std::string("400 for ") + name, __FILE__, __LINE__,
				"got " + std::to_string(response.status));
	}
	CHECK(fixture.filesOnDisk().empty());
	CHECK(!fs::exists(fs::u8path(fixture.incoming).parent_path() / "escape.pkg"));
}

ORBISLINK_TEST(upload_size_limits)
{
	WebRemoteServer::Config config;
	config.maxUploadBytes = 1000;
	Fixture fixture("limits", config);
	fixture.pair();
	const uint16_t port = fixture.server.port();
	// Exactly the limit goes in.
	CHECK_EQ(fixture.upload("ok.bin", std::string(1000, 'x')).status, 201);
	// Over it: refused from the Content-Length, before the body is read
	// (the client here never even sends it).
	socket_t sock = connectTo(port);
	sendRaw(sock, "POST /api/upload?path=big.bin HTTP/1.1\r\nHost: " + fixture.host() + "\r\n" + fixture.authHeaders()
			+ "Content-Type: application/octet-stream\r\nContent-Length: 5000000000\r\n\r\n");
	const RawResponse big = readResponse(sock);
	closeSocketHandle(sock);
	CHECK_EQ(big.status, 413);
	// No length, a chunked body, a bad length, the wrong type.
	CHECK_EQ(rawRequest(port, fixture.request("POST", "/api/upload?path=a.bin",
								   fixture.authHeaders() + "Content-Type: application/octet-stream\r\n", "", false))
				 .status,
		411);
	CHECK_EQ(rawRequest(port, fixture.request("POST", "/api/upload?path=a.bin",
								   fixture.authHeaders()
									   + "Content-Type: application/octet-stream\r\nTransfer-Encoding: chunked\r\n",
								   "4\r\nabcd\r\n0\r\n\r\n", false))
				 .status,
		501);
	CHECK_EQ(rawRequest(port, fixture.request("POST", "/api/upload?path=a.bin",
								   fixture.authHeaders()
									   + "Content-Type: application/octet-stream\r\nContent-Length: 12abc\r\n",
								   "", false))
				 .status,
		400);
	CHECK_EQ(rawRequest(port, fixture.request("POST", "/api/upload?path=a.bin",
								   fixture.authHeaders() + "Content-Type: multipart/form-data\r\n", "abc"))
				 .status,
		415);
	// Bytes after the Content-Length are not part of the file.
	const RawResponse extra = rawRequest(port, fixture.request("POST", "/api/upload?path=extra.bin",
												   fixture.authHeaders() + "Content-Type: application/octet-stream\r\n"
													   + "Content-Length: 10\r\n",
												   std::string(2000, 'y'), false));
	CHECK_EQ(extra.status, 201);
	CHECK_EQ(fs::file_size(fs::u8path(fixture.incoming) / "extra.bin"), uintmax_t(10));
	const std::vector<std::string> files = fixture.filesOnDisk();
	CHECK_EQ(files.size(), size_t(2));
}

ORBISLINK_TEST(upload_checks_free_space)
{
	WebRemoteServer::Config config;
	config.keepFreeBytes = int64_t(1) << 60; // more than any disk has
	Fixture fixture("space", config);
	fixture.pair();
	CHECK_EQ(fixture.upload("a.bin", "abc").status, 507);
	CHECK(fixture.filesOnDisk().empty());
}

ORBISLINK_TEST(uploads_never_overwrite)
{
	Fixture fixture("overwrite");
	fixture.pair();
	CHECK_EQ(fixture.upload("game.pkg", "first").status, 201);
	const RawResponse second = fixture.upload("game.pkg", "second");
	CHECK_EQ(second.status, 201);
	CHECK_EQ(second.json()["name"].toString(), std::string("game (2).pkg"));
	CHECK(second.json()["renamed"].toBool());
	CHECK_EQ(readFile(fixture.incoming + "/game.pkg"), std::string("first"));
	CHECK_EQ(readFile(fixture.incoming + "/game (2).pkg"), std::string("second"));
	// A file already there from before (not from this server) is not replaced.
	{
		std::ofstream out(fs::u8path(fixture.incoming) / "mine.txt", std::ios::binary);
		out << "keep";
	}
	CHECK_EQ(fixture.upload("mine.txt", "new").json()["name"].toString(), std::string("mine (2).txt"));
	CHECK_EQ(readFile(fixture.incoming + "/mine.txt"), std::string("keep"));
}

ORBISLINK_TEST(streamed_upload_arrives_whole)
{
	Fixture fixture("stream");
	fixture.pair();
	// 6 MB of noise, sent in uneven pieces with pauses, as a phone would.
	std::string data(6 * 1024 * 1024 + 123, '\0');
	std::mt19937 random(42);
	for(char &c : data)
		c = static_cast<char>(random() & 0xFF);
	const std::string expected = sha256Hex(data);

	socket_t sock = connectTo(fixture.server.port());
	CHECK(sendRaw(sock, "POST /api/upload?path=" + urlEncodePath("Big Game.pkg") + "&sha256=1 HTTP/1.1\r\nHost: "
			+ fixture.host() + "\r\n" + fixture.authHeaders() + "Content-Type: application/octet-stream\r\nContent-Length: "
			+ std::to_string(data.size()) + "\r\n\r\n"));
	size_t offset = 0;
	size_t piece = 1000;
	while(offset < data.size())
	{
		const size_t size = std::min(piece, data.size() - offset);
		CHECK(sendRaw(sock, data.substr(offset, size)));
		offset += size;
		piece = piece * 3 % 700001 + 4096;
		if(offset % 7 == 0)
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	const RawResponse response = readResponse(sock);
	closeSocketHandle(sock);
	CHECK_EQ(response.status, 201);
	CHECK_EQ(response.json()["sha256"].toString(), expected);
	CHECK_EQ(response.json()["bytes"].toInt(), static_cast<int64_t>(data.size()));
	CHECK_EQ(sha256File(fixture.incoming + "/Big Game.pkg"), expected);
	// No temporary file left behind.
	const std::vector<std::string> files = fixture.filesOnDisk();
	CHECK_EQ(files.size(), size_t(1));
	CHECK_EQ(files[0], std::string("Big Game.pkg"));

	// Listed for sending, as a package.
	const Json state = fixture.getState().json();
	CHECK_EQ(state["uploads"].size(), size_t(1));
	CHECK(state["uploads"].at(0)["hasPkg"].toBool());
	CHECK(state["uploads"].at(0)["path"].isNull()); // the PC's paths stay on the PC
}

ORBISLINK_TEST(cut_upload_leaves_nothing)
{
	WebRemoteServer::Config config;
	config.bodyIdleTimeoutMs = 300;
	Fixture fixture("cut", config);
	fixture.pair();
	// Stalls half way: answered 408, the partial file removed.
	socket_t sock = connectTo(fixture.server.port());
	sendRaw(sock, "POST /api/upload?path=half.bin HTTP/1.1\r\nHost: " + fixture.host() + "\r\n" + fixture.authHeaders()
			+ "Content-Type: application/octet-stream\r\nContent-Length: 1000\r\n\r\n" + std::string(500, 'z'));
	const RawResponse stalled = readResponse(sock);
	closeSocketHandle(sock);
	CHECK_EQ(stalled.status, 408);
	// Goes away half way.
	sock = connectTo(fixture.server.port());
	sendRaw(sock, "POST /api/upload?path=gone.bin HTTP/1.1\r\nHost: " + fixture.host() + "\r\n" + fixture.authHeaders()
			+ "Content-Type: application/octet-stream\r\nContent-Length: 1000\r\n\r\n" + std::string(500, 'z'));
	closeSocketHandle(sock);
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	CHECK(fixture.filesOnDisk().empty());
}

ORBISLINK_TEST(folder_upload_keeps_its_tree)
{
	Fixture fixture("folder");
	fixture.pair();
	CHECK_EQ(fixture.upload("Homebrew/eboot.bin", "e", "batch1").status, 201);
	CHECK_EQ(fixture.upload("Homebrew/sce_sys/param.sfo", "p", "batch1").status, 201);
	CHECK_EQ(fixture.upload("Homebrew/app.pkg", "k", "batch1").status, 201);
	// The same folder again, another time: another folder, not a merge.
	CHECK_EQ(fixture.upload("Homebrew/eboot.bin", "e2", "batch2").status, 201);
	const std::vector<std::string> files = fixture.filesOnDisk();
	CHECK_EQ(files.size(), size_t(4));
	CHECK_EQ(files[0], std::string("Homebrew (2)/eboot.bin"));
	CHECK_EQ(files[1], std::string("Homebrew/app.pkg"));
	CHECK_EQ(files[3], std::string("Homebrew/sce_sys/param.sfo"));

	const Json state = fixture.getState().json();
	CHECK_EQ(state["uploads"].size(), size_t(2));
	const Json first = state["uploads"].at(1);
	CHECK(first["folder"].toBool());
	CHECK_EQ(first["name"].toString(), std::string("Homebrew"));
	CHECK_EQ(first["files"].toInt(), int64_t(3));
	CHECK(first["hasPkg"].toBool());
	CHECK(!state["uploads"].at(0)["hasPkg"].toBool());

	// Sent on with the app's flows: by id, never by a path from the phone.
	const std::string id = first["id"].toString();
	const std::string other = state["uploads"].at(0)["id"].toString();
	CHECK_EQ(fixture.post("/api/send", "{\"console\":\"3f9a1c07\",\"ids\":[\"" + id + "\"],\"target\":\"ftp\",\"directory\":\"/data/homebrew/\"}")
				 .status,
		202);
	CHECK_EQ(fixture.post("/api/send", "{\"console\":\"3f9a1c07\",\"ids\":[\"" + id + "\"],\"target\":\"install\"}").status, 202);
	CHECK_EQ(fixture.post("/api/send", "{\"console\":\"3f9a1c07\",\"ids\":[\"" + other + "\"],\"target\":\"install\"}").status, 400);
	CHECK_EQ(fixture.post("/api/send", "{\"console\":\"3f9a1c07\",\"ids\":[\"" + id + "\"],\"target\":\"ftp\",\"directory\":\"/data/../etc\"}")
				 .status,
		400);
	CHECK_EQ(fixture.post("/api/send", "{\"console\":\"3f9a1c07\",\"ids\":[\"nope\"],\"target\":\"ftp\"}").status, 404);
	CHECK_EQ(fixture.post("/api/send", "{\"console\":\"3f9a1c07\",\"ids\":[\"" + id + "\"],\"target\":\"delete\"}").status, 400);
	for(const char *console : { "", "\"console\":\"\",", "\"console\":\"192.0.2.10\",", "\"console\":7," })
		CHECK_EQ(fixture.post("/api/send", std::string("{") + console + "\"ids\":[\"" + id + "\"],\"target\":\"install\"}").status, 400);
	CHECK_EQ(fixture.sent.size(), size_t(2));
	const std::string folderPath = (fs::u8path(fixture.incoming) / "Homebrew").u8string();
	CHECK_EQ(fixture.sent[0], "3f9a1c07 ftp:/data/homebrew/:" + folderPath);
	CHECK_EQ(fixture.sent[1], "3f9a1c07 install::" + folderPath);
}

ORBISLINK_TEST(malformed_requests_are_refused)
{
	Fixture fixture("malformed");
	const uint16_t port = fixture.server.port();
	const std::string host = "Host: " + fixture.host() + "\r\n";
	const std::string cases[] = {
		"garbage\r\n\r\n",
		"GET /\r\n" + host + "\r\n",
		"GET / HTTP/2.0\r\n" + host + "\r\n",
		"get / HTTP/1.1\r\n" + host + "\r\n",
		"GET  / HTTP/1.1\r\n" + host + "\r\n",
		"GET relative HTTP/1.1\r\n" + host + "\r\n",
		"GET / HTTP/1.1\r\n" + host + "X-Folded: a\r\n b\r\n\r\n",
		"GET / HTTP/1.1\r\n" + host + "No colon here\r\n\r\n",
		"GET / HTTP/1.1\r\n" + host + "Bad Name: x\r\n\r\n",
		"GET / HTTP/1.1\r\n" + host + host + "\r\n",
		"POST /api/login HTTP/1.1\r\n" + host + "Content-Length: 1\r\nContent-Length: 2\r\n\r\n",
		"GET / HTTP/1.1\r\n" + host + "X-Nul: a" + std::string(1, '\0') + "b\r\n\r\n",
		"GET /\x7f HTTP/1.1\r\n" + host + "\r\n",
	};
	for(const std::string &request : cases)
	{
		const RawResponse response = rawRequest(port, request);
		if(response.status != 400)
			orbislink_test::failCheck("400 for " + request.substr(0, request.find('\r')), __FILE__, __LINE__,
				"got " + std::to_string(response.status));
	}
	// A head larger than the limit.
	const RawResponse huge =
		rawRequest(port, "GET / HTTP/1.1\r\n" + host + "X-Big: " + std::string(20000, 'a') + "\r\n\r\n");
	CHECK_EQ(huge.status, 431);
	// Still serving after all that.
	CHECK_EQ(rawRequest(port, fixture.request("GET", "/", "")).status, 200);
	CHECK_EQ(rawRequest(port, fixture.request("GET", "/nothing", "")).status, 404);
	CHECK_EQ(rawRequest(port, fixture.request("DELETE", "/", "")).status, 405);
}

ORBISLINK_TEST(slow_headers_time_out)
{
	WebRemoteServer::Config config;
	config.headerTimeoutMs = 300;
	Fixture fixture("slowloris", config);
	socket_t sock = connectTo(fixture.server.port());
	const auto started = std::chrono::steady_clock::now();
	// A head sent a byte at a time and never finished.
	sendRaw(sock, "GET / HTTP/1.1\r\n");
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	sendRaw(sock, "X-A: b\r\n");
	const RawResponse response = readResponse(sock);
	closeSocketHandle(sock);
	const auto elapsed =
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
	CHECK_EQ(response.status, 408);
	CHECK(response.closed);
	CHECK(elapsed < 3000);
}

ORBISLINK_TEST(connections_are_capped)
{
	WebRemoteServer::Config config;
	config.maxConnections = 2;
	config.headerTimeoutMs = 1500;
	Fixture fixture("cap", config);
	socket_t a = connectTo(fixture.server.port());
	socket_t b = connectTo(fixture.server.port());
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	const RawResponse third = rawRequest(fixture.server.port(), fixture.request("GET", "/", ""));
	CHECK_EQ(third.status, 503);
	closeSocketHandle(a);
	closeSocketHandle(b);
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.request("GET", "/", "")).status, 200);
}

// An answer read whole ends the request: its place is free for the next one
// from the same address at once, even before that connection is closed
// (a busy machine may close it late; ctest -j8 did, and got 503s).
ORBISLINK_TEST(an_answered_request_frees_its_place_at_once)
{
	Fixture fixture("answered");
	std::vector<socket_t> answered;
	for(int i = 0; i < 2 * WebRemoteServer::Config().maxConnectionsPerClient; ++i)
	{
		socket_t sock = connectTo(fixture.server.port());
		sendRaw(sock, fixture.request("GET", "/", ""));
		std::string raw;
		char buffer[4096];
		size_t split = std::string::npos;
		size_t length = 0;
		while(split == std::string::npos || raw.size() < split + 4 + length)
		{
			const int got = static_cast<int>(recv(sock, buffer, sizeof(buffer), 0));
			if(got <= 0)
				break;
			raw.append(buffer, static_cast<size_t>(got));
			split = raw.find("\r\n\r\n");
			const size_t field = toLower(raw).find("content-length:");
			if(split != std::string::npos && field != std::string::npos && field < split)
				length = static_cast<size_t>(std::atoi(raw.c_str() + field + 15));
		}
		CHECK_EQ(raw.substr(0, 12), std::string("HTTP/1.1 200"));
		answered.push_back(sock);
	}
	for(socket_t sock : answered)
		closeSocketHandle(sock);
}

// A client that asks for something big and never reads it: the answer gives
// up at its deadline, so such clients cannot keep every thread.
ORBISLINK_TEST(an_answer_nobody_reads_ends_at_its_deadline)
{
	WebRemoteServer::Config config;
	config.maxConnections = 2;
	config.bodyIdleTimeoutMs = 300;
	Fixture fixture("unread", config);
	fixture.server.setAssets({ { "/", { "text/html; charset=utf-8", "<!doctype html><title>t</title>" } },
		{ "/big.bin", { "application/octet-stream", std::string(8 * 1024 * 1024, 'x') } } });
	std::vector<socket_t> stuck;
	for(int i = 0; i < config.maxConnections; ++i)
	{
		socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
		const int small = 4096; // set before connecting, so little of the answer fits
		setsockopt(sock, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char *>(&small), sizeof(small));
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(fixture.server.port());
		inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
		CHECK_EQ(connect(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)), 0);
		CHECK(sendRaw(sock, fixture.request("GET", "/big.bin", "")));
		stuck.push_back(sock);
	}
	int status = 0;
	for(int i = 0; i < 50 && status != 200; ++i)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
		status = rawRequest(fixture.server.port(), fixture.request("GET", "/", "")).status;
	}
	CHECK_EQ(status, 200);
	for(socket_t sock : stuck)
		closeSocketHandle(sock);
}

// A phone that goes away in the middle of an answer: the app lives on
// (on Linux, writing to it would otherwise end the process with SIGPIPE).
ORBISLINK_TEST(a_client_that_hangs_up_mid_answer_does_not_end_the_server)
{
	Fixture fixture("hangup");
	fixture.server.setAssets({ { "/", { "text/html; charset=utf-8", "<!doctype html><title>t</title>" } },
		{ "/big.bin", { "application/octet-stream", std::string(8 * 1024 * 1024, 'x') } } });
	socket_t sock = connectTo(fixture.server.port());
	CHECK(sendRaw(sock, fixture.request("GET", "/big.bin", "")));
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
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.request("GET", "/", "")).status, 200);
}

ORBISLINK_TEST(small_requests_have_a_deadline_for_the_whole_of_them)
{
	WebRemoteServer::Config config;
	config.smallRequestTimeoutMs = 600;
	config.bodyIdleTimeoutMs = 30 * 1000; // a byte now and then never trips this
	Fixture fixture("smalldeadline", config);
	// The login, its body a byte every 100 ms: closed once the deadline for
	// the whole request is up, not kept as long as bytes trickle in.
	socket_t sock = connectTo(fixture.server.port());
	auto started = std::chrono::steady_clock::now();
	sendRaw(sock, "POST /api/login HTTP/1.1\r\nHost: " + fixture.host()
			+ "\r\nContent-Type: application/json\r\nX-OrbisLink-Request: 1\r\nContent-Length: 1000\r\n\r\n");
	RawResponse response = trickle(sock, 100, 5000);
	closeSocketHandle(sock);
	CHECK_EQ(response.status, 408);
	CHECK(millisSince(started) < 2500);

	// The same for the other JSON requests.
	fixture.pair();
	sock = connectTo(fixture.server.port());
	started = std::chrono::steady_clock::now();
	sendRaw(sock, "POST /api/queue HTTP/1.1\r\nHost: " + fixture.host() + "\r\n" + fixture.authHeaders()
			+ "Content-Type: application/json\r\nContent-Length: 1000\r\n\r\n");
	response = trickle(sock, 100, 5000);
	closeSocketHandle(sock);
	CHECK_EQ(response.status, 408);
	CHECK(millisSince(started) < 2500);
	CHECK(fixture.actions.empty());
}

ORBISLINK_TEST(slow_uploads_are_cut_off)
{
	WebRemoteServer::Config config;
	config.minUploadBytesPerSecond = 16 * 1024;
	config.uploadGraceMs = 300;
	config.uploadRateWindowMs = 600;
	Fixture fixture("slowupload", config);
	fixture.pair();
	socket_t sock = connectTo(fixture.server.port());
	const auto started = std::chrono::steady_clock::now();
	sendRaw(sock, "POST /api/upload?path=slow.bin HTTP/1.1\r\nHost: " + fixture.host() + "\r\n" + fixture.authHeaders()
			+ "Content-Type: application/octet-stream\r\nContent-Length: 100000\r\n\r\n");
	const RawResponse response = trickle(sock, 50, 8000);
	closeSocketHandle(sock);
	CHECK_EQ(response.status, 408);
	CHECK(millisSince(started) < 4000);
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	CHECK(fixture.filesOnDisk().empty());
	CHECK_EQ(fixture.server.reservedUploadBytes(), int64_t(0));

	// A quick one under the same rule goes through.
	CHECK_EQ(fixture.upload("fast.bin", std::string(200000, 'f')).status, 201);
}

ORBISLINK_TEST(connections_are_capped_for_each_address)
{
	WebRemoteServer::Config config;
	config.maxConnections = 16;
	config.maxConnectionsPerClient = 2;
	config.headerTimeoutMs = 1500;
	Fixture fixture("capclient", config);
	socket_t a = connectTo(fixture.server.port());
	socket_t b = connectTo(fixture.server.port());
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	// A third from the same address is refused, though there is room in all.
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.request("GET", "/", "")).status, 503);
	// Another address still gets in.
	socket_t other = connectFrom(fixture.server.port(), "127.0.0.2");
	if(other != ORBISLINK_INVALID_SOCKET)
	{
		sendRaw(other, fixture.request("GET", "/", ""));
		CHECK_EQ(readResponse(other).status, 200);
		closeSocketHandle(other);
	}
	closeSocketHandle(a);
	closeSocketHandle(b);
	std::this_thread::sleep_for(std::chrono::milliseconds(400));
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.request("GET", "/", "")).status, 200);
}

ORBISLINK_TEST(an_answered_connection_never_keeps_its_device_out)
{
	WebRemoteServer::Config config;
	config.maxConnections = 8;
	config.maxConnectionsPerClient = 2;
	Fixture fixture("answered", config);
	const std::string page = fixture.request("GET", "/", "");
	// One thing after the other, as the page asks, each connection still open
	// on this side: the server has not had the time to see it is done with.
	std::vector<socket_t> done;
	for(int i = 0; i < 10; ++i)
	{
		done.push_back(connectTo(fixture.server.port()));
		sendRaw(done.back(), page);
		CHECK_EQ(readResponse(done.back()).status, 200);
	}
	// They hold no more than this address's two places: another still gets in.
	socket_t other = connectFrom(fixture.server.port(), "127.0.0.2");
	if(other != ORBISLINK_INVALID_SOCKET)
	{
		sendRaw(other, page);
		CHECK_EQ(readResponse(other).status, 200);
		closeSocketHandle(other);
	}
	// One that is still waiting for its answer never gives its place.
	socket_t a = connectTo(fixture.server.port());
	socket_t b = connectTo(fixture.server.port());
	CHECK_EQ(rawRequest(fixture.server.port(), page).status, 503);
	for(socket_t waiting : { a, b })
	{
		sendRaw(waiting, page);
		CHECK_EQ(readResponse(waiting).status, 200);
		closeSocketHandle(waiting);
	}
	for(socket_t sock : done)
		closeSocketHandle(sock);
}

ORBISLINK_TEST(a_refused_connection_reads_why_even_when_it_asks_late)
{
	// Closed at once with the request unread, the answer could be lost: the
	// phone then showed a network error instead of what to do.
	WebRemoteServer::Config config;
	config.maxConnectionsPerClient = 1;
	Fixture fixture("late", config);
	socket_t held = connectTo(fixture.server.port());
	for(int i = 0; i < 5; ++i)
	{
		socket_t refused = connectTo(fixture.server.port());
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
		sendRaw(refused, fixture.request("GET", "/", ""));
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
		CHECK_EQ(readResponse(refused).status, 503);
		closeSocketHandle(refused);
	}
	closeSocketHandle(held);
}

// A browser reads the answer only once its whole body has gone out: an upload
// that is refused must still be taken to the end, and its answer read then.
ORBISLINK_TEST(a_refused_upload_reads_why_whatever_its_size)
{
	constexpr int64_t kMega = 1024 * 1024;
	const std::string binary = "Content-Type: application/octet-stream\r\n";
	auto refusedWith = [&](const Fixture &fixture, const std::string &target, const std::string &headers, int64_t size) {
		socket_t sock = connectTo(fixture.server.port());
		sendRaw(sock, "POST " + target + " HTTP/1.1\r\nHost: " + fixture.host() + "\r\n" + headers
				+ "Content-Length: " + std::to_string(size) + "\r\n\r\n");
		CHECK_EQ(sendBody(sock, size), size);
		const RawResponse response = readResponse(sock);
		closeSocketHandle(sock);
		CHECK(!response.json()["error"].toString().empty());
		return response.status;
	};

	WebRemoteServer::Config config;
	config.maxUploadBytes = 100;
	Fixture small("refusedlimit", config);
	small.pair();
	config = WebRemoteServer::Config();
	config.keepFreeBytes = INT64_MAX / 2; // more than any disk has
	Fixture full("refusedspace", config);
	full.pair();
	config = WebRemoteServer::Config();
	config.maxConnectionsPerClient = 1;
	config.headerTimeoutMs = 300 * 1000; // the one that says nothing keeps the place
	Fixture busy("refusedbusy", config);
	busy.pair();
	socket_t held = connectTo(busy.server.port());
	std::this_thread::sleep_for(std::chrono::milliseconds(50));

	const std::string upload = "/api/upload?path=a.bin";
	for(const int64_t size : { kMega, 5 * kMega })
	{
		CHECK_EQ(refusedWith(small, upload, small.authHeaders() + binary, size), 413);
		CHECK_EQ(refusedWith(small, upload, binary, size), 401);
		CHECK_EQ(refusedWith(small, upload, "Cookie: " + small.cookie + "\r\n" + binary, size), 403);
		CHECK_EQ(refusedWith(small, upload, small.authHeaders() + "Origin: http://192.0.2.9\r\n" + binary, size), 403);
		CHECK_EQ(refusedWith(small, upload, small.authHeaders(), size), 415);
		CHECK_EQ(refusedWith(small, "/api/other", small.authHeaders() + binary, size), 404);
		CHECK_EQ(refusedWith(small, "/", binary, size), 405);
		CHECK_EQ(refusedWith(small, "/api/queue", small.authHeaders() + "Content-Type: application/json\r\n", size), 413);
		CHECK_EQ(refusedWith(full, "/api/upload?path=..%2Fa.bin", full.authHeaders() + binary, size), 400);
		CHECK_EQ(refusedWith(full, upload, full.authHeaders() + binary, size), 507);
		CHECK_EQ(refusedWith(busy, upload, busy.authHeaders() + binary, size), 503);
	}
	CHECK_EQ(refusedWith(small, upload, small.authHeaders() + binary, 200 * kMega), 413);
	CHECK_EQ(refusedWith(small, upload, binary, 200 * kMega), 401);
	CHECK_EQ(refusedWith(busy, upload, busy.authHeaders() + binary, 200 * kMega), 503);
	closeSocketHandle(held);
	CHECK(small.filesOnDisk().empty());
	CHECK(full.filesOnDisk().empty());
	CHECK(busy.filesOnDisk().empty());
}

ORBISLINK_TEST(a_refused_sender_gets_a_bounded_time_and_size)
{
	WebRemoteServer::Config config;
	config.maxConnectionsPerClient = 1;
	config.refusedDrainMs = 3000;
	config.refusedDrainBytes = 4 * 1024 * 1024;
	Fixture fixture("refusedbounds", config);
	const std::string head = "POST /api/upload?path=a.bin HTTP/1.1\r\nHost: " + fixture.host()
		+ "\r\nContent-Length: 900000000000\r\n\r\n";

	// A little now and then, whatever it was told.
	socket_t slow = connectTo(fixture.server.port());
	auto started = std::chrono::steady_clock::now();
	sendRaw(slow, head);
	char first = 0;
	CHECK_EQ(recv(slow, &first, 1, MSG_PEEK), 1);
	while(millisSince(started) < 400)
	{
		CHECK_EQ(sendBody(slow, 1), int64_t(1));
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
	// It holds its one place meanwhile: the limit still counts it.
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.request("GET", "/", "")).status, 503);
	while(millisSince(started) < 15000 && sendBody(slow, 1) == 1)
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	CHECK(millisSince(started) >= config.refusedDrainMs);
	CHECK(millisSince(started) < 10000);
	closeSocketHandle(slow);

	// One that never stops: cut off soon after the bytes it is given (what
	// the system holds on both sides comes on top).
	socket_t endless = connectTo(fixture.server.port());
	started = std::chrono::steady_clock::now();
	sendRaw(endless, head);
	const int64_t taken = sendBody(endless, int64_t(2) * 1024 * 1024 * 1024);
	CHECK(taken < int64_t(256) * 1024 * 1024);
	CHECK(millisSince(started) < 10000);
	closeSocketHandle(endless);

	// Its place is free again, and stop() does not wait for a sender.
	int status = 503;
	started = std::chrono::steady_clock::now();
	while(status == 503 && millisSince(started) < 10000)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		status = rawRequest(fixture.server.port(), fixture.request("GET", "/", "")).status;
	}
	CHECK_EQ(status, 200);
	socket_t last = connectTo(fixture.server.port());
	sendRaw(last, head);
	CHECK_EQ(recv(last, &first, 1, MSG_PEEK), 1);
	started = std::chrono::steady_clock::now();
	fixture.server.stop();
	CHECK(millisSince(started) < 2500); // well before the drain would end
	closeSocketHandle(last);
}

ORBISLINK_TEST(many_refused_uploads_at_once_all_read_why)
{
	Fixture fixture("refusedmany");
	const std::string head = "POST /api/upload?path=a.bin HTTP/1.1\r\nHost: " + fixture.host()
		+ "\r\nContent-Length: 5242880\r\n\r\n";
	// Four have a place and hear that they are not paired; the others that
	// there are too many. None hears nothing.
	std::vector<std::future<int>> all;
	for(int i = 0; i < 10; ++i)
		all.push_back(std::async(std::launch::async, [&]() {
			socket_t sock = connectTo(fixture.server.port());
			sendRaw(sock, head);
			const bool whole = sendBody(sock, 5242880) == 5242880;
			const int status = readResponse(sock).status;
			closeSocketHandle(sock);
			return whole ? status : -status;
		}));
	int notPaired = 0;
	for(std::future<int> &one : all)
	{
		const int status = one.get();
		CHECK(status == 401 || status == 503);
		notPaired += status == 401 ? 1 : 0;
	}
	CHECK(notPaired >= 1);
	// One device that keeps as many as it can does not shut the others out.
	std::vector<socket_t> greedy;
	for(int i = 0; i < 40; ++i)
	{
		greedy.push_back(connectTo(fixture.server.port()));
		sendRaw(greedy.back(), head);
	}
	socket_t other = connectFrom(fixture.server.port(), "127.0.0.2");
	if(other != ORBISLINK_INVALID_SOCKET)
	{
		sendRaw(other, fixture.request("GET", "/", ""));
		CHECK_EQ(readResponse(other).status, 200);
		closeSocketHandle(other);
	}
	for(socket_t sock : greedy)
		closeSocketHandle(sock);
}

ORBISLINK_TEST(refused_connections_that_say_nothing_keep_nobody_waiting)
{
	WebRemoteServer::Config config;
	config.maxConnectionsPerClient = 1;
	Fixture fixture("silent", config);
	std::vector<socket_t> silent;
	for(int i = 0; i < 11; ++i)
		silent.push_back(connectTo(fixture.server.port()));
	const auto before = std::chrono::steady_clock::now();
	socket_t other = connectFrom(fixture.server.port(), "127.0.0.2");
	if(other != ORBISLINK_INVALID_SOCKET)
	{
		sendRaw(other, fixture.request("GET", "/", ""));
		CHECK_EQ(readResponse(other).status, 200);
		CHECK(std::chrono::steady_clock::now() - before < std::chrono::milliseconds(500));
		closeSocketHandle(other);
	}
	for(socket_t sock : silent)
		closeSocketHandle(sock);
}

ORBISLINK_TEST(an_upload_under_way_never_gives_its_place)
{
	WebRemoteServer::Config config;
	config.maxConnectionsPerClient = 2;
	Fixture fixture("underway", config);
	fixture.pair();
	// Half of a file sent; the other place goes from one request to the next.
	const std::string data(300000, 'u');
	socket_t upload = connectTo(fixture.server.port());
	sendRaw(upload, "POST /api/upload?path=big.bin HTTP/1.1\r\nHost: " + fixture.host() + "\r\n" + fixture.authHeaders()
			+ "Content-Type: application/octet-stream\r\nContent-Length: " + std::to_string(data.size()) + "\r\n\r\n"
			+ data.substr(0, data.size() / 2));
	std::vector<socket_t> done;
	for(int i = 0; i < 10; ++i)
	{
		done.push_back(connectTo(fixture.server.port()));
		sendRaw(done.back(), fixture.request("GET", "/", ""));
		CHECK_EQ(readResponse(done.back()).status, 200);
	}
	// With another connection still waiting, nothing is left to give: the
	// next is refused and the upload goes on.
	socket_t waiting = connectTo(fixture.server.port());
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.request("GET", "/", "")).status, 503);
	sendRaw(upload, data.substr(data.size() / 2));
	CHECK_EQ(readResponse(upload).status, 201);
	CHECK_EQ(readFile(fixture.incoming + "/big.bin"), data);
	CHECK_EQ(fixture.filesOnDisk().size(), size_t(1));
	for(socket_t sock : done)
		closeSocketHandle(sock);
	closeSocketHandle(waiting);
	closeSocketHandle(upload);
}

ORBISLINK_TEST(a_lockout_is_for_one_address)
{
	WebRemoteServer::Config config;
	config.lockoutMs = 60 * 1000;
	Fixture fixture("lockperip", config);
	const std::string code = fixture.server.pairingCode();
	const std::string wrong = code == "000000" ? "111111" : "000000";
	if(fixture.loginFrom("127.0.0.2", wrong).status == 0)
		return; // no second loopback address on this system
	for(int i = 0; i < 5; ++i)
		fixture.login(wrong);
	CHECK_EQ(fixture.login(code).status, 429);
	// 127.0.0.2 has one wrong code of its own and is not locked by 127.0.0.1's.
	const RawResponse other = fixture.loginFrom("127.0.0.2", code);
	CHECK_EQ(other.status, 200);
	// Its success leaves 127.0.0.1 locked.
	CHECK_EQ(fixture.login(code).status, 429);
	// And a lockout of 127.0.0.2 does not touch 127.0.0.3.
	for(int i = 0; i < 5; ++i)
		fixture.loginFrom("127.0.0.2", wrong);
	CHECK_EQ(fixture.loginFrom("127.0.0.2", code).status, 429);
	CHECK_EQ(fixture.loginFrom("127.0.0.3", code).status, 200);
}

ORBISLINK_TEST(too_many_wrong_codes_in_all_lock_everyone)
{
	WebRemoteServer::Config config;
	config.maxFailedLogins = 100; // never reached from one address here
	config.maxFailedLoginsTotal = 6;
	config.failedLoginWindowMs = 60 * 1000;
	Fixture fixture("lockglobal", config);
	const std::string code = fixture.server.pairingCode();
	const std::string wrong = code == "000000" ? "111111" : "000000";
	for(int i = 0; i < 5; ++i)
		CHECK_EQ(fixture.login(wrong).status, 401);
	const RawResponse locked = fixture.login(wrong);
	CHECK_EQ(locked.status, 429);
	CHECK(!locked.header("Retry-After").empty());
	CHECK_EQ(fixture.login(code).status, 429);
	// Every address, not only the one that guessed.
	const RawResponse other = fixture.loginFrom("127.0.0.2", code);
	if(other.status != 0)
		CHECK_EQ(other.status, 429);
	// A new code starts afresh.
	const std::string fresh = fixture.server.rotatePairingCode();
	CHECK_EQ(fixture.login(fresh).status, 200);
}

ORBISLINK_TEST(a_new_code_ends_lockouts)
{
	WebRemoteServer::Config config;
	config.lockoutMs = 60 * 1000;
	Fixture fixture("lockrotate", config);
	const std::string code = fixture.server.pairingCode();
	const std::string wrong = code == "000000" ? "111111" : "000000";
	for(int i = 0; i < 5; ++i)
		fixture.login(wrong);
	CHECK_EQ(fixture.login(code).status, 429);
	std::string fresh = fixture.server.rotatePairingCode();
	while(fresh == wrong)
		fresh = fixture.server.rotatePairingCode();
	// Unlocked, with all its attempts back.
	const RawResponse again = fixture.login(wrong);
	CHECK_EQ(again.status, 401);
	CHECK_EQ(again.json()["attemptsLeft"].toInt(), int64_t(4));
	CHECK_EQ(fixture.login(fresh).status, 200);
}

ORBISLINK_TEST(uploads_on_their_way_hold_their_space)
{
	// Free space now, with room for 64 MiB above what is kept free: one 40 MiB
	// upload fits, two at once do not. (Other programs writing meanwhile
	// would have to change the free space by over 20 MiB to upset this.)
	const std::string probe = testDirectory("spaceprobe");
	fs::create_directories(fs::u8path(probe));
	std::error_code ec;
	const int64_t available = static_cast<int64_t>(fs::space(fs::u8path(probe), ec).available);
	fs::remove_all(fs::u8path(probe), ec);
	const int64_t mib = 1024 * 1024;
	if(available < 256 * mib)
		return; // not enough room on this disk to try it
	WebRemoteServer::Config config;
	config.keepFreeBytes = available - 64 * mib;
	Fixture fixture("reserve", config);
	fixture.pair();

	const std::string head = "POST /api/upload?path=%s HTTP/1.1\r\nHost: " + fixture.host() + "\r\n"
		+ fixture.authHeaders() + "Content-Type: application/octet-stream\r\nContent-Length: "
		+ std::to_string(40 * mib) + "\r\n\r\n";
	auto headFor = [&](const std::string &name) {
		std::string text = head;
		text.replace(text.find("%s"), 2, name);
		return text;
	};
	socket_t first = connectTo(fixture.server.port());
	sendRaw(first, headFor("first.bin") + "abc");
	for(int i = 0; i < 50 && fixture.server.reservedUploadBytes() == 0; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	CHECK_EQ(fixture.server.reservedUploadBytes(), 40 * mib);
	// The second one counts what the first still has to write.
	socket_t second = connectTo(fixture.server.port());
	sendRaw(second, headFor("second.bin"));
	CHECK_EQ(readResponse(second).status, 507);
	closeSocketHandle(second);
	// The first goes away: its space is given back.
	closeSocketHandle(first);
	for(int i = 0; i < 50 && fixture.server.reservedUploadBytes() != 0; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	CHECK_EQ(fixture.server.reservedUploadBytes(), int64_t(0));
	CHECK_EQ(fixture.upload("small.bin", "abc").status, 201);
	CHECK_EQ(fixture.server.reservedUploadBytes(), int64_t(0));
}

ORBISLINK_TEST(names_unsafe_on_windows_are_refused)
{
	std::vector<std::string> parts;
	const std::string bad[] = {
		"a:b.pkg",                          // an alternate data stream
		"bad\xFF.pkg",                      // not UTF-8
		"bad\xC0\xAF.pkg",                  // an overlong "/"
		"bad\xED\xA0\x80.pkg",              // a surrogate
		"bad\xC3.pkg",                      // cut short
		"bad\xF4\x90\x80\x80.pkg",          // past U+10FFFF
		"x\xC2\x85y",                       // a C1 control (NEL)
		"invoice\xE2\x80\xAEgpj.exe",       // U+202E right-to-left override
		"a\xE2\x80\x8B.pkg",                // U+200B zero-width space
		"a\xE2\x80\x8F.pkg",                // U+200F right-to-left mark
		"a\xE2\x81\xA6.pkg",                // U+2066 left-to-right isolate
		"a\xE2\x81\xA9.pkg",                // U+2069 pop directional isolate
		"\xEF\xBB\xBF" "a.pkg",             // U+FEFF byte-order mark
		"a\xC2\xAD.pkg",                    // U+00AD soft hyphen
		"a\xF3\xA0\x80\x81.pkg",            // U+E0001 language tag
		"desktop.ini", "Folder/DESKTOP.INI", "Desktop.ini.", "game.lnk", "Game.LNK", "link.url", "x.Url ",
		"cmd.scf", "folder/sub/run.SCF",
	};
	for(const std::string &name : bad)
	{
		if(WebRemoteServer::sanitizeRelativePath(name, &parts))
			orbislink_test::failCheck("refused: " + name, __FILE__, __LINE__, "");
	}
	// Device names with superscript digits are devices too: renamed, as
	// CON and COM1 are.
	CHECK(WebRemoteServer::sanitizeRelativePath("COM\xC2\xB9", &parts));
	CHECK_EQ(parts[0], std::string("_COM\xC2\xB9"));
	CHECK(WebRemoteServer::sanitizeRelativePath("lpt\xC2\xB2.txt", &parts));
	CHECK_EQ(parts[0], std::string("_lpt\xC2\xB2.txt"));
	CHECK(WebRemoteServer::sanitizeRelativePath("dir/COM\xC2\xB3.log", &parts));
	CHECK_EQ(parts[1], std::string("_COM\xC2\xB3.log"));
	CHECK(WebRemoteServer::sanitizeRelativePath("COM1.bin", &parts));
	CHECK_EQ(parts[0], std::string("_COM1.bin"));
	// What is fine stays fine.
	CHECK(WebRemoteServer::sanitizeRelativePath("COM\xC2\xB9" "0.txt", &parts));
	CHECK_EQ(parts[0], std::string("COM\xC2\xB9" "0.txt"));
	CHECK(WebRemoteServer::sanitizeRelativePath("desktop.ini.txt", &parts));
	CHECK(WebRemoteServer::sanitizeRelativePath("links/readme.txt", &parts));
	CHECK(WebRemoteServer::sanitizeRelativePath("\xE6\x97\xA5\xE6\x9C\xAC/\xF0\x9F\x8E\xAE.pkg", &parts));
	CHECK_EQ(parts.size(), size_t(2));
}

ORBISLINK_TEST(first_files_of_a_folder_share_one_folder)
{
	WebRemoteServer::Config config;
	config.maxConnectionsPerClient = 16;
	Fixture fixture("batchrace", config);
	fixture.pair();
	// Eight first files of the same folder at once: all of them in one folder.
	const int count = 8;
	std::vector<std::thread> threads;
	std::atomic<int> created { 0 };
	for(int i = 0; i < count; ++i)
	{
		threads.emplace_back([&fixture, &created, i]() {
			if(fixture.upload("Pack/file" + std::to_string(i) + ".bin", "x", "racebatch").status == 201)
				++created;
		});
	}
	for(std::thread &thread : threads)
		thread.join();
	CHECK_EQ(created.load(), count);
	const std::vector<std::string> files = fixture.filesOnDisk();
	CHECK_EQ(files.size(), size_t(count));
	for(const std::string &file : files)
		if(!startsWith(file, "Pack/"))
			orbislink_test::failCheck("in Pack/: " + file, __FILE__, __LINE__, "");
	const std::vector<WebRemoteServer::Upload> uploads = fixture.server.uploads();
	CHECK_EQ(uploads.size(), size_t(1));
	CHECK_EQ(uploads[0].files, count);
}

ORBISLINK_TEST(the_uploads_list_keeps_the_newest)
{
	Fixture fixture("remembered");
	fixture.pair();
	for(int i = 0; i < 1005; ++i)
		if(fixture.upload("f" + std::to_string(i) + ".bin", "x").status != 201)
			orbislink_test::failCheck("upload " + std::to_string(i), __FILE__, __LINE__, "");
	const std::vector<WebRemoteServer::Upload> uploads = fixture.server.uploads();
	CHECK_EQ(uploads.size(), size_t(1000));
	CHECK_EQ(uploads.front().name, std::string("f5.bin"));
	CHECK_EQ(uploads.back().name, std::string("f1004.bin"));
}

ORBISLINK_TEST(the_upload_limit_setting_is_clamped)
{
	bool ok = false;
	CHECK_EQ(Settings::fromJson(R"({"web_max_upload_mib":9223372036854775807})", &ok).webMaxUploadMiB,
		int64_t(1024) * 1024);
	CHECK_EQ(Settings::fromJson(R"({"web_max_upload_mib":-5})", &ok).webMaxUploadMiB, int64_t(1));
	CHECK_EQ(Settings::fromJson(R"({"web_max_upload_mib":2048})", &ok).webMaxUploadMiB, int64_t(2048));
}

ORBISLINK_TEST(what_the_phone_may_do_is_kept_in_the_settings)
{
	using Permission = WebRemoteServer::Permission;
	const auto allowed = [](const std::string &json) {
		bool ok = false;
		return WebRemoteServer::permissionsOf(Settings::fromJson(json, &ok).webPermissions);
	};
	const std::set<Permission> library { Permission::Library };
	CHECK(allowed("{}") == library);
	CHECK(allowed(R"({"web_permissions":[]})").empty());
	CHECK(allowed(R"({"web_permissions":["captures","delete","later",7]})")
		== std::set<Permission>({ Permission::Captures, Permission::Delete }));

	Settings settings;
	settings.webPermissions = { "library", "store", "payloads", "later" };
	settings.webSharedFolders = { "D:\\jogos", "/home/user/Transfer\xC3\xAAncias" };
	bool ok = false;
	const Settings back = Settings::fromJson(settings.toJson(), &ok);
	CHECK(ok);
	CHECK(back.webPermissions == settings.webPermissions); // the one not known too
	CHECK(back.webSharedFolders == settings.webSharedFolders);
	CHECK(Settings().webSharedFolders.empty());
}

ORBISLINK_TEST(stopping_during_an_answer_does_not_end_the_app)
{
	// The page turned off, or the app closed, while a phone is being
	// answered. Without protection the next send ends the whole process.
	Fixture fixture("stop-answer");
	fixture.server.setAssets({ { "/", { "text/html; charset=utf-8", std::string(8 * 1024 * 1024, 'x') } } });
	socket_t slow = connectTo(fixture.server.port());
	sendRaw(slow, fixture.request("GET", "/", ""));
	char first = 0;
	CHECK(recv(slow, &first, 1, 0) > 0);
	// Until what the phone does not read has stood still for 3 s: before that,
	// a waiting send on Windows may still end by itself and hide the fault.
	std::string waiting(8 * 1024 * 1024, 0);
	int before = -1;
	for(int still = 0; still < 30; ++still)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
		const int now = static_cast<int>(recv(slow, &waiting[0], static_cast<int>(waiting.size()), MSG_PEEK));
		CHECK(now > 0);
		if(now != before)
			still = 0;
		before = now;
	}
	auto stopping = std::async(std::launch::async, [&]() { fixture.server.stop(); });
	const bool prompt = stopping.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
	closeSocketHandle(slow); // lets go a stop that does wait
	stopping.wait();
	CHECK(prompt);
	CHECK(!fixture.server.running());
}

ORBISLINK_TEST(a_phone_that_reads_nothing_gives_its_place_back)
{
	WebRemoteServer::Config config;
	config.bodyIdleTimeoutMs = 1000;
	config.maxConnectionsPerClient = 1;
	Fixture fixture("reads-nothing", config);
	const std::string page(8 * 1024 * 1024, 'x'); // more than the sockets hold
	fixture.server.setAssets({ { "/", { "text/html; charset=utf-8", page } } });
	const std::string ask = fixture.request("GET", "/", "");
	socket_t stuck = connectTo(fixture.server.port());
	sendRaw(stuck, ask);
	char first = 0;
	CHECK(recv(stuck, &first, 1, 0) > 0);
	CHECK_EQ(rawRequest(fixture.server.port(), ask).status, 503);
	const auto started = std::chrono::steady_clock::now();
	int status = 503;
	while(status != 200 && millisSince(started) < 10 * 1000)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
		status = rawRequest(fixture.server.port(), ask).status;
	}
	CHECK_EQ(status, 200);
	closeSocketHandle(stuck);

	// Slow is not the same: read little by little, for longer than the limit
	// in all, the page arrives whole.
	const auto slowStarted = std::chrono::steady_clock::now();
	socket_t slow = connectTo(fixture.server.port());
	sendRaw(slow, ask);
	std::vector<char> piece(64 * 1024);
	size_t arrived = 0;
	size_t nextPause = 0;
	for(;;)
	{
		const int got = static_cast<int>(recv(slow, piece.data(), static_cast<int>(piece.size()), 0));
		if(got <= 0)
			break;
		arrived += static_cast<size_t>(got);
		if(arrived >= nextPause)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(150));
			nextPause += 512 * 1024;
		}
	}
	closeSocketHandle(slow);
	CHECK(arrived > page.size());
	CHECK(millisSince(slowStarted) > config.bodyIdleTimeoutMs);
}

ORBISLINK_TEST(stop_is_prompt_and_can_repeat)
{
	// Started and stopped over and over, with a connection open each time:
	// the accept thread is gone before its socket is closed, and stop does
	// not wait for anything slow.
	for(int i = 0; i < 5; ++i)
	{
		WebRemoteServer::Config config;
		config.headerTimeoutMs = 30 * 1000;
		Fixture fixture("stop" + std::to_string(i), config);
		socket_t idle = connectTo(fixture.server.port());
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
		const auto started = std::chrono::steady_clock::now();
		fixture.server.stop();
		CHECK(millisSince(started) < 2000);
		CHECK(!fixture.server.running());
		closeSocketHandle(idle);
	}
}

namespace {

// A server with things to install, whose backend counts what it is asked.
struct LibraryFixture : Fixture
{
	using Answer = WebRemoteServer::LibraryAnswer;
	std::atomic<int> listed { 0 };
	std::atomic<int> installs { 0 };
	std::string lastConsole;
	std::vector<std::string> lastItems;
	std::function<Answer()> answer = []() { return Answer { Answer::Result::Accepted, "", "", -1, {} }; };

	explicit LibraryFixture(const std::string &name, WebRemoteServer::Config config = WebRemoteServer::Config())
		: Fixture(name, config)
	{
		WebRemoteServer::Backend backend;
		backend.library = [this]() {
			++listed;
			return Json::parse(R"({"items":[{"id":"a1","title":"Game"}]})");
		};
		backend.installShared = [this](const std::string &console, const std::vector<std::string> &items) {
			{
				std::lock_guard<std::mutex> guard(lock);
				lastConsole = console;
				lastItems = items;
			}
			++installs;
			return answer();
		};
		server.setBackend(backend);
		pair();
	}
	~LibraryFixture() { server.stop(); }

	RawResponse library() const { return rawRequest(server.port(), request("GET", "/api/library", authHeaders())); }
	RawResponse install(const std::string &json) const { return post("/api/library/install", json); }
};

const std::string kInstall = R"({"console":"3f9a1c07","items":["a1","b2"]})";

} // namespace

ORBISLINK_TEST(the_library_lists_and_installs_on_the_console_it_is_told)
{
	LibraryFixture fixture("library");
	RawResponse response = fixture.library();
	CHECK_EQ(response.status, 200);
	CHECK_EQ(response.json()["items"].at(0)["id"].toString(), std::string("a1"));

	response = fixture.install(R"({"console":"3F9A1C07","items":["b2","a1"]})");
	CHECK_EQ(response.status, 202);
	CHECK_EQ(response.json()["queued"].toInt(), int64_t(2));
	CHECK_EQ(fixture.lastConsole, std::string("3f9a1c07"));
	CHECK(fixture.lastItems == std::vector<std::string>({ "b2", "a1" })); // in the order asked for

	using Answer = LibraryFixture::Answer;
	// Some of it was there already: it says how many go.
	fixture.answer = []() { return Answer { Answer::Result::Accepted, "", "", 1 }; };
	response = fixture.install(R"({"console":"3f9a1c07","items":["d4","e5"]})");
	CHECK_EQ(response.json()["queued"].toInt(), int64_t(1));
	// Several consoles: none, and not the first one alone.
	const int before = fixture.installs;
	CHECK_EQ(fixture.install(R"({"console":"3f9a1c07","consoles":["3f9a1c07","11112222"],"items":["f6"]})").status, 409);
	CHECK_EQ(fixture.installs.load(), before);
	CHECK_EQ(fixture.install(R"({"console":"3f9a1c07","consoles":["3f9a1c07"],"items":["f6"]})").status, 202);
	fixture.answer = []() { return Answer(); };
	response = fixture.install(R"({"console":"3f9a1c07","items":["c3"]})");
	CHECK_EQ(response.status, 404);
	CHECK(!response.json()["error"].toString().empty());
	fixture.answer = []() { return Answer { Answer::Result::Question, "other", "Another device is installing it.", -1, {} }; };
	response = fixture.install(R"({"console":"3f9a1c07","items":["c3"]})");
	CHECK_EQ(response.status, 409);
	CHECK_EQ(response.json()["code"].toString(), std::string("other"));
	CHECK_EQ(response.json()["error"].toString(), std::string("Another device is installing it."));
	// What a failure says (a path, maybe) stays here.
	fixture.answer = []() -> Answer { throw std::runtime_error("C:/Games/secret.pkg"); };
	response = fixture.install(R"({"console":"3f9a1c07","items":["c3"]})");
	CHECK_EQ(response.status, 500);
	CHECK(response.body.find("secret") == std::string::npos);
	// None of the refused is remembered: asked again, it goes through.
	fixture.answer = []() { return Answer { Answer::Result::Accepted, "", "", -1, {} }; };
	CHECK_EQ(fixture.install(R"({"console":"3f9a1c07","items":["c3"]})").status, 202);
	CHECK_EQ(fixture.installs.load(), 7);
}

ORBISLINK_TEST(a_refused_library_request_never_reaches_the_app)
{
	LibraryFixture fixture("libraryrefused");
	const uint16_t port = fixture.server.port();
	const std::string json = "Content-Type: application/json\r\n";
	const std::string cookie = "Cookie: " + fixture.cookie + "\r\n";
	const std::string install = "/api/library/install";
	CHECK_EQ(rawRequest(port, fixture.request("GET", "/api/library", "")).status, 401);
	CHECK_EQ(rawRequest(port, fixture.request("POST", install, json, kInstall)).status, 401);
	CHECK_EQ(rawRequest(port, fixture.request("POST", install, cookie + json, kInstall)).status, 403);
	CHECK_EQ(rawRequest(port, fixture.request("GET", install, fixture.authHeaders())).status, 405);
	CHECK_EQ(fixture.post("/api/library", "{}").status, 405);
	CHECK_EQ(rawRequest(port, fixture.request("POST", install, fixture.authHeaders(), kInstall)).status, 415);

	std::string many;
	for(int i = 0; i < 1001; ++i)
		many += (i ? ",\"i" : "\"i") + std::to_string(i) + "\"";
	const std::string bad[] = {
		R"({"items":["a1"]})",
		R"({"console":"","items":["a1"]})",
		R"({"console":"3f9a1c0","items":["a1"]})",
		R"({"console":"3f9a1c077","items":["a1"]})",
		R"({"console":"3f9a1c0g","items":["a1"]})",
		R"({"console":"192.0.2.10","items":["a1"]})",
		R"({"console":12345678,"items":["a1"]})",
		R"({"console":"3f9a1c07"})",
		R"({"console":"3f9a1c07","items":[]})",
		R"({"console":"3f9a1c07","items":"a1"})",
		R"({"console":"3f9a1c07","items":["a1","b2","a1"]})",
		R"({"console":"3f9a1c07","items":["../a1"]})",
		R"({"console":"3f9a1c07","items":["C:/Games/a.pkg"]})",
		R"({"console":"3f9a1c07","items":["a1",""]})",
		R"({"console":"3f9a1c07","items":[1]})",
		R"({"console":"3f9a1c07","items":[")" + std::string(129, 'a') + R"("]})",
		R"({"console":"3f9a1c07","items":[)" + many + "]}",
	};
	for(const std::string &body : bad)
		if(fixture.install(body).status != 400)
			orbislink_test::failCheck("refused: " + body.substr(0, 100), __FILE__, __LINE__, "");
	CHECK_EQ(fixture.listed.load(), 0);
	CHECK_EQ(fixture.installs.load(), 0);
	// A thousand is still taken.
	CHECK_EQ(fixture.install(R"({"console":"3f9a1c07","items":[)" + many.substr(0, many.rfind(',')) + "]}").status, 202);
	CHECK_EQ(fixture.lastItems.size(), size_t(1000));
}

ORBISLINK_TEST(a_permission_counts_from_the_next_request)
{
	using Permission = WebRemoteServer::Permission;
	LibraryFixture fixture("permission");
	CHECK_EQ(fixture.getState().json()["can"].dump(), std::string(R"(["library"])"));
	CHECK_EQ(fixture.library().status, 200);
	CHECK_EQ(fixture.install(kInstall).status, 202);

	// Every other one says nothing about this one.
	fixture.server.setPermissions(
		{ Permission::Captures, Permission::StoreCheats, Permission::Payloads, Permission::Delete });
	const RawResponse refused = fixture.library();
	CHECK_EQ(refused.status, 403);
	CHECK(!refused.json()["error"].toString().empty());
	// Not even as the second tap of the one accepted before.
	CHECK_EQ(fixture.install(kInstall).status, 403);
	CHECK_EQ(fixture.install(R"({"console":"3f9a1c07","items":["c3"]})").status, 403);
	CHECK_EQ(fixture.getState().json()["can"].dump(), std::string("[]"));
	CHECK_EQ(fixture.listed.load(), 1);
	CHECK_EQ(fixture.installs.load(), 1);

	// Nor by the older ways of installing, nor on the queue.
	CHECK_EQ(fixture.post("/api/send", R"({"ids":["a1"],"mode":"install"})").status, 403);
	CHECK_EQ(fixture.post("/api/queue", R"({"action":"pause"})").status, 403);
	CHECK_EQ(rawRequest(fixture.server.port(), fixture.request("POST", "/api/upload?name=a.pkg",
				 fixture.authHeaders() + "Content-Type: application/octet-stream\r\n", "abc")).status, 403);
	CHECK_EQ(fixture.server.uploads().size(), size_t(0));

	fixture.server.setPermissions({ Permission::Library });
	CHECK_EQ(fixture.library().status, 200);
	CHECK_EQ(fixture.getState().json()["can"].size(), size_t(1));

	// An app with nothing to list offers nothing, whatever is allowed.
	Fixture without("permissionnone");
	without.pair();
	const Json can = without.getState().json()["can"];
	CHECK(can.isArray());
	CHECK_EQ(can.size(), size_t(0));
	CHECK_EQ(rawRequest(without.server.port(), without.request("GET", "/api/library", without.authHeaders())).status, 409);
	CHECK_EQ(without.post("/api/library/install", kInstall).status, 409);
	without.server.setPermissions({});
	CHECK_EQ(without.post("/api/library/install", kInstall).status, 403);
}

// A phone that sends the head of a request, and its body only after `meanwhile`.
int slowPost(const Fixture &fixture, const std::string &path, const std::string &json, const std::function<void()> &meanwhile)
{
	const socket_t sock = connectTo(fixture.server.port());
	sendRaw(sock, "POST " + path + " HTTP/1.1\r\nHost: " + fixture.host() + "\r\n" + fixture.authHeaders()
			+ "Content-Type: application/json\r\nContent-Length: " + std::to_string(json.size()) + "\r\n\r\n");
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	meanwhile();
	sendRaw(sock, json);
	const int status = readResponse(sock).status;
	closeSocketHandle(sock);
	return status;
}

ORBISLINK_TEST(what_is_no_longer_allowed_when_the_body_ends_is_refused)
{
	for(const bool removed : { false, true })
	{
		Fixture fixture(removed ? "slowremoved" : "slowoff");
		LibraryFixture library(removed ? "slowlibraryremoved" : "slowlibraryoff");
		fixture.pair();
		CHECK_EQ(fixture.upload("a.pkg", "abc").status, 201);
		const std::string send = R"({"console":"3f9a1c07","target":"install","ids":[")" + fixture.server.uploads()[0].id + R"("]})";
		const auto during = [removed](Fixture &one, const std::string &path, const std::string &json) {
			const int status = slowPost(one, path, json, [&]() {
				removed ? one.server.revokeAllSessions() : one.server.setPermissions({});
			});
			if(removed)
				one.pair();
			one.server.setPermissions({ WebRemoteServer::Permission::Library });
			return status;
		};
		const int no = removed ? 401 : 403;
		CHECK_EQ(during(fixture, "/api/send", send), no);
		CHECK_EQ(during(fixture, "/api/queue", R"({"action":"cancel","id":"t1"})"), no);
		CHECK_EQ(during(library, "/api/library/install", kInstall), no);
		CHECK(fixture.sent.empty() && fixture.actions.empty());
		CHECK_EQ(library.installs.load(), 0);
		// As slow, and allowed.
		CHECK_EQ(slowPost(fixture, "/api/send", send, []() {}), 202);
	}
}

ORBISLINK_TEST(an_upload_that_ends_when_it_is_no_longer_allowed_is_not_kept)
{
	Fixture fixture("uploadlast");
	fixture.pair();
	const socket_t sock = connectTo(fixture.server.port());
	sendRaw(sock, "POST /api/upload?path=a.bin HTTP/1.1\r\nHost: " + fixture.host() + "\r\n" + fixture.authHeaders()
			+ "Content-Type: application/octet-stream\r\nContent-Length: 6\r\n\r\nabc");
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	fixture.server.setPermissions({});
	sendRaw(sock, "def"); // before the next look at what is allowed
	CHECK_EQ(readResponse(sock).status, 403);
	closeSocketHandle(sock);
	CHECK(fixture.filesOnDisk().empty() && fixture.server.uploads().empty());
}

ORBISLINK_TEST(a_retry_says_on_which_console)
{
	Fixture fixture("retry");
	fixture.pair();
	CHECK_EQ(fixture.post("/api/queue", R"({"action":"retry","ids":["t1"]})").status, 400);
	CHECK_EQ(fixture.post("/api/queue", R"({"action":"retry","ids":["t1"],"console":"192.0.2.10"})").status, 400);
	CHECK_EQ(fixture.post("/api/queue", R"({"action":"retry","ids":["t1"],"console":"3f9a1c07"})").status, 202);
	CHECK_EQ(fixture.post("/api/queue", R"({"action":"cancel","ids":["t1"]})").status, 202);
	CHECK(fixture.actions == (std::vector<std::string> { "3f9a1c07 retry:t1", "cancel:t1" }));
}

ORBISLINK_TEST(a_disk_that_does_not_answer_holds_neither_the_close_nor_what_is_allowed)
{
	using Answer = LibraryFixture::Answer;
	std::atomic<int> sent { 0 };
	std::promise<void> disk;
	const std::shared_future<void> answers = disk.get_future().share();
	const auto look = [answers, &sent]() {
		answers.wait();
		return Answer { Answer::Result::Accepted, "", "", 1, [&sent]() { ++sent; } };
	};
	Fixture closing("diskclose"), off("diskoff");
	for(Fixture *one : { &closing, &off })
	{
		WebRemoteServer::Backend backend;
		backend.installShared = [look](const std::string &, const std::vector<std::string> &) { return look(); };
		backend.send = [look](const std::string &, const std::vector<std::string> &, bool, const std::string &) { return look(); };
		one->server.setBackend(backend);
		one->pair();
		CHECK_EQ(one->upload("a.pkg", "abc").status, 201);
	}
	const auto ask = [](Fixture &one, bool sendIt) {
		const std::string id = one.server.uploads()[0].id;
		return std::async(std::launch::async, [&one, sendIt, id]() {
			return sendIt ? one.post("/api/send", R"({"console":"3f9a1c07","target":"install","ids":[")" + id + R"("]})").status
						  : one.post("/api/library/install", kInstall).status;
		});
	};
	auto first = ask(closing, false), firstSent = ask(closing, true), second = ask(off, false), secondSent = ask(off, true);
	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	const auto started = std::chrono::steady_clock::now();
	closing.server.stop();
	CHECK(millisSince(started) < 2000);
	first.wait();
	firstSent.wait();
	// Turned off while the disk was awaited: nothing is sent when it answers.
	off.server.setPermissions({});
	disk.set_value();
	CHECK_EQ(second.get(), 403);
	CHECK_EQ(secondSent.get(), 403);
	off.server.setPermissions({ WebRemoteServer::Permission::Library });
	CHECK_EQ(off.post("/api/library/install", kInstall).status, 202);
	CHECK_EQ(sent.load(), 1);
}

// The real folders behind the server: what a phone gets of a picture.
ORBISLINK_TEST(a_cover_is_a_png_or_a_jpeg_of_the_list_and_nothing_else)
{
	Fixture fixture("cover");
	const fs::path games = fs::u8path(testDirectory("covergames"));
	const auto put = [](const fs::path &file, const std::string &text) {
		fs::create_directories(file.parent_path());
		std::ofstream(file, std::ios::binary) << text;
	};
	const std::string png = "\x89PNG\r\n\x1A\n" + std::string("\0binary", 7), jpeg = "\xFF\xD8\xFF\xE0picture";
	put(games / "in/png.iso", "disc");
	put(games / "in/png.jpg", png); // what it is, not what it is called
	put(games / "in/jpeg.iso", "disc");
	put(games / "in/jpeg.jpg", jpeg);
	put(games / "in/text.iso", "disc");
	put(games / "in/text.png", "<svg onload=alert(1)>");
	put(games / "in/huge.iso", "disc");
	put(games / "in/huge.jpg", jpeg);
	put(games / "in/bare.iso", "disc");
	put(games / "in/linked.iso", "disc");
	put(games / "in/linked.jpg", jpeg);
	put(games / "out.jpg", jpeg);
	library::SharedFolders shared([](const std::string &path, library::SharedItem *item) {
		item->path = path;
		return true;
	});
	shared.setFolders({ (games / "in").u8string() });
	CHECK(shared.scan());
	WebRemoteServer::Backend backend;
	backend.library = [&]() { return shared.listing(); };
	backend.librarySummary = [&]() { return shared.summary(); };
	std::atomic<int> asked { 0 };
	backend.libraryCover = [&](const std::string &id, std::string *bytes, std::string *version) {
		++asked;
		return shared.cover(id, bytes, version);
	};
	fixture.server.setBackend(backend);
	fixture.pair();
	const auto get = [&](const std::string &target, const std::string &headers) {
		return rawRequest(fixture.server.port(), fixture.request("GET", target, headers));
	};
	const RawResponse listed = get("/api/library", fixture.authHeaders());
	CHECK_EQ(listed.status, 200);
	std::map<std::string, std::string> links; // by name, as the page writes them
	const Json items = listed.json()["items"];
	for(size_t i = 0; i < items.size(); ++i)
		links[items.at(i)["title"].toString()] =
			"/api/library/cover?id=" + items.at(i)["id"].toString() + "&v=" + items.at(i)["cover"].toString();
	const auto cover = [&](const std::string &name) { return get(links.at(name), fixture.authHeaders()); };

	RawResponse response = cover("png.iso");
	CHECK_EQ(response.status, 200);
	CHECK_EQ(response.header("Content-Type"), std::string("image/png"));
	CHECK_EQ(response.header("Cache-Control"), std::string("private, max-age=31536000, immutable"));
	CHECK_EQ(response.header("X-Content-Type-Options"), std::string("nosniff"));
	CHECK(response.body == png);
	response = cover("jpeg.iso");
	CHECK_EQ(response.status, 200);
	CHECK_EQ(response.header("Content-Type"), std::string("image/jpeg"));
	CHECK(response.body == jpeg);
	// Any other version, or none, is not kept.
	const std::string bare = links.at("jpeg.iso").substr(0, links.at("jpeg.iso").find("&v="));
	for(const char *version : { "", "&v=", "&v=0" })
	{
		response = get(bare + version, fixture.authHeaders());
		CHECK_EQ(response.status, 200);
		CHECK_EQ(response.header("Cache-Control"), std::string("no-store"));
	}
	response = cover("text.iso");
	CHECK_EQ(response.status, 404);
	CHECK(response.body.find("svg") == std::string::npos);
	CHECK_EQ(cover("bare.iso").status, 404);

	// Grown, or turned into a link, since the list was made.
	put(games / "in/huge.jpg", jpeg + std::string(library::SharedFolders::kMostCoverBytes, 'x'));
	CHECK_EQ(cover("huge.iso").status, 404);
	CHECK_EQ(cover("linked.iso").status, 200);
	fs::remove(games / "in/linked.jpg");
	std::error_code ec;
	fs::create_symlink(games / "out.jpg", games / "in/linked.jpg", ec);
	if(ec)
		std::cout << "[skip] no symbolic links here" << std::endl;
	CHECK_EQ(cover("linked.iso").status, 404);

	const int before = asked.load();
	for(const char *id : { "", "../in/jpeg.jpg", "%2e%2e%2fout.jpg", "C:/out.jpg", "a%00b" })
		CHECK_EQ(get(std::string("/api/library/cover?id=") + id, fixture.authHeaders()).status, 400);
	CHECK_EQ(get("/api/library/cover", fixture.authHeaders()).status, 400);
	CHECK_EQ(get(links.at("jpeg.iso"), "").status, 401);
	CHECK_EQ(fixture.post("/api/library/cover", "{}").status, 405);
	const std::string state = fixture.getState().json()["library"].dump();
	CHECK_EQ(state, shared.summary().dump());
	CHECK_EQ(fixture.getState().json()["library"]["rev"].toString(), listed.json()["rev"].toString());
	CHECK_EQ(fixture.getState().json()["library"]["counts"]["pc"].toInt(), int64_t(6));
	fixture.server.setPermissions({ WebRemoteServer::Permission::Captures });
	CHECK_EQ(cover("jpeg.iso").status, 403);
	CHECK(!fixture.getState().json().contains("library"));
	CHECK_EQ(asked.load(), before);
	fixture.server.setPermissions({ WebRemoteServer::Permission::Library });
	CHECK_EQ(cover("jpeg.iso").status, 200);
	CHECK_EQ(get("/api/library/cover?id=" + std::string(32, '0'), fixture.authHeaders()).status, 404);

	// An app without covers, as today's.
	fixture.server.setBackend({});
	CHECK_EQ(cover("jpeg.iso").status, 404);
	CHECK(!fixture.getState().json().contains("library"));
	fixture.server.stop();
	fs::remove_all(games, ec);
}

ORBISLINK_TEST(covers_are_read_one_at_a_time_and_hold_nothing_else_up)
{
	Fixture fixture("coveronce");
	std::promise<void> release;
	const std::shared_future<void> released = release.get_future().share();
	std::atomic<int> now { 0 }, most { 0 }, asked { 0 };
	WebRemoteServer::Backend backend;
	backend.library = []() { return Json::makeObject(); };
	backend.libraryCover = [&](const std::string &, std::string *bytes, std::string *) {
		most = std::max(most.load(), ++now);
		++asked;
		released.wait();
		--now;
		*bytes = "\xFF\xD8\xFF";
		return true;
	};
	fixture.server.setBackend(backend);
	fixture.pair();
	const auto cover = [&]() {
		return rawRequest(fixture.server.port(), fixture.request("GET", "/api/library/cover?id=a1", fixture.authHeaders())).status;
	};
	std::future<int> one = std::async(std::launch::async, cover), two = std::async(std::launch::async, cover);
	for(int i = 0; i < 500 && asked.load() == 0; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	const RawResponse listed =
		rawRequest(fixture.server.port(), fixture.request("GET", "/api/library", fixture.authHeaders()));
	CHECK_EQ(listed.status, 200);
	CHECK_EQ(fixture.getState().status, 200);
	const int refused = cover(); // the disk does not answer: it is told, not left waiting
	release.set_value();
	CHECK_EQ(refused, 503);
	const int first = one.get(), second = two.get(); // one was being read, the other waited too long as well
	CHECK(first == 200 || second == 200);
	CHECK_EQ(most.load(), 1);
	CHECK_EQ(cover(), 200);
}

ORBISLINK_TEST(a_cover_the_disk_never_gives_holds_nobody)
{
	// What the callback uses outlives the test: it may still be reading then.
	const auto release = std::make_shared<std::promise<void>>();
	const auto released = std::make_shared<std::shared_future<void>>(release->get_future().share());
	const auto asked = std::make_shared<std::atomic<int>>(0);
	Fixture fixture("coverstuck");
	fixture.server.setPermissions({ WebRemoteServer::Permission::Library });
	WebRemoteServer::Backend backend;
	backend.libraryCover = [released, asked](const std::string &, std::string *bytes, std::string *) {
		++*asked;
		released->wait();
		*bytes = "\xFF\xD8\xFF";
		return true;
	};
	fixture.server.setBackend(backend);
	fixture.pair();
	const std::string request = fixture.request("GET", "/api/library/cover?id=a1", fixture.authHeaders());
	const uint16_t port = fixture.server.port();
	const auto cover = [request, port]() { return rawRequest(port, request).status; };
	std::future<int> reading = std::async(std::launch::async, cover);
	for(int i = 0; i < 500 && asked->load() == 0; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	CHECK_EQ(asked->load(), 1);
	// Turned off meanwhile: what was being read is not sent, and nothing more is read.
	std::future<int> waiting = std::async(std::launch::async, cover);
	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	fixture.server.setPermissions({});
	CHECK_EQ(waiting.get(), 403);
	const auto before = std::chrono::steady_clock::now();
	fixture.server.stop();
	CHECK(std::chrono::steady_clock::now() - before < std::chrono::seconds(3));
	CHECK(reading.get() != 200);
	CHECK_EQ(asked->load(), 1);
	release->set_value();
}

ORBISLINK_TEST(an_upload_ends_when_it_is_no_longer_allowed)
{
	for(const bool removed : { false, true })
	{
		LibraryFixture fixture("uploadended");
		socket_t sock = connectTo(fixture.server.port());
		sendRaw(sock, "POST /api/upload?path=big.pkg HTTP/1.1\r\nHost: " + fixture.host() + "\r\n" + fixture.authHeaders()
				+ "Content-Type: application/octet-stream\r\nContent-Length: 100000000\r\n\r\n");
		std::thread later([&]() {
			std::this_thread::sleep_for(std::chrono::milliseconds(300));
			if(removed)
				fixture.server.revokeAllSessions();
			else
				fixture.server.setPermissions({});
		});
		const auto started = std::chrono::steady_clock::now();
		const RawResponse response = trickle(sock, 50, 20000);
		later.join();
		closeSocketHandle(sock);
		CHECK_EQ(response.status, removed ? 401 : 403);
		CHECK(millisSince(started) >= 300);
		CHECK(millisSince(started) < 15000); // not by the trickle running out
		CHECK(fixture.filesOnDisk().empty());
		CHECK_EQ(fixture.server.reservedUploadBytes(), int64_t(0));
	}
}

// Hours of a large file are not thrown away because the session's time ran out.
ORBISLINK_TEST(an_upload_goes_on_to_its_end_past_the_sessions_time)
{
	WebRemoteServer::Config config;
	config.sessionLifetimeSeconds = 1;
	LibraryFixture fixture("uploadexpired", config);
	socket_t sock = connectTo(fixture.server.port());
	sendRaw(sock, "POST /api/upload?path=big.bin HTTP/1.1\r\nHost: " + fixture.host() + "\r\n" + fixture.authHeaders()
			+ "Content-Type: application/octet-stream\r\nContent-Length: 30\r\n\r\n");
	const RawResponse response = [&]() {
		for(int i = 0; i < 30; ++i)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(70));
			sendRaw(sock, "x");
		}
		return readResponse(sock);
	}();
	closeSocketHandle(sock);
	CHECK_EQ(response.status, 201);
	CHECK_EQ(fixture.library().status, 401); // for anything new it has to pair again
}

ORBISLINK_TEST(no_game_is_named_while_the_library_is_off)
{
	Fixture fixture("stateoff");
	WebRemoteServer::Backend backend;
	backend.state = []() {
		return Json::parse(R"({"console":{"name":"Living room"},"queue":[{"title":"A game"}],"history":[{"title":"A game"}],"statusMessage":"A game was sent"})");
	};
	fixture.server.setBackend(backend);
	fixture.pair();
	CHECK_EQ(fixture.upload("A game.pkg", "abc").status, 201);
	CHECK_EQ(fixture.getState().json()["uploads"].size(), size_t(1));
	CHECK_EQ(fixture.getState().json()["app"]["queue"].size(), size_t(1));

	fixture.server.setPermissions({});
	const RawResponse state = fixture.getState();
	CHECK_EQ(state.status, 200);
	CHECK(state.body.find("A game") == std::string::npos);
	CHECK(state.json()["app"]["queue"].isArray());
	CHECK(state.json()["app"]["history"].isArray());
	CHECK(state.json()["uploads"].isArray());
	CHECK_EQ(state.json()["app"]["console"]["name"].toString(), std::string("Living room"));

	fixture.server.setPermissions({ WebRemoteServer::Permission::Library });
	CHECK_EQ(fixture.getState().json()["uploads"].size(), size_t(1));
}

ORBISLINK_TEST(two_taps_install_once)
{
	const std::string turned = R"({"items":["b2","a1"],"console":"3f9a1c07"})";
	LibraryFixture fixture("twotaps");
	// One after the other.
	CHECK_EQ(fixture.install(kInstall).status, 202);
	const auto accepted = std::chrono::steady_clock::now();
	const int again = fixture.install(turned).status;
	CHECK_EQ(again, 202);
	CHECK(fixture.installs.load() == 1 || millisSince(accepted) >= 1900); // or a very slow machine
	// Another console, or other items, is another request.
	int before = fixture.installs.load();
	CHECK_EQ(fixture.install(R"({"console":"3f9a1c08","items":["a1","b2"]})").status, 202);
	CHECK_EQ(fixture.install(R"({"console":"3f9a1c07","items":["a1"]})").status, 202);
	CHECK_EQ(fixture.installs.load(), before + 2);
	// Later on it is meant.
	std::this_thread::sleep_for(std::chrono::milliseconds(2100));
	before = fixture.installs.load();
	CHECK_EQ(fixture.install(kInstall).status, 202);
	CHECK_EQ(fixture.installs.load(), before + 1);
	// A session that ended leaves nothing to the next one.
	fixture.post("/api/logout", "{}");
	fixture.pair();
	CHECK_EQ(fixture.install(kInstall).status, 202);
	CHECK_EQ(fixture.installs.load(), before + 2);
}

ORBISLINK_TEST(a_second_tap_waits_for_the_first_ones_answer)
{
	using Answer = LibraryFixture::Answer;
	LibraryFixture fixture("tapsatonce");
	const std::string firstCookie = fixture.cookie;
	const std::string firstCsrf = fixture.csrf;
	fixture.pair(); // another device, with the session the fixture now speaks for
	const std::string asFirst = "Cookie: " + firstCookie + "\r\nX-OrbisLink-CSRF: " + firstCsrf
		+ "\r\nContent-Type: application/json\r\n";
	std::promise<void> release;
	const std::shared_future<void> released = release.get_future().share();
	fixture.answer = [released]() {
		released.wait();
		return Answer { Answer::Result::Accepted, "", "", -1 };
	};
	auto waitForInstalls = [&](int count) {
		for(int i = 0; i < 500 && fixture.installs.load() < count; ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		CHECK_EQ(fixture.installs.load(), count);
	};
	auto tap = [&]() {
		return std::async(std::launch::async, [&]() {
			return rawRequest(fixture.server.port(), fixture.request("POST", "/api/library/install", asFirst, kInstall)).status;
		});
	};
	std::future<int> one = tap();
	waitForInstalls(1);
	std::future<int> two = tap();
	// The same from another device is its own.
	std::future<int> other = std::async(std::launch::async, [&]() { return fixture.install(kInstall).status; });
	waitForInstalls(2);
	CHECK(two.wait_for(std::chrono::milliseconds(300)) == std::future_status::timeout);
	release.set_value();
	CHECK_EQ(one.get(), 202);
	CHECK_EQ(two.get(), 202);
	CHECK_EQ(other.get(), 202);
	CHECK_EQ(fixture.installs.load(), 2);
}

ORBISLINK_TEST(a_client_from_outside_gives_its_place_back)
{
	// Only where this machine has 192.0.2.5 itself (ip addr add 192.0.2.5/32
	// dev lo): loopback has no address from outside the local network.
	WebRemoteServer::Config config;
	config.maxConnections = 1;
	Fixture fixture("outside", config);
	socket_t outside = connectFrom(fixture.server.port(), "192.0.2.5");
	if(outside == ORBISLINK_INVALID_SOCKET)
		return;
	const auto started = std::chrono::steady_clock::now();
	char first = 0;
	CHECK_EQ(recv(outside, &first, 1, MSG_PEEK), 1); // refused, and stays open
	const std::string page = fixture.request("GET", "/", "");
	int status = 503;
	while(status == 503 && millisSince(started) < 15000)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		status = rawRequest(fixture.server.port(), page).status;
	}
	CHECK_EQ(status, 200);
	CHECK(millisSince(started) < config.refusedDrainMs / 2);
	CHECK_EQ(readResponse(outside).status, 403);
	closeSocketHandle(outside);
}

namespace {

using Permission = WebRemoteServer::Permission;

constexpr int64_t kMiB = 1024 * 1024;
const std::string kOnConsole = "console=3f9a1c07";
const std::string kFile = "/api/captures/file?" + kOnConsole + "&id=";

// A console with captures that counts what it is asked. Each byte of a file
// says where it is from, so that a wrong part of it shows.
struct CapturesFixture : Fixture
{
	using Answer = WebRemoteServer::LibraryAnswer;
	std::atomic<int> asked { 0 }; // listings, pictures and files opened
	std::atomic<int> reads { 0 };
	std::atomic<size_t> largestRead { 0 };
	std::atomic<int64_t> size { 1000 };
	std::string type = "video/mp4";
	std::string name = "Game.mp4";
	Answer answer { Answer::Result::Accepted, "", "" };
	std::function<void()> whileAsked = []() {};
	std::function<bool(int64_t, size_t, std::vector<uint8_t> *)> read;
	// Held by each file the server has open.
	std::shared_ptr<int> open = std::make_shared<int>(0);

	static uint8_t byteAt(int64_t offset) { return static_cast<uint8_t>((offset * 31) ^ (offset >> 8) ^ (offset >> 20)); }
	static bool fill(int64_t offset, size_t length, std::vector<uint8_t> *bytes)
	{
		for(size_t i = 0; i < length; ++i)
			bytes->push_back(byteAt(offset + static_cast<int64_t>(i)));
		return true;
	}

	explicit CapturesFixture(const std::string &name, WebRemoteServer::Config config = WebRemoteServer::Config())
		: Fixture(name, config), read(fill)
	{
		const auto ask = [this](const std::string &console) {
			++asked;
			server.sessionCount(); // would wait for ever if the server's mutex were held
			whileAsked();
			return console == "3f9a1c07" ? answer : Answer();
		};
		WebRemoteServer::Backend backend;
		backend.captures = [ask](const std::string &console, Json *list) {
			*list = Json::parse(R"({"captures":[{"id":"c1","name":"Game.mkv","kind":"video"}]})");
			return ask(console);
		};
		backend.captureThumb = [ask](const std::string &console, const std::string &id, WebRemoteServer::Asset *picture) {
			*picture = { id == "odd" ? "image/svg+xml" : "image/jpeg", "small" };
			return ask(console);
		};
		backend.captureOpen = [this, ask](const std::string &console, const std::string &, WebRemoteServer::CaptureFile *file) {
			file->size = size.load();
			file->contentType = type;
			file->name = this->name;
			file->read = [this, held = open](int64_t offset, size_t length, std::vector<uint8_t> *bytes) {
				++reads;
				largestRead.store(std::max(largestRead.load(), length));
				server.sessionCount();
				return read(offset, length, bytes);
			};
			return ask(console);
		};
		server.setBackend(backend);
		server.setPermissions({ Permission::Captures });
		pair();
	}
	~CapturesFixture() { server.stop(); }

	RawResponse get(const std::string &target, const std::string &headers = std::string()) const
	{
		return rawRequest(server.port(), request("GET", target, "Cookie: " + cookie + "\r\n" + headers));
	}
	// Asks for the file and reads its start, no more.
	socket_t play(socket_t sock) const
	{
		sendRaw(sock, request("GET", kFile + "c1", "Cookie: " + cookie + "\r\n"));
		char start[12] = { 0 };
		CHECK_EQ(recv(sock, start, sizeof(start), 0), int(sizeof(start)));
		CHECK_EQ(std::string(start, sizeof(start)), std::string("HTTP/1.1 200"));
		return sock;
	}
	socket_t play() const { return play(connectTo(server.port())); }
	// How long until the server has no file open, or -1 after 8 s.
	int64_t untilClosed() const
	{
		const auto started = std::chrono::steady_clock::now();
		while(open.use_count() > 1)
		{
			if(millisSince(started) > 8000)
				return -1;
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		return millisSince(started);
	}
};

std::string bytesOf(int64_t first, int64_t last)
{
	std::string text;
	for(int64_t i = first; i <= last; ++i)
		text.push_back(static_cast<char>(CapturesFixture::byteAt(i)));
	return text;
}

} // namespace

ORBISLINK_TEST(captures_are_listed_shown_and_read)
{
	CapturesFixture fixture("captures");
	CHECK_EQ(fixture.getState().json()["can"].dump(), std::string(R"(["captures"])"));
	const RawResponse list = fixture.get("/api/captures?console=3F9A1C07");
	CHECK_EQ(list.status, 200);
	CHECK_EQ(list.json()["captures"].at(0)["id"].toString(), std::string("c1"));
	const RawResponse picture = fixture.get("/api/captures/thumb?" + kOnConsole + "&id=c1");
	CHECK_EQ(picture.status, 200);
	CHECK_EQ(picture.header("Content-Type"), std::string("image/jpeg"));
	CHECK_EQ(picture.body, std::string("small"));
	const RawResponse file = fixture.get(kFile + "c1");
	CHECK_EQ(file.status, 200);
	CHECK_EQ(file.header("Content-Type"), std::string("video/mp4"));
	CHECK_EQ(file.header("Content-Length"), std::string("1000"));
	CHECK_EQ(file.header("Accept-Ranges"), std::string("bytes"));
	CHECK(file.header("Content-Disposition").empty());
	CHECK(file.body == bytesOf(0, 999));
	for(const RawResponse &response : { list, picture, file })
	{
		CHECK_EQ(response.header("Cache-Control"), std::string("no-store"));
		CHECK_EQ(response.header("X-Content-Type-Options"), std::string("nosniff"));
		CHECK_EQ(response.header("Cross-Origin-Resource-Policy"), std::string("same-origin"));
		CHECK(startsWith(response.header("Content-Security-Policy"), "default-src 'none'"));
		CHECK(response.header("Content-Security-Policy").find("media-src 'self';") != std::string::npos);
	}

	// Nothing from a console is ever a page.
	CHECK_EQ(fixture.get("/api/captures/thumb?" + kOnConsole + "&id=odd").header("Content-Type"),
		std::string("application/octet-stream"));
	const std::pair<const char *, const char *> types[] = { { "image/png", "image/png" }, { "video/webm", "video/webm" },
		{ "Image/JPEG; x=y", "image/jpeg" }, { "text/html", "application/octet-stream" },
		{ "video/mp4\r\nX-Bad: 1", "application/octet-stream" }, { "", "application/octet-stream" } };
	for(const auto &type : types)
	{
		fixture.type = type.first;
		const RawResponse response = fixture.get(kFile + "c1");
		CHECK_EQ(response.header("Content-Type"), std::string(type.second));
		CHECK(response.header("X-Bad").empty());
	}

	// Whole over many pieces, none of them larger than 1 MiB, and with a
	// reader that gives less than asked for.
	fixture.size = 3 * kMiB + 5;
	const std::string whole = bytesOf(0, 3 * kMiB + 4);
	CHECK(fixture.get(kFile + "c1").body == whole);
	CHECK_EQ(fixture.largestRead.load(), size_t(kMiB));
	fixture.read = [](int64_t offset, size_t length, std::vector<uint8_t> *bytes) {
		return CapturesFixture::fill(offset, std::min<size_t>(length, 100 * 1000), bytes);
	};
	CHECK(fixture.get(kFile + "c1").body == whole);
	fixture.size = 0;
	const RawResponse empty = fixture.get(kFile + "c1");
	CHECK_EQ(empty.status, 200);
	CHECK_EQ(empty.header("Content-Length"), std::string("0"));
}

ORBISLINK_TEST(a_refused_captures_request_never_reaches_the_app)
{
	CapturesFixture fixture("capturesrefused");
	const uint16_t port = fixture.server.port();
	const std::string cookie = "Cookie: " + fixture.cookie + "\r\n";
	for(const std::string path : { "/api/captures", "/api/captures/thumb", "/api/captures/file" })
	{
		const std::string target = path + "?" + kOnConsole + "&id=c1";
		CHECK_EQ(rawRequest(port, fixture.request("GET", target, "")).status, 401);
		CHECK_EQ(rawRequest(port, fixture.request("HEAD", target, cookie)).status, 405);
		CHECK_EQ(rawRequest(port, fixture.request("POST", target, fixture.authHeaders())).status, 405);
		// What another site makes a browser ask for, even with the cookie.
		for(const std::string site : { "cross-site", "same-site" })
			CHECK_EQ(fixture.get(target, "Sec-Fetch-Site: " + site + "\r\nSec-Fetch-Dest: video\r\n").status, 403);
		CHECK_EQ(fixture.get(target, "Origin: http://other.example\r\n").status, 403);
		CHECK_EQ(fixture.get(target, "Origin: http://127.0.0.1:1\r\n").status, 403);
		CHECK_EQ(rawRequest(port, "GET " + target + " HTTP/1.1\r\nHost: rebind.example:" + std::to_string(port) + "\r\n"
				+ cookie + "\r\n").status, 421);
		for(const std::string console : { "", "?console=", "?console=3f9a1c0", "?console=3f9a1c077", "?console=3f9a1c0g",
				"?console=192.0.2.10" })
			CHECK_EQ(fixture.get(path + console + (console.empty() ? "?" : "&") + "id=c1").status, 400);
		if(path != "/api/captures")
			for(const std::string id : { "", "&id=", "&id=../c1", "&id=%2Fuser%2Fc1.mp4", "&id=c1%0d%0a", "&id=c1%00" })
				CHECK_EQ(fixture.get(path + "?" + kOnConsole + id).status, 400);
		CHECK_EQ(fixture.get(path + "?" + kOnConsole + "&id=" + std::string(129, 'a')).status,
			path == "/api/captures" ? 200 : 400);

		// Off, whatever else is on; said before anything about the request.
		fixture.asked = 0;
		fixture.server.setPermissions(
			{ Permission::Library, Permission::StoreCheats, Permission::Payloads, Permission::Delete });
		CHECK_EQ(fixture.get(target).status, 403);
		CHECK_EQ(fixture.get(path).status, 403);
		fixture.server.setPermissions({ Permission::Captures });
		CHECK_EQ(fixture.asked.load(), 0);
	}
	CHECK_EQ(fixture.reads.load(), 0);
	// The page's own requests are not taken for another site's.
	const std::string origin = "Origin: http://" + fixture.host() + "\r\n";
	CHECK_EQ(fixture.get(kFile + "c1", "Sec-Fetch-Site: same-origin\r\nSec-Fetch-Dest: video\r\n" + origin).status, 200);

	// Off until it is turned on, and not offered by an app that has only part of it.
	Fixture without("capturesnone");
	without.pair();
	const std::string own = "Cookie: " + without.cookie + "\r\n";
	const std::string ask = without.request("GET", "/api/captures?" + kOnConsole, own);
	CHECK_EQ(rawRequest(without.server.port(), ask).status, 403);
	without.server.setPermissions({ Permission::Captures });
	CHECK_EQ(rawRequest(without.server.port(), ask).status, 409);
	WebRemoteServer::Backend part;
	part.captures = [](const std::string &, Json *) { return CapturesFixture::Answer(); };
	without.server.setBackend(part);
	CHECK_EQ(rawRequest(without.server.port(), ask).status, 409);
	CHECK_EQ(without.getState().json()["can"].size(), size_t(0));
}

ORBISLINK_TEST(what_a_console_says_of_its_captures_stays_here)
{
	using Answer = CapturesFixture::Answer;
	CapturesFixture fixture("captureswords");
	const std::string secret = "ftp://192.0.2.10:2121/user/av_contents/video/CUSA00000/Game.mp4";
	for(const std::string target : { "/api/captures?console=3f9a1c07", "/api/captures/thumb?console=3f9a1c07&id=c1",
			"/api/captures/file?console=3f9a1c07&id=c1" })
	{
		std::string other = target;
		other.replace(other.find("3f9a1c07"), 8, "00000000");
		CHECK_EQ(fixture.get(other).status, 404);
		fixture.answer = { Answer::Result::Unknown, "", secret };
		RawResponse response = fixture.get(target);
		CHECK_EQ(response.status, 404);
		CHECK(response.body.find("192.0.2.10") == std::string::npos);
		fixture.answer = { Answer::Result::Question, "off", secret };
		response = fixture.get(target);
		CHECK_EQ(response.status, 409);
		CHECK_EQ(response.json()["code"].toString(), std::string("off"));
		CHECK(response.body.find("192.0.2.10") == std::string::npos);
		fixture.answer = { Answer::Result::Accepted, "", "" };
		fixture.whileAsked = [&]() { throw std::runtime_error(secret); };
		response = fixture.get(target);
		CHECK_EQ(response.status, 500);
		CHECK(response.body.find("192.0.2.10") == std::string::npos);
		// Turned off, or the device removed, while the console was answering.
		fixture.whileAsked = [&]() { fixture.server.setPermissions({}); };
		CHECK_EQ(fixture.get(target).status, 403);
		fixture.server.setPermissions({ Permission::Captures });
		fixture.whileAsked = [&]() { fixture.server.revokeAllSessions(); };
		CHECK_EQ(fixture.get(target).status, 401);
		fixture.whileAsked = []() {};
		fixture.pair();
	}
	CHECK_EQ(fixture.reads.load(), 0);
	CHECK_EQ(fixture.get(kFile + "c1").status, 200); // each gave its place back
}

ORBISLINK_TEST(a_capture_is_read_from_where_it_is_asked)
{
	CapturesFixture fixture("capturesrange");
	struct Case
	{
		const char *range;
		int status;
		int64_t first, last;
	};
	const Case cases[] = {
		{ "bytes=0-", 206, 0, 999 },
		{ "bytes=0-0", 206, 0, 0 },
		{ "bytes=0-1", 206, 0, 1 },
		{ "bytes=10-19", 206, 10, 19 },
		{ "Bytes=990-", 206, 990, 999 },
		{ "bytes=999-", 206, 999, 999 },
		{ "bytes=990-5000", 206, 990, 999 },
		{ "bytes=990-99999999999999999999", 206, 990, 999 },
		{ "bytes=-1", 206, 999, 999 },
		{ "bytes=-300", 206, 700, 999 },
		{ "bytes=-1000", 206, 0, 999 },
		{ "bytes=-99999999999999999999", 206, 0, 999 },
		{ "bytes=1000-", 416, 0, 0 },
		{ "bytes=1000-1001", 416, 0, 0 },
		{ "bytes=99999999999999999999-", 416, 0, 0 },
		{ "bytes=-0", 416, 0, 0 },
		{ "bytes=0-1,5-9", 200, 0, 999 },
		{ "bytes=20-10", 200, 0, 999 },
		{ "bytes=-", 200, 0, 999 },
		{ "bytes=", 200, 0, 999 },
		{ "bytes=5", 200, 0, 999 },
		{ "bytes=a-9", 200, 0, 999 },
		{ "bytes=1-9x", 200, 0, 999 },
		{ "bytes=--5", 200, 0, 999 },
		{ "-5", 200, 0, 999 },
		{ "items=0-1", 200, 0, 999 },
		{ "", 200, 0, 999 },
	};
	for(const Case &one : cases)
	{
		const RawResponse response = fixture.get(kFile + "c1", std::string("Range: ") + one.range + "\r\n");
		std::string part;
		if(one.status == 206)
			part = "bytes " + std::to_string(one.first) + "-" + std::to_string(one.last) + "/1000";
		else if(one.status == 416)
			part = "bytes */1000";
		const bool right = response.status == one.status && response.header("Content-Range") == part
			&& response.header("Content-Length") == std::to_string(response.body.size())
			&& (one.status == 416 || response.body == bytesOf(one.first, one.last));
		if(!right)
			orbislink_test::failCheck(one.range, __FILE__, __LINE__, std::to_string(response.status) + " "
				+ response.header("Content-Range"));
	}
	// Two of them, or one tied to a version that no answer here ever named.
	CHECK_EQ(fixture.get(kFile + "c1", "Range: bytes=0-1\r\nRange: bytes=5-6\r\n").status, 200);
	CHECK_EQ(fixture.get(kFile + "c1", "Range: bytes=0-1\r\nIf-Range: \"x\"\r\n").status, 200);
	fixture.size = 0;
	for(const std::string range : { "0-", "-5" })
		CHECK_EQ(fixture.get(kFile + "c1", "Range: bytes=" + range + "\r\n").status, 416);

	// Past 4 GiB, and only what was asked for is read.
	fixture.size = int64_t(6) * 1024 * kMiB;
	fixture.reads = 0;
	const RawResponse deep = fixture.get(kFile + "c1", "Range: bytes=5000000000-5000000099\r\n");
	CHECK_EQ(deep.status, 206);
	CHECK_EQ(deep.header("Content-Range"), std::string("bytes 5000000000-5000000099/6442450944"));
	CHECK(deep.body == bytesOf(5000000000, 5000000099));
	CHECK_EQ(fixture.reads.load(), 1);
}

ORBISLINK_TEST(a_capture_saved_has_a_safe_name)
{
	CapturesFixture fixture("capturesname");
	const std::pair<const char *, const char *> names[] = {
		{ "Game_1.mp4", "filename=\"Game_1.mp4\"; filename*=UTF-8''Game_1.mp4" },
		{ "A;b='c' 100%.mp4", "filename=\"A;b='c' 100_.mp4\"; filename*=UTF-8''A%3Bb%3D%27c%27%20100%25.mp4" },
		{ "Jo\xC3\xA3o.jpg", "filename=\"Jo__o.jpg\"; filename*=UTF-8''Jo%C3%A3o.jpg" },
		{ "a\"b.jpg", "filename=\"a_b.jpg\"; filename*=UTF-8''a_b.jpg" },
		{ "a\r\nSet-Cookie: x=1.jpg", "filename=\"a__Set-Cookie_ x=1.jpg\"; filename*=UTF-8''a__Set-Cookie_%20x%3D1.jpg" },
		{ "/user/av_contents/video/CUSA00000/x.mp4", "filename=\"x.mp4\"; filename*=UTF-8''x.mp4" },
		{ "C:\\Users\\someone\\x.mp4", "filename=\"x.mp4\"; filename*=UTF-8''x.mp4" },
		{ "a\xE2\x80\xAE" "gpj.exe", "filename=\"capture\"; filename*=UTF-8''capture" }, // shows as "aexe.jpg"
		{ "a\xFF.jpg", "filename=\"capture\"; filename*=UTF-8''capture" },
		{ "..", "filename=\"capture\"; filename*=UTF-8''capture" },
		{ "", "filename=\"capture\"; filename*=UTF-8''capture" },
	};
	for(const auto &name : names)
	{
		fixture.name = name.first;
		const RawResponse response = fixture.get(kFile + "c1&save=1");
		CHECK_EQ(response.status, 200);
		CHECK_EQ(response.header("Content-Disposition"), std::string("attachment; ") + name.second);
		CHECK(response.header("Set-Cookie").empty());
		CHECK_EQ(response.body.size(), size_t(1000));
	}
}

ORBISLINK_TEST(a_capture_on_its_way_ends_when_it_is_no_longer_allowed)
{
	// Read as it comes, and not read at all.
	for(const bool reading : { true, false })
		for(const std::string how : { "permission", "session", "logout", "stop", "gone" })
		{
			CapturesFixture fixture("capturesended");
			fixture.size = int64_t(6) * 1024 * kMiB;
			socket_t sock = fixture.play();
			std::atomic<bool> gone { false };
			std::atomic<int64_t> arrived { 0 };
			std::thread reader([&]() {
				std::vector<char> piece(64 * 1024);
				int got = 1;
				while(reading && got > 0 && !gone.load())
				{
					got = static_cast<int>(recv(sock, piece.data(), static_cast<int>(piece.size()), 0));
					arrived += std::max(0, got);
				}
			});
			std::this_thread::sleep_for(std::chrono::milliseconds(300));
			const long open = fixture.open.use_count();
			if(how == "permission")
				fixture.server.setPermissions({ Permission::Library });
			else if(how == "session")
				fixture.server.revokeAllSessions();
			else if(how == "logout")
				fixture.post("/api/logout", "{}");
			else if(how == "stop")
				fixture.server.stop();
			else
			{
				gone = true;
				reader.join();
				closeSocketHandle(sock);
			}
			const int64_t took = fixture.untilClosed();
			const int reads = fixture.reads.load();
			std::this_thread::sleep_for(std::chrono::milliseconds(500));
			int last = -1;
			if(how != "gone")
			{
				gone = took < 0;
				reader.join(); // the connection was closed too
				// What had not reached the phone yet never does.
				std::vector<char> piece(64 * 1024);
				while(!reading && (last = static_cast<int>(recv(sock, piece.data(), static_cast<int>(piece.size()), 0))) > 0)
					;
				closeSocketHandle(sock);
			}
			CHECK_EQ(open, 2L);
			if(took < 0 || took > 1500) // about half a second, on a busy machine
				orbislink_test::failCheck(how, __FILE__, __LINE__, std::to_string(took) + " ms");
			if(last != -1 && how != "stop") // macOS takes no option on a socket that stop() shut down
				orbislink_test::failCheck(how + (reading ? ", reading" : ", not reading"), __FILE__, __LINE__, "closed as if whole: " + std::to_string(last));
			CHECK(arrived.load() < fixture.size.load());
			CHECK_EQ(fixture.reads.load(), reads);
		}
}

ORBISLINK_TEST(a_capture_that_fails_halfway_is_never_taken_for_whole)
{
	CapturesFixture fixture("captureshalf");
	fixture.size = 5 * kMiB;
	const std::function<bool(std::vector<uint8_t> *)> failures[] = {
		[](std::vector<uint8_t> *) { return false; },
		[](std::vector<uint8_t> *) { return true; }, // nothing, where there was to be more
		[](std::vector<uint8_t> *bytes) { bytes->assign(3 * kMiB, 'x'); return true; }, // more than asked for
		[](std::vector<uint8_t> *) -> bool { throw std::runtime_error("/user/av_contents/x.mp4"); },
	};
	for(const auto &fail : failures)
	{
		fixture.read = [fail](int64_t offset, size_t length, std::vector<uint8_t> *bytes) {
			return offset < 2 * kMiB ? CapturesFixture::fill(offset, length, bytes) : fail(bytes);
		};
		const RawResponse half = fixture.get(kFile + "c1");
		CHECK_EQ(half.status, 200);
		CHECK_EQ(half.header("Content-Length"), std::to_string(5 * kMiB));
		CHECK(half.body.size() <= size_t(2 * kMiB));
		CHECK(half.body == bytesOf(0, static_cast<int64_t>(half.body.size()) - 1));
		// Before any of it was sent it can still be said.
		const RawResponse none = fixture.get(kFile + "c1&save=1", "Range: bytes=3000000-\r\n");
		CHECK_EQ(none.status, 503);
		CHECK(!none.json()["error"].toString().empty());
		CHECK(none.body.find("av_contents") == std::string::npos);
		CHECK(none.header("Content-Range").empty());
		CHECK(none.header("Content-Disposition").empty());
	}
	CHECK_EQ(fixture.open.use_count(), 1L);
}

ORBISLINK_TEST(captures_leave_room_for_the_page)
{
	CapturesFixture fixture("capturesroom");
	const uint16_t port = fixture.server.port();
	fixture.size = int64_t(6) * 1024 * kMiB;
	const socket_t one = fixture.play();
	const socket_t two = fixture.play();
	const int asked = fixture.asked.load();
	const RawResponse third = fixture.get(kFile + "c1", "Range: bytes=0-9\r\n");
	CHECK_EQ(third.status, 503);
	CHECK_EQ(third.header("Retry-After"), std::string("1"));
	CHECK_EQ(fixture.asked.load(), asked);
	CHECK_EQ(fixture.getState().status, 200);
	CHECK_EQ(fixture.get("/api/captures?" + kOnConsole).status, 200);
	// Another device has two of its own.
	const socket_t other = connectFrom(port, "127.0.0.2");
	if(other != ORBISLINK_INVALID_SOCKET)
		closeSocketHandle(fixture.play(other));

	// With the console slow over a picture too, there is still a place.
	std::promise<void> release;
	const std::shared_future<void> released = release.get_future().share();
	fixture.whileAsked = [released]() { released.wait(); };
	const int before = fixture.asked.load();
	std::future<int> picture = std::async(std::launch::async,
		[&]() { return fixture.get("/api/captures/thumb?" + kOnConsole + "&id=c1").status; });
	for(int i = 0; i < 500 && fixture.asked.load() == before; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	const int second = fixture.get("/api/captures/thumb?" + kOnConsole + "&id=c2").status;
	const int state = fixture.getState().status;
	release.set_value();
	CHECK_EQ(picture.get(), 200);
	CHECK_EQ(second, 503);
	CHECK_EQ(state, 200);
	CHECK_EQ(fixture.asked.load(), before + 1);

	closeSocketHandle(one);
	closeSocketHandle(two);
	CHECK(fixture.untilClosed() >= 0);
	closeSocketHandle(fixture.play());
}

ORBISLINK_TEST(a_phone_that_stops_reading_a_capture_gives_its_place_back)
{
	WebRemoteServer::Config config;
	config.bodyIdleTimeoutMs = 1000;
	CapturesFixture fixture("capturesidle", config);
	fixture.size = int64_t(6) * 1024 * kMiB;
	const socket_t stuck = fixture.play();
	CHECK(fixture.untilClosed() >= 900);
	closeSocketHandle(stuck);
}

TEST_MAIN()
