// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The console's kernel log (/dev/klog), read live over TCP.
//
// A jailbroken console can hand out its kernel log to whoever connects to
// a TCP port. There is no handshake and no framing: the server copies the
// bytes of /dev/klog to the socket as they come, in chunks of a couple of
// hundred bytes that do not respect line ends. What is known about the
// servers (checked against their sources, see the .cpp):
//   - klogsrv (ps5-payload-dev, PS4 and PS5 payload): port 3232, several
//     clients at a time.
//   - GoldHEN (PS4): its own klog server, port 3232.
//   - etaHEN (PS5): port 9081, one client at a time, off unless "Klog" is
//     turned on in its settings.
//
// This file has four parts, none of them tied to Qt: the cutting of the
// byte stream into clean lines, a bounded store of lines, the hand-over of
// lines between threads and the client that keeps a connection on a thread
// of its own.

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace orbislink {

// klogsrv's and GoldHEN's port.
constexpr uint16_t kKlogDefaultPort = 3232;
// etaHEN's port.
constexpr uint16_t kKlogEtaHenPort = 9081;

// Cuts a stream of bytes into lines. A line ends at '\n'; a '\r' before it
// is dropped. A line longer than `maxLineBytes` is cut into pieces of at
// most that size (on a UTF-8 character boundary), so a stream with no line
// ends at all cannot grow memory without bound. Each line comes out clean
// (see clean()), and still within the limit after cleaning: cleaning can
// make a line longer (each bad byte becomes a three-byte U+FFFD), and what
// goes beyond the limit comes out as further lines.
class KlogLineSplitter
{
public:
	explicit KlogLineSplitter(size_t maxLineBytes = 4096);

	// Adds bytes; the lines they complete go to the end of `out`.
	void feed(const char *data, size_t size, std::vector<std::string> &out);
	// The bytes of a line not yet ended, as a line of its own (when the
	// connection closes, or the server has been quiet for a while).
	void flush(std::vector<std::string> &out);
	void reset() { pending_.clear(); }
	size_t pendingBytes() const { return pending_.size(); }
	size_t maxLineBytes() const { return maxLineBytes_; }

	// A raw line made fit to show: valid UTF-8 (each byte that is not part of
	// a valid sequence becomes U+FFFD), without terminal colour codes (ESC
	// sequences) and without control characters other than the tab.
	static std::string clean(const std::string &raw);

private:
	void emitPiece(size_t length, std::vector<std::string> &out);

	size_t maxLineBytes_;
	std::string pending_;
};

// The last lines received, at most `maxLines`: older ones are dropped as
// new ones come. Each line has a sequence number that never repeats (the
// first line ever stored is 0), so a view can tell which lines are gone.
// Not thread-safe: one owner uses it.
class KlogBuffer
{
public:
	explicit KlogBuffer(size_t maxLines = 20000);

	size_t maxLines() const { return maxLines_; }
	size_t size() const { return lines_.size(); }
	bool empty() const { return lines_.empty(); }
	// The sequence number of the oldest line kept (of the next one when empty).
	uint64_t firstSeq() const { return nextSeq_ - lines_.size(); }
	uint64_t nextSeq() const { return nextSeq_; }
	// How many lines were dropped to stay within the limit.
	uint64_t dropped() const { return dropped_; }
	const std::string &at(size_t index) const { return lines_[index]; }

	// How many of the oldest lines would go if `incoming` lines came now.
	size_t overflowFor(size_t incoming) const;
	// Drops the `count` oldest lines.
	void dropFront(size_t count);
	// Adds the lines, dropping the oldest ones beyond the limit. Returns how
	// many were dropped.
	size_t append(std::vector<std::string> &&lines);
	// Empties it and resets the dropped count; sequence numbers go on.
	void clear();

private:
	size_t maxLines_;
	std::deque<std::string> lines_;
	uint64_t nextSeq_ = 0;
	uint64_t dropped_ = 0;
};

// The lines on their way from the client's thread to the one that shows
// them. Each connection has a number (a generation); the receiving side
// posts one pickup at a time and takes everything waiting with it. A new
// connection (reset()) drops what was waiting, and also the pickup posted
// for the old one: that one takes nothing when it runs, and the first
// lines of the new connection get a pickup of their own. Thread-safe.
class KlogInbox
{
public:
	explicit KlogInbox(size_t maxLines = 20000);

	// From now on only `generation`'s lines are taken in. Returns what was
	// waiting (of the generation before).
	std::vector<std::string> reset(unsigned generation);
	// From the client's thread. Lines of another generation are dropped.
	// True when the caller has to post a pickup (take()) for `generation`:
	// none is on its way. Beyond `maxLines` the oldest waiting lines go.
	bool push(unsigned generation, std::vector<std::string> &&lines);
	// The pickup: the lines waiting, if `generation` is still the current
	// one; nothing (and nothing changed) for a pickup of an older one.
	std::vector<std::string> take(unsigned generation);

private:
	size_t maxLines_;
	std::mutex mutex_;
	unsigned generation_ = 0;
	std::vector<std::string> lines_;
	bool pickupPosted_ = false;
};

// Keeps a connection to a klog server on a thread of its own and hands over
// the lines it reads. While it is wanted (between start() and stop()) a lost
// or refused connection is tried again, waiting a little longer each time
// (back-off), and from the start again once a connection did bring data.
// Nothing here blocks the caller: start() and stop() return at once
// (stop() waits only for the thread to notice, a fraction of a second).
// An address given as an IP literal is used as it is; only a name is
// resolved (getaddrinfo, which can block for seconds). stop() does not wait
// for a resolve in progress: the thread is let go and ends by itself, with
// state of its own, and no callback runs once stop() has returned.
class KlogClient
{
public:
	enum class State {
		Idle, // not running
		Connecting,
		Connected,
		Waiting, // between attempts: `retryInMs` says for how long
	};
	// Why the last connection ended or did not happen.
	enum class Reason {
		None,
		Refused, // nothing listens on the port: the klog server is not running
		TimedOut, // nothing answered
		ClosedByPeer, // the console closed the connection
		Unreachable, // no route, network down
		BadAddress, // the address could not be resolved
		Error, // anything else: see the detail
		Stopped, // stop() was called
	};

	struct Options
	{
		int connectTimeoutMs = 4000;
		size_t maxLineBytes = 4096;
		// The first wait before trying again, doubled after each failure up
		// to `maxRetryMs`.
		int firstRetryMs = 1000;
		int maxRetryMs = 16000;
		// False: one attempt, then Idle.
		bool reconnect = true;
		// A line not ended after this much silence is handed over as it is
		// (0: only when the connection ends).
		int partialFlushMs = 1500;
	};

	struct Callbacks
	{
		// Called on the client's thread.
		std::function<void(State state, Reason reason, int retryInMs, const std::string &detail)> onState;
		std::function<void(std::vector<std::string> &&lines)> onLines;
	};

	KlogClient(Callbacks callbacks, Options options);
	KlogClient(const KlogClient &) = delete;
	KlogClient &operator=(const KlogClient &) = delete;
	// Stops (see stop()).
	~KlogClient();

	// Starts (or restarts, on another address) the connection.
	void start(const std::string &host, uint16_t port);
	// Stops it. The thread usually ends within a fraction of a second and is
	// waited for; one still busy after that (resolving a name) is left to
	// end by itself. Either way no callback runs after this returns. Not to
	// be called from a callback.
	void stop();
	bool running() const;

	static const char *reasonName(Reason reason);
	// True when `host` is an IPv4 or IPv6 address written out, which needs no
	// name lookup.
	static bool isAddressLiteral(const std::string &host);

	// The thread's state, shared with it so a thread let go by stop() never
	// touches the client. Public only for the .cpp's helpers.
	struct Shared;

private:
	Callbacks callbacks_;
	Options options_;
	std::shared_ptr<Shared> shared_;
	std::thread worker_;
};

} // namespace orbislink
