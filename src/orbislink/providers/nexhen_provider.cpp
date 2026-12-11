// SPDX-License-Identifier: AGPL-3.0-or-later
//
// nexHEN's package server (its pkg_server.cpp, v1.05, read as a reference;
// docs/NEXHEN_STUDY.md): POST /api/install {"target"} queues an install, GET
// /state lists the queue, any other GET is refused with 405 and an unknown
// POST with 404 "not found". It listens on the PS4's 12800 and the PS5's
// 9090; only the installer port is asked (on a PS5, 9090 can be etaHEN's DPI
// v1, which shows a notification for every connection). Only the package
// server and its kernel log are used: never its IPC (9028), shell, debugger
// or RPC. Tested against fixtures and the fake console, not a real console.

#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/net/http_client.h"
#include "orbislink/providers/console_provider.h"

#include <mutex>

namespace orbislink::provider {
namespace {

constexpr uint16_t kNexHenKlogPort = 3232; // klogsrv

const char *const kNotOffered = QT_TRANSLATE_NOOP("Messages",
	"nexHEN does not offer the Remote Package Installer API: its package server only installs.");

class NexHenInstaller : public InstallOnlyBackend
{
public:
	explicit NexHenInstaller(ProviderTarget target) : InstallOnlyBackend(kNotOffered), target_(std::move(target)) {}

	std::string name() const override { return "nexHEN"; }
	std::string endpoint() const override
	{
		return "http://" + target_.host + ":" + std::to_string(target_.installerPort);
	}

	// GET /state: its queue, in `state`. Unreachable when nothing answers;
	// ProviderChanged when the answer is not a queue in v1.05's shape (an
	// "items" array whose entries have their target and state).
	InstallerResult queue(int timeoutMs, Json *state) const
	{
		HttpClient client(timeoutMs);
		const HttpResponse response = client.get(endpoint() + "/state");
		if(!response.transportOk)
			return away(response.error);
		*state = Json::parse(response.body);
		bool shaped = response.status == 200 && (*state)["items"].isArray();
		for(const Json &item : (*state)["items"].items())
			shaped = shaped && item["target"].isString() && item["state"].isString();
		if(!shaped)
			return InstallerResult::error(ErrorKind::ProviderChanged,
				std::string(QT_TRANSLATE_NOOP("Messages",
					"What answers on the installer port is not nexHEN's package server (v1.05)."))
					+ " (HTTP " + std::to_string(response.status) + ")");
		return InstallerResult::success();
	}

	bool probe(std::string *detail) override
	{
		Json state;
		const InstallerResult result = queue(target_.probeTimeoutMs, &state);
		if(detail)
			*detail = result.ok ? "nexHEN package server" : result.message;
		return result.ok;
	}

	InstallerResult installDirect(const std::vector<std::string> &packageUrls, InstallTaskHandle *handle) override
	{
		if(packageUrls.empty())
			return InstallerResult::failure(QT_TRANSLATE_NOOP("Messages", "No package given to install."));
		// One install per request; no task id: it is followed by its target.
		InstallerResult result = InstallerResult::success();
		for(const std::string &target : packageUrls)
		{
			result = installOne(target);
			if(!result.ok)
				break;
		}
		if(handle)
			handle->taskId = -1;
		return result;
	}

	InstallerResult taskProgress(int, TaskProgress *progress) override
	{
		std::string target;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			target = installing_;
		}
		Json state;
		const InstallerResult asked = queue(target_.timeoutMs, &state);
		if(!asked.ok)
			return asked;
		for(const Json &item : state["items"].items())
		{
			if(item["target"].toString() != target)
				continue;
			InstallerResult result = InstallerResult::success();
			if(!progress)
				return result;
			const std::string phase = item["state"].toString();
			const int64_t size = item["size"].toInt(0);
			progress->lengthTotal = progress->length = size;
			progress->transferredTotal = progress->transferred = item["sent"].toInt(0);
			if(phase == "done")
			{
				// Finished, whatever the byte counts say.
				progress->lengthTotal = progress->length = size > 0 ? size : 1;
				progress->transferredTotal = progress->transferred = progress->lengthTotal;
			}
			else if(phase == "error")
			{
				const std::string message = item["msg"].toString();
				progress->errorText = message.empty()
					? std::string(QT_TRANSLATE_NOOP("Messages", "nexHEN could not install the package."))
					: std::string(QT_TRANSLATE_NOOP("Messages", "nexHEN could not install the package")) + ": "
						+ message;
			}
			return result;
		}
		return InstallerResult::failure(QT_TRANSLATE_NOOP("Messages",
			"nexHEN's package server no longer lists this install."));
	}

	bool installsFromConsole() const override { return target_.ps5; }

private:
	static InstallerResult away(const std::string &why)
	{
		return InstallerResult::error(ErrorKind::Unreachable,
			std::string(QT_TRANSLATE_NOOP("Messages",
				"nexHEN's package server is not answering: check that nexHEN is running."))
				+ " (" + why + ")");
	}

	InstallerResult installOne(const std::string &target)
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
			std::lock_guard<std::mutex> lock(mutex_);
			installing_ = target;
			result.ok = true;
			return result;
		}
		// Refusals come as plain text with HTTP 400.
		std::string why = trim(response.body.substr(0, 200));
		if(why.empty())
			why = "HTTP " + std::to_string(response.status);
		result.message = std::string(QT_TRANSLATE_NOOP("Messages", "nexHEN refused the install")) + ": " + why;
		logError("Remote installer (nexHEN): " + target + " -> " + why);
		return result;
	}

	ProviderTarget target_;
	std::mutex mutex_;
	std::string installing_; // what it was last asked to install: its queue is matched by target
};

class NexHenProvider : public ConsoleProvider
{
public:
	explicit NexHenProvider(const ProviderTarget &target) : target_(target), installer_(target) {}

	std::string id() const override { return "nexhen"; }
	std::string displayName() const override { return "nexHEN"; }
	std::string versionsChecked() const override { return "v1.05 (0b15de9)"; }
	IInstallerBackend *installer() override { return &installer_; }

	ProviderReport detect(const ProviderFacts &facts) override
	{
		ProviderReport report = emptyReport(id(), displayName());
		// It does not say its version (only on screen and in its boot log),
		// so there is no version to hold against a tested list: a queue in
		// v1.05's shape is nexHEN's; anything else is not.
		Json state;
		if(target_.host.empty() || !installer_.queue(target_.probeTimeoutMs, &state).ok)
			return report;
		report.present = true;
		report.detectedBy = QT_TRANSLATE_NOOP("Messages", "Its package server answered.");
		for(Capability capability : { Capability::Install, Capability::InstallQueue })
		{
			CapabilityInfo &item = report.capabilities[capability];
			item.support = Support::Supported;
			item.reach = Reach::Answered;
			item.port = target_.installerPort;
		}
		report.capabilities[Capability::Uninstall].note = kNotOffered;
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

std::unique_ptr<ConsoleProvider> makeNexHenProvider(const ProviderTarget &target)
{
	return std::make_unique<NexHenProvider>(target);
}

} // namespace orbislink::provider
