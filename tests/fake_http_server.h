// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A minimal HTTP server on 127.0.0.1 for the tests: answers each request by
// a handler, or by a recorded fixture (tests/fixtures/providers/*.json), and
// keeps the last request it received.
//
// A fixture lists routes: {"name", "method", "path", "status", "type",
// "body", "close"}. A request gets the first route whose method and path
// match ("*" matches any), unless prefer() picked another route of the same
// method and path; "close": true drops the connection without a reply.
//
// serveRoutes() reads a folder of per-route files instead
// (tests/fixtures/shadowmount): {route, method, responses: [{name,
// http_status, body}]}, each response a route named "<route>#<name>".

#include "orbislink/common/json.h"
#include "orbislink/net/socket_compat.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace orbislink::test {

struct FixtureRoute
{
	std::string name, method, path, type = "application/json", body;
	int status = 200;
	bool close = false;
};

// The routes of a fixture file; empty when it cannot be read.
inline std::vector<FixtureRoute> loadFixture(const std::string &file)
{
	std::ifstream in(file, std::ios::binary);
	std::stringstream text;
	text << in.rdbuf();
	std::vector<FixtureRoute> routes;
	const Json json = Json::parse(text.str());
	for(const Json &item : json["routes"].items())
	{
		FixtureRoute route;
		route.name = item["name"].toString();
		route.method = item["method"].toString();
		route.path = item["path"].toString();
		route.status = static_cast<int>(item["status"].toInt(200));
		if(item["type"].isString())
			route.type = item["type"].toString();
		route.body = item["body"].toString();
		route.close = item["close"].toLooseBool();
		routes.push_back(route);
	}
	return routes;
}

// The responses of every per-route file in `folder`, in file-name order.
inline std::vector<FixtureRoute> loadRouteFolder(const std::string &folder)
{
	std::vector<std::filesystem::path> files;
	for(const auto &entry : std::filesystem::directory_iterator(folder))
		if(entry.path().extension() == ".json")
			files.push_back(entry.path());
	std::sort(files.begin(), files.end());
	std::vector<FixtureRoute> routes;
	for(const auto &file : files)
	{
		std::ifstream in(file, std::ios::binary);
		std::stringstream text;
		text << in.rdbuf();
		const Json json = Json::parse(text.str());
		for(const Json &item : json["responses"].items())
		{
			FixtureRoute route;
			route.method = json["method"].toString();
			route.path = json["route"].toString();
			route.name = route.path + "#" + item["name"].toString();
			route.status = static_cast<int>(item["http_status"].toInt(200));
			route.body = item["body"].dump();
			routes.push_back(route);
		}
	}
	return routes;
}

class FakeHttpServer
{
public:
	struct Answer
	{
		int status = 200;
		std::string body;
		std::string type = "application/json";
		bool close = false; // drop the connection without a reply
		std::vector<std::string> headers; // extra lines ("Location: …")
	};
	using Handler = std::function<Answer(const std::string &method, const std::string &path, const std::string &body)>;

	FakeHttpServer() { initSocketsOnce(); }
	~FakeHttpServer() { stop(); }

	// `port` 0: one the system picks.
	bool start(uint16_t port = 0)
	{
		listen_ = socket(AF_INET, SOCK_STREAM, 0);
		if(listen_ == ORBISLINK_INVALID_SOCKET)
			return false;
		int reuse = 1;
		setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse), sizeof(reuse));
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(port);
		inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
		if(bind(listen_, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0)
			return false;
		if(::listen(listen_, 8) != 0)
			return false;
		socklen_t length = sizeof(addr);
		getsockname(listen_, reinterpret_cast<struct sockaddr *>(&addr), &length);
		port_ = ntohs(addr.sin_port);
		running_.store(true);
		thread_ = std::thread(&FakeHttpServer::loop, this);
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

	// Set before start().
	void setHandler(Handler handler) { handler_ = std::move(handler); }
	// Answers from a fixture's routes; false when it has none.
	bool serveFixture(const std::string &file)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		routes_ = loadFixture(file);
		return !routes_.empty();
	}
	// Answers from per-route folders; a later folder's route replaces an
	// earlier one's (1.7beta1's changes over 1.7). False when none was read.
	bool serveRoutes(const std::vector<std::string> &folders)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		routes_.clear();
		for(const std::string &folder : folders)
		{
			const std::vector<FixtureRoute> added = loadRouteFolder(folder);
			routes_.erase(std::remove_if(routes_.begin(), routes_.end(),
							  [&added](const FixtureRoute &old) {
								  return std::any_of(added.begin(), added.end(),
									  [&old](const FixtureRoute &route) { return route.path == old.path; });
							  }),
				routes_.end());
			routes_.insert(routes_.end(), added.begin(), added.end());
		}
		return !routes_.empty();
	}
	// Answers its method and path with the route of that name from now on.
	void prefer(const std::string &name)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(const FixtureRoute &route : routes_)
			if(route.name == name)
				for(const FixtureRoute &other : routes_)
					if(other.method == route.method && other.path == route.path)
						preferred_.erase(other.name);
		preferred_.insert(name);
	}
	// The fixture's route of that name ("" body when there is none).
	FixtureRoute route(const std::string &name) const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(const FixtureRoute &route : routes_)
			if(route.name == name)
				return route;
		return FixtureRoute();
	}

	uint16_t port() const { return port_; }
	std::string lastMethod() const { std::lock_guard<std::mutex> lock(mutex_); return lastMethod_; }
	std::string lastPath() const { std::lock_guard<std::mutex> lock(mutex_); return lastPath_; }
	std::string lastBody() const { std::lock_guard<std::mutex> lock(mutex_); return lastBody_; }
	std::string lastHeaders() const { std::lock_guard<std::mutex> lock(mutex_); return lastHeaders_; }
	// The body of the last request to `path` ("" when there was none).
	std::string lastBodyTo(const std::string &path) const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const auto found = bodies_.find(path);
		return found == bodies_.end() ? std::string() : found->second;
	}
	int requests() const { return requests_.load(); }
	// Connections accepted, with or without a request.
	int connections() const { return connections_.load(); }
	// How many requests went to `path`.
	int hits(const std::string &path) const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const auto found = hits_.find(path);
		return found == hits_.end() ? 0 : found->second;
	}

private:
	Answer fromFixture(const std::string &method, const std::string &path)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const FixtureRoute *found = nullptr;
		for(const FixtureRoute &route : routes_)
		{
			const bool matches = (route.method == "*" || route.method == method) && (route.path == "*" || route.path == path);
			if(!matches)
				continue;
			if(preferred_.count(route.name))
			{
				found = &route;
				break;
			}
			if(!found)
				found = &route;
		}
		Answer answer;
		if(!found)
		{
			answer.status = 404;
			answer.type = "text/plain";
			answer.body = "no fixture route";
			return answer;
		}
		answer.status = found->status;
		answer.body = found->body;
		answer.type = found->type;
		answer.close = found->close;
		return answer;
	}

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
			++connections_;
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
							contentLength = static_cast<size_t>(std::atoi(headers.c_str() + marker + 15));
					}
				}
				if(headerEnd != std::string::npos && request.size() >= headerEnd + 4 + contentLength)
					break;
			}
			if(headerEnd == std::string::npos)
			{
				closeSocketHandle(client);
				continue;
			}
			const size_t firstSpace = request.find(' ');
			const size_t secondSpace = request.find(' ', firstSpace + 1);
			const std::string method = request.substr(0, firstSpace);
			const std::string path = request.substr(firstSpace + 1, secondSpace - firstSpace - 1);
			const std::string body = request.substr(headerEnd + 4, contentLength);
			{
				std::lock_guard<std::mutex> lock(mutex_);
				lastMethod_ = method;
				lastPath_ = path;
				lastBody_ = body;
				lastHeaders_ = request.substr(0, headerEnd);
				bodies_[path] = body;
				++hits_[path];
			}
			++requests_;
			const Answer answer = handler_ ? handler_(method, path, body) : fromFixture(method, path);
			if(!answer.close)
			{
				std::string extra;
				for(const std::string &header : answer.headers)
					extra += header + "\r\n";
				const std::string response = "HTTP/1.1 " + std::to_string(answer.status)
					+ (answer.status == 200 ? " OK" : " Error") + "\r\nContent-Type: " + answer.type
					+ "\r\nContent-Length: " + std::to_string(answer.body.size()) + "\r\nConnection: close\r\n"
					+ extra + "\r\n" + answer.body;
				send(client, response.data(), static_cast<int>(response.size()), 0);
			}
			closeSocketHandle(client);
		}
	}

	socket_t listen_ = ORBISLINK_INVALID_SOCKET;
	uint16_t port_ = 0;
	std::atomic<bool> running_ { false };
	std::atomic<int> requests_ { 0 };
	std::atomic<int> connections_ { 0 };
	std::thread thread_;
	Handler handler_;
	mutable std::mutex mutex_;
	std::vector<FixtureRoute> routes_;
	std::set<std::string> preferred_;
	std::string lastMethod_, lastPath_, lastBody_, lastHeaders_;
	std::map<std::string, std::string> bodies_;
	std::map<std::string, int> hits_;
};

// A port nobody listens on: opened and closed to get one the system just freed.
inline uint16_t closedPort()
{
	FakeHttpServer server;
	server.start();
	const uint16_t port = server.port();
	server.stop();
	return port;
}

} // namespace orbislink::test
