// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// orbislink-transfer/1 over the network, the PC side: the announcements on
// UDP 7720 (spec 3.3), the address the user types (spec 3.4) and one session
// over TCP with the spec's limits (spec 6.2, 6.3), on a worker thread.
//
// Nothing from a session is logged (spec 9).

#include "orbislink/transfer/transfer_protocol.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace orbislink::transfer {

// Spec 3.4: an IP literal and an optional port (default 7721); an IPv6
// literal with a port in brackets ("[2001:db8::1]:7721"). Spaces around it
// are ignored.
bool parseTvAddress(const std::string &text, std::string *host, uint16_t *port);

// The TVs heard on UDP 7720 while the dialog is open.
class AnnouncementListener
{
public:
	struct Tv
	{
		std::string address; // the datagram's source
		uint16_t port = 0;
		std::string name; // announced, unauthenticated: a secondary label only
	};

	AnnouncementListener() = default;
	~AnnouncementListener();
	AnnouncementListener(const AnnouncementListener &) = delete;
	AnnouncementListener &operator=(const AnnouncementListener &) = delete;

	// `port` is 7720 except in the tests (0: any free port); false when it cannot listen.
	bool start(uint16_t port = kAnnouncePort);
	uint16_t port() const { return port_; }
	void stop();
	// Each address and port once, without those not heard for 3 s.
	std::vector<Tv> current();
	// At most this many TVs are listed at a time.
	static constexpr size_t kMaxTvs = 32;

private:
	void run();
	void pruneSilent(); // drops those not heard for 3 s; mutex_ held

	struct Entry
	{
		Tv tv;
		std::chrono::steady_clock::time_point heard;
	};
	std::mutex mutex_;
	std::vector<Entry> entries_;
	std::atomic<bool> stop_ { false };
	std::thread thread_;
	uint16_t port_ = 0;
};

// The spec's limits; shorter only in the tests.
struct TransferLimits
{
	int connectMs = 10000;
	int commitMs = 10000;
	int revealMs = 10000;
	int resultMs = 90000;
	int sessionMs = 180000;
};

// One session against one TV.
class TransferClient
{
public:
	enum class Outcome
	{
		Saved,           // TV_RESULT 0x01
		Declined,        // TV_RESULT 0x02
		NoValidAnswer,   // PC_SEALED went out, but no verified answer came back
		NotAccepted,     // refused, unreachable or closed before TV_COMMIT
		ConnectionLost,  // closed by the TV after TV_COMMIT, before PC_SEALED
		WrongCodeThrice, // ABORT wrong_code
		Cancelled,       // the user cancelled: ABORT cancelled
		Aborted,         // the PC ended it, ABORT `reason`
		PeerAborted,     // the TV ended it before PC_SEALED (`peerReason`)
	};
	struct Result
	{
		Outcome outcome = Outcome::Aborted;
		Abort reason = Abort::Unspecified;
		uint8_t peerReason = 0;
	};

	// Called on the worker thread.
	struct Events
	{
		// TV_REVEAL checked: the user can type the code now.
		std::function<void()> codeNeeded;
		// A typed code that did not match (Wrong, with the tries left) or was not 6 digits.
		std::function<void(PcSession::Entry entry, int triesLeft)> codeRejected;
		// PC_SEALED sent: the verified TV name and the confirmation code.
		std::function<void(const std::string &tvName, const std::string &conf)> confirming;
		std::function<void(const Result &result)> finished;
	};


	TransferClient() = default;
	~TransferClient(); // cancels and waits
	TransferClient(const TransferClient &) = delete;
	TransferClient &operator=(const TransferClient &) = delete;

	// Starts the session. `buildPayload` makes the payload's JSON text after
	// the match (on the worker thread); false ends the session (ABORT
	// unspecified). `key` and `nonce` are fresh except in the tests.
	void start(const std::string &host, uint16_t port, const std::string &pcName,
		std::function<bool(std::string *json)> buildPayload, Events events, TransferLimits limits = TransferLimits(),
		std::unique_ptr<KeyPair> key = nullptr, const std::array<uint8_t, 32> *nonce = nullptr);
	// From any thread.
	void submitCode(const std::string &typed);
	void cancel();
	// Waits for the worker to end.
	void wait();

private:
	void run(std::string host, uint16_t port, std::string pcName, std::function<bool(std::string *)> buildPayload,
		Events events, TransferLimits limits, std::unique_ptr<KeyPair> key, std::array<uint8_t, 32> nonce, bool fixedNonce);

	std::mutex mutex_;
	std::condition_variable wake_;
	std::deque<std::string> codes_;
	std::atomic<bool> cancelled_ { false };
	std::thread thread_;
};

} // namespace orbislink::transfer
