// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/shadowmount/smp_client.h"

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/net/http_client.h"
#include "orbislink/net/net_utils.h"

#include <algorithm>
#include <vector>

namespace orbislink::smp {

namespace {

struct Route
{
	const char *path;
	size_t maxBytes;
	int timeoutMs;
};

// Its JSON bodies are at most 4096 bytes (413 otherwise).
constexpr size_t kMaxBody = 4096;

const Route kRoutes[] = {
	{ "/api/v1/version", 16 << 10, 3000 },
	{ "/api/v1/settings", 64 << 10, 5000 },
	{ "/api/v1/storage", 256 << 10, 5000 },
	{ "/api/v1/games", 16 << 20, 15000 },
	{ "/api/v1/images", 4 << 20, 15000 },
	{ "/api/v1/scan", 16 << 10, 5000 },
	{ "/api/v1/games/mount", 16 << 10, 5000 },
	{ "/api/v1/games/unmount", 16 << 10, 5000 },
	{ "/api/v1/games/uninstall", 16 << 10, 5000 },
	{ "/api/v1/games/move", 16 << 10, 5000 },
	{ "/api/v1/games/storage/status", 16 << 10, 5000 },
	{ "/api/v1/games/storage/cancel", 16 << 10, 5000 },
};

const Route *findRoute(const std::string &path)
{
	for(const Route &route : kRoutes)
		if(path == route.path)
			return &route;
	return nullptr;
}

Result refused(const std::string &why)
{
	Result result;
	result.kind = Result::Kind::Refused;
	result.error = why;
	return result;
}

} // namespace

Client::Client(std::string address, uint16_t port, const std::atomic<bool> *cancel)
	: address_(std::move(address)), port_(port), cancel_(cancel)
{
}

std::string Client::refusal() const
{
	uint32_t ip = 0;
	if(!parseIPv4(address_, &ip))
		return QT_TRANSLATE_NOOP("Messages", "ShadowMountPlus is only asked at the console's IPv4 address.");
	if(portRefused(port_))
		return QT_TRANSLATE_NOOP("Messages",
			"Its settings put its API on a port a payload loader, a command channel or FTP uses: nothing is sent there.");
	return {};
}

bool Client::routeAllowed(const std::string &route) { return findRoute(route) != nullptr; }

Result Client::call(const std::string &path, const std::string &body) const
{
	const Route *route = findRoute(path);
	if(!route)
		return refused(QT_TRANSLATE_NOOP("Messages", "This app does not use that part of ShadowMountPlus."));
	const std::string why = refusal();
	if(!why.empty())
		return refused(why);
	// Its SMB shares are asked with a path: only the plain question is sent.
	if(body.size() > kMaxBody || (path == "/api/v1/storage" && body != "{}"))
		return refused(QT_TRANSLATE_NOOP("Messages", "This app does not use that part of ShadowMountPlus."));

	HttpClient http(route->timeoutMs);
	HttpClient::RequestOptions options;
	options.maxBytes = route->maxBytes;
	options.cancel = cancel_;
	const HttpResponse response =
		http.post("http://" + address_ + ":" + std::to_string(port_) + path, body, "application/json", options);
	Result result;
	result.httpStatus = response.status;
	if(response.tooLarge)
		result.kind = Result::Kind::TooLarge;
	else if(response.cancelled)
		result.kind = Result::Kind::Cancelled;
	else if(!response.transportOk)
	{
		result.kind = Result::Kind::Unreachable;
		result.error = response.error;
	}
	else
	{
		result.body = Json::parse(response.body);
		if(!result.body.isObject() || !result.body["status"].isNumber())
			result.kind = Result::Kind::NotApi;
		else
		{
			result.status = static_cast<int>(result.body["status"].toInt());
			const bool success = result.status == 0 && response.status >= 200 && response.status < 300;
			result.kind = success ? Result::Kind::Ok : Result::Kind::Failed;
			if(!success)
			{
				result.error = shortText(result.body["error"].toString());
				result.reason = shortText(result.body["error_reason"].toString());
			}
		}
	}
	// The route and its status only: never the address, a title or a body.
	logInfo("ShadowMountPlus: POST " + path + " -> "
		+ (response.transportOk ? std::to_string(response.status) : std::string(response.tooLarge ? "too large" : "no reply")));
	return result;
}

MoveCheck checkMove(const Client &client, SavedMove &saved)
{
	MoveCheck check;
	const Result result = client.call("/api/v1/games/storage/status", jobBody(saved.jobId));
	Job job;
	const bool parsed = result.ok() && parseJob(result.body, &job);
	// Its ids start again at 1 after a reboot: the same id is ours only for the
	// same title, and a move (a delete started from its web page is not).
	const bool same = job.id == saved.jobId && job.titleId == saved.titleId
		&& (job.operation.empty() || job.operation == "move");
	if(parsed && same && job.state != "idle")
	{
		check.job = job;
		// It failed or ended while deleting the original: that one may be incomplete.
		check.deleting = jobDeleting(saved.lastState) || jobDeleting(job.state);
		saved.lastState = job.state;
		if(job.state == "completed")
			check.kind = MoveCheck::Kind::Completed;
		else if(job.state == "failed")
			check.kind = MoveCheck::Kind::Failed;
		else if(job.state == "cancelled")
			check.kind = MoveCheck::Kind::Cancelled;
		else
			check.kind = MoveCheck::Kind::Running;
		return check;
	}
	// Only the last job is kept: 404, idle or another id means ours is gone.
	if(parsed || (result.kind == Result::Kind::Failed && result.httpStatus == 404))
	{
		check.kind = MoveCheck::Kind::Lost;
		check.deleting = jobDeleting(saved.lastState);
		return check;
	}
	check.kind = MoveCheck::Kind::NoAnswer;
	return check;
}

int Follow::next(const MoveCheck &check, int64_t nowMs)
{
	if(check.kind == MoveCheck::Kind::NoAnswer)
	{
		++failures;
		return stalled() ? 5000 : 1000;
	}
	failures = 0;
	if(sameSinceMs < 0 || check.job.state != lastState || check.job.processedBytes != lastProcessed)
	{
		lastState = check.job.state;
		lastProcessed = check.job.processedBytes;
		sameSinceMs = nowMs;
	}
	quiet = nowMs - sameSinceMs >= 60000;
	return quiet ? 5000 : 1000;
}

bool currentJob(const Client &client, Job *job, Result *result)
{
	const Result answer = client.call("/api/v1/games/storage/status", "{}");
	if(result)
		*result = answer;
	return answer.ok() && parseJob(answer.body, job);
}

MoveStart startMove(const Client &client, const std::string &titleId, const std::string &from,
	const std::string &destination, SavedMove *saved)
{
	MoveStart start;
	const std::string body = moveBody(titleId, destination);
	if(body.empty())
	{
		start.kind = MoveStart::Kind::Refused;
		start.result = refused(QT_TRANSLATE_NOOP("Messages", "That is not a drive ShadowMountPlus offered."));
		return start;
	}
	start.result = client.call("/api/v1/games/move", body);
	SavedMove move;
	move.address = client.address();
	move.titleId = titleId;
	move.from = from;
	move.to = destination;
	Job job;
	if(start.result.ok() && parseJob(start.result.body, &job) && job.id > 0)
	{
		move.jobId = job.id;
		move.lastState = job.state;
		*saved = move;
		start.kind = MoveStart::Kind::Started;
		return start;
	}
	if(start.result.kind == Result::Kind::Failed || start.result.kind == Result::Kind::Refused)
	{
		start.kind = MoveStart::Kind::Refused;
		return start;
	}
	// Sent, but the outcome is unknown: a job for this title means it started.
	if(currentJob(client, &job) && job.id > 0 && job.active && job.titleId == titleId && job.operation == "move")
	{
		move.jobId = job.id;
		move.lastState = job.state;
		*saved = move;
		start.kind = MoveStart::Kind::Started;
		return start;
	}
	start.kind = MoveStart::Kind::Unknown;
	return start;
}

Probe probe(const std::string &host, FtpClient *ftp, uint16_t port, const std::atomic<bool> *cancel)
{
	Probe found;
	bool configRead = false, absent = false;
	if(ftp)
	{
		// At most 64 KiB into memory, never a file on this PC. No SIZE first:
		// some console servers do not know it.
		std::vector<uint8_t> raw;
		const FtpResult read = ftp->read(kConfigPath, 0, 64 * 1024, &raw);
		absent = !read.ok && read.final;
		if(read.ok)
		{
			std::string text(raw.begin(), raw.end());
			std::fill(raw.begin(), raw.end(), 0);
			found.api = readApiConfig(text);
			configRead = true;
		}
	}
	if(port != 0)
		found.api.port = port;
	const Client client(host, found.api.port, cancel);
	const std::string refusal = client.refusal();
	if(refusal.empty() && found.api.enabled)
		found.answer = client.call("/api/v1/version");
	else if(!refusal.empty())
		found.answer = refused(refusal);
	const Result &answer = found.answer;
	if(answer.ok() && parseVersion(answer.body, &found.version) && found.version.apiVersion == 1)
		found.state = Probe::State::Answered;
	else if(answer.ok() && answer.body["api_version"].isNumber())
		found.state = Probe::State::OtherApi;
	else if(!refusal.empty())
		found.state = Probe::State::Refused;
	else if(answer.kind == Result::Kind::NotApi || answer.kind == Result::Kind::Failed
		|| answer.kind == Result::Kind::TooLarge)
		found.state = Probe::State::NotApi;
	else if(configRead)
		found.state = found.api.enabled ? Probe::State::Silent : Probe::State::Off;
	else if(!ftp)
		found.state = Probe::State::NoFtp;
	else
		found.state = absent ? Probe::State::Absent : Probe::State::Unknown;
	return found;
}

} // namespace orbislink::smp
