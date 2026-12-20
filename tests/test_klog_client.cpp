// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/net/klog_client.h"
#include "orbislink/net/socket_compat.h"
#include "test_support.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace orbislink;

namespace {

std::vector<std::string> split(KlogLineSplitter &splitter, const std::string &bytes)
{
	std::vector<std::string> out;
	splitter.feed(bytes.data(), bytes.size(), out);
	return out;
}

// A klog server on 127.0.0.1: each accepted connection is handed to the
// next script in the list (the last one is used again), on the server's
// thread; the connection closes when the script returns.
class LocalKlogServer
{
public:
	using Script = std::function<void(socket_t client)>;

	explicit LocalKlogServer(std::vector<Script> scripts) : scripts_(std::move(scripts))
	{
		initSocketsOnce();
		listener_ = socket(AF_INET, SOCK_STREAM, 0);
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_port = 0;
		inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
		if(bind(listener_, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0
			|| listen(listener_, 4) != 0)
			throw std::runtime_error("could not listen");
		socklen_t len = sizeof(addr);
		getsockname(listener_, reinterpret_cast<struct sockaddr *>(&addr), &len);
		port_ = ntohs(addr.sin_port);
		thread_ = std::thread([this]() { serve(); });
	}

	~LocalKlogServer()
	{
		stop_.store(true);
		if(thread_.joinable())
			thread_.join();
		closeSocketHandle(listener_);
	}

	uint16_t port() const { return port_; }
	int accepted() const { return accepted_.load(); }

	static void sendText(socket_t client, const std::string &text)
	{
		size_t sent = 0;
		while(sent < text.size())
		{
			const auto n = ::send(client, text.data() + sent, static_cast<int>(text.size() - sent), 0);
			if(n <= 0)
				return;
			sent += static_cast<size_t>(n);
		}
	}

private:
	void serve()
	{
		while(!stop_.load())
		{
			fd_set readSet;
			FD_ZERO(&readSet);
			FD_SET(listener_, &readSet);
			struct timeval tv {};
			tv.tv_usec = 50 * 1000;
#ifdef _WIN32
			const int nfds = 0;
#else
			const int nfds = static_cast<int>(listener_) + 1;
#endif
			if(select(nfds, &readSet, nullptr, nullptr, &tv) <= 0)
				continue;
			socket_t client = accept(listener_, nullptr, nullptr);
			if(client == ORBISLINK_INVALID_SOCKET)
				continue;
			const size_t index = static_cast<size_t>(accepted_.fetch_add(1));
			scripts_[std::min(index, scripts_.size() - 1)](client);
			closeSocketHandle(client);
		}
	}

	std::vector<Script> scripts_;
	socket_t listener_ = ORBISLINK_INVALID_SOCKET;
	uint16_t port_ = 0;
	std::thread thread_;
	std::atomic<bool> stop_ { false };
	std::atomic<int> accepted_ { 0 };
};

// What a client reported, waited on from the test's thread.
struct Recorder
{
	struct Event
	{
		KlogClient::State state;
		KlogClient::Reason reason;
		int retryInMs;
	};

	std::mutex mutex;
	std::condition_variable changed;
	std::vector<std::string> lines;
	std::vector<Event> events;

	KlogClient::Callbacks callbacks()
	{
		KlogClient::Callbacks callbacks;
		callbacks.onState = [this](KlogClient::State state, KlogClient::Reason reason, int retryInMs,
								const std::string &) {
			std::lock_guard<std::mutex> lock(mutex);
			events.push_back({ state, reason, retryInMs });
			changed.notify_all();
		};
		callbacks.onLines = [this](std::vector<std::string> &&incoming) {
			std::lock_guard<std::mutex> lock(mutex);
			for(auto &line : incoming)
				lines.push_back(std::move(line));
			changed.notify_all();
		};
		return callbacks;
	}

	bool waitFor(const std::function<bool()> &condition, int ms = 5000)
	{
		std::unique_lock<std::mutex> lock(mutex);
		return changed.wait_for(lock, std::chrono::milliseconds(ms), condition);
	}

	size_t count(KlogClient::State state, KlogClient::Reason reason)
	{
		size_t n = 0;
		for(const auto &event : events)
			if(event.state == state && event.reason == reason)
				++n;
		return n;
	}
};

KlogClient::Options fastOptions()
{
	KlogClient::Options options;
	options.connectTimeoutMs = 2000;
	options.firstRetryMs = 50;
	options.maxRetryMs = 200;
	options.maxLineBytes = 1024;
	options.partialFlushMs = 0;
	return options;
}

// For a port nothing listens on. Windows resends the SYN twice after a refusal
// before connect() fails, about 2 s even on 127.0.0.1, so the connect deadline
// must be well past that or the refusal reads as a timeout.
KlogClient::Options refusedOptions()
{
	KlogClient::Options options = fastOptions();
	options.connectTimeoutMs = 6000;
	return options;
}

void pause(int ms)
{
	std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

} // namespace

ORBISLINK_TEST(splitter_cuts_lines_and_keeps_the_partial_one)
{
	KlogLineSplitter splitter(256);
	auto out = split(splitter, "first\nsecond\r\nthi");
	CHECK_EQ(out.size(), size_t(2));
	CHECK_EQ(out[0], std::string("first"));
	CHECK_EQ(out[1], std::string("second"));
	CHECK_EQ(splitter.pendingBytes(), size_t(3));
	out = split(splitter, "rd\n\n");
	CHECK_EQ(out.size(), size_t(2));
	CHECK_EQ(out[0], std::string("third"));
	CHECK_EQ(out[1], std::string(""));
	out = split(splitter, "tail");
	CHECK(out.empty());
	splitter.flush(out);
	CHECK_EQ(out.size(), size_t(1));
	CHECK_EQ(out[0], std::string("tail"));
	CHECK_EQ(splitter.pendingBytes(), size_t(0));
}

ORBISLINK_TEST(splitter_bounds_very_long_lines)
{
	KlogLineSplitter splitter(100);
	const std::string longLine(1000, 'x');
	auto out = split(splitter, longLine);
	// Nothing waits beyond the limit, even without a line end.
	CHECK(splitter.pendingBytes() <= size_t(100));
	out.clear();
	splitter.feed("\n", 1, out);
	CHECK(!out.empty());
	KlogLineSplitter again(100);
	out = split(again, longLine + "\n");
	size_t total = 0;
	for(const auto &piece : out)
	{
		CHECK(piece.size() <= size_t(100));
		total += piece.size();
	}
	CHECK_EQ(total, size_t(1000));
	CHECK_EQ(out.size(), size_t(10));
}

ORBISLINK_TEST(splitter_does_not_cut_a_character_in_two)
{
	KlogLineSplitter splitter(16);
	// 15 ASCII bytes and then "é" (two bytes): the cut at 16 would split it.
	std::string text(15, 'a');
	text += "\xC3\xA9";
	text += "bc\n";
	const auto out = split(splitter, text);
	CHECK_EQ(out.size(), size_t(2));
	CHECK_EQ(out[0], std::string(15, 'a'));
	CHECK_EQ(out[1], std::string("\xC3\xA9" "bc"));
}

ORBISLINK_TEST(clean_repairs_utf8_and_drops_control_codes)
{
	CHECK_EQ(KlogLineSplitter::clean("plain text"), std::string("plain text"));
	CHECK_EQ(KlogLineSplitter::clean("caf\xC3\xA9"), std::string("caf\xC3\xA9"));
	// A lone continuation byte, a truncated sequence, an overlong form and
	// a surrogate: each bad byte becomes U+FFFD.
	CHECK_EQ(KlogLineSplitter::clean("a\x80" "b"), std::string("a\xEF\xBF\xBD" "b"));
	CHECK_EQ(KlogLineSplitter::clean("a\xE2\x82"), std::string("a\xEF\xBF\xBD\xEF\xBF\xBD"));
	CHECK_EQ(KlogLineSplitter::clean("\xC0\xAF"), std::string("\xEF\xBF\xBD\xEF\xBF\xBD"));
	CHECK_EQ(KlogLineSplitter::clean("\xED\xA0\x80").find("\xED\xA0\x80"), std::string::npos);
	// Colour codes go, the tab stays, other control bytes go.
	CHECK_EQ(KlogLineSplitter::clean("\x1B[1;31mred\x1B[0m"), std::string("red"));
	CHECK_EQ(KlogLineSplitter::clean("a\tb\x01\x07\x7F" "c"), std::string("a\tbc"));
	CHECK_EQ(KlogLineSplitter::clean(std::string("nul\0in", 6)), std::string("nulin"));
}

ORBISLINK_TEST(cleaned_lines_stay_within_the_limit)
{
	// Every invalid byte becomes U+FFFD, three bytes: a line of 16 bad bytes
	// cleans to 48. It comes out as several lines, none above the limit, cut
	// between characters, nothing lost.
	KlogLineSplitter splitter(16);
	const auto out = split(splitter, std::string(16, '\xFF') + "\n");
	CHECK(out.size() > size_t(1));
	size_t total = 0;
	for(const auto &line : out)
	{
		CHECK(line.size() <= size_t(16));
		CHECK_EQ(line.size() % 3, size_t(0));
		CHECK_EQ(KlogLineSplitter::clean(line), line);
		total += line.size();
	}
	CHECK_EQ(total, size_t(48));

	// Junk with no line end at all is bounded the same way.
	KlogLineSplitter junk(64);
	std::vector<std::string> pieces;
	const std::string bad(4096, '\x80');
	junk.feed(bad.data(), bad.size(), pieces);
	junk.flush(pieces);
	for(const auto &line : pieces)
		CHECK(line.size() <= size_t(64));
}

ORBISLINK_TEST(inbox_ignores_a_stale_pickup)
{
	KlogInbox inbox(100);
	inbox.reset(1);
	// The first lines need a pickup, the next ones ride along with it.
	CHECK(inbox.push(1, { "one" }));
	CHECK(!inbox.push(1, { "two" }));
	// A new connection before that pickup ran: its lines need one of their
	// own, and a late line from the old connection is dropped.
	CHECK_EQ(inbox.reset(2).size(), size_t(2));
	CHECK(!inbox.push(1, { "late" }));
	CHECK(inbox.push(2, { "new first" }));
	// The old pickup runs now: it takes nothing and leaves the new lines…
	CHECK(inbox.take(1).empty());
	CHECK(!inbox.push(2, { "new second" }));
	// …for the new one.
	const auto lines = inbox.take(2);
	CHECK_EQ(lines.size(), size_t(2));
	CHECK_EQ(lines[0], std::string("new first"));
	CHECK_EQ(lines[1], std::string("new second"));
	CHECK(inbox.push(2, { "after" }));

	// Bounded while nobody picks up.
	KlogInbox small(3);
	small.reset(1);
	for(int i = 0; i < 10; ++i)
		small.push(1, { std::to_string(i) });
	const auto kept = small.take(1);
	CHECK_EQ(kept.size(), size_t(3));
	CHECK_EQ(kept[0], std::string("7"));
}

ORBISLINK_TEST(ip_literals_need_no_lookup)
{
	CHECK(KlogClient::isAddressLiteral("192.0.2.20"));
	CHECK(KlogClient::isAddressLiteral("127.0.0.1"));
	CHECK(KlogClient::isAddressLiteral("::1"));
	CHECK(KlogClient::isAddressLiteral("fe80::1"));
	CHECK(!KlogClient::isAddressLiteral(""));
	CHECK(!KlogClient::isAddressLiteral("ps5.local"));
	CHECK(!KlogClient::isAddressLiteral("localhost"));
	CHECK(!KlogClient::isAddressLiteral("300.1.1.1"));
}

ORBISLINK_TEST(splitter_survives_binary_junk)
{
	KlogLineSplitter splitter(64);
	std::string junk;
	for(int i = 0; i < 4096; ++i)
		junk.push_back(static_cast<char>((i * 131 + 7) & 0xFF));
	std::vector<std::string> out;
	splitter.feed(junk.data(), junk.size(), out);
	splitter.flush(out);
	for(const auto &line : out)
	{
		// Each line is valid UTF-8 again: cleaning it changes nothing.
		CHECK_EQ(KlogLineSplitter::clean(line), line);
		CHECK(line.find('\n') == std::string::npos);
	}
}

ORBISLINK_TEST(buffer_keeps_at_most_its_limit)
{
	KlogBuffer buffer(20000);
	for(int batch = 0; batch < 25; ++batch)
	{
		std::vector<std::string> lines;
		for(int i = 0; i < 1000; ++i)
			lines.push_back("line " + std::to_string(batch * 1000 + i));
		buffer.append(std::move(lines));
	}
	CHECK_EQ(buffer.size(), size_t(20000));
	CHECK_EQ(buffer.dropped(), uint64_t(5000));
	CHECK_EQ(buffer.firstSeq(), uint64_t(5000));
	CHECK_EQ(buffer.nextSeq(), uint64_t(25000));
	CHECK_EQ(buffer.at(0), std::string("line 5000"));
	CHECK_EQ(buffer.at(buffer.size() - 1), std::string("line 24999"));

	// A batch larger than the whole buffer: only its newest lines stay.
	KlogBuffer small(10);
	std::vector<std::string> many;
	for(int i = 0; i < 25; ++i)
		many.push_back(std::to_string(i));
	CHECK_EQ(small.append(std::move(many)), size_t(15));
	CHECK_EQ(small.size(), size_t(10));
	CHECK_EQ(small.at(0), std::string("15"));
	CHECK_EQ(small.firstSeq(), uint64_t(15));
	CHECK_EQ(small.overflowFor(3), size_t(3));
	small.clear();
	CHECK(small.empty());
	CHECK_EQ(small.firstSeq(), uint64_t(25));
}

ORBISLINK_TEST(client_reads_lines_partial_long_and_junk_then_reconnects)
{
	const std::string longLine(5000, 'L');
	LocalKlogServer server({
		[&](socket_t client) {
			LocalKlogServer::sendText(client, "boot ok\nhalf ");
			pause(80);
			LocalKlogServer::sendText(client, "a line\n");
			LocalKlogServer::sendText(client, longLine + "\n");
			LocalKlogServer::sendText(client, std::string("bin\x01\xFF\xFE\0junk\n", 12));
			LocalKlogServer::sendText(client, "unended");
			pause(50);
		},
		[&](socket_t client) {
			LocalKlogServer::sendText(client, "second connection\n");
			pause(2000);
		},
	});

	Recorder recorder;
	KlogClient client(recorder.callbacks(), fastOptions());
	client.start("127.0.0.1", server.port());
	CHECK(recorder.waitFor([&]() {
		for(const auto &line : recorder.lines)
			if(line == "second connection")
				return true;
		return false;
	}));
	client.stop();
	CHECK(!client.running());

	std::lock_guard<std::mutex> lock(recorder.mutex);
	const auto &lines = recorder.lines;
	CHECK(lines.size() >= size_t(9));
	CHECK_EQ(lines[0], std::string("boot ok"));
	CHECK_EQ(lines[1], std::string("half a line"));
	// 5000 bytes at 1024 a line: five pieces, nothing lost.
	size_t longBytes = 0;
	size_t index = 2;
	while(index < lines.size() && !lines[index].empty() && lines[index][0] == 'L')
		longBytes += lines[index++].size();
	CHECK_EQ(longBytes, size_t(5000));
	CHECK_EQ(index, size_t(7));
	CHECK_EQ(lines[7], std::string("bin\xEF\xBF\xBD\xEF\xBF\xBDjunk"));
	// The line not ended comes out when the console closes the connection.
	CHECK_EQ(lines[8], std::string("unended"));
	CHECK_EQ(lines[9], std::string("second connection"));
	CHECK(recorder.count(KlogClient::State::Waiting, KlogClient::Reason::ClosedByPeer) >= size_t(1));
	CHECK(recorder.count(KlogClient::State::Connected, KlogClient::Reason::None) >= size_t(2));
	CHECK(recorder.events.back().state == KlogClient::State::Idle);
	CHECK(recorder.events.back().reason == KlogClient::Reason::Stopped);
	CHECK(server.accepted() >= 2);
}

ORBISLINK_TEST(client_backs_off_while_refused)
{
	// A port nothing listens on: open a listener to get one, then close it.
	uint16_t port = 0;
	{
		LocalKlogServer server({ [](socket_t) {} });
		port = server.port();
	}
	Recorder recorder;
	KlogClient client(recorder.callbacks(), refusedOptions());
	client.start("127.0.0.1", port);
	// Four refusals: about 8 s on Windows (see refusedOptions), instant elsewhere.
	CHECK(recorder.waitFor([&]() {
		return recorder.count(KlogClient::State::Waiting, KlogClient::Reason::Refused) >= 4;
	}, 30000));
	client.stop();

	std::lock_guard<std::mutex> lock(recorder.mutex);
	std::vector<int> waits;
	for(const auto &event : recorder.events)
		if(event.state == KlogClient::State::Waiting)
			waits.push_back(event.retryInMs);
	CHECK(waits.size() >= size_t(4));
	CHECK_EQ(waits[0], 50);
	CHECK_EQ(waits[1], 100);
	CHECK_EQ(waits[2], 200);
	CHECK_EQ(waits[3], 200); // never beyond the limit
}

ORBISLINK_TEST(client_without_reconnect_stops_after_one_try)
{
	uint16_t port = 0;
	{
		LocalKlogServer server({ [](socket_t) {} });
		port = server.port();
	}
	Recorder recorder;
	auto options = refusedOptions();
	options.reconnect = false;
	KlogClient client(recorder.callbacks(), options);
	client.start("127.0.0.1", port);
	CHECK(recorder.waitFor([&]() {
		return recorder.count(KlogClient::State::Idle, KlogClient::Reason::Refused) == 1;
	}));
	client.stop();
	CHECK(!client.running());
}

ORBISLINK_TEST(client_flushes_a_partial_line_after_silence)
{
	LocalKlogServer server({ [](socket_t client) {
		LocalKlogServer::sendText(client, "prompt> ");
		pause(1500);
	} });
	Recorder recorder;
	auto options = fastOptions();
	options.partialFlushMs = 200;
	KlogClient client(recorder.callbacks(), options);
	client.start("127.0.0.1", server.port());
	CHECK(recorder.waitFor([&]() { return !recorder.lines.empty(); }, 1200));
	client.stop();
	std::lock_guard<std::mutex> lock(recorder.mutex);
	CHECK_EQ(recorder.lines[0], std::string("prompt> "));
}

ORBISLINK_TEST(client_stops_quickly_while_connected_or_waiting)
{
	LocalKlogServer server({ [](socket_t) { pause(1500); } });
	Recorder recorder;
	KlogClient client(recorder.callbacks(), fastOptions());
	client.start("127.0.0.1", server.port());
	CHECK(recorder.waitFor([&]() {
		return recorder.count(KlogClient::State::Connected, KlogClient::Reason::None) >= 1;
	}));
	const auto before = std::chrono::steady_clock::now();
	client.stop();
	const auto took = std::chrono::steady_clock::now() - before;
	CHECK(took < std::chrono::milliseconds(1000));

	// An address that cannot be resolved is reported as such, and a start on
	// a running client restarts it.
	Recorder other;
	KlogClient bad(other.callbacks(), fastOptions());
	bad.start("", 3232);
	CHECK(other.waitFor([&]() {
		return other.count(KlogClient::State::Waiting, KlogClient::Reason::BadAddress) >= 1;
	}));
	bad.start("127.0.0.1", server.port());
	bad.stop();
	CHECK(!bad.running());

	// Once stop() has returned no callback runs, even with the thread let go.
	Recorder quiet;
	KlogClient last(quiet.callbacks(), fastOptions());
	last.start("127.0.0.1", server.port());
	last.stop();
	size_t events = 0;
	{
		std::lock_guard<std::mutex> lock(quiet.mutex);
		events = quiet.events.size();
	}
	pause(300);
	std::lock_guard<std::mutex> lock(quiet.mutex);
	CHECK_EQ(quiet.events.size(), events);
}

TEST_MAIN()
