// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/net/klog_client.h"

#include "orbislink/net/socket_compat.h"

#include <algorithm>
#include <chrono>
#include <cstring>

// What the servers do, from their sources:
//   - klogsrv, https://github.com/ps5-payload-dev/klogsrv (main.c): listens
//     on 3232 (-p changes it), opens /dev/klog when someone connects and
//     writes what it reads, 255 bytes at a time, to every client; no
//     greeting, no framing. Its README: "nc $HOSTNAME_OR_IP 3232".
//   - GoldHEN, https://github.com/GoldHEN/GoldHEN/releases: "Klog Server on
//     3232 port" in its features; 2.4b18 moved it to userland.
//   - etaHEN, https://github.com/etaHEN/etaHEN (README, util/source/klog.c):
//     "Klog server on port 9081", one client at a time, raw bytes in chunks
//     of 256; off by default ("Klog" in its settings).
// All three send the raw text and nothing else, so one reader serves them.

namespace orbislink {

namespace {

using Clock = std::chrono::steady_clock;

// How long one wait on the socket lasts at most, so stop() is noticed soon.
constexpr int kTickMs = 100;

inline int selectNfds(socket_t sock)
{
#ifdef _WIN32
	(void)sock;
	return 0;
#else
	return static_cast<int>(sock) + 1;
#endif
}

bool wouldBlock(int error)
{
#ifdef _WIN32
	return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS;
#else
	return error == EINPROGRESS || error == EWOULDBLOCK || error == EAGAIN || error == EINTR;
#endif
}

KlogClient::Reason reasonForError(int error)
{
#ifdef _WIN32
	switch(error)
	{
	case WSAECONNREFUSED: return KlogClient::Reason::Refused;
	case WSAETIMEDOUT: return KlogClient::Reason::TimedOut;
	case WSAENETUNREACH:
	case WSAEHOSTUNREACH:
	case WSAENETDOWN: return KlogClient::Reason::Unreachable;
	case WSAECONNRESET:
	case WSAECONNABORTED: return KlogClient::Reason::ClosedByPeer;
	default: return KlogClient::Reason::Error;
	}
#else
	switch(error)
	{
	case ECONNREFUSED: return KlogClient::Reason::Refused;
	case ETIMEDOUT: return KlogClient::Reason::TimedOut;
	case ENETUNREACH:
	case EHOSTUNREACH:
	case ENETDOWN: return KlogClient::Reason::Unreachable;
	case ECONNRESET:
	case ECONNABORTED:
	case EPIPE: return KlogClient::Reason::ClosedByPeer;
	default: return KlogClient::Reason::Error;
	}
#endif
}

int pendingSocketError(socket_t sock)
{
	int soError = 0;
#ifdef _WIN32
	int len = sizeof(soError);
	getsockopt(sock, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&soError), &len);
#else
	socklen_t len = sizeof(soError);
	getsockopt(sock, SOL_SOCKET, SO_ERROR, &soError, &len);
#endif
	return soError;
}

// The length of the valid UTF-8 sequence at `s[i]`, or 0 when it is not one
// (overlong forms, surrogates and code points past U+10FFFF included).
size_t validSequenceAt(const std::string &s, size_t i)
{
	const auto byte = [&](size_t k) { return static_cast<unsigned char>(s[k]); };
	const unsigned char c = byte(i);
	size_t length = 0;
	unsigned char low = 0x80, high = 0xBF; // the allowed range of the second byte
	if(c < 0x80)
		return 1;
	if(c >= 0xC2 && c <= 0xDF)
		length = 2;
	else if(c >= 0xE0 && c <= 0xEF)
	{
		length = 3;
		if(c == 0xE0)
			low = 0xA0;
		else if(c == 0xED)
			high = 0x9F;
	}
	else if(c >= 0xF0 && c <= 0xF4)
	{
		length = 4;
		if(c == 0xF0)
			low = 0x90;
		else if(c == 0xF4)
			high = 0x8F;
	}
	else
		return 0;
	if(i + length > s.size())
		return 0;
	if(byte(i + 1) < low || byte(i + 1) > high)
		return 0;
	for(size_t k = 2; k < length; ++k)
		if(byte(i + k) < 0x80 || byte(i + k) > 0xBF)
			return 0;
	return length;
}

} // namespace

// --- KlogLineSplitter -------------------------------------------------------

KlogLineSplitter::KlogLineSplitter(size_t maxLineBytes)
	: maxLineBytes_(std::max<size_t>(maxLineBytes, 16))
{
}

void KlogLineSplitter::emitPiece(size_t length, std::vector<std::string> &out)
{
	std::string piece = pending_.substr(0, length);
	pending_.erase(0, length);
	if(!piece.empty() && piece.back() == '\r')
		piece.pop_back();
	std::string text = clean(piece);
	if(text.size() <= maxLineBytes_)
	{
		out.push_back(std::move(text));
		return;
	}
	// Cleaning made it longer than the limit (bad bytes became U+FFFD, three
	// bytes each): the rest comes out as further lines, so no line kept is
	// ever larger than the limit. The text is valid UTF-8 by now, so a cut
	// only has to step back off continuation bytes to fall between two
	// characters.
	size_t from = 0;
	while(from < text.size())
	{
		size_t cut = std::min(text.size(), from + maxLineBytes_);
		if(cut < text.size())
			while(cut > from + 1 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
				--cut;
		out.push_back(text.substr(from, cut - from));
		from = cut;
	}
}

void KlogLineSplitter::feed(const char *data, size_t size, std::vector<std::string> &out)
{
	size_t start = 0;
	while(start < size)
	{
		const char *end = static_cast<const char *>(std::memchr(data + start, '\n', size - start));
		const size_t length = end ? static_cast<size_t>(end - (data + start)) : size - start;
		pending_.append(data + start, length);
		// Too long without an end: cut it, at a character boundary when one
		// is close (never more than three bytes back).
		while(pending_.size() > maxLineBytes_)
		{
			size_t cut = maxLineBytes_;
			for(size_t back = 0; back < 3 && cut > 1; ++back)
			{
				const auto c = static_cast<unsigned char>(pending_[cut]);
				if((c & 0xC0) != 0x80)
					break;
				--cut;
			}
			if((static_cast<unsigned char>(pending_[cut]) & 0xC0) == 0x80)
				cut = maxLineBytes_; // not UTF-8 there anyway
			emitPiece(cut, out);
		}
		if(!end)
			break;
		emitPiece(pending_.size(), out);
		start += length + 1;
	}
}

void KlogLineSplitter::flush(std::vector<std::string> &out)
{
	if(!pending_.empty())
		emitPiece(pending_.size(), out);
}

std::string KlogLineSplitter::clean(const std::string &raw)
{
	std::string text;
	text.reserve(raw.size());
	size_t i = 0;
	while(i < raw.size())
	{
		const auto c = static_cast<unsigned char>(raw[i]);
		if(c == 0x1B)
		{
			// ESC [ … final byte (0x40–0x7E): a colour or cursor code. Any other
			// ESC drops itself and the byte after it.
			if(i + 1 < raw.size() && raw[i + 1] == '[')
			{
				i += 2;
				while(i < raw.size())
				{
					const auto f = static_cast<unsigned char>(raw[i++]);
					if(f >= 0x40 && f <= 0x7E)
						break;
				}
			}
			else
				i += 2;
			continue;
		}
		if(c < 0x80)
		{
			if(c >= 0x20 && c != 0x7F)
				text.push_back(static_cast<char>(c));
			else if(c == '\t')
				text.push_back('\t');
			++i;
			continue;
		}
		const size_t length = validSequenceAt(raw, i);
		if(length == 0)
		{
			text.append("\xEF\xBF\xBD"); // U+FFFD
			++i;
			continue;
		}
		// C1 control characters (U+0080–U+009F) go too.
		if(!(c == 0xC2 && static_cast<unsigned char>(raw[i + 1]) < 0xA0))
			text.append(raw, i, length);
		i += length;
	}
	return text;
}

// --- KlogBuffer -------------------------------------------------------------

KlogBuffer::KlogBuffer(size_t maxLines) : maxLines_(std::max<size_t>(maxLines, 1)) {}

size_t KlogBuffer::overflowFor(size_t incoming) const
{
	const size_t total = lines_.size() + incoming;
	return total > maxLines_ ? std::min(total - maxLines_, lines_.size()) : 0;
}

void KlogBuffer::dropFront(size_t count)
{
	count = std::min(count, lines_.size());
	lines_.erase(lines_.begin(), lines_.begin() + static_cast<std::ptrdiff_t>(count));
	dropped_ += count;
}

size_t KlogBuffer::append(std::vector<std::string> &&lines)
{
	size_t dropped = 0;
	// More lines than fit: only the newest ones are kept (the others count as
	// received and dropped).
	size_t from = 0;
	if(lines.size() > maxLines_)
	{
		from = lines.size() - maxLines_;
		nextSeq_ += from;
		dropped_ += from;
		dropped += from;
	}
	const size_t overflow = overflowFor(lines.size() - from);
	dropFront(overflow);
	dropped += overflow;
	for(size_t i = from; i < lines.size(); ++i)
		lines_.push_back(std::move(lines[i]));
	nextSeq_ += lines.size() - from;
	return dropped;
}

void KlogBuffer::clear()
{
	lines_.clear();
	dropped_ = 0;
}

// --- KlogInbox --------------------------------------------------------------

KlogInbox::KlogInbox(size_t maxLines) : maxLines_(std::max<size_t>(maxLines, 1)) {}

std::vector<std::string> KlogInbox::reset(unsigned generation)
{
	std::lock_guard<std::mutex> lock(mutex_);
	generation_ = generation;
	// A pickup posted for the generation before takes nothing (take() checks
	// the number): the next lines need one of their own.
	pickupPosted_ = false;
	std::vector<std::string> waiting;
	waiting.swap(lines_);
	return waiting;
}

bool KlogInbox::push(unsigned generation, std::vector<std::string> &&lines)
{
	std::lock_guard<std::mutex> lock(mutex_);
	// A connection that has been replaced, whose thread is still finishing.
	if(generation != generation_ || lines.empty())
		return false;
	for(auto &line : lines)
		lines_.push_back(std::move(line));
	// Should the client's thread run far ahead, the oldest lines go here already.
	if(lines_.size() > maxLines_)
		lines_.erase(lines_.begin(), lines_.begin() + static_cast<std::ptrdiff_t>(lines_.size() - maxLines_));
	const bool post = !pickupPosted_;
	pickupPosted_ = true;
	return post;
}

std::vector<std::string> KlogInbox::take(unsigned generation)
{
	std::vector<std::string> lines;
	std::lock_guard<std::mutex> lock(mutex_);
	// A pickup of an older connection: what is waiting belongs to the new
	// one, whose own pickup is on its way.
	if(generation != generation_)
		return lines;
	lines.swap(lines_);
	pickupPosted_ = false;
	return lines;
}

// --- KlogClient -------------------------------------------------------------

namespace {

// How long stop() waits for the thread to end before letting it go. It
// notices a stop within kTickMs, except while a name is being resolved.
constexpr int kStopWaitMs = 500;

} // namespace

struct KlogClient::Shared
{
	Shared(Callbacks givenCallbacks, Options givenOptions)
		: callbacks(std::move(givenCallbacks)), options(givenOptions)
	{
	}

	// Waits `ms` unless stopped meanwhile; false when stopped.
	bool sleepFor(int ms)
	{
		std::unique_lock<std::mutex> lock(waitMutex);
		wake.wait_for(lock, std::chrono::milliseconds(ms), [this]() { return stopping.load(); });
		return !stopping.load();
	}

	void report(State state, Reason reason, int retryInMs = 0, const std::string &detail = std::string())
	{
		std::lock_guard<std::mutex> lock(callbackMutex);
		if(!silenced && callbacks.onState)
			callbacks.onState(state, reason, retryInMs, detail);
	}

	void hand(std::vector<std::string> &&lines)
	{
		if(lines.empty())
			return;
		std::lock_guard<std::mutex> lock(callbackMutex);
		if(!silenced && callbacks.onLines)
			callbacks.onLines(std::move(lines));
	}

	const Callbacks callbacks;
	const Options options;
	std::atomic<bool> stopping { false };
	std::atomic<bool> running { false };
	// For the waits (between attempts, and stop() waiting for the end).
	std::mutex waitMutex;
	std::condition_variable wake;
	bool finished = false;
	// Held while a callback runs. Once stop() sets `silenced` (under it, so
	// after any callback in progress has returned), none runs again.
	std::mutex callbackMutex;
	bool silenced = false;
};

namespace {

// Where to connect: one address for an IP literal, those the name resolves
// to otherwise.
struct Target
{
	struct sockaddr_storage address {};
	int length = 0;
	int family = AF_UNSPEC;
};

std::vector<Target> targetsFor(const std::string &host, uint16_t port)
{
	std::vector<Target> targets;
	if(host.empty())
		return targets;
	// An address written out needs no lookup: inet_pton only parses, it never
	// asks the network.
	Target literal;
	auto *v4 = reinterpret_cast<struct sockaddr_in *>(&literal.address);
	auto *v6 = reinterpret_cast<struct sockaddr_in6 *>(&literal.address);
	if(inet_pton(AF_INET, host.c_str(), &v4->sin_addr) == 1)
	{
		v4->sin_family = AF_INET;
		v4->sin_port = htons(port);
		literal.length = sizeof(struct sockaddr_in);
		literal.family = AF_INET;
		targets.push_back(literal);
		return targets;
	}
	literal = Target();
	if(inet_pton(AF_INET6, host.c_str(), &v6->sin6_addr) == 1)
	{
		v6->sin6_family = AF_INET6;
		v6->sin6_port = htons(port);
		literal.length = sizeof(struct sockaddr_in6);
		literal.family = AF_INET6;
		targets.push_back(literal);
		return targets;
	}

	// A name: this can block for seconds (DNS). stop() does not wait for it.
	struct addrinfo hints {};
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	struct addrinfo *info = nullptr;
	const std::string portText = std::to_string(port);
	if(getaddrinfo(host.c_str(), portText.c_str(), &hints, &info) != 0 || !info)
		return targets;
	for(struct addrinfo *it = info; it; it = it->ai_next)
	{
		if(!it->ai_addr || it->ai_addrlen > sizeof(Target::address))
			continue;
		Target target;
		std::memcpy(&target.address, it->ai_addr, it->ai_addrlen);
		target.length = static_cast<int>(it->ai_addrlen);
		target.family = it->ai_family;
		targets.push_back(target);
	}
	freeaddrinfo(info);
	return targets;
}

void runClient(std::shared_ptr<KlogClient::Shared> shared, std::string host, uint16_t port);

} // namespace

KlogClient::KlogClient(Callbacks callbacks, Options options)
	: callbacks_(std::move(callbacks)), options_(options)
{
}

KlogClient::~KlogClient()
{
	stop();
}

bool KlogClient::isAddressLiteral(const std::string &host)
{
	initSocketsOnce();
	unsigned char buffer[sizeof(struct in6_addr)] = {};
	return !host.empty()
		&& (inet_pton(AF_INET, host.c_str(), buffer) == 1 || inet_pton(AF_INET6, host.c_str(), buffer) == 1);
}

bool KlogClient::running() const { return shared_ && shared_->running.load(); }

const char *KlogClient::reasonName(Reason reason)
{
	switch(reason)
	{
	case Reason::None: return "none";
	case Reason::Refused: return "refused";
	case Reason::TimedOut: return "timed out";
	case Reason::ClosedByPeer: return "closed by the console";
	case Reason::Unreachable: return "unreachable";
	case Reason::BadAddress: return "bad address";
	case Reason::Error: return "error";
	case Reason::Stopped: return "stopped";
	}
	return "unknown";
}

void KlogClient::start(const std::string &host, uint16_t port)
{
	stop();
	// New state for every thread: one let go by an earlier stop() keeps its own.
	shared_ = std::make_shared<Shared>(callbacks_, options_);
	shared_->running.store(true);
	worker_ = std::thread(runClient, shared_, host, port);
}

void KlogClient::stop()
{
	std::shared_ptr<Shared> shared = std::move(shared_);
	shared_.reset();
	if(!shared)
		return;
	{
		std::lock_guard<std::mutex> lock(shared->waitMutex);
		shared->stopping.store(true);
	}
	shared->wake.notify_all();
	// The thread notices within a tick, except in the middle of a name
	// lookup, which the system does not let us cut short: that one is not
	// waited for (this runs on the interface's thread).
	bool finished = false;
	{
		std::unique_lock<std::mutex> lock(shared->waitMutex);
		finished = shared->wake.wait_for(lock, std::chrono::milliseconds(kStopWaitMs),
			[&shared]() { return shared->finished; });
	}
	{
		// A callback in progress ends first; none starts after this.
		std::lock_guard<std::mutex> lock(shared->callbackMutex);
		shared->silenced = true;
	}
	if(worker_.joinable())
	{
		if(finished)
			worker_.join();
		else
			worker_.detach(); // it holds `shared` and ends by itself
	}
}

namespace {

void runClient(std::shared_ptr<KlogClient::Shared> shared, std::string host, uint16_t port)
{
	using State = KlogClient::State;
	using Reason = KlogClient::Reason;
	// Only `shared` from here on: after stop() lets this thread go, the
	// client may be gone.
	const KlogClient::Options &options = shared->options;
	const std::atomic<bool> &stopping = shared->stopping;
	const auto report = [&shared](State state, Reason reason, int retryInMs = 0,
							const std::string &detail = std::string()) {
		shared->report(state, reason, retryInMs, detail);
	};
	initSocketsOnce();
	int retryMs = std::max(options.firstRetryMs, 1);
	KlogLineSplitter splitter(options.maxLineBytes);
	std::vector<char> buffer(16384);
	bool stoppedBySelf = false;

	while(!stopping.load())
	{
		report(State::Connecting, Reason::None);
		Reason reason = Reason::None;
		std::string detail;
		bool gotData = false;

		// Resolve and connect, a little at a time so a stop is noticed.
		const std::vector<Target> targets = targetsFor(host, port);
		socket_t sock = ORBISLINK_INVALID_SOCKET;
		if(targets.empty())
			reason = Reason::BadAddress;
		for(auto it = targets.begin(); it != targets.end() && sock == ORBISLINK_INVALID_SOCKET && !stopping.load();
			++it)
		{
			socket_t candidate = socket(it->family, SOCK_STREAM, 0);
			if(candidate == ORBISLINK_INVALID_SOCKET)
			{
				reason = Reason::Error;
				detail = socketErrorString(lastSocketError());
				continue;
			}
			setSocketNonBlocking(candidate, true);
			bool ok = ::connect(candidate, reinterpret_cast<const struct sockaddr *>(&it->address), it->length) == 0;
			if(!ok)
			{
				const int error = lastSocketError();
				if(!wouldBlock(error))
				{
					reason = reasonForError(error);
					detail = socketErrorString(error);
				}
				else
				{
					const auto deadline = Clock::now() + std::chrono::milliseconds(options.connectTimeoutMs);
					reason = Reason::TimedOut;
					while(!stopping.load() && Clock::now() < deadline)
					{
						fd_set writeSet, errorSet;
						FD_ZERO(&writeSet);
						FD_ZERO(&errorSet);
						FD_SET(candidate, &writeSet);
						// Windows reports a refused connection here, not as writable.
						FD_SET(candidate, &errorSet);
						struct timeval tv {};
						tv.tv_usec = kTickMs * 1000;
						const int ready = select(selectNfds(candidate), nullptr, &writeSet, &errorSet, &tv);
						if(ready == 0)
							continue;
						if(ready < 0)
						{
							reason = Reason::Error;
							detail = socketErrorString(lastSocketError());
							break;
						}
						const int soError = pendingSocketError(candidate);
						ok = soError == 0 && FD_ISSET(candidate, &writeSet);
						if(!ok)
						{
							reason = soError ? reasonForError(soError) : Reason::Error;
							detail = soError ? socketErrorString(soError) : std::string();
						}
						break;
					}
				}
			}
			if(ok)
				sock = candidate;
			else
				closeSocketHandle(candidate);
		}

		if(sock != ORBISLINK_INVALID_SOCKET)
		{
			reason = Reason::None;
			detail.clear();
			report(State::Connected, Reason::None);
			splitter.reset();
			auto lastData = Clock::now();
			while(!stopping.load())
			{
				fd_set readSet;
				FD_ZERO(&readSet);
				FD_SET(sock, &readSet);
				struct timeval tv {};
				tv.tv_usec = kTickMs * 1000;
				const int ready = select(selectNfds(sock), &readSet, nullptr, nullptr, &tv);
				if(ready < 0)
				{
					const int error = lastSocketError();
					if(wouldBlock(error))
						continue;
					reason = Reason::Error;
					detail = socketErrorString(error);
					break;
				}
				std::vector<std::string> lines;
				if(ready == 0)
				{
					// Quiet for a while with half a line: show what there is.
					if(options.partialFlushMs > 0 && splitter.pendingBytes() > 0
						&& Clock::now() - lastData >= std::chrono::milliseconds(options.partialFlushMs))
					{
						splitter.flush(lines);
						shared->hand(std::move(lines));
					}
					continue;
				}
				const auto n = ::recv(sock, buffer.data(), static_cast<int>(buffer.size()), 0);
				if(n == 0)
				{
					reason = Reason::ClosedByPeer;
					break;
				}
				if(n < 0)
				{
					const int error = lastSocketError();
					if(wouldBlock(error))
						continue;
					reason = reasonForError(error);
					detail = socketErrorString(error);
					break;
				}
				gotData = true;
				lastData = Clock::now();
				splitter.feed(buffer.data(), static_cast<size_t>(n), lines);
				shared->hand(std::move(lines));
			}
			closeSocketHandle(sock);
			std::vector<std::string> rest;
			splitter.flush(rest);
			shared->hand(std::move(rest));
		}

		if(stopping.load())
			break;
		if(!options.reconnect)
		{
			report(State::Idle, reason, 0, detail);
			stoppedBySelf = true;
			break;
		}
		// A connection that brought data worked: the next wait starts short.
		if(gotData)
			retryMs = std::max(options.firstRetryMs, 1);
		report(State::Waiting, reason, retryMs, detail);
		if(!shared->sleepFor(retryMs))
			break;
		retryMs = std::min(retryMs * 2, std::max(options.maxRetryMs, 1));
	}
	if(!stoppedBySelf)
		report(State::Idle, Reason::Stopped);
	shared->running.store(false);
	{
		std::lock_guard<std::mutex> lock(shared->waitMutex);
		shared->finished = true;
	}
	shared->wake.notify_all();
}


} // namespace

} // namespace orbislink
