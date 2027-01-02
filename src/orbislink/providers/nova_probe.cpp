// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/providers/nova_probe.h"

#include "orbislink/common/json.h"
#include "orbislink/common/util.h"
#include "orbislink/net/socket_compat.h"
#include "orbislink/update/version.h"

#include <random>
#include <regex>

namespace orbislink {

namespace {

// The hello is a few hundred bytes; anything far bigger is not it.
constexpr size_t kMaxHelloBytes = 64 * 1024;

std::string base64(const unsigned char *data, size_t size)
{
	static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string out;
	for(size_t i = 0; i < size; i += 3)
	{
		const uint32_t chunk = (static_cast<uint32_t>(data[i]) << 16)
			| (i + 1 < size ? static_cast<uint32_t>(data[i + 1]) << 8 : 0u)
			| (i + 2 < size ? static_cast<uint32_t>(data[i + 2]) : 0u);
		out += alphabet[(chunk >> 18) & 63];
		out += alphabet[(chunk >> 12) & 63];
		out += i + 1 < size ? alphabet[(chunk >> 6) & 63] : '=';
		out += i + 2 < size ? alphabet[chunk & 63] : '=';
	}
	return out;
}

int sendFlags()
{
#ifdef MSG_NOSIGNAL
	return MSG_NOSIGNAL; // a peer that hangs up must not take the app with it
#else
	return 0;
#endif
}

// The text comes from the console: bounded before the expression sees it.
NovaReleaseKind releaseKind(const std::string &text)
{
	static const std::regex shape("(0|[1-9][0-9]{0,4})(\\.(0|[1-9][0-9]{0,4})){2}(-dev\\.[1-9][0-9]{0,8}|(-local))?");
	std::smatch parts;
	if(text.size() > 32 || !std::regex_match(text, parts, shape))
		return NovaReleaseKind::Absent;
	return parts[5].matched ? NovaReleaseKind::Local : NovaReleaseKind::Release;
}

// Reads until `buffer` holds at least `wanted` bytes or the deadline passes.
bool readAtLeast(socket_t sock, std::string *buffer, size_t wanted, int64_t deadlineMs)
{
	while(buffer->size() < wanted)
	{
		const int64_t left = deadlineMs - monotonicMillis();
		if(left <= 0)
			return false;
		fd_set readSet;
		FD_ZERO(&readSet);
		FD_SET(sock, &readSet);
		struct timeval tv {};
		tv.tv_sec = static_cast<long>(left / 1000);
		tv.tv_usec = static_cast<long>((left % 1000) * 1000);
		if(select(selectFirstArgument(sock), &readSet, nullptr, nullptr, &tv) <= 0)
			return false;
		char chunk[2048];
		const auto n = ::recv(sock, chunk, sizeof(chunk), 0);
		if(n <= 0)
			return false;
		buffer->append(chunk, static_cast<size_t>(n));
	}
	return true;
}

} // namespace

NovaReleaseCheck checkNovaRelease(const std::string &bridgeRelease, const std::string &tag)
{
	NovaReleaseCheck check;
	check.kind = releaseKind(bridgeRelease);
	const std::string published = startsWith(tag, "v") ? tag.substr(1) : tag;
	if(check.kind == NovaReleaseKind::Release && releaseKind(published) == NovaReleaseKind::Release)
	{
		const int order = compareVersions(bridgeRelease, published);
		check.order = order < 0 ? NovaReleaseOrder::Older : order > 0 ? NovaReleaseOrder::Newer : NovaReleaseOrder::Same;
	}
	return check;
}

std::string novaRunningName(const NovaHello &hello)
{
	return hello.bridgeRelease.empty() ? hello.bridgeVersion : hello.bridgeRelease;
}

bool parseNovaHello(const std::string &json, NovaHello *out)
{
	const Json message = Json::parse(json);
	if(!message.isObject() || message["protocol"].toString() != "nova.bridge"
		|| message["type"].toString() != "event" || message["event"].toString() != "hello")
		return false;
	// Any 1.x is spoken (PROTOCOL.md §2); another major is not this protocol.
	const std::string version = message["version"].toString();
	if(!startsWith(version, "1."))
		return false;
	if(out)
	{
		const Json &payload = message["payload"];
		out->found = true;
		out->version = version;
		out->bridgeVersion = payload["bridge_version"].toString();
		const std::string release = payload["bridge_release"].isString() ? payload["bridge_release"].toString() : std::string();
		out->bridgeRelease = releaseKind(release) == NovaReleaseKind::Absent ? std::string() : release;
		out->replaceable = payload["replaceable"].toBool();
		out->provider = payload["provider"].isString() ? payload["provider"].toString() : std::string();
	}
	return true;
}

NovaHello probeNovaBridge(const std::string &host, uint16_t port, int timeoutMs)
{
	NovaHello hello;
	hello.port = port;
	const int64_t deadline = monotonicMillis() + timeoutMs;
	const socket_t sock = connectTcp(host, port, timeoutMs, nullptr, &hello.refused);
	if(sock == ORBISLINK_INVALID_SOCKET)
	{
		hello.detail = "nothing answers on port " + std::to_string(port);
		return hello;
	}
	hello.taken = true;

	unsigned char nonce[16];
	std::random_device random;
	for(unsigned char &byte : nonce)
		byte = static_cast<unsigned char>(random() & 0xFF);
	const std::string request = std::string("GET ") + kNovaBridgePath + " HTTP/1.1\r\nHost: " + host + ":"
		+ std::to_string(port) + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: "
		+ base64(nonce, sizeof(nonce)) + "\r\nSec-WebSocket-Version: 13\r\n\r\n";
	std::string buffer;
	const auto finish = [&](const std::string &detail) {
		hello.detail = detail;
		closeSocketHandle(sock);
		return hello;
	};
	if(::send(sock, request.data(), static_cast<int>(request.size()), sendFlags()) != static_cast<int>(request.size()))
		return finish("the upgrade request could not be sent");

	// The upgrade's answer. Sec-WebSocket-Accept is not checked (no SHA-1
	// in the core): the hello event below is what identifies the Bridge.
	size_t headerEnd = std::string::npos;
	while(headerEnd == std::string::npos)
	{
		if(buffer.size() > 8192 || !readAtLeast(sock, &buffer, buffer.size() + 1, deadline))
			return finish("no WebSocket upgrade on port " + std::to_string(port));
		headerEnd = buffer.find("\r\n\r\n");
	}
	if(!startsWith(buffer, "HTTP/1.1 101"))
		return finish("port " + std::to_string(port) + " answered \"" + trim(buffer.substr(0, buffer.find('\r')))
			+ "\", not a WebSocket upgrade");
	buffer.erase(0, headerEnd + 4);

	// The first frame: unmasked from a server, a single text frame.
	if(!readAtLeast(sock, &buffer, 2, deadline))
		return finish("the upgrade was accepted, but no hello came");
	const unsigned char first = static_cast<unsigned char>(buffer[0]);
	const unsigned char second = static_cast<unsigned char>(buffer[1]);
	if((first & 0x0F) != 0x1 || !(first & 0x80) || (second & 0x80))
		return finish("the first WebSocket frame is not a whole text frame");
	uint64_t length = second & 0x7F;
	size_t header = 2;
	if(length == 126 || length == 127)
	{
		header = length == 126 ? 4 : 10;
		if(!readAtLeast(sock, &buffer, header, deadline))
			return finish("the hello frame was cut short");
		length = 0;
		for(size_t i = 2; i < header; ++i)
			length = (length << 8) | static_cast<unsigned char>(buffer[i]);
	}
	if(length > kMaxHelloBytes)
		return finish("the first WebSocket frame is too big for a hello");
	if(!readAtLeast(sock, &buffer, header + static_cast<size_t>(length), deadline))
		return finish("the hello frame was cut short");
	if(!parseNovaHello(buffer.substr(header, static_cast<size_t>(length)), &hello))
		return finish("the first message is not a NOVA Bridge hello");

	// A polite goodbye (close 1000, masked as a client must), then gone.
	const unsigned char close[] = { 0x88, 0x82, 0, 0, 0, 0, 0x03, 0xE8 };
	::send(sock, reinterpret_cast<const char *>(close), static_cast<int>(sizeof(close)), sendFlags());
	return finish("hello on port " + std::to_string(port));
}

} // namespace orbislink
