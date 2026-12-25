// SPDX-License-Identifier: AGPL-3.0-or-later
//
// HTTP by hand, for the tests of the phone page: a request goes byte by byte
// as it is written, and the answer is read to its end.
#pragma once

#include "orbislink/common/json.h"
#include "orbislink/common/util.h"
#include "orbislink/net/socket_compat.h"

#include <cstdint>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <string>

namespace orbislink {
namespace test {

struct RawResponse
{
	int status = 0;
	std::string headers;
	std::string body;
	bool closed = false;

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
	Json json() const { return Json::parse(body); }
};

inline void setReceiveTimeout(socket_t sock, int ms)
{
#ifdef _WIN32
	DWORD value = static_cast<DWORD>(ms);
	setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&value), sizeof(value));
#else
	struct timeval value {};
	value.tv_sec = ms / 1000;
	value.tv_usec = (ms % 1000) * 1000;
	setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&value), sizeof(value));
#endif
}

inline socket_t connectTo(uint16_t port)
{
	initSocketsOnce();
	socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
	if(sock == ORBISLINK_INVALID_SOCKET)
		throw std::runtime_error("socket");
	struct sockaddr_in addr {};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(port);
	inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
	if(connect(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0)
	{
		closeSocketHandle(sock);
		throw std::runtime_error("connect");
	}
	setReceiveTimeout(sock, 10000);
	return sock;
}

inline bool sendRaw(socket_t sock, const std::string &data)
{
	size_t sent = 0;
	while(sent < data.size())
	{
		const int n = static_cast<int>(send(sock, data.data() + sent, static_cast<int>(data.size() - sent), 0));
		if(n <= 0)
			return false;
		sent += static_cast<size_t>(n);
	}
	return true;
}

inline RawResponse readResponse(socket_t sock)
{
	RawResponse response;
	std::string raw;
	char buffer[4096];
	for(;;)
	{
		const int received = static_cast<int>(recv(sock, buffer, sizeof(buffer), 0));
		if(received <= 0)
		{
			response.closed = received == 0;
			break;
		}
		raw.append(buffer, static_cast<size_t>(received));
	}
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

inline RawResponse rawRequest(uint16_t port, const std::string &request)
{
	socket_t sock = connectTo(port);
	sendRaw(sock, request);
	RawResponse response = readResponse(sock);
	closeSocketHandle(sock);
	return response;
}

} // namespace test
} // namespace orbislink
