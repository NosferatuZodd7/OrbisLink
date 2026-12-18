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
	// Lost while the original was being deleted: the copy is the one to keep.
	bool deleting = false;
};

// One look at a saved move, always by its id ({"job_id": N}); updates
// `saved.lastState` while the job is known. Never cancels or retries.
MoveCheck checkMove(const Client &client, SavedMove &saved);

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

} // namespace orbislink::smp
