// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/http/web_remote_server.h"

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/update/sha256.h"

#ifndef _WIN32
#	include <poll.h>
#endif

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace orbislink {

namespace {

constexpr const char *kSessionCookie = "orbislink_session";
constexpr const char *kCsrfHeader = "x-orbislink-csrf";
constexpr const char *kRequestHeader = "x-orbislink-request";
constexpr size_t kMaxJsonBody = 64 * 1024;
constexpr size_t kMaxHeaders = 100;
constexpr size_t kMaxTarget = 4096;
constexpr const char *kTempPrefix = ".orbislink-upload-";
// The uploads and folder batches remembered for the page's list; older ones
// are forgotten (their files stay on disk).
constexpr size_t kMaxRememberedUploads = 1000;
constexpr size_t kMaxRememberedBatches = 1000;
// Addresses whose wrong codes are remembered at once.
constexpr size_t kMaxLoginGuards = 4096;
constexpr size_t kMaxLibraryItems = 1000; // within kMaxJsonBody
// Covers are read from the disk one at a time; one that waited this long is refused.
constexpr int kCoverWaitMs = 3000;
// A drive that was asleep takes some seconds to start turning.
constexpr int kCoverReadMs = 8000;
constexpr const char *kLibraryOff = "seeing and installing files is turned off in OrbisLink";
constexpr const char *kWhichConsole = "which console is missing or malformed";
// The same install asked for again this soon after it was accepted is a second tap.
constexpr int64_t kSameInstallMs = 2000;
// Installs remembered for each session; past this the oldest is forgotten.
constexpr size_t kMaxRememberedInstalls = 64;
constexpr const char *kCapturesOff = "seeing captures is turned off in OrbisLink";
// Capture files sent at once to one address: one playing and one being saved.
constexpr int kMaxCaptureFiles = 2;
// Read from the console at a time: all that is held of a file.
constexpr int64_t kCapturePieceBytes = 1024 * 1024;

bool wouldBlock(int error)
{
#ifdef _WIN32
	return error == WSAEWOULDBLOCK;
#else
	return error == EWOULDBLOCK || error == EAGAIN;
#endif
}

// Waits until `sock` has something to read (or room to write) or `deadlineMs`
// (monotonic) passes. 1 ready (or the other side closed), 0 time is up, -1 error.
int waitReady(socket_t sock, int64_t deadlineMs, bool toWrite = false)
{
	const int64_t left = deadlineMs - monotonicMillis();
	if(left <= 0)
		return 0;
	const int timeout = static_cast<int>(std::min<int64_t>(left, 60 * 1000));
#ifdef _WIN32
	WSAPOLLFD entry {};
	entry.fd = sock;
	entry.events = toWrite ? POLLWRNORM : POLLRDNORM;
	const int result = WSAPoll(&entry, 1, timeout);
#else
	struct pollfd entry {};
	entry.fd = sock;
	entry.events = toWrite ? POLLOUT : POLLIN;
	const int result = poll(&entry, 1, timeout);
#endif
	if(result < 0)
		return -1;
	if(result == 0)
		return monotonicMillis() >= deadlineMs ? 0 : waitReady(sock, deadlineMs, toWrite);
	return 1;
}

// One read that gives up at the deadline. >0 bytes, 0 closed, -1 error, -2 timeout.
int receiveBefore(socket_t sock, char *buffer, size_t size, int64_t deadlineMs)
{
	const int ready = waitReady(sock, deadlineMs);
	if(ready == 0)
		return -2;
	if(ready < 0)
		return -1;
	const int received = static_cast<int>(recv(sock, buffer, static_cast<int>(size), 0));
	if(received < 0)
		return wouldBlock(lastSocketError()) ? -2 : -1;
	return received;
}

// receiveBefore in slices of 250 ms, so that stop() is not held up: on
// Windows a shutdown does not wake a WSAPoll that is waiting. -3 when the
// server is stopping.
int receiveUnlessStopping(socket_t sock, char *buffer, size_t size, int64_t deadlineMs,
	const std::atomic<bool> &stopping)
{
	for(;;)
	{
		const int received = receiveBefore(sock, buffer, size, std::min(deadlineMs, monotonicMillis() + 250));
		if(received != -2 || monotonicMillis() >= deadlineMs)
			return received;
		if(stopping.load())
			return -3;
	}
}

// Called with everything said: what the other side still sends (a request or a
// body that was refused) is read and dropped, up to `bytes` and for `forMs` at
// most, so that closing does not reset the connection before the answer is
// read: a browser reads it only once its body has gone out.
void drainBeforeClose(socket_t sock, int forMs, int64_t bytes, const std::atomic<bool> &stopping)
{
	// Cut off on purpose (dropUnsentOnClose): saying "that was all" first would
	// let the other side take what it has for the end.
	struct linger set {};
	socklen_t size = sizeof(set);
	if(getsockopt(sock, SOL_SOCKET, SO_LINGER, reinterpret_cast<char *>(&set), &size) == 0 && set.l_onoff != 0)
		return;
#ifdef _WIN32
	shutdown(sock, SD_SEND);
#else
	shutdown(sock, SHUT_WR);
#endif
	const int64_t until = monotonicMillis() + forMs;
	char sink[64 * 1024];
	while(bytes > 0 && !stopping.load())
	{
		const int received = receiveUnlessStopping(sock, sink, sizeof(sink), until, stopping);
		if(received <= 0)
			return;
		bytes -= received;
	}
}

// Both ways, which also wakes whoever waits on it (not on Windows).
void shutdownSocket(socket_t sock)
{
#ifdef _WIN32
	shutdown(sock, SD_BOTH);
#else
	shutdown(sock, SHUT_RDWR);
#endif
}

// `sock` does not block. What it does not take yet is offered again at least
// every 250 ms, so that stop() is not held up by a phone that reads nothing:
// on Windows a shutdown does not wake a waiting send, only fails the next one.
// Given up after idleMs in which nothing at all was taken: a phone that never
// reads would keep its place for good. A slow one is never cut off, but by
// `goOn`, asked every 250 ms.
bool sendAll(socket_t sock, const char *data, size_t size, int idleMs,
	const std::function<bool()> &goOn = nullptr)
{
#ifdef MSG_NOSIGNAL
	// A phone that drops the connection must not take the app with it.
	const int flags = MSG_NOSIGNAL;
#else
	const int flags = 0;
#endif
	size_t sent = 0;
	int64_t lastTakenMs = monotonicMillis();
	int64_t askedMs = lastTakenMs;
	while(sent < size)
	{
		if(goOn && monotonicMillis() - askedMs >= 250)
		{
			if(!goOn())
				return false;
			askedMs = monotonicMillis();
		}
		const int chunk = static_cast<int>(std::min<size_t>(size - sent, 64 * 1024));
		const int written = static_cast<int>(send(sock, data + sent, chunk, flags));
		if(written > 0)
		{
			sent += static_cast<size_t>(written);
			lastTakenMs = monotonicMillis();
		}
		else if(written == 0 || !wouldBlock(lastSocketError()) || monotonicMillis() - lastTakenMs >= idleMs)
			return false;
		else
			waitReady(sock, monotonicMillis() + 250, true);
	}
	return true;
}

// Closing `sock` then drops what was sent and not taken yet, and tells the
// other side that it was cut off.
void dropUnsentOnClose(socket_t sock)
{
	struct linger now {};
	now.l_onoff = 1;
	setsockopt(sock, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char *>(&now), sizeof(now));
}

struct AtEnd
{
	std::function<void()> run;
	~AtEnd() { run(); }
};

const char *reasonPhrase(int code)
{
	switch(code)
	{
		case 200: return "OK";
		case 201: return "Created";
		case 202: return "Accepted";
		case 206: return "Partial Content";
		case 400: return "Bad Request";
		case 401: return "Unauthorized";
		case 403: return "Forbidden";
		case 404: return "Not Found";
		case 405: return "Method Not Allowed";
		case 408: return "Request Timeout";
		case 409: return "Conflict";
		case 411: return "Length Required";
		case 413: return "Content Too Large";
		case 415: return "Unsupported Media Type";
		case 416: return "Range Not Satisfiable";
		case 421: return "Misdirected Request";
		case 429: return "Too Many Requests";
		case 431: return "Request Header Fields Too Large";
		case 501: return "Not Implemented";
		case 503: return "Service Unavailable";
		case 507: return "Insufficient Storage";
		default: return "Internal Server Error";
	}
}

bool isTokenChar(unsigned char c)
{
	return std::isalnum(c) || std::strchr("!#$%&'*+-.^_`|~", c) != nullptr;
}

// Compares without stopping at the first difference: how long a wrong code or
// token takes says nothing about how much of it was right.
bool sameSecret(const std::string &a, const std::string &b)
{
	if(a.size() != b.size() || a.empty())
		return false;
	unsigned char diff = 0;
	for(size_t i = 0; i < a.size(); ++i)
		diff |= static_cast<unsigned char>(a[i] ^ b[i]);
	return diff == 0;
}

// "application/json; charset=utf-8" → "application/json".
std::string mediaType(const std::string &contentType)
{
	return toLower(trim(contentType.substr(0, contentType.find(';'))));
}

// A console's identifier in lower case; empty when it is not one.
std::string consoleId(const std::string &text)
{
	const bool valid = text.size() == 8
		&& std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
	return valid ? toLower(text) : std::string();
}

// The console a request's body is for; empty when it does not say.
std::string consoleIn(const Json &body)
{
	return consoleId(body["console"].isString() ? body["console"].toString() : std::string());
}

bool simpleId(const std::string &text, size_t maxSize)
{
	if(text.empty() || text.size() > maxSize)
		return false;
	for(unsigned char c : text)
		if(!std::isalnum(c) && c != '-' && c != '_')
			return false;
	return true;
}

// What a browser is told a picture is, from its first bytes; null when it is
// neither a PNG nor a JPEG.
const char *pictureType(const std::string &bytes)
{
	if(startsWith(bytes, "\x89PNG\r\n\x1A\n"))
		return "image/png";
	return startsWith(bytes, "\xFF\xD8\xFF") ? "image/jpeg" : nullptr;
}

bool isReservedDeviceName(const std::string &segment)
{
	// Windows will not make files with these names, with any extension.
	std::string stem = toUpper(segment.substr(0, segment.find('.')));
	while(!stem.empty() && stem.back() == ' ')
		stem.pop_back();
	static const char *names[] = { "CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$" };
	for(const char *name : names)
		if(stem == name)
			return true;
	if(stem.size() == 4 && (startsWith(stem, "COM") || startsWith(stem, "LPT"))
		&& std::isdigit(static_cast<unsigned char>(stem[3])))
		return true;
	// Windows also takes the superscript digits ¹ ² ³ (UTF-8 C2 B9, C2 B2,
	// C2 B3) as port numbers: "COM¹" is a device too.
	if(stem.size() == 5 && (startsWith(stem, "COM") || startsWith(stem, "LPT"))
		&& static_cast<unsigned char>(stem[3]) == 0xC2
		&& (static_cast<unsigned char>(stem[4]) == 0xB9 || static_cast<unsigned char>(stem[4]) == 0xB2
			|| static_cast<unsigned char>(stem[4]) == 0xB3))
		return true;
	return false;
}

// Files Windows acts on by their name alone: a desktop.ini changes how
// Explorer shows its folder (and can point it at another file), and
// shortcuts run what they point to when opened, or fetch an icon over the
// network as soon as their folder is shown.
bool isShellFileName(const std::string &segment)
{
	const std::string lower = toLower(segment);
	return lower == "desktop.ini" || endsWith(lower, ".lnk") || endsWith(lower, ".url")
		|| endsWith(lower, ".scf");
}

// Decodes UTF-8 into code points. False when it is not UTF-8: a stray or
// missing continuation byte, an overlong form, a surrogate, or a value past
// U+10FFFF.
bool decodeUtf8(const std::string &text, std::vector<uint32_t> *out)
{
	out->clear();
	size_t i = 0;
	while(i < text.size())
	{
		const unsigned char lead = static_cast<unsigned char>(text[i]);
		uint32_t value = 0;
		size_t extra = 0;
		uint32_t minimum = 0;
		if(lead < 0x80)
		{
			out->push_back(lead);
			++i;
			continue;
		}
		else if((lead & 0xE0) == 0xC0)
		{
			value = lead & 0x1F;
			extra = 1;
			minimum = 0x80;
		}
		else if((lead & 0xF0) == 0xE0)
		{
			value = lead & 0x0F;
			extra = 2;
			minimum = 0x800;
		}
		else if((lead & 0xF8) == 0xF0)
		{
			value = lead & 0x07;
			extra = 3;
			minimum = 0x10000;
		}
		else
			return false;
		if(i + extra >= text.size())
			return false;
		for(size_t k = 1; k <= extra; ++k)
		{
			const unsigned char next = static_cast<unsigned char>(text[i + k]);
			if((next & 0xC0) != 0x80)
				return false;
			value = (value << 6) | (next & 0x3F);
		}
		if(value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF))
			return false;
		out->push_back(value);
		i += extra + 1;
	}
	return true;
}

// Characters that do not show but change what a name looks like: C1
// controls, bidirectional overrides and isolates (which turn "gpj.exe"
// around on screen), zero-width spaces and joiners, the byte-order mark and
// the other Unicode format characters.
bool isInvisibleCharacter(uint32_t c)
{
	return (c >= 0x80 && c <= 0x9F) || c == 0xAD || (c >= 0x600 && c <= 0x605) || c == 0x61C || c == 0x6DD
		|| c == 0x70F || c == 0x8E2 || c == 0x180E || (c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E)
		|| (c >= 0x2060 && c <= 0x206F) || c == 0xFEFF || (c >= 0xFFF9 && c <= 0xFFFB) || c == 0x110BD
		|| c == 0x110CD || (c >= 0x13430 && c <= 0x1343F) || (c >= 0x1BCA0 && c <= 0x1BCA3)
		|| (c >= 0x1D173 && c <= 0x1D17A) || c == 0xE0001 || (c >= 0xE0020 && c <= 0xE007F);
}

} // namespace

struct WebRemoteServer::Request
{
	std::string peer;
	int64_t startedMs = 0; // when the connection was taken (monotonic)
	std::string method;
	std::string path;
	std::map<std::string, std::string> query;
	std::map<std::string, std::string> headers;
	// What came after the head in the same reads: the start of the body.
	std::string bodyStart;
	bool bodyUnread = false; // the other side may still be sending it
	std::shared_ptr<const std::atomic<bool>> removed; // its session's

	std::string header(const std::string &name) const
	{
		auto it = headers.find(name);
		return it == headers.end() ? std::string() : it->second;
	}
	std::string param(const std::string &name) const
	{
		auto it = query.find(name);
		return it == query.end() ? std::string() : it->second;
	}
};

struct WebRemoteServer::Response
{
	int status = 200;
	std::string contentType;
	std::string body;
	std::vector<std::string> headers;
	std::string cache = "no-store";
	bool headOnly = false;

	void json(int code, const Json &value)
	{
		status = code;
		contentType = "application/json; charset=utf-8";
		body = value.dump();
	}
	void error(int code, const std::string &message)
	{
		Json value = Json::makeObject();
		value.set("error", Json::fromString(message));
		json(code, value);
	}
};

namespace {

std::string renderResponse(int status, const std::string &contentType,
	const std::string &body, const std::vector<std::string> &extra, bool headOnly, const std::string &cache = "no-store",
	int64_t length = -1)
{
	std::ostringstream os;
	os << "HTTP/1.1 " << status << ' ' << reasonPhrase(status) << "\r\n"
	   << "Server: OrbisLink\r\n"
	   << "Content-Length: " << (length < 0 ? static_cast<int64_t>(body.size()) : length) << "\r\n"
	   << "Connection: close\r\n"
	   << "Cache-Control: " << cache << "\r\n"
	   << "X-Content-Type-Options: nosniff\r\n"
	   << "X-Frame-Options: DENY\r\n"
	   << "Referrer-Policy: no-referrer\r\n"
	   << "Cross-Origin-Opener-Policy: same-origin\r\n"
	   << "Cross-Origin-Resource-Policy: same-origin\r\n"
	   << "Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self'; "
		  "img-src 'self' data:; media-src 'self'; connect-src 'self'; form-action 'none'; frame-ancestors 'none'; "
		  "base-uri 'none'\r\n";
	if(!contentType.empty())
		os << "Content-Type: " << contentType << "\r\n";
	for(const std::string &line : extra)
		os << line << "\r\n";
	os << "\r\n";
	if(!headOnly)
		os << body;
	return os.str();
}

void sendResponse(socket_t sock, const WebRemoteServer::Config &config, int status,
	const std::string &message = std::string())
{
	std::string body;
	std::string type;
	if(!message.empty())
	{
		Json value = Json::makeObject();
		value.set("error", Json::fromString(message));
		body = value.dump();
		type = "application/json; charset=utf-8";
	}
	const std::string text = renderResponse(status, type, body, {}, false);
	sendAll(sock, text.data(), text.size(), config.bodyIdleTimeoutMs);
}

enum class HeadResult { Ok, Closed, Timeout, TooLarge, Malformed };

// Reads and checks the request head. Strict on purpose: whatever a browser
// would never send is refused rather than guessed at.
HeadResult readHead(socket_t sock, const WebRemoteServer::Config &config, std::string *rawHead,
	std::string *rest, const std::atomic<bool> &stopping)
{
	const int64_t deadline = monotonicMillis() + config.headerTimeoutMs;
	std::string buffer;
	char chunk[4096];
	for(;;)
	{
		const size_t end = buffer.find("\r\n\r\n");
		if(end != std::string::npos)
		{
			if(end + 4 > config.maxHeaderBytes)
				return HeadResult::TooLarge;
			*rawHead = buffer.substr(0, end);
			*rest = buffer.substr(end + 4);
			return HeadResult::Ok;
		}
		if(buffer.size() >= config.maxHeaderBytes)
			return HeadResult::TooLarge;
		const size_t want = std::min(sizeof(chunk), config.maxHeaderBytes + 4 - buffer.size());
		const int received = receiveUnlessStopping(sock, chunk, want, deadline, stopping);
		if(received == -2)
			return HeadResult::Timeout;
		if(received == -3)
			return HeadResult::Closed;
		if(received <= 0)
			return buffer.empty() ? HeadResult::Closed : HeadResult::Malformed;
		buffer.append(chunk, static_cast<size_t>(received));
	}
}

bool parseHead(const std::string &head, std::string *method, std::string *target,
	std::map<std::string, std::string> *headers)
{
	if(head.find('\0') != std::string::npos)
		return false;
	std::vector<std::string> lines;
	size_t start = 0;
	for(;;)
	{
		const size_t end = head.find("\r\n", start);
		lines.push_back(head.substr(start, end == std::string::npos ? std::string::npos : end - start));
		if(end == std::string::npos)
			break;
		start = end + 2;
	}
	if(lines.empty() || lines.size() > kMaxHeaders + 1)
		return false;

	// "GET /path HTTP/1.1": exactly three parts, one space apart.
	const std::string &first = lines[0];
	const size_t a = first.find(' ');
	const size_t b = a == std::string::npos ? a : first.find(' ', a + 1);
	if(a == std::string::npos || b == std::string::npos || first.find(' ', b + 1) != std::string::npos)
		return false;
	*method = first.substr(0, a);
	*target = first.substr(a + 1, b - a - 1);
	const std::string version = first.substr(b + 1);
	if(version != "HTTP/1.1" && version != "HTTP/1.0")
		return false;
	if(method->empty() || method->size() > 16)
		return false;
	for(unsigned char c : *method)
		if(!std::isupper(c))
			return false;
	if(target->empty() || target->size() > kMaxTarget || (*target)[0] != '/')
		return false;
	for(unsigned char c : *target)
		if(c <= 0x20 || c >= 0x7F)
			return false;

	for(size_t i = 1; i < lines.size(); ++i)
	{
		const std::string &line = lines[i];
		// A line starting with a space continues the one before (obsolete
		// folding): no browser sends it, and it is a smuggling tool.
		if(line.empty() || line[0] == ' ' || line[0] == '\t')
			return false;
		const size_t colon = line.find(':');
		if(colon == std::string::npos || colon == 0)
			return false;
		const std::string name = toLower(line.substr(0, colon));
		for(unsigned char c : name)
			if(!isTokenChar(c))
				return false;
		const std::string value = trim(line.substr(colon + 1));
		for(unsigned char c : value)
			if((c < 0x20 && c != '\t') || c == 0x7F)
				return false;
		auto existing = headers->find(name);
		if(existing != headers->end())
		{
			// Two of these means two readings of one request.
			if(name == "host" || name == "content-length" || name == "content-type"
				|| name == "transfer-encoding" || name == "origin" || name == kCsrfHeader)
				return false;
			existing->second += (name == "cookie" ? "; " : ", ") + value;
		}
		else
			(*headers)[name] = value;
	}
	return true;
}

std::map<std::string, std::string> parseQuery(const std::string &text)
{
	std::map<std::string, std::string> result;
	for(const std::string &pair : split(text, '&', false))
	{
		const size_t eq = pair.find('=');
		std::string key = pair.substr(0, eq);
		std::string value = eq == std::string::npos ? std::string() : pair.substr(eq + 1);
		std::replace(key.begin(), key.end(), '+', ' ');
		std::replace(value.begin(), value.end(), '+', ' ');
		result[urlDecode(key)] = urlDecode(value);
	}
	return result;
}

std::string cookieValue(const std::string &header, const std::string &name)
{
	for(const std::string &part : split(header, ';', false))
	{
		const std::string item = trim(part);
		const size_t eq = item.find('=');
		if(eq != std::string::npos && item.substr(0, eq) == name)
			return item.substr(eq + 1);
	}
	return std::string();
}

// Content-Length as digits only; -1 when absent, -2 when malformed.
int64_t contentLength(const std::string &value)
{
	if(value.empty())
		return -1;
	if(value.size() > 18)
		return -2;
	int64_t result = 0;
	for(unsigned char c : value)
	{
		if(!std::isdigit(c))
			return -2;
		result = result * 10 + (c - '0');
	}
	return result;
}

enum class RangeResult { Whole, Part, Unsatisfiable };

// One range of a file of `size` bytes: "bytes=a-b", "bytes=a-" or "bytes=-n".
// Anything else, several ranges among them, is the whole file (RFC 9110, 14.2).
RangeResult parseRange(const std::string &value, int64_t size, int64_t *first, int64_t *last)
{
	const size_t dash = value.find('-');
	if(!startsWith(toLower(value), "bytes=") || dash == std::string::npos)
		return RangeResult::Whole;
	const std::string from = trim(value.substr(6, dash - 6));
	const std::string to = trim(value.substr(dash + 1));
	const std::string digits = from + to;
	if(digits.empty() || !std::all_of(digits.begin(), digits.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
		return RangeResult::Whole;
	// Only digits, so contentLength() refuses just what is past any file.
	const auto number = [](const std::string &text) {
		const int64_t parsed = contentLength(text);
		return parsed < 0 ? INT64_MAX : parsed;
	};
	if(from.empty())
	{
		const int64_t suffix = number(to);
		if(suffix == 0 || size == 0)
			return RangeResult::Unsatisfiable;
		*first = suffix >= size ? 0 : size - suffix;
		*last = size - 1;
		return RangeResult::Part;
	}
	const int64_t start = number(from);
	const int64_t end = to.empty() ? INT64_MAX : number(to);
	if(end < start)
		return RangeResult::Whole;
	if(start >= size)
		return RangeResult::Unsatisfiable;
	*first = start;
	*last = std::min(end, size - 1);
	return RangeResult::Part;
}

// What a capture is sent as: nothing from a console is ever run as a page.
std::string captureType(const std::string &contentType)
{
	const std::string type = mediaType(contentType);
	for(const char *known : { "image/jpeg", "image/png", "video/mp4", "video/webm" })
		if(type == known)
			return type;
	return "application/octet-stream";
}

// The header that has a capture saved under `name`, whatever is in it.
std::string saveAs(std::string name)
{
	name = baseName(name);
	for(char &c : name)
		if(static_cast<unsigned char>(c) < 0x20 || c == 0x7F || c == ':')
			c = '_';
	std::vector<std::string> parts;
	name = WebRemoteServer::sanitizeRelativePath(name, &parts) ? parts.back() : "capture";
	std::string plain = name;
	for(char &c : plain)
		if(static_cast<unsigned char>(c) >= 0x80 || c == '%')
			c = '_';
	return "Content-Disposition: attachment; filename=\"" + plain + "\"; filename*=UTF-8''" + urlEncodePath(name);
}

// Reads a body of `length` bytes, of which `start` already came with the
// head. 0 when whole, 408 when it stalls or is not whole by `deadlineMs`
// (monotonic), -1 when the other side went away.
int readBody(socket_t sock, const std::string &start, int64_t length, int idleTimeoutMs, int64_t deadlineMs,
	std::string *text, const std::atomic<bool> &stopping)
{
	*text = start.substr(0, static_cast<size_t>(length));
	char chunk[4096];
	while(static_cast<int64_t>(text->size()) < length)
	{
		// Each read waits for the idle limit at most, and never past the
		// deadline for the whole request: a byte now and then does not keep
		// a connection forever.
		const int received = receiveUnlessStopping(sock, chunk,
			std::min(sizeof(chunk), static_cast<size_t>(length) - text->size()),
			std::min(monotonicMillis() + idleTimeoutMs, deadlineMs), stopping);
		if(received == -2)
			return 408;
		if(received <= 0)
			return -1;
		text->append(chunk, static_cast<size_t>(received));
	}
	return 0;
}

fs::path pathOf(const std::string &utf8) { return fs::u8path(utf8); }

std::string utf8Of(const fs::path &path) { return path.u8string(); }

} // namespace

WebRemoteServer::WebRemoteServer() { initSocketsOnce(); }

WebRemoteServer::~WebRemoteServer() { stop(); }

bool WebRemoteServer::isLanClient(const std::string &address)
{
	uint32_t ip = 0;
	if(!parseIPv4(address, &ip))
		return false;
	const uint32_t a = ip >> 24;
	const uint32_t b = (ip >> 16) & 0xFF;
	if(a == 10 || a == 127)
		return true;
	if(a == 172 && b >= 16 && b <= 31)
		return true;
	if(a == 192 && b == 168)
		return true;
	// Link-local, but not its first and last /24 (reserved).
	if(a == 169 && b == 254)
	{
		const uint32_t c = (ip >> 8) & 0xFF;
		return c != 0 && c != 255;
	}
	return false;
}

bool WebRemoteServer::hostMatches(const std::string &host, const std::string &bindAddress, uint16_t port)
{
	if(host.empty() || host.size() > 255 || host[0] == '[')
		return false;
	std::string name = host;
	uint16_t named = 80;
	const size_t colon = host.rfind(':');
	if(colon != std::string::npos)
	{
		name = host.substr(0, colon);
		const std::string digits = host.substr(colon + 1);
		const int64_t value = contentLength(digits);
		if(value < 0 || value > 65535)
			return false;
		named = static_cast<uint16_t>(value);
	}
	if(named != port)
		return false;
	name = toLower(name);
	if(name == bindAddress)
		return true;
	// On the loopback address the browser may say "localhost".
	return startsWith(bindAddress, "127.") && name == "localhost";
}

bool WebRemoteServer::sanitizeRelativePath(const std::string &relative, std::vector<std::string> *parts)
{
	std::vector<std::string> result;
	if(relative.empty() || relative.size() > 1024 || relative[0] == '/')
		return false;
	for(unsigned char c : relative)
	{
		// Control characters (NUL among them), backslashes (another separator
		// on Windows) and colons (drive letters, alternate data streams).
		if(c < 0x20 || c == 0x7F || c == '\\' || c == ':')
			return false;
	}
	std::vector<uint32_t> characters;
	if(!decodeUtf8(relative, &characters))
		return false;
	for(uint32_t c : characters)
		if(isInvisibleCharacter(c))
			return false;
	for(const std::string &raw : split(relative, '/', true))
	{
		if(raw.empty() || raw == "." || raw == ".." || raw.size() > 255)
			return false;
		std::string segment;
		for(char c : raw)
			segment.push_back(std::strchr("<>\"|?*", c) != nullptr ? '_' : c);
		// Windows drops trailing dots and spaces: "a.." would be "a".
		while(!segment.empty() && (segment.back() == '.' || segment.back() == ' '))
			segment.pop_back();
		while(!segment.empty() && segment.front() == ' ')
			segment.erase(segment.begin());
		if(segment.empty() || segment == "." || segment == "..")
			return false;
		if(isShellFileName(segment))
			return false;
		if(isReservedDeviceName(segment))
			segment = "_" + segment;
		// The server's own temporary files are never named by a browser.
		if(startsWith(segment, kTempPrefix))
			segment = "_" + segment;
		result.push_back(segment);
	}
	if(result.empty() || result.size() > 32)
		return false;
	if(parts)
		*parts = std::move(result);
	return true;
}

bool WebRemoteServer::start(const Config &config, std::string *error)
{
	auto fail = [&](const std::string &message) {
		if(error)
			*error = message;
		logError("Phone page server: " + message);
		return false;
	};
	if(running_.load())
		return fail("the server is already running");

	Config effective = config;
	if(effective.bindAddress.empty())
		effective.bindAddress = "127.0.0.1";
	// Never every interface: the page belongs to one network.
	if(effective.bindAddress == "0.0.0.0")
		return fail("refusing to listen on every interface");
	if(!isLanClient(effective.bindAddress))
		return fail("the address " + effective.bindAddress + " is not on a local network");
	effective.pairingCodeDigits = std::clamp(effective.pairingCodeDigits, 6, 8);
	effective.maxConnections = std::max(1, effective.maxConnections);
	effective.maxFailedLogins = std::max(1, effective.maxFailedLogins);

	uint16_t port = effective.port;
	if(effective.autoSelectPort && !findFreePort(effective.bindAddress, port, &port))
		return fail("no free ports from " + std::to_string(effective.port));

	socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
	if(sock == ORBISLINK_INVALID_SOCKET)
		return fail("could not create the socket: " + socketErrorString(lastSocketError()));
	int reuse = 1;
	setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse), sizeof(reuse));

	struct sockaddr_in addr {};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(port);
	if(inet_pton(AF_INET, effective.bindAddress.c_str(), &addr.sin_addr) != 1)
	{
		closeSocketHandle(sock);
		return fail("invalid bind address: " + effective.bindAddress);
	}
	if(bind(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0
		|| listen(sock, effective.backlog) != 0)
	{
		const std::string message = socketErrorString(lastSocketError());
		closeSocketHandle(sock);
		return fail("could not listen on " + effective.bindAddress + ":" + std::to_string(port) + ": " + message);
	}
	struct sockaddr_in actual {};
#ifdef _WIN32
	int actualLen = sizeof(actual);
#else
	socklen_t actualLen = sizeof(actual);
#endif
	if(getsockname(sock, reinterpret_cast<struct sockaddr *>(&actual), &actualLen) == 0)
		port = ntohs(actual.sin_port);

	{
		std::lock_guard<std::mutex> lock(mutex_);
		config_ = effective;
		pairingCode_ = newPairingCode();
		sessions_.clear();
		loginGuards_.clear();
		recentFailedLogins_.clear();
		connectionsByClient_.clear();
	}
	// accept() must not wait for a phone that gave up after it was announced.
	setSocketNonBlocking(sock, true);
	listenSocket_ = sock;
	boundPort_ = port;
	stopping_.store(false);
	running_.store(true);
	// The thread gets its own copy of the socket: stop() changes the member.
	acceptThread_ = std::thread(&WebRemoteServer::acceptLoop, this, sock);
	logInfo("Phone page at " + url());
	if(error)
		error->clear();
	return true;
}

void WebRemoteServer::stop()
{
	if(!running_.load() && listenSocket_ == ORBISLINK_INVALID_SOCKET)
		return;
	stopping_.store(true);
	running_.store(false);
	// The listening socket is shut down (which wakes a waiting accept on most
	// systems), the accept thread is waited for, and only then is the socket
	// closed: closed first, its number could be reused by another socket
	// while the thread still uses it. The thread also looks at stopping_ a
	// few times a second, for systems where shutting down does not wake it.
	if(listenSocket_ != ORBISLINK_INVALID_SOCKET)
		shutdownSocket(listenSocket_);
	if(acceptThread_.joinable())
		acceptThread_.join();
	if(listenSocket_ != ORBISLINK_INVALID_SOCKET)
	{
		closeSocketHandle(listenSocket_);
		listenSocket_ = ORBISLINK_INVALID_SOCKET;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(socket_t client : clients_)
			shutdownSocket(client);
	}
	{
		std::unique_lock<std::mutex> lock(mutex_);
		workersDone_.wait(lock, [this]() { return workers_ == 0; });
		// Sessions live only as long as the server.
		sessions_.clear();
	}
	logInfo("Phone page stopped.");
}

std::string WebRemoteServer::bindAddress() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return config_.bindAddress;
}

std::string WebRemoteServer::url() const
{
	return "http://" + bindAddress() + ":" + std::to_string(boundPort_) + "/";
}

void WebRemoteServer::setBackend(Backend backend)
{
	std::lock_guard<std::mutex> lock(mutex_);
	backend_ = std::move(backend);
}

void WebRemoteServer::setAssets(std::map<std::string, Asset> assets)
{
	std::lock_guard<std::mutex> lock(mutex_);
	assets_ = std::move(assets);
}

void WebRemoteServer::setPermissions(std::set<Permission> permissions)
{
	std::lock_guard<std::mutex> lock(mutex_);
	permissions_ = std::move(permissions);
}

std::set<WebRemoteServer::Permission> WebRemoteServer::permissionsOf(const std::vector<std::string> &codes)
{
	static const std::map<std::string, Permission> known = { { "library", Permission::Library },
		{ "captures", Permission::Captures }, { "store", Permission::StoreCheats }, { "payloads", Permission::Payloads },
		{ "delete", Permission::Delete } };
	std::set<Permission> permissions;
	for(const std::string &code : codes)
		if(const auto found = known.find(code); found != known.end())
			permissions.insert(found->second);
	return permissions;
}

bool WebRemoteServer::allowed(Permission permission) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return permissions_.count(permission) != 0;
}

bool WebRemoteServer::noLongerAllowed(const Request &request, bool library, Response *response) const
{
	if(stopping_.load())
		response->error(503, "OrbisLink is closing");
	else if(request.removed->load())
		response->error(401, "pairing needed");
	else if(library && !allowed(Permission::Library))
		response->error(403, kLibraryOff);
	else
		return false;
	return true;
}

void WebRemoteServer::lookApart(const std::shared_ptr<std::promise<LibraryAnswer>> &promise, std::function<LibraryAnswer()> look)
{
	try
	{
		std::thread([promise, look = std::move(look)]() {
			try
			{
				promise->set_value(look());
			}
			catch(...)
			{
				promise->set_exception(std::current_exception());
			}
		}).detach();
	}
	catch(const std::system_error &)
	{
		promise->set_exception(std::current_exception()); // no thread to be had: said, not waited for
	}
}

bool WebRemoteServer::awaited(const Request &request, const std::shared_future<LibraryAnswer> &answer, Response *response) const
{
	while(answer.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready && !stopping_.load())
		continue;
	return !noLongerAllowed(request, true, response);
}

std::string WebRemoteServer::newPairingCode() const
{
	std::random_device device;
	int64_t limit = 1;
	for(int i = 0; i < config_.pairingCodeDigits; ++i)
		limit *= 10;
	std::uniform_int_distribution<int64_t> pick(0, limit - 1);
	std::string code = std::to_string(pick(device));
	while(static_cast<int>(code.size()) < config_.pairingCodeDigits)
		code.insert(code.begin(), '0');
	return code;
}

std::string WebRemoteServer::pairingCode() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return pairingCode_;
}

std::string WebRemoteServer::rotatePairingCode()
{
	std::lock_guard<std::mutex> lock(mutex_);
	pairingCode_ = newPairingCode();
	// A new code starts afresh: wrong guesses at the old one say nothing
	// about the new one, and a lockout should not outlive the code.
	loginGuards_.clear();
	recentFailedLogins_.clear();
	return pairingCode_;
}

void WebRemoteServer::revokeAllSessions()
{
	std::lock_guard<std::mutex> lock(mutex_);
	for(const auto &entry : sessions_)
		entry.second.removed->store(true);
	sessions_.clear();
	logInfo("Phone page: every device disconnected.");
}

int WebRemoteServer::sessionCount() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	const int64_t now = monotonicMillis();
	int count = 0;
	for(const auto &entry : sessions_)
		if(entry.second.expiresAtMs > now)
			++count;
	return count;
}

std::vector<WebRemoteServer::Upload> WebRemoteServer::uploads() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return uploads_;
}

int64_t WebRemoteServer::reservedUploadBytes() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return reservedBytes_;
}

void WebRemoteServer::acceptLoop(socket_t listener)
{
	while(!stopping_.load())
	{
		// Waits a short while at a time, so a stop is seen even where shutting
		// the socket down does not wake accept().
		const int ready = waitReady(listener, monotonicMillis() + 250);
		if(ready <= 0)
		{
			if(ready < 0 && !stopping_.load())
				std::this_thread::sleep_for(std::chrono::milliseconds(50));
			continue;
		}
		struct sockaddr_in peer {};
#ifdef _WIN32
		int peerLen = sizeof(peer);
#else
		socklen_t peerLen = sizeof(peer);
#endif
		socket_t client = accept(listener, reinterpret_cast<struct sockaddr *>(&peer), &peerLen);
		if(client == ORBISLINK_INVALID_SOCKET)
		{
			if(stopping_.load())
				break;
			continue;
		}
		setSocketNonBlocking(client, true);
		char addressText[INET_ADDRSTRLEN] = { 0 };
		inet_ntop(AF_INET, &peer.sin_addr, addressText, sizeof(addressText));
		const std::string peerAddress = addressText;

		// Capped in all, and for each address: one device holding many slow
		// connections must not take every place.
		bool full = false;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			Client &from = connectionsByClient_[peerAddress];
			full = places_ >= config_.maxConnections || from.places >= std::max(1, config_.maxConnectionsPerClient);
			if(!full)
			{
				++places_;
				++from.places;
			}
			// One of its own that already has its answer is let go at once and
			// this one takes its place. A device that asks one thing after the
			// other is there before that thread had its turn on a busy machine.
			// The threads let go have only to end, and stay bounded too.
			else if(!from.answered.empty() && workers_ < 2 * config_.maxConnections)
			{
				shutdownSocket(from.answered.front());
				from.answered.pop_front();
				full = false;
			}
			else
				forgetIfGoneLocked(peerAddress);
			if(!full)
			{
				clients_.insert(client);
				++workers_;
			}
		}
		if(full)
		{
			// Too many at once: answered at once and closed, never queued. On
			// its own thread, so that nobody else waits for it to be read;
			// with too many of those too (in all, or from one address), it is
			// closed without waiting.
			{
				std::lock_guard<std::mutex> lock(mutex_);
				Client &from = connectionsByClient_[peerAddress];
				if(workers_ >= 2 * config_.maxConnections || from.refused >= std::max(1, config_.maxConnections / 2))
				{
					forgetIfGoneLocked(peerAddress);
					sendResponse(client, config_, 503, "too many connections");
					closeSocketHandle(client);
					continue;
				}
				++from.refused;
				++workers_;
			}
			std::thread([this, client, peerAddress]() {
				sendResponse(client, config_, 503, "too many connections");
				drainBeforeClose(client, config_.refusedDrainMs, config_.refusedDrainBytes, stopping_);
				closeSocketHandle(client);
				std::lock_guard<std::mutex> lock(mutex_);
				--connectionsByClient_[peerAddress].refused;
				forgetIfGoneLocked(peerAddress);
				if(--workers_ == 0)
					workersDone_.notify_all();
			}).detach();
			continue;
		}
		std::thread([this, client, peerAddress]() {
			// Refused with its body still coming: it keeps its place meanwhile.
			if(handleConnection(client, peerAddress))
				drainBeforeClose(client, config_.refusedDrainMs, config_.refusedDrainBytes, stopping_);
			{
				std::lock_guard<std::mutex> lock(mutex_);
				clients_.erase(client);
				connectionsByClient_[peerAddress].answered.push_back(client);
			}
			drainBeforeClose(client, 250, 1024 * 1024, stopping_);
			{
				// Its place is given back, unless another connection has it.
				std::lock_guard<std::mutex> lock(mutex_);
				const auto counted = connectionsByClient_.find(peerAddress);
				if(counted != connectionsByClient_.end())
				{
					std::deque<socket_t> &answered = counted->second.answered;
					const auto own = std::find(answered.begin(), answered.end(), client);
					if(own != answered.end())
					{
						answered.erase(own);
						--places_;
						--counted->second.places;
						forgetIfGoneLocked(peerAddress);
					}
				}
			}
			closeSocketHandle(client);
			std::lock_guard<std::mutex> lock(mutex_);
			if(--workers_ == 0)
				workersDone_.notify_all();
		}).detach();
	}
}

void WebRemoteServer::forgetIfGoneLocked(const std::string &peerAddress)
{
	const auto found = connectionsByClient_.find(peerAddress);
	if(found != connectionsByClient_.end() && found->second.places == 0 && found->second.refused == 0)
		connectionsByClient_.erase(found);
}

bool WebRemoteServer::handleConnection(socket_t client, const std::string &peerAddress)
{
	// Nobody outside the local network, whatever they ask for.
	if(!isLanClient(peerAddress))
	{
		logWarning("Phone page: refused " + peerAddress + " (not on a local network).");
		sendResponse(client, config_, 403, "not on a local network");
		return false; // a stranger keeps no place while what it sends is dropped
	}

	std::string head;
	Request request;
	request.startedMs = monotonicMillis();
	switch(readHead(client, config_, &head, &request.bodyStart, stopping_))
	{
		case HeadResult::Closed: return false;
		case HeadResult::Timeout: sendResponse(client, config_, 408, "request too slow"); return false;
		case HeadResult::TooLarge: sendResponse(client, config_, 431, "request head too large"); return true;
		case HeadResult::Malformed: sendResponse(client, config_, 400, "malformed request"); return true;
		case HeadResult::Ok: break;
	}
	std::string target;
	if(!parseHead(head, &request.method, &target, &request.headers))
	{
		sendResponse(client, config_, 400, "malformed request");
		return true;
	}
	request.peer = peerAddress;
	const std::string length = request.header("content-length");
	request.bodyUnread = !request.header("transfer-encoding").empty()
		|| (!length.empty() && contentLength(length) != static_cast<int64_t>(request.bodyStart.size()));
	const size_t question = target.find('?');
	request.path = target.substr(0, question);
	if(question != std::string::npos)
		request.query = parseQuery(target.substr(question + 1));

	Response response;
	try
	{
		route(client, request, &response);
	}
	catch(const std::exception &error)
	{
		logError(std::string("Phone page: ") + error.what());
		response = Response();
		response.error(500, "internal error");
	}
	if(response.status == 0)
		return false; // the other side went away, or it was answered already
	const std::string text =
		renderResponse(response.status, response.contentType, response.body, response.headers, response.headOnly,
			response.cache);
	sendAll(client, text.data(), text.size(), config_.bodyIdleTimeoutMs);
	return request.bodyUnread;
}

bool WebRemoteServer::sessionFor(const Request &request, Session *out)
{
	const std::string token = cookieValue(request.header("cookie"), kSessionCookie);
	if(token.size() != 64)
		return false;
	std::lock_guard<std::mutex> lock(mutex_);
	const int64_t now = monotonicMillis();
	for(auto it = sessions_.begin(); it != sessions_.end();)
		it = it->second.expiresAtMs <= now ? sessions_.erase(it) : std::next(it);
	// Looked up by comparing every one in full, not by the map's ordering.
	for(const auto &entry : sessions_)
	{
		if(sameSecret(entry.first, token))
		{
			if(out)
				*out = entry.second;
			return true;
		}
	}
	return false;
}

void WebRemoteServer::route(socket_t client, Request &request, Response *response)
{
	// DNS rebinding: a page from elsewhere reaching us through a name of its
	// own sends that name here.
	if(!hostMatches(request.header("host"), config_.bindAddress, boundPort_))
	{
		response->error(421, "wrong host");
		return;
	}
	// A browser says where a request comes from: only this page's own.
	const std::string origin = request.header("origin");
	if(!origin.empty() && origin != "http://" + request.header("host"))
	{
		response->error(403, "cross-origin request");
		return;
	}
	const std::string fetchSite = toLower(request.header("sec-fetch-site"));
	if(!fetchSite.empty() && fetchSite != "same-origin" && fetchSite != "none")
	{
		response->error(403, "cross-site request");
		return;
	}
	// Only Content-Length bodies: chunked ones (and two ways of saying the
	// length) are where request smuggling lives.
	if(!request.header("transfer-encoding").empty())
	{
		response->error(501, "transfer-encoding is not supported");
		return;
	}

	const bool get = request.method == "GET" || request.method == "HEAD";
	const bool post = request.method == "POST";

	// The page's files: public, they hold no data.
	if(!startsWith(request.path, "/api/"))
	{
		Asset asset;
		bool found = false;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			auto it = assets_.find(request.path == "/index.html" ? "/" : request.path);
			if(it != assets_.end())
			{
				asset = it->second;
				found = true;
			}
		}
		if(!found)
		{
			response->error(404, "not found");
			return;
		}
		if(!get)
		{
			response->headers.push_back("Allow: GET, HEAD");
			response->error(405, "method not allowed");
			return;
		}
		response->status = 200;
		response->contentType = asset.contentType;
		response->body = asset.body;
		response->headOnly = request.method == "HEAD";
		return;
	}

	if(request.path == "/api/login")
	{
		if(!post)
		{
			response->headers.push_back("Allow: POST");
			response->error(405, "method not allowed");
			return;
		}
		// The same strictness as every other change: a JSON body (a type a
		// cross-site form cannot send) and the page's own header.
		if(request.header(kRequestHeader) != "1")
		{
			response->error(403, "missing request header");
			return;
		}
		if(mediaType(request.header("content-type")) != "application/json")
		{
			response->error(415, "expected application/json");
			return;
		}
		const int64_t length = contentLength(request.header("content-length"));
		if(length < 0 || length > 1024)
		{
			response->error(length == -1 ? 411 : (length == -2 ? 400 : 413), "bad Content-Length");
			return;
		}
		std::string text;
		const int read = readBody(client, request.bodyStart, length, config_.bodyIdleTimeoutMs,
			request.startedMs + config_.smallRequestTimeoutMs, &text, stopping_);
		if(read != 0)
		{
			if(read == 408)
				response->error(408, "request too slow");
			else
				response->status = 0;
			return;
		}
		request.bodyUnread = false;
		handleLogin(request, text, response);
		return;
	}

	Session session;
	if(!sessionFor(request, &session))
	{
		response->error(401, "pairing needed");
		return;
	}
	request.removed = session.removed;

	// Every change: a POST that says it comes from the page (a header no
	// form and no cross-site request without our consent can carry) with
	// the session's own CSRF token.
	if(post && !sameSecret(request.header(kCsrfHeader), session.csrf))
	{
		response->error(403, "missing or wrong CSRF token");
		return;
	}

	struct Route
	{
		const char *path;
		bool post;
		bool library; // needs that permission
		bool captures = false; // or that one
	};
	static const Route routes[] = {
		{ "/api/session", false, false }, { "/api/state", false, false }, { "/api/logout", true, false },
		{ "/api/queue", true, true }, { "/api/upload", true, true }, { "/api/send", true, true },
		{ "/api/library", false, true }, { "/api/library/install", true, true },
		{ "/api/library/cover", false, true },
		{ "/api/captures", false, false, true }, { "/api/captures/thumb", false, false, true },
		{ "/api/captures/file", false, false, true },
	};
	const Route *match = nullptr;
	for(const Route &candidate : routes)
		if(request.path == candidate.path)
			match = &candidate;
	if(!match)
	{
		response->error(404, "not found");
		return;
	}
	if(match->post ? !post : request.method != "GET")
	{
		response->headers.push_back(match->post ? "Allow: POST" : "Allow: GET");
		response->error(405, "method not allowed");
		return;
	}
	if(match->library && !allowed(Permission::Library))
	{
		response->error(403, kLibraryOff);
		return;
	}
	if(match->captures)
	{
		if(allowed(Permission::Captures))
			handleCaptures(client, request, response);
		else
			response->error(403, kCapturesOff);
		return;
	}

	if(request.path == "/api/upload")
	{
		handleUpload(client, request, response);
		return;
	}

	// The other POSTs carry a small JSON body.
	Json body = Json::makeObject();
	if(post)
	{
		if(mediaType(request.header("content-type")) != "application/json")
		{
			response->error(415, "expected application/json");
			return;
		}
		const int64_t length = contentLength(request.header("content-length"));
		if(length == -1)
		{
			response->error(411, "Content-Length required");
			return;
		}
		if(length < 0)
		{
			response->error(400, "bad Content-Length");
			return;
		}
		if(length > static_cast<int64_t>(kMaxJsonBody))
		{
			response->error(413, "body too large");
			return;
		}
		std::string text;
		const int read = readBody(client, request.bodyStart, length, config_.bodyIdleTimeoutMs,
			request.startedMs + config_.smallRequestTimeoutMs, &text, stopping_);
		if(read != 0)
		{
			if(read == 408)
				response->error(408, "request too slow");
			else
				response->status = 0;
			return;
		}
		request.bodyUnread = false;
		std::string parseError;
		body = Json::parse(text, &parseError);
		if(!body.isObject())
		{
			response->error(400, "the body is not a JSON object");
			return;
		}
		// The body may have taken seconds to come.
		if(noLongerAllowed(request, match->library, response))
			return;
	}

	if(request.path == "/api/session")
	{
		Json value = Json::makeObject();
		value.set("csrf", Json::fromString(session.csrf));
		value.set("expiresIn", Json::fromInt((session.expiresAtMs - monotonicMillis()) / 1000));
		response->json(200, value);
		return;
	}
	if(request.path == "/api/logout")
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			session.removed->store(true);
			sessions_.erase(cookieValue(request.header("cookie"), kSessionCookie));
		}
		response->headers.push_back(std::string("Set-Cookie: ") + kSessionCookie
			+ "=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict");
		response->json(200, Json::makeObject());
		return;
	}
	if(request.path == "/api/state")
	{
		Backend backend;
		std::vector<Upload> uploads;
		int64_t maxUpload = 0;
		// The other permissions join when the backend can do what they allow.
		Json can = Json::makeArray();
		bool library = false;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			backend = backend_;
			library = permissions_.count(Permission::Library) != 0;
			if(backend.library && library)
				can.push(Json::fromString("library"));
			if(backend.captures && backend.captureThumb && backend.captureOpen
				&& permissions_.count(Permission::Captures) != 0)
				can.push(Json::fromString("captures"));
			if(library)
				uploads = uploads_;
			maxUpload = config_.maxUploadBytes;
		}
		Json value = Json::makeObject();
		Json app = backend.state ? backend.state() : Json::makeObject();
		// All of the app's that can name a game.
		if(!library)
		{
			app.set("queue", Json::makeArray());
			app.set("history", Json::makeArray());
			app.set("statusMessage", Json::fromString(std::string()));
		}
		value.set("app", app);
		if(library && backend.librarySummary)
			value.set("library", backend.librarySummary());
		Json list = Json::makeArray();
		for(auto it = uploads.rbegin(); it != uploads.rend(); ++it)
		{
			Json item = backend.aboutUpload ? backend.aboutUpload(*it) : Json::makeObject();
			item.set("id", Json::fromString(it->id));
			item.set("name", Json::fromString(it->name));
			item.set("folder", Json::fromBool(it->folder));
			item.set("bytes", Json::fromInt(it->bytes));
			item.set("files", Json::fromInt(it->files));
			item.set("hasPkg", Json::fromBool(it->hasPkg));
			list.push(item);
		}
		value.set("uploads", list);
		value.set("can", can);
		value.set("maxUploadBytes", Json::fromInt(maxUpload));
		value.set("expiresIn", Json::fromInt((session.expiresAtMs - monotonicMillis()) / 1000));
		response->json(200, value);
		return;
	}
	if(request.path == "/api/queue")
	{
		const std::string action = body["action"].toString();
		// One, or those of a game together: its update and its DLC go with it.
		std::vector<std::string> ids;
		if(body["ids"].isArray())
			for(const Json &one : body["ids"].items())
				ids.push_back(one.isString() ? one.toString() : std::string());
		else
			ids.push_back(body["id"].toString());
		const bool needsId = action == "cancel" || action == "retry";
		if(!(needsId || action == "pause" || action == "resume" || action == "clear"))
		{
			response->error(400, "unknown action");
			return;
		}
		if(needsId && (ids.empty() || ids.size() > kMaxLibraryItems
				|| !std::all_of(ids.begin(), ids.end(), [](const std::string &id) { return simpleId(id, 128); })))
		{
			response->error(400, "bad task id");
			return;
		}
		// A retry installs: on the console the phone shows, or on none.
		const std::string console = action == "retry" ? consoleIn(body) : std::string();
		if(action == "retry" && console.empty())
		{
			response->error(400, kWhichConsole);
			return;
		}
		Backend backend;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			backend = backend_;
		}
		std::string error;
		if(!needsId)
			ids.clear();
		if(!backend.queueAction || !backend.queueAction(action, ids, console, &error))
		{
			response->error(409, error.empty() ? "not possible now" : error);
			return;
		}
		response->json(202, Json::makeObject());
		return;
	}
	if(request.path == "/api/send")
	{
		handleSend(request, body, response);
		return;
	}
	if(request.path == "/api/library" || request.path == "/api/library/install" || request.path == "/api/library/cover")
	{
		handleLibrary(request, body, response);
		return;
	}
}

void WebRemoteServer::handleLogin(const Request &request, const std::string &text, Response *response)
{
	std::lock_guard<std::mutex> lock(mutex_);
	const int64_t now = monotonicMillis();
	auto refuse = [&](int64_t untilMs, const char *message) {
		const int64_t seconds = std::max<int64_t>(1, (untilMs - now + 999) / 1000);
		response->headers.push_back("Retry-After: " + std::to_string(seconds));
		Json value = Json::makeObject();
		value.set("error", Json::fromString(message));
		value.set("retryAfter", Json::fromInt(seconds));
		response->json(429, value);
	};

	// Wrong codes from every address together, over the last window.
	while(!recentFailedLogins_.empty() && recentFailedLogins_.front() + config_.failedLoginWindowMs <= now)
		recentFailedLogins_.pop_front();
	if(static_cast<int>(recentFailedLogins_.size()) >= std::max(1, config_.maxFailedLoginsTotal))
	{
		refuse(recentFailedLogins_.front() + config_.failedLoginWindowMs, "too many wrong codes on this network");
		return;
	}

	// The lockouts are kept by address: a wrong code from one device does
	// not lock out another.
	auto guardIt = loginGuards_.find(request.peer);
	if(guardIt != loginGuards_.end() && now < guardIt->second.lockedUntilMs)
	{
		refuse(guardIt->second.lockedUntilMs, "too many wrong codes");
		return;
	}
	const Json body = Json::parse(text);
	const std::string code = body["code"].toString();
	if(!sameSecret(code, pairingCode_))
	{
		if(guardIt == loginGuards_.end())
		{
			// Addresses nothing is held against any more are forgotten, so
			// the list stays short; past its limit, the oldest go first.
			for(auto it = loginGuards_.begin(); it != loginGuards_.end();)
			{
				const bool idle = it->second.lockedUntilMs <= now
					&& it->second.lastFailureMs + std::max(config_.maxLockoutMs, config_.failedLoginWindowMs) <= now;
				it = idle ? loginGuards_.erase(it) : std::next(it);
			}
			while(loginGuards_.size() >= kMaxLoginGuards)
			{
				auto oldest = std::min_element(loginGuards_.begin(), loginGuards_.end(),
					[](const auto &a, const auto &b) { return a.second.lastFailureMs < b.second.lastFailureMs; });
				loginGuards_.erase(oldest);
			}
			guardIt = loginGuards_.emplace(request.peer, LoginGuard()).first;
		}
		LoginGuard &guard = guardIt->second;
		++guard.failed;
		guard.lastFailureMs = now;
		recentFailedLogins_.push_back(now);
		if(static_cast<int>(recentFailedLogins_.size()) >= std::max(1, config_.maxFailedLoginsTotal))
		{
			logWarning("Phone page: pairing locked for every device after too many wrong codes on the network.");
			refuse(recentFailedLogins_.front() + config_.failedLoginWindowMs, "too many wrong codes on this network");
			return;
		}
		Json value = Json::makeObject();
		if(guard.failed >= config_.maxFailedLogins)
		{
			// Locked for a while, twice as long each time it happens again.
			const int shift = std::min(guard.lockouts, 20);
			const int64_t wait = std::min(config_.lockoutMs << shift, config_.maxLockoutMs);
			++guard.lockouts;
			guard.failed = 0;
			guard.lockedUntilMs = now + wait;
			logWarning("Phone page: pairing locked for " + std::to_string(wait / 1000) + " s after wrong codes from "
				+ request.peer + ".");
			refuse(guard.lockedUntilMs, "too many wrong codes");
			return;
		}
		value.set("error", Json::fromString("wrong code"));
		value.set("attemptsLeft", Json::fromInt(config_.maxFailedLogins - guard.failed));
		response->json(401, value);
		return;
	}

	if(guardIt != loginGuards_.end())
		loginGuards_.erase(guardIt);
	// The oldest session makes room when there are too many.
	while(!sessions_.empty() && sessions_.size() >= config_.maxSessions)
	{
		auto oldest = std::min_element(sessions_.begin(), sessions_.end(),
			[](const auto &a, const auto &b) { return a.second.createdAtMs < b.second.createdAtMs; });
		sessions_.erase(oldest);
	}
	Session session;
	session.csrf = randomToken(32);
	session.createdAtMs = now;
	session.expiresAtMs = now + config_.sessionLifetimeSeconds * 1000;
	const std::string token = randomToken(32); // 256 bits
	sessions_[token] = session;
	logInfo("Phone page: a device paired from " + request.peer + ".");

	response->headers.push_back(std::string("Set-Cookie: ") + kSessionCookie + "=" + token
		+ "; Path=/; Max-Age=" + std::to_string(config_.sessionLifetimeSeconds) + "; HttpOnly; SameSite=Strict");
	Json value = Json::makeObject();
	value.set("csrf", Json::fromString(session.csrf));
	value.set("expiresIn", Json::fromInt(config_.sessionLifetimeSeconds));
	response->json(200, value);
}

std::string WebRemoteServer::claimFreeName(const std::string &directory, const std::string &name, bool folder)
{
	std::lock_guard<std::mutex> lock(mutex_);
	return claimFreeNameLocked(directory, name, folder);
}

std::string WebRemoteServer::claimFreeNameLocked(const std::string &directory, const std::string &name, bool folder)
{
	std::string stem = name;
	std::string extension;
	const size_t dot = name.rfind('.');
	if(!folder && dot != std::string::npos && dot > 0)
	{
		stem = name.substr(0, dot);
		extension = name.substr(dot);
	}
	for(int n = 1; n < 10000; ++n)
	{
		const std::string candidate = n == 1 ? name : stem + " (" + std::to_string(n) + ")" + extension;
		const std::string full = utf8Of(pathOf(directory) / pathOf(candidate));
		std::error_code ec;
		if(claimed_.count(full) || fs::exists(pathOf(full), ec) || ec)
			continue;
		claimed_.insert(full);
		return candidate;
	}
	return std::string();
}

void WebRemoteServer::trimRememberedLocked()
{
	if(uploads_.size() > kMaxRememberedUploads)
		uploads_.erase(uploads_.begin(), uploads_.end() - static_cast<std::ptrdiff_t>(kMaxRememberedUploads));
	while(batchOrder_.size() > kMaxRememberedBatches)
	{
		batchFolders_.erase(batchOrder_.front());
		batchOrder_.pop_front();
	}
}

void WebRemoteServer::handleUpload(socket_t client, Request &request, Response *response)
{
	Config config;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		config = config_;
	}
	if(config.incomingDirectory.empty())
	{
		response->error(503, "no incoming folder set");
		return;
	}
	if(mediaType(request.header("content-type")) != "application/octet-stream")
	{
		response->error(415, "expected application/octet-stream");
		return;
	}
	const int64_t length = contentLength(request.header("content-length"));
	if(length == -1)
	{
		response->error(411, "Content-Length required");
		return;
	}
	if(length < 0)
	{
		response->error(400, "bad Content-Length");
		return;
	}
	// Over the limit: refused before a byte of it is read.
	if(length > config.maxUploadBytes)
	{
		response->error(413, "file larger than the limit");
		return;
	}
	std::vector<std::string> parts;
	if(!sanitizeRelativePath(request.param("path"), &parts))
	{
		response->error(400, "bad file name");
		return;
	}
	std::string batch = request.param("batch");
	if(!batch.empty() && !simpleId(batch, 64))
	{
		response->error(400, "bad batch id");
		return;
	}
	if(batch.empty())
		batch = randomToken(8);

	const fs::path incoming = pathOf(config.incomingDirectory);
	std::error_code ec;
	fs::create_directories(incoming, ec);
	if(!fs::is_directory(incoming, ec))
	{
		response->error(500, "the incoming folder cannot be made");
		return;
	}
	// The free space must hold this file, the space kept free, and what the
	// other uploads on their way have yet to write (or several at once could
	// each pass the check and together fill the disk). That much is held for
	// this one until it ends, and given back as it is written.
	const fs::space_info space = fs::space(incoming, ec);
	int64_t reserved = 0;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const int64_t available = static_cast<int64_t>(std::min<uintmax_t>(space.available, INT64_MAX));
		if(ec || available - config.keepFreeBytes - reservedBytes_ < length)
		{
			response->error(507, "not enough free space on this PC");
			return;
		}
		reservedBytes_ += length;
		reserved = length;
	}
	// Gives back what is still held, down to `keep` bytes.
	auto unreserve = [&](int64_t keep) {
		if(reserved <= keep)
			return;
		std::lock_guard<std::mutex> lock(mutex_);
		reservedBytes_ -= reserved - keep;
		reserved = keep;
	};
	const AtEnd unreserveAtEnd { [&]() { unreserve(0); } };

	// Where it goes: a single file in the incoming folder; a file of a folder
	// upload under that folder's top, which the first file of the batch picks.
	std::string uploadId;
	std::string top;
	fs::path directory = incoming;
	if(parts.size() > 1)
	{
		bool madeHere = false;
		{
			// Looked up and, for the batch's first file, claimed under one
			// lock: two first files arriving together must not each make a
			// folder of their own.
			std::lock_guard<std::mutex> lock(mutex_);
			auto batchIt = batchFolders_.find(batch);
			if(batchIt == batchFolders_.end())
			{
				batchIt = batchFolders_.emplace(batch, std::map<std::string, std::string>()).first;
				batchOrder_.push_back(batch);
			}
			auto found = batchIt->second.find(parts[0]);
			if(found != batchIt->second.end())
				top = found->second;
			else
			{
				top = claimFreeNameLocked(config.incomingDirectory, parts[0], true);
				if(top.empty())
				{
					response->error(409, "no free name");
					return;
				}
				madeHere = true;
				batchIt->second[parts[0]] = top;
				Upload folder;
				folder.id = randomToken(8);
				folder.name = top;
				folder.path = utf8Of(incoming / pathOf(top));
				folder.folder = true;
				folder.addedAtUnix = nowUnixSeconds();
				uploads_.push_back(folder);
				trimRememberedLocked();
			}
		}
		if(madeHere)
		{
			// The name stays claimed until the folder is on disk.
			fs::create_directories(incoming / pathOf(top), ec);
			std::lock_guard<std::mutex> lock(mutex_);
			claimed_.erase(utf8Of(incoming / pathOf(top)));
		}
		directory = incoming / pathOf(top);
		for(size_t i = 1; i + 1 < parts.size(); ++i)
			directory /= pathOf(parts[i]);
		fs::create_directories(directory, ec);
		if(!fs::is_directory(directory, ec))
		{
			response->error(409, "a file is in the way of that folder");
			return;
		}
	}
	const std::string name = claimFreeName(utf8Of(directory), parts.back(), false);
	if(name.empty())
	{
		response->error(409, "no free name");
		return;
	}
	const fs::path finalPath = directory / pathOf(name);
	const fs::path tempPath = incoming / pathOf(kTempPrefix + randomToken(12) + ".part");
	std::ofstream out;
	auto release = [&]() {
		// Closed first: Windows does not delete a file that is still open.
		out.close();
		std::error_code ignored;
		fs::remove(tempPath, ignored);
		std::lock_guard<std::mutex> lock(mutex_);
		claimed_.erase(utf8Of(finalPath));
	};

	out.open(tempPath, std::ios::binary | std::ios::trunc);
	if(!out)
	{
		release();
		response->error(500, "cannot write to the incoming folder");
		return;
	}
	const bool hash = request.param("sha256") == "1";
	Sha256 sha;
	int64_t written = 0;
	auto write = [&](const char *data, size_t size) {
		out.write(data, static_cast<std::streamsize>(size));
		if(hash)
			sha.update(data, size);
		written += static_cast<int64_t>(size);
	};
	// Never more than Content-Length: anything after it is not this file.
	const size_t first = static_cast<size_t>(std::min<int64_t>(length, static_cast<int64_t>(request.bodyStart.size())));
	write(request.bodyStart.data(), first);
	std::vector<char> buffer(256 * 1024);
	// The pace: (when, bytes written by then) now and then, the oldest one
	// first. After the grace time, the bytes since the oldest sample within
	// the window must have come at the minimum rate.
	const int64_t bodyStartMs = monotonicMillis();
	std::deque<std::pair<int64_t, int64_t>> pace;
	pace.emplace_back(bodyStartMs, written);
	const int64_t window = std::max(1, config.uploadRateWindowMs);
	const int64_t sampleStep = std::max<int64_t>(1, window / 30);
	auto tooSlow = [&](int64_t now) {
		if(config.minUploadBytesPerSecond <= 0)
			return false;
		if(now - pace.back().first >= sampleStep)
			pace.emplace_back(now, written);
		// Keeps one sample at least a window old, and none older than that.
		while(pace.size() > 1 && now - pace[1].first >= window)
			pace.pop_front();
		if(now - bodyStartMs < config.uploadGraceMs)
			return false;
		const int64_t span = std::max<int64_t>(1, now - pace.front().first);
		return (written - pace.front().second) * 1000 / span < config.minUploadBytesPerSecond;
	};
	int64_t lastDataMs = bodyStartMs;
	int64_t unreservedAt = written;
	int64_t allowedAtMs = bodyStartMs;
	while(written < length && !stopping_.load())
	{
		const size_t want = static_cast<size_t>(std::min<int64_t>(length - written, static_cast<int64_t>(buffer.size())));
		// Waits at most a second at a time, so the pace is checked even when
		// nothing comes.
		const int received = receiveBefore(client, buffer.data(), want,
			std::min(lastDataMs + config.bodyIdleTimeoutMs, monotonicMillis() + 1000));
		const int64_t now = monotonicMillis();
		// A device removed, or the permission turned off, ends what is on its way too.
		if(now - allowedAtMs >= 500)
		{
			allowedAtMs = now;
			const bool paired = !request.removed->load();
			if(!paired || !allowed(Permission::Library))
			{
				release();
				logWarning("Phone page: an upload of " + name + " was stopped: it is no longer allowed.");
				request.bodyUnread = true;
				if(paired)
					response->error(403, kLibraryOff);
				else
					response->error(401, "pairing needed");
				return;
			}
		}
		auto cutOff = [&]() {
			release();
			logWarning("Phone page: an upload of " + name + " from " + request.peer + " was too slow and was cut off.");
			response->error(408, "upload stalled");
		};
		if(received == -2)
		{
			if(now < lastDataMs + config.bodyIdleTimeoutMs && !tooSlow(now))
				continue;
			cutOff();
			return;
		}
		if(received <= 0)
		{
			release();
			logWarning("Phone page: an upload of " + name + " was cut short.");
			response->status = 0;
			return;
		}
		write(buffer.data(), static_cast<size_t>(received));
		lastDataMs = now;
		if(written < length && tooSlow(now))
		{
			cutOff();
			return;
		}
		// What is on disk now no longer needs holding; given back every few
		// MiB rather than on every read.
		if(written - unreservedAt >= 8 * 1024 * 1024)
		{
			unreserve(length - written);
			unreservedAt = written;
		}
		// The limit holds while the bytes come, not only by what was said.
		if(written > config.maxUploadBytes)
		{
			release();
			response->error(413, "file larger than the limit");
			return;
		}
		if(!out)
			break;
	}
	out.close();
	request.bodyUnread = written != length;
	if(request.bodyUnread || !out)
	{
		release();
		response->error(stopping_.load() ? 503 : 500, "the file could not be written whole");
		return;
	}
	if(noLongerAllowed(request, true, response))
	{
		release();
		return;
	}
	// Only now does it take its name, and never a name another file has.
	if(fs::exists(finalPath, ec))
	{
		release();
		response->error(409, "a file with that name appeared meanwhile");
		return;
	}
	fs::rename(tempPath, finalPath, ec);
	if(ec)
	{
		release();
		response->error(500, "the file could not be put in place");
		return;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		claimed_.erase(utf8Of(finalPath));
	}
	const bool isPkg = endsWith(toLower(name), ".pkg");

	Json value = Json::makeObject();
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(parts.size() > 1)
		{
			const std::string topPath = utf8Of(incoming / pathOf(top));
			for(Upload &entry : uploads_)
			{
				if(entry.folder && entry.path == topPath)
				{
					entry.bytes += written;
					entry.files += 1;
					entry.hasPkg = entry.hasPkg || isPkg;
					uploadId = entry.id;
				}
			}
		}
		else
		{
			Upload file;
			file.id = randomToken(8);
			file.name = name;
			file.path = utf8Of(finalPath);
			file.bytes = written;
			file.files = 1;
			file.hasPkg = isPkg;
			file.addedAtUnix = nowUnixSeconds();
			uploads_.push_back(file);
			uploadId = file.id;
			trimRememberedLocked();
		}
	}
	logInfo("Phone page: received " + name + " (" + humanBytes(written) + ") from " + request.peer + ".");
	value.set("id", Json::fromString(uploadId));
	value.set("name", Json::fromString(name));
	value.set("renamed", Json::fromBool(name != parts.back()));
	value.set("bytes", Json::fromInt(written));
	if(hash)
		value.set("sha256", Json::fromString(sha.hex()));
	response->json(201, value);
}

void WebRemoteServer::handleSend(const Request &request, const Json &body, Response *response)
{
	const std::string target = body["target"].toString();
	if(target != "install" && target != "ftp")
	{
		response->error(400, "target must be install or ftp");
		return;
	}
	const bool install = target == "install";
	std::string directory = body["directory"].toString();
	if(!install && !directory.empty())
	{
		// A folder on the console, written as the app takes it.
		bool ok = directory.size() <= 512 && directory[0] == '/';
		for(unsigned char c : directory)
			if(c < 0x20 || c == 0x7F || c == '\\')
				ok = false;
		for(const std::string &segment : split(directory, '/', false))
			if(segment == "..")
				ok = false;
		if(!ok)
		{
			response->error(400, "bad folder on the console");
			return;
		}
	}
	if(install)
		directory.clear();

	const std::string console = consoleIn(body);
	if(console.empty())
	{
		response->error(400, kWhichConsole);
		return;
	}
	const Json &ids = body["ids"];
	if(!ids.isArray() || ids.size() == 0 || ids.size() > 256)
	{
		response->error(400, "nothing chosen");
		return;
	}
	std::vector<std::string> paths;
	Backend backend;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		backend = backend_;
		for(const Json &id : ids.items())
		{
			const std::string wanted = id.toString();
			auto it = std::find_if(uploads_.begin(), uploads_.end(),
				[&](const Upload &entry) { return entry.id == wanted; });
			if(it == uploads_.end())
			{
				response->error(404, "unknown upload");
				return;
			}
			if(install && !it->hasPkg)
			{
				response->error(400, it->name + " has no .pkg to install");
				return;
			}
			paths.push_back(it->path);
		}
	}
	if(!backend.send)
	{
		response->error(409, "not possible now");
		return;
	}
	const auto promise = std::make_shared<std::promise<LibraryAnswer>>();
	const std::shared_future<LibraryAnswer> answer = promise->get_future().share();
	lookApart(promise, [look = backend.send, console, paths, install, directory]() { return look(console, paths, install, directory); });
	if(!awaited(request, answer, response))
		return;
	const LibraryAnswer &given = answer.get();
	if(given.result != LibraryAnswer::Result::Accepted)
	{
		response->error(409, given.error.empty() ? "not possible now" : given.error);
		return;
	}
	if(given.then)
		given.then();
	Json value = Json::makeObject();
	value.set("queued", Json::fromInt(static_cast<int64_t>(paths.size())));
	response->json(202, value);
}

void WebRemoteServer::handleLibrary(const Request &request, const Json &body, Response *response)
{
	Backend backend;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		backend = backend_;
	}
	if(request.path == "/api/library")
	{
		if(backend.library)
			response->json(200, backend.library());
		else
			response->error(409, "not possible now");
		return;
	}
	if(request.path == "/api/library/cover")
	{
		const std::string id = request.param("id");
		if(!simpleId(id, 128))
		{
			response->error(400, "bad item id");
			return;
		}
		struct Picture
		{
			bool done = false, found = false;
			std::string bytes, version;
		};
		const auto picture = std::make_shared<Picture>();
		// Turned off, or this device removed, while it waited: nothing more is read nor sent.
		const auto refused = [&]() { return noLongerAllowed(request, true, response); };
		const auto waited = [&](std::unique_lock<std::mutex> &lock, int ms, const auto &ready) {
			const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
			while(!ready() && !stopping_.load() && std::chrono::steady_clock::now() < until)
				coverReads_->changed.wait_for(lock, std::chrono::milliseconds(100));
			return ready();
		};
		{
			std::unique_lock<std::mutex> lock(coverReads_->mutex);
			const bool free = waited(lock, kCoverWaitMs, [&]() { return !coverReads_->busy; });
			if(refused())
				return;
			if(!free)
			{
				response->error(503, "the disk is busy");
				return;
			}
			if(backend.libraryCover)
			{
				std::thread([reads = coverReads_, read = backend.libraryCover, id, picture]() {
					Picture got;
					try
					{
						got.found = read(id, &got.bytes, &got.version);
					}
					catch(const std::exception &)
					{
						got.found = false;
					}
					got.done = true;
					const std::lock_guard<std::mutex> lock(reads->mutex);
					*picture = std::move(got);
					reads->busy = false;
					reads->changed.notify_all();
				}).detach();
				coverReads_->busy = true;
				const bool read = waited(lock, kCoverReadMs, [&]() { return picture->done; });
				if(refused())
					return;
				if(!read)
				{
					response->error(503, "the disk is busy");
					return;
				}
			}
		}
		std::string &bytes = picture->bytes;
		const std::string &version = picture->version;
		const char *type = picture->found ? pictureType(bytes) : nullptr;
		if(!type)
		{
			response->error(404, "no cover");
			return;
		}
		response->status = 200;
		response->contentType = type;
		response->body = std::move(bytes);
		// Kept for good only under the name of what it is now.
		if(!version.empty() && version == request.param("v"))
			response->cache = "private, max-age=31536000, immutable";
		return;
	}

	const std::string console = consoleIn(body);
	if(console.empty())
	{
		response->error(400, kWhichConsole);
		return;
	}
	// The page can ask for several; the queue of this PC is of one. Nothing goes
	// anywhere rather than only to the first.
	if(body["consoles"].isArray() && body["consoles"].size() > 1)
	{
		response->error(409, "one console at a time");
		return;
	}
	const Json &ids = body["items"];
	if(!ids.isArray() || ids.size() == 0 || ids.size() > kMaxLibraryItems)
	{
		response->error(400, "nothing chosen, or too much at once");
		return;
	}
	std::vector<std::string> items;
	for(const Json &id : ids.items())
	{
		if(!id.isString() || !simpleId(id.toString(), 128))
		{
			response->error(400, "bad item id");
			return;
		}
		items.push_back(id.toString());
	}
	std::vector<std::string> sorted = items;
	std::sort(sorted.begin(), sorted.end());
	if(std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end())
	{
		response->error(400, "the same item twice");
		return;
	}
	if(!backend.installShared)
	{
		response->error(409, "not possible now");
		return;
	}

	std::string key = console;
	for(const std::string &id : sorted)
		key += "," + id;
	key = sha256Hex(key);
	const auto sameKey = [&key](const Install &install) { return install.key == key; };
	const std::string token = cookieValue(request.header("cookie"), kSessionCookie);
	const auto promise = std::make_shared<std::promise<LibraryAnswer>>();
	std::shared_future<LibraryAnswer> answer;
	bool first = false;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const auto session = sessions_.find(token);
		if(session == sessions_.end()) // ended while the body came in
		{
			response->error(401, "pairing needed");
			return;
		}
		std::vector<Install> &installs = session->second.installs;
		const int64_t now = monotonicMillis();
		installs.erase(std::remove_if(installs.begin(), installs.end(),
						   [now](const Install &install) { return install.forgetAtMs <= now; }),
			installs.end());
		const auto same = std::find_if(installs.begin(), installs.end(), sameKey);
		first = same == installs.end();
		if(first)
		{
			answer = promise->get_future().share();
			if(installs.size() >= kMaxRememberedInstalls)
				installs.erase(installs.begin());
			installs.push_back({ key, answer });
		}
		else
			answer = same->answer;
	}
	if(first)
		lookApart(promise, [look = backend.installShared, console, items]() { return look(console, items); });
	// The second tap waits here for the first one's answer.
	const bool refused = !awaited(request, answer, response);
	if(first)
	{
		bool accepted = false;
		if(!refused)
		{
			try
			{
				accepted = answer.get().result == LibraryAnswer::Result::Accepted;
				if(accepted && answer.get().then)
					answer.get().then();
			}
			catch(...)
			{
				accepted = false; // said below
			}
		}
		// One that was refused can be asked for again at once.
		std::lock_guard<std::mutex> lock(mutex_);
		const auto session = sessions_.find(token);
		if(session != sessions_.end())
			for(Install &install : session->second.installs)
				if(sameKey(install))
					install.forgetAtMs = accepted ? monotonicMillis() + kSameInstallMs : 0;
	}

	if(refused)
		return;
	const LibraryAnswer &result = answer.get();
	Json value = Json::makeObject();
	switch(result.result)
	{
		case LibraryAnswer::Result::Accepted:
			value.set("queued", Json::fromInt(result.queued >= 0 ? result.queued : static_cast<int64_t>(items.size())));
			response->json(202, value);
			return;
		case LibraryAnswer::Result::Unknown:
			response->error(404, result.error.empty() ? "unknown console or item" : result.error);
			return;
		case LibraryAnswer::Result::Question:
			value.set("code", Json::fromString(result.code));
			value.set("error", Json::fromString(result.error));
			response->json(409, value);
			return;
	}
}

void WebRemoteServer::handleCaptures(socket_t client, const Request &request, Response *response)
{
	const std::string console = consoleId(request.param("console"));
	if(console.empty())
	{
		response->error(400, kWhichConsole);
		return;
	}
	const bool listing = request.path == "/api/captures";
	const bool file = request.path == "/api/captures/file";
	const std::string id = request.param("id");
	if(!listing && !simpleId(id, 128))
	{
		response->error(400, "bad capture id");
		return;
	}
	Backend backend;
	bool room = false;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		backend = backend_;
		if(!backend.captures || !backend.captureThumb || !backend.captureOpen)
		{
			response->error(409, "not possible now");
			return;
		}
		// The console may be slow to answer: one place is always left for the rest.
		Client &from = connectionsByClient_[request.peer];
		room = from.captures < std::max(1, config_.maxConnectionsPerClient - 1)
			&& (!file || from.captureFiles < kMaxCaptureFiles);
		if(room)
		{
			++from.captures;
			from.captureFiles += file ? 1 : 0;
		}
	}
	if(!room)
	{
		response->headers.push_back("Retry-After: 1");
		response->error(503, "too many captures at once");
		return;
	}
	const AtEnd leave { [&]() {
		std::lock_guard<std::mutex> lock(mutex_);
		Client &from = connectionsByClient_[request.peer];
		--from.captures;
		from.captureFiles -= file ? 1 : 0;
	} };

	Json list;
	Asset picture;
	CaptureFile capture;
	const LibraryAnswer answer = listing ? backend.captures(console, &list)
		: file ? backend.captureOpen(console, id, &capture) : backend.captureThumb(console, id, &picture);
	// Asked again after each wait for the console, and while a file goes out.
	const auto refused = [&]() {
		if(request.removed->load())
			response->error(401, "pairing needed");
		else if(!allowed(Permission::Captures))
			response->error(403, kCapturesOff);
		else
			return false;
		return true;
	};
	if(refused())
		return;
	if(answer.result == LibraryAnswer::Result::Unknown)
	{
		response->error(404, "unknown console or capture");
		return;
	}
	if(answer.result == LibraryAnswer::Result::Question)
	{
		// Its words may be the console's own, with a path in them.
		Json value = Json::makeObject();
		value.set("code", Json::fromString(simpleId(answer.code, 64) ? answer.code : std::string()));
		value.set("error", Json::fromString("the console's captures cannot be read now"));
		response->json(409, value);
		return;
	}
	if(listing)
	{
		response->json(200, list);
		return;
	}
	if(!file)
	{
		response->contentType = captureType(picture.contentType);
		response->body = std::move(picture.body);
		return;
	}

	const int64_t size = std::max<int64_t>(0, capture.size);
	int64_t first = 0;
	int64_t last = size - 1;
	// No answer here has a validator, so an If-Range matches none of them.
	const RangeResult range = request.header("if-range").empty()
		? parseRange(request.header("range"), size, &first, &last) : RangeResult::Whole;
	if(range == RangeResult::Unsatisfiable)
	{
		response->headers.push_back("Content-Range: bytes */" + std::to_string(size));
		response->error(416, "no such part of the file");
		return;
	}
	std::vector<std::string> headers { "Accept-Ranges: bytes" };
	if(range == RangeResult::Part)
		headers.push_back("Content-Range: bytes " + std::to_string(first) + "-" + std::to_string(last) + "/"
			+ std::to_string(size));
	if(request.param("save") == "1")
		headers.push_back(saveAs(capture.name));
	// Goes out with the first piece: until then a failure can still be told.
	std::string out = renderResponse(range == RangeResult::Part ? 206 : 200, captureType(capture.contentType),
		std::string(), headers, true, "no-store", last - first + 1);
	response->error(503, "the capture could not be read");
	const auto goOn = [&]() { return !stopping_.load() && !refused(); };
	std::vector<uint8_t> bytes;
	bool begun = false;
	bool whole = false;
	while(!whole)
	{
		const size_t want = static_cast<size_t>(std::min(last - first + 1, kCapturePieceBytes));
		if(want > 0)
		{
			bytes.clear();
			bool read = false;
			try
			{
				read = capture.read(first, want, &bytes);
			}
			catch(const std::exception &error)
			{
				// Not let out: its answer would go into the middle of the file.
				logError(std::string("Phone page: ") + error.what());
			}
			if(!read || bytes.empty() || bytes.size() > want)
				break;
			out.append(bytes.begin(), bytes.end());
			first += static_cast<int64_t>(bytes.size());
		}
		if(!goOn())
			break;
		begun = true;
		if(!sendAll(client, out.data(), out.size(), config_.bodyIdleTimeoutMs, goOn))
			break;
		out.clear();
		whole = first > last;
	}
	if(!begun)
		return;
	if(!whole)
		dropUnsentOnClose(client);
	response->status = 0;
}

} // namespace orbislink
