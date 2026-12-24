// SPDX-License-Identifier: AGPL-3.0-or-later
//
// nexHEN's package server (its pkg_server.cpp, v1.05 and v1.10, read as a
// reference; docs/NEXHEN_STUDY.md): POST /api/install {"target"} queues an
// install, GET /state lists the queue, POST /pause, /resume, /cancel, /retry
// and /remove (?id=) and /clear act on it; any other GET is refused with 405
// and an unknown POST with 404 "not found". It listens on the PS4's 12800 and
// the PS5's 9090; only the installer port is asked (on a PS5, 9090 can be
// etaHEN's DPI v1, which shows a notification for every connection). Its
// version is read from its own log over FTP (/data/nexHEN/logs). Only the
// package server, its log files and its kernel log are used: never its IPC
// (9028), shell, debugger or RPC. Tested against fixtures and the fake
// console, not a real console.

#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/net/http_client.h"
#include "orbislink/providers/console_provider.h"
#include "orbislink/providers/nexhen_queue.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <regex>

namespace orbislink::provider {
namespace {

constexpr uint16_t kNexHenKlogPort = 3232; // klogsrv
constexpr int64_t kVersionReadEveryMs = 60000;

const char *const kNotOffered = QT_TRANSLATE_NOOP("Messages",
	"nexHEN does not offer the Remote Package Installer API: its package server installs and manages its own "
	"queue, but cannot say what is installed or uninstall it.");

std::string endpointOf(const ProviderTarget &target)
{
	return "http://" + target.host + ":" + std::to_string(target.askedPort());
}

InstallerResult away(const std::string &why)
{
	return InstallerResult::error(ErrorKind::Unreachable,
		std::string(QT_TRANSLATE_NOOP("Messages", "nexHEN's package server is not answering: check that nexHEN is running."))
			+ " (" + why + ")");
}

// Its queue in a reply, or ProviderChanged when the reply is not one.
InstallerResult queueIn(const HttpResponse &response, NexHenQueue *queue)
{
	if(!response.transportOk)
		return away(response.error);
	NexHenQueue parsed;
	if(response.status != 200 || !parseNexHenQueue(response.body, &parsed))
		return InstallerResult::error(ErrorKind::ProviderChanged,
			std::string(QT_TRANSLATE_NOOP("Messages", "What answers on the installer port is not nexHEN's package server."))
				+ " (HTTP " + std::to_string(response.status) + ")");
	if(queue)
		*queue = std::move(parsed);
	return InstallerResult::success();
}

// The version in its log files over FTP, read at most once a minute per
// console: a restarted or updated nexHEN writes a new line there.
std::string versionOverFtp(const std::string &host, uint16_t ftpPort)
{
	static std::mutex mutex;
	static std::map<std::string, std::pair<int64_t, std::string>> known; // host:port -> (read at, version)
	const std::string key = host + ":" + std::to_string(ftpPort);
	const int64_t now = monotonicMillis();
	{
		std::lock_guard<std::mutex> lock(mutex);
		const auto found = known.find(key);
		if(found != known.end() && now - found->second.first < kVersionReadEveryMs)
			return found->second.second;
	}
	FtpClient::Config config;
	config.host = host;
	config.port = ftpPort;
	config.connectTimeoutSeconds = 3;
	config.idleTimeoutSeconds = 5;
	config.maxRetries = 0;
	FtpClient ftp(config);
	std::string version;
	// The daemon's log (and the PS4's bootstrapper's): the first lines after
	// a boot, and the end for a daemon started again since.
	for(const char *path : { "/data/nexHEN/logs/daemon.txt", "/data/nexHEN/logs/bootstrapper.txt" })
	{
		int64_t size = -1;
		if(!ftp.remoteSize(path, &size).ok || size <= 0)
			continue;
		constexpr int64_t kPart = 64 * 1024;
		std::string text;
		for(const int64_t from : { int64_t(0), std::max<int64_t>(0, size - kPart) })
		{
			std::vector<uint8_t> bytes;
			if(ftp.read(path, from, static_cast<size_t>(std::min(kPart, size - from)), &bytes).ok)
				text.append(bytes.begin(), bytes.end()).push_back('\n');
		}
		version = nexHenVersionInLog(text);
		if(!version.empty())
			break;
	}
	std::lock_guard<std::mutex> lock(mutex);
	known[key] = { now, version };
	return version;
}

class NexHenInstaller : public InstallOnlyBackend
{
public:
	explicit NexHenInstaller(ProviderTarget target) : InstallOnlyBackend(kNotOffered), target_(std::move(target)) {}

	std::string name() const override { return "nexHEN"; }
	std::string endpoint() const override { return endpointOf(target_); }

	// GET /state: its queue. Unreachable when nothing answers;
	// ProviderChanged when the answer is not its queue.
	InstallerResult queue(int timeoutMs, NexHenQueue *state) const
	{
		HttpClient client(timeoutMs);
		return queueIn(client.get(endpoint() + "/state"), state);
	}

	bool probe(std::string *detail) override
	{
		const InstallerResult result = queue(target_.probeTimeoutMs, nullptr);
		if(detail)
			*detail = result.ok ? "nexHEN package server" : result.message;
		return result.ok;
	}

	// One install per request. Its reply has no id: the item is found in
	// its queue by target once, and followed by its id from then on.
	InstallerResult installDirect(const std::vector<std::string> &packageUrls, InstallTaskHandle *handle) override
	{
		if(packageUrls.empty())
			return InstallerResult::failure(QT_TRANSLATE_NOOP("Messages", "No package given to install."));
		InstallerResult result = InstallerResult::success();
		int id = -1;
		for(const std::string &target : packageUrls)
		{
			result = installOne(target, &id);
			if(!result.ok)
				break;
		}
		if(handle)
			handle->taskId = id;
		return result;
	}

	InstallerResult taskProgress(int taskId, TaskProgress *progress) override
	{
		NexHenQueue state;
		const InstallerResult asked = queue(target_.timeoutMs, &state);
		if(!asked.ok)
			return asked;
		const NexHenItem *item = find(state, taskId);
		if(!item)
			return InstallerResult::failure(QT_TRANSLATE_NOOP("Messages",
				"nexHEN's package server no longer lists this install."));
		if(!progress)
			return InstallerResult::success();
		// An upload to it counts bytes; an install by address or path only
		// a percentage.
		progress->lengthTotal = progress->length = item->size;
		progress->transferredTotal = progress->transferred = item->sent;
		// Finished when it says so, whatever the figures say before.
		progress->reportedPercent = item->state == "done" ? 100 : std::clamp(item->pct, 0.0, 99.9);
		progress->waiting = item->state == "waiting" || item->state == "paused";
		if(item->state == "done")
			progress->transferredTotal = progress->transferred = item->size;
		else if(item->state == "error")
			progress->errorText = item->msg.empty()
				? std::string(QT_TRANSLATE_NOOP("Messages", "nexHEN could not install the package."))
				: std::string(QT_TRANSLATE_NOOP("Messages", "nexHEN could not install the package")) + ": " + item->msg;
		return InstallerResult::success();
	}

	// Its own words for the queue's commands: retry starts a finished one again.
	InstallerResult startTask(int taskId) override { return act("retry", taskId); }
	InstallerResult stopTask(int taskId) override { return act("cancel", taskId); }
	InstallerResult pauseTask(int taskId) override { return act("pause", taskId); }
	InstallerResult resumeTask(int taskId) override { return act("resume", taskId); }
	InstallerResult unregisterTask(int taskId) override { return act("remove", taskId); }

	bool installsFromConsole() const override { return target_.ps5; }

private:
	// The item `taskId`; with none (-1), the one it was last asked to install.
	const NexHenItem *find(const NexHenQueue &state, int taskId) const
	{
		std::string target;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			target = installing_;
		}
		const NexHenItem *found = nullptr;
		for(const NexHenItem &item : state.items)
			if(taskId >= 0 ? item.id == taskId : item.target == target)
				found = &item; // the newest of that target
		return found;
	}

	InstallerResult act(const std::string &action, int taskId)
	{
		if(taskId < 0)
		{
			NexHenQueue state;
			const InstallerResult asked = queue(target_.timeoutMs, &state);
			if(!asked.ok)
				return asked;
			const NexHenItem *item = find(state, taskId);
			if(!item)
				return InstallerResult::failure(QT_TRANSLATE_NOOP("Messages",
					"nexHEN's package server no longer lists this install."));
			taskId = item->id;
		}
		return nexHenQueueAction(target_, action, taskId);
	}

	InstallerResult installOne(const std::string &target, int *id)
	{
		HttpClient client(target_.timeoutMs);
		Json request = Json::makeObject();
		request.set("target", Json::fromString(target));
		const HttpResponse response = client.post(endpoint() + "/api/install", request.dump());
		if(!response.transportOk)
			return away(response.error);
		InstallerResult result;
		result.httpStatus = response.status;
		result.rawBody = response.body;
		if(response.status == 200 && Json::parse(response.body)["status"].toString() == "success")
		{
			{
				std::lock_guard<std::mutex> lock(mutex_);
				installing_ = target;
			}
			NexHenQueue state;
			const NexHenItem *item = queue(target_.timeoutMs, &state).ok ? find(state, -1) : nullptr;
			*id = item ? item->id : -1;
			result.ok = true;
			return result;
		}
		// Refusals come as {"status":"fail","error":"…"} (HTTP 400, 403, 405); plain text is kept too.
		const std::string said = Json::parse(response.body)["error"].toString();
		std::string why = trim((said.empty() ? response.body : said).substr(0, 200));
		if(why.empty())
			why = "HTTP " + std::to_string(response.status);
		result.message = std::string(QT_TRANSLATE_NOOP("Messages", "nexHEN refused the install")) + ": " + why;
		logError("Remote installer (nexHEN): " + target + " -> " + why);
		return result;
	}

	ProviderTarget target_;
	mutable std::mutex mutex_;
	std::string installing_; // what it was last asked to install, until its id is known
};

class NexHenProvider : public ConsoleProvider
{
public:
	explicit NexHenProvider(const ProviderTarget &target) : target_(target), installer_(target) {}

	std::string id() const override { return "nexhen"; }
	std::string displayName() const override { return "nexHEN"; }
	std::string versionsChecked() const override { return "v1.05 (0b15de9), v1.10 (b27d091)"; }
	IInstallerBackend *installer() override { return &installer_; }
	bool tellsJailbreak() const override { return !target_.host.empty(); }

	ProviderReport detect(const ProviderFacts &facts) override
	{
		ProviderReport report = emptyReport(id(), displayName());
		report.present = facts.jailbreak.name == "nexHEN";
		if(!report.present)
			return report;
		// Its queue in its shape is nexHEN's; anything else is not. The
		// version is only shown: the package server's API is the same in
		// the versions checked, so another one is not held back.
		const bool answered = facts.jailbreak.installer == id();
		report.detectedBy = answered ? QT_TRANSLATE_NOOP("Messages", "Its package server answered.")
									 : QT_TRANSLATE_NOOP("Messages", "Its folder in /data, over FTP.");
		if(facts.ftpOk)
			report.version = versionOverFtp(target_.host, facts.ftpPort);
		for(Capability capability : { Capability::Install, Capability::InstallQueue })
		{
			CapabilityInfo &item = report.capabilities[capability];
			item.support = Support::Supported;
			item.reach = answered ? Reach::Answered : Reach::Silent;
			item.port = target_.askedPort();
			// Its folder is there, its package server not on this port.
			if(!answered)
				item.note = QT_TRANSLATE_NOOP("Messages", "nexHEN's package server did not answer on the installer "
					"port: set it to 12800 on a PS4 or 9090 on a PS5.");
		}
		report.capabilities[Capability::Uninstall].note = target_.ps5
			? kNotOffered
			: QT_TRANSLATE_NOOP("Messages", "Open the Remote Package Installer on the PS4 and try again.");
		// A folder may be left from before: it does not say what runs now.
		if(!facts.jailbreak.answered())
			return report;
		CapabilityInfo &klog = report.capabilities[Capability::Klog];
		klog.support = Support::Supported;
		klog.port = kNexHenKlogPort;
		if(facts.ftpOk)
		{
			CapabilityInfo &files = report.capabilities[Capability::Files];
			files.support = Support::Supported;
			files.port = facts.ftpPort;
			files.reach = Reach::Answered;
		}
		return report;
	}

private:
	ProviderTarget target_;
	NexHenInstaller installer_;
};

} // namespace

bool parseNexHenQueue(const std::string &body, NexHenQueue *queue)
{
	const Json state = Json::parse(body);
	if(!state["items"].isArray())
		return false;
	NexHenQueue parsed;
	parsed.deleteAfter = state["deleteAfter"].toLooseBool();
	for(const Json &entry : state["items"].items())
	{
		if(!entry["id"].isNumber() || !entry["state"].isString())
			return false;
		NexHenItem item;
		item.id = static_cast<int>(entry["id"].toInt(-1));
		item.state = entry["state"].toString();
		item.label = entry["label"].toString();
		item.target = entry["target"].toString();
		item.sent = entry["sent"].toInt(0);
		item.size = entry["size"].toInt(0);
		item.pct = entry["pct"].toDouble(0);
		item.msg = entry["msg"].toString();
		parsed.items.push_back(std::move(item));
	}
	if(queue)
		*queue = std::move(parsed);
	return true;
}

InstallerResult readNexHenQueue(const ProviderTarget &target, NexHenQueue *queue)
{
	HttpClient client(target.timeoutMs);
	return queueIn(client.get(endpointOf(target) + "/state"), queue);
}

InstallerResult nexHenQueueAction(const ProviderTarget &target, const std::string &action, int id,
	NexHenQueue *queue)
{
	static const char *const kActions[] = { "pause", "resume", "cancel", "retry", "remove", "clear" };
	if(std::find(std::begin(kActions), std::end(kActions), action) == std::end(kActions))
		return InstallerResult::error(ErrorKind::NotSupported, "nexHEN: " + action);
	// Every route but / and /state wants a POST (a GET is refused with 405).
	std::string route = "/" + action;
	if(action != "clear")
		route += "?id=" + std::to_string(id);
	HttpClient client(target.timeoutMs);
	const HttpResponse response = client.post(endpointOf(target) + route, std::string(), "text/plain");
	const InstallerResult result = queueIn(response, queue);
	if(!result.ok)
		logWarning("nexHEN: " + route + " -> " + (response.transportOk ? "HTTP " + std::to_string(response.status)
																	  : response.error));
	return result;
}

std::string nexHenVersionInLog(const std::string &text)
{
	// "[Boot] nexHEN PS4 v1.10 build 75 starting", "[Daemon] v1.10 build 75 starting; …"
	static const std::regex line(R"((v\d+(?:\.\d+)*[A-Za-z]?) build (\d+) starting)");
	std::string version;
	for(auto it = std::sregex_iterator(text.begin(), text.end(), line); it != std::sregex_iterator(); ++it)
		version = (*it)[1].str() + " build " + (*it)[2].str();
	return version;
}

std::unique_ptr<ConsoleProvider> makeNexHenProvider(const ProviderTarget &target)
{
	return std::make_unique<NexHenProvider>(target);
}

} // namespace orbislink::provider
