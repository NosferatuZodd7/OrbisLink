// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Talks to ShadowMountPlus's API on the console in use, and to nothing else:
// the address must be an IPv4 literal (no name to resolve), the port is not
// one of the loaders', IPC's or FTP's (smp::portRefused), and only the
// routes this app uses can be asked, each with its own size cap and time
// limit. No credentials, no redirects. Routes that delete, reach SMB shares
// or change its settings are not reachable from here at all.

#include "orbislink/shadowmount/smp_api.h"

#include <atomic>
#include <string>

namespace orbislink {
class FtpClient;
}

namespace orbislink::smp {

struct Result
{
	enum class Kind
	{
		Ok,          // status 0
		Refused,     // not sent: refusal says why
		Unreachable, // no reply (refused, timed out, dropped)
		TooLarge,    // the reply passed the route's cap
		Cancelled,
		NotApi,      // a reply, but not a JSON object with a numeric status
		Failed,      // its own refusal: status, error, reason
	};
	Kind kind = Kind::Unreachable;
	long httpStatus = 0;
	int status = -1;
	std::string error;  // its `error` text (English), or why nothing was sent
	std::string reason; // its `error_reason` (1.7)
	Json body;
	bool ok() const { return kind == Kind::Ok; }
};

class Client
{
public:
	Client(std::string address, uint16_t port, const std::atomic<bool> *cancel = nullptr);

	// Why nothing can be sent to this address and port ("" when it can).
	std::string refusal() const;
	static bool routeAllowed(const std::string &route);

	Result call(const std::string &route, const std::string &body = "{}") const;

	const std::string &address() const { return address_; }
	uint16_t port() const { return port_; }

private:
	std::string address_;
	uint16_t port_;
	const std::atomic<bool> *cancel_;
};

// A move this app started, kept in the settings until it ends, so a reboot,
// an app restart or a lost reply never leaves it unexplained.
struct SavedMove
{
	std::string address;
	int64_t jobId = 0;
	std::string titleId, from, to;
	std::string name;      // the game's name, as shown when it was started
	std::string lastState; // the last state ShadowMountPlus reported
};

struct MoveCheck
{
	enum class Kind
	{
		Running,
		Completed,
		Failed,    // job.resultError / job.resultReason say why
		Cancelled,
		NoAnswer,  // the console did not answer: ask again later
		Lost,      // the job is gone (404, idle, another job): see `deleting`
	};
	Kind kind = Kind::NoAnswer;
	Job job;
	// Lost or failed while the original was being deleted: the copy is the
	// one to keep.
	bool deleting = false;
};

// One look at a saved move, always by its id ({"job_id": N}); updates
// `saved.lastState` while the job is known. Never cancels or retries.
MoveCheck checkMove(const Client &client, SavedMove &saved);

// How often a followed move is looked at: every second while it answers
// and moves on; every 5 s once it has missed three answers in a row, or has
// answered without progress for a minute. Never longer, and it never gives
// up, cancels or retries on its own: the move is the console's to finish.
struct Follow
{
	int failures = 0;
	bool quiet = false; // it answers, but nothing has moved for a minute
	std::string lastState;
	int64_t lastProcessed = -1;
	int64_t sameSinceMs = -1;
	bool stalled() const { return failures >= 3; }
	// The wait before the next look, after `check` at `nowMs`.
	int next(const MoveCheck &check, int64_t nowMs);
};

// The job ShadowMountPlus has now, asked with {} (ours or not). False when
// it did not answer as the API does.
bool currentJob(const Client &client, Job *job, Result *result = nullptr);

struct MoveStart
{
	enum class Kind
	{
		Started,  // saved holds the job to follow
		Refused,  // its refusal, or a bad argument: result says why
		Unknown,  // no usable answer, and no job for the title: check before trying again
	};
	Kind kind = Kind::Unknown;
	Result result;
};

// Asks for a move. When the reply is lost or has no job id, the outcome is
// unknown: it asks {} once, and follows a job for that title if there is one.
MoveStart startMove(const Client &client, const std::string &titleId, const std::string &from,
	const std::string &destination, SavedMove *saved);

// What asking a console for ShadowMountPlus found.
struct Probe
{
	enum class State
	{
		Answered, // API version 1 answered: `version`
		OtherApi, // a reply with another api_version: nothing more is sent
		Refused,  // the address or its port is refused: nothing was sent
		NotApi,   // something else answers on its port
		Off,      // installed, and its settings turn the API off
		Silent,   // installed, and its API does not answer this PC
		NoFtp,    // its API is silent and FTP is down: can't tell
		Absent,   // no settings file, and its API is silent
		Unknown,  // its settings file could not be read, and its API is silent
	};
	State state = State::Unknown;
	ApiConfig api;
	Version version;
	Result answer;
};

// Its config.ini read over `ftp` (none: FTP is down) into memory for its API
// values only, then its API asked for its version on that port, or on
// `port` when given.
Probe probe(const std::string &host, FtpClient *ftp, uint16_t port = 0, const std::atomic<bool> *cancel = nullptr);

} // namespace orbislink::smp
