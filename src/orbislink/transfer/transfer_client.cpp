// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/transfer/transfer_client.h"

#include "orbislink/net/socket_compat.h"
#include "orbislink/transfer/transfer_names.h"
#include "orbislink/transfer/transfer_payload.h"

#include <algorithm>
#include <cstring>

namespace orbislink::transfer {

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kSliceMs = 100; // how soon a cancel is seen while waiting

int sendFlags()
{
#ifdef MSG_NOSIGNAL
	return MSG_NOSIGNAL; // a TV that hangs up must not take the app with it
#else
	return 0;
#endif
}

bool sendAll(socket_t sock, const Bytes &data)
{
	size_t sent = 0;
	while(sent < data.size())
	{
		const auto n = ::send(sock, reinterpret_cast<const char *>(data.data() + sent),
			static_cast<int>(data.size() - sent), sendFlags());
		if(n <= 0)
			return false;
		sent += static_cast<size_t>(n);
	}
	return true;
}

// Waits up to `ms` for `sock` to be readable.
bool readable(socket_t sock, int ms)
{
	fd_set set;
	FD_ZERO(&set);
	FD_SET(sock, &set);
	struct timeval tv;
	tv.tv_sec = ms / 1000;
	tv.tv_usec = (ms % 1000) * 1000;
	return ::select(selectFirstArgument(sock), &set, nullptr, nullptr, &tv) > 0;
}

// While the user types the code: whether what the TV sent so far settles the
// session without waiting (a closed connection, a header that readFrame
// rejects at once, or a whole ABORT), or is only part of a frame.
bool frameDecidable(socket_t sock)
{
	if(!readable(sock, 0))
		return false;
	uint8_t peek[4];
	const auto n = ::recv(sock, reinterpret_cast<char *>(peek), sizeof peek, MSG_PEEK);
	if(n <= 0)
		return true; // closed or failed: readFrame says so
	if(n < 3)
		return false;
	const size_t length = (static_cast<size_t>(peek[1]) << 8) | peek[2];
	return peek[0] != kAbort || length != 1 || n >= 4;
}

int msUntil(Clock::time_point deadline)
{
	const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
	return left < 0 ? 0 : static_cast<int>(left);
}

// Frames from the TCP connection, with a deadline and the user's cancel.
class SocketSource : public ByteSource
{
public:
	SocketSource(socket_t sock, const std::atomic<bool> &cancelled) : sock_(sock), cancelled_(cancelled) {}

	void setDeadline(Clock::time_point deadline) { deadline_ = deadline; }
	bool closed() const { return closed_; }
	size_t received() const { return received_; }

	Status read(uint8_t *out, size_t size) override
	{
		size_t got = 0;
		while(got < size)
		{
			if(cancelled_)
				return Status::Cancelled;
			const int left = msUntil(deadline_);
			if(left == 0)
				return Status::Timeout;
			if(!readable(sock_, std::min(left, kSliceMs)))
				continue;
			const auto n = ::recv(sock_, reinterpret_cast<char *>(out + got), static_cast<int>(size - got), 0);
			if(n <= 0)
			{
				closed_ = true;
				return Status::Closed;
			}
			got += static_cast<size_t>(n);
			received_ += static_cast<size_t>(n);
		}
		return Status::Ok;
	}

private:
	socket_t sock_;
	const std::atomic<bool> &cancelled_;
	Clock::time_point deadline_ = Clock::now();
	bool closed_ = false;
	size_t received_ = 0;
};

bool parsePort(const std::string &text, uint16_t *port)
{
	if(text.empty() || text.size() > 5 || text[0] == '0')
		return false;
	unsigned value = 0;
	for(char c : text)
	{
		if(c < '0' || c > '9')
			return false;
		value = value * 10 + static_cast<unsigned>(c - '0');
	}
	if(value < 1 || value > 65535)
		return false;
	*port = static_cast<uint16_t>(value);
	return true;
}

} // namespace

bool parseTvAddress(const std::string &text, std::string *host, uint16_t *port)
{
	const size_t first = text.find_first_not_of(' ');
	if(first == std::string::npos)
		return false;
	const std::string s = text.substr(first, text.find_last_not_of(' ') - first + 1);
	std::string address = s;
	uint16_t value = kDefaultTvPort;
	if(s[0] == '[')
	{
		const size_t close = s.find(']');
		if(close == std::string::npos)
			return false;
		address = s.substr(1, close - 1);
		const std::string rest = s.substr(close + 1);
		if(address.find(':') == std::string::npos)
			return false; // brackets are for IPv6 only
		if(!rest.empty() && (rest[0] != ':' || !parsePort(rest.substr(1), &value)))
			return false;
	}
	else if(std::count(s.begin(), s.end(), ':') == 1)
	{
		const size_t colon = s.find(':');
		address = s.substr(0, colon);
		if(!parsePort(s.substr(colon + 1), &value))
			return false;
	}
	if(!ipLiteralOk(address))
		return false;
	*host = address;
	*port = value;
	return true;
}

AnnouncementListener::~AnnouncementListener() { stop(); }

bool AnnouncementListener::start(uint16_t port)
{
	stop();
	initSocketsOnce();
	const socket_t sock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if(sock == ORBISLINK_INVALID_SOCKET)
		return false;
	const int yes = 1;
	::setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof yes);
	struct sockaddr_in addr {};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(port);
	addr.sin_addr.s_addr = htonl(INADDR_ANY);
	if(::bind(sock, reinterpret_cast<const struct sockaddr *>(&addr), sizeof addr) != 0)
	{
		closeSocketHandle(sock);
		return false;
	}
	socklen_t boundLen = sizeof addr;
	::getsockname(sock, reinterpret_cast<struct sockaddr *>(&addr), &boundLen);
	port_ = ntohs(addr.sin_port);
	stop_ = false;
	thread_ = std::thread([this, sock] {
		char buffer[2048];
		while(!stop_)
		{
			if(!readable(sock, kSliceMs))
				continue;
			struct sockaddr_in from {};
			socklen_t fromLen = sizeof from;
			const auto n = ::recvfrom(sock, buffer, sizeof buffer, 0, reinterpret_cast<struct sockaddr *>(&from), &fromLen);
			if(n <= 0 || from.sin_family != AF_INET)
				continue;
			Announcement announcement;
			if(!parseAnnouncement(std::string(buffer, static_cast<size_t>(n)), &announcement))
				continue;
			char text[INET_ADDRSTRLEN] = {};
			if(!::inet_ntop(AF_INET, &from.sin_addr, text, sizeof text))
				continue;
			std::lock_guard<std::mutex> lock(mutex_);
			auto same = std::find_if(entries_.begin(), entries_.end(), [&](const Entry &e) {
				return e.tv.address == text && e.tv.port == announcement.port;
			});
			if(same == entries_.end())
			{
				// Announcements are unauthenticated: a flood of spoofed sources
				// must not grow the list without bound. A full list takes no newcomer.
				if(entries_.size() >= kMaxTvs)
					pruneSilent();
				if(entries_.size() >= kMaxTvs)
					continue;
				same = entries_.insert(entries_.end(), Entry {});
			}
			same->tv = { text, announcement.port, announcement.name };
			same->heard = Clock::now();
		}
		closeSocketHandle(sock);
	});
	return true;
}

void AnnouncementListener::stop()
{
	stop_ = true;
	if(thread_.joinable())
		thread_.join();
	std::lock_guard<std::mutex> lock(mutex_);
	entries_.clear();
}

void AnnouncementListener::pruneSilent()
{
	const auto cutoff = Clock::now() - std::chrono::seconds(3);
	entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const Entry &e) { return e.heard < cutoff; }),
		entries_.end());
}

std::vector<AnnouncementListener::Tv> AnnouncementListener::current()
{
	std::lock_guard<std::mutex> lock(mutex_);
	pruneSilent();
	std::vector<Tv> out;
	for(const Entry &e : entries_)
		out.push_back(e.tv);
	return out;
}

TransferClient::~TransferClient()
{
	cancel();
	wait();
}

void TransferClient::start(const std::string &host, uint16_t port, const std::string &pcName,
	std::function<bool(std::string *json)> buildPayload, Events events, TransferLimits limits, std::unique_ptr<KeyPair> key,
	const std::array<uint8_t, 32> *nonce)
{
	cancel();
	wait();
	cancelled_ = false;
	codes_.clear();
	std::array<uint8_t, 32> fixed {};
	if(nonce)
		fixed = *nonce;
	thread_ = std::thread(&TransferClient::run, this, host, port, pcName, std::move(buildPayload), std::move(events),
		limits, std::move(key), fixed, nonce != nullptr);
}

void TransferClient::submitCode(const std::string &typed)
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		codes_.push_back(typed);
	}
	wake_.notify_all();
}

void TransferClient::cancel()
{
	cancelled_ = true;
	wake_.notify_all();
}

void TransferClient::wait()
{
	if(thread_.joinable())
		thread_.join();
	std::lock_guard<std::mutex> lock(mutex_);
	for(std::string &code : codes_)
		wipe(code);
	codes_.clear();
}

void TransferClient::run(std::string host, uint16_t port, std::string pcName,
	std::function<bool(std::string *)> buildPayload, Events events, TransferLimits limits, std::unique_ptr<KeyPair> key,
	std::array<uint8_t, 32> nonce, bool fixedNonce)
{
	initSocketsOnce();
	auto done = [&events](Result result) {
		if(events.finished)
			events.finished(result);
	};
	if(!key)
	{
		key = std::make_unique<KeyPair>();
		if(!key->generate())
			return done({ Outcome::Aborted, Abort::Unspecified, 0 });
	}
	if(!fixedNonce && !randomNonce(&nonce))
		return done({ Outcome::Aborted, Abort::Unspecified, 0 });

	const socket_t sock = connectTcp(host, port, limits.connectMs, &cancelled_);
	if(sock == ORBISLINK_INVALID_SOCKET)
		return done({ Outcome::NotAccepted, Abort::Unspecified, 0 });

	PcSession session(std::move(key), nonce, pcName);
	wipe(nonce.data(), nonce.size());
	SocketSource source(sock, cancelled_);
	bool sealed = false;

	// Ends the session: the ABORT (if any) sent, the secrets wiped, the socket closed.
	auto end = [&](Result result, bool sendAbort) {
		if(sendAbort)
			sendAll(sock, abortFrame(result.reason));
		session.wipeSecrets();
		closeSocketHandle(sock);
		done(result);
	};
	auto abortWith = [&](Abort reason) {
		if(reason == Abort::Cancelled)
			return end({ sealed ? Outcome::NoValidAnswer : Outcome::Cancelled, reason, 0 }, true);
		if(sealed)
			return end({ Outcome::NoValidAnswer, reason, 0 }, true);
		end({ source.closed() ? Outcome::ConnectionLost : Outcome::Aborted, reason, 0 }, !source.closed());
	};
	// A frame that is not the expected one; false when the session ended.
	auto check = [&](const Received &r) {
		switch(r.kind)
		{
			case Received::Kind::Frame:
				return true;
			case Received::Kind::PeerAborted:
			case Received::Kind::AbortMalformed:
				// Never answered with an ABORT (spec 4.3).
				end({ sealed ? Outcome::NoValidAnswer : Outcome::PeerAborted, Abort::Unspecified, r.peerReason }, false);
				return false;
			case Received::Kind::Cancelled:
				abortWith(Abort::Cancelled);
				return false;
			case Received::Kind::Fail:
				abortWith(r.reason);
				return false;
		}
		return false;
	};

	// Spec 6.2 step 3.
	source.setDeadline(Clock::now() + std::chrono::milliseconds(limits.commitMs));
	const Received commit = readFrame(source, kTvCommit);
	if(commit.kind == Received::Kind::Fail && source.closed() && source.received() == 0)
		return end({ Outcome::NotAccepted, Abort::Unspecified, 0 }, false);
	if(!check(commit))
		return;
	PcSession::Step step = session.onCommit(commit);
	if(!step.ok)
		return abortWith(step.reason);
	if(!sendAll(sock, session.hello()))
		return end({ Outcome::ConnectionLost, Abort::Unspecified, 0 }, false);

	source.setDeadline(Clock::now() + std::chrono::milliseconds(limits.revealMs));
	const Received reveal = readFrame(source, kTvReveal);
	if(!check(reveal))
		return;
	const Clock::time_point sessionEnd = Clock::now() + std::chrono::milliseconds(limits.sessionMs);
	step = session.onReveal(reveal);
	if(!step.ok)
		return abortWith(step.reason);

	// Step 4: the code the user types, while watching the connection.
	if(events.codeNeeded)
		events.codeNeeded();
	source.setDeadline(sessionEnd);
	for(;;)
	{
		std::string code;
		{
			std::unique_lock<std::mutex> lock(mutex_);
			wake_.wait_until(lock, std::min(sessionEnd, Clock::now() + std::chrono::milliseconds(kSliceMs)),
				[this] { return cancelled_ || !codes_.empty(); });
			if(!codes_.empty())
			{
				code = std::move(codes_.front());
				codes_.pop_front();
			}
		}
		if(cancelled_)
		{
			wipe(code);
			return abortWith(Abort::Cancelled);
		}
		if(code.empty())
		{
			if(Clock::now() >= sessionEnd)
				return abortWith(Abort::Timeout);
			// Nothing is expected now: an ABORT, or the end of the session.
			// Read only once enough has arrived to decide, so a TV that sends
			// part of a frame does not hold up the codes the user types.
			if(frameDecidable(sock))
			{
				const Received early = readFrame(source, 0);
				if(!check(early))
					return;
			}
			continue;
		}
		const PcSession::Entry entry = session.enterCode(code);
		wipe(code);
		if(entry == PcSession::Entry::Match)
			break;
		if(entry == PcSession::Entry::WrongThird)
			return end({ Outcome::WrongCodeThrice, Abort::WrongCode, 0 }, true);
		if(events.codeRejected)
			events.codeRejected(entry, 3 - session.wrongTries());
	}

	// Step 5.
	std::string json;
	const bool built = buildPayload && buildPayload(&json);
	Bytes frame;
	const bool ready = built && session.seal(json, &frame);
	wipe(json);
	if(!ready)
		return abortWith(Abort::Unspecified);
	if(!sendAll(sock, frame))
		return end({ Outcome::NoValidAnswer, Abort::Unspecified, 0 }, false);
	sealed = true;
	if(events.confirming)
		events.confirming(session.tvName(), session.confirmationCode());

	// Step 6.
	source.setDeadline(std::min(sessionEnd, Clock::now() + std::chrono::milliseconds(limits.resultMs)));
	const Received result = readFrame(source, kTvResult);
	if(!check(result))
		return;
	uint8_t status = 0;
	step = session.onResult(result, &status);
	if(!step.ok)
		return abortWith(step.reason);
	end({ status == kStatusSaved ? Outcome::Saved : Outcome::Declined, Abort::Unspecified, 0 }, false);
}

} // namespace orbislink::transfer
