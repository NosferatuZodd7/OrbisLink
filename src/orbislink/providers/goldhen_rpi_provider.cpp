// SPDX-License-Identifier: AGPL-3.0-or-later
//
// GoldHEN on a PS4, with flatz's Remote Package Installer: its JSON API on
// the installer port (12800). Every route, field and format was read in the
// installer's source (server.c, main.c; docs/validation.md §4). Its replies
// use hexadecimal numbers without quotes and "exists" as a string, which is
// why OrbisLink's JSON parser is tolerant. GoldHEN's own services (klog
// 3232) come from its README. See docs/PROVIDERS.md.

#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/console/console_manager.h"
#include "orbislink/installer/error_codes.h"
#include "orbislink/net/curl_global.h"
#include "orbislink/net/http_client.h"
#include "orbislink/providers/console_provider.h"

#include <chrono>
#include <thread>

namespace orbislink::provider {
namespace {

constexpr uint16_t kGoldHenKlogPort = 3232;

class RpiInstaller : public IInstallerBackend
{
public:
	explicit RpiInstaller(ProviderTarget target) : target_(std::move(target)) {}

	std::string name() const override { return "Remote Package Installer"; }
	std::string endpoint() const override
	{
		return "http://" + target_.host + ":" + std::to_string(target_.askedPort());
	}

	bool probe(std::string *detail) override
	{
		HttpClient client(target_.probeTimeoutMs);
		const HttpResponse response = client.post(endpoint() + "/api/is_exists", R"({ "title_id": "CUSA00000" })");
		// Its own form: "success" with whether it is installed, or "fail" with why.
		const Json reply = Json::parse(response.body);
		const std::string status = reply["status"].toString();
		const bool api = response.transportOk && ((status == "success" && reply.contains("exists"))
			|| (status == "fail" && (reply.contains("error_code") || reply.contains("error"))));
		if(detail)
			*detail = !response.transportOk ? response.error : "HTTP " + std::to_string(response.status);
		return api;
	}

	InstallerResult installDirect(const std::vector<std::string> &packageUrls, InstallTaskHandle *handle) override
	{
		if(packageUrls.empty())
			return InstallerResult::failure(QT_TRANSLATE_NOOP("Messages", "No package given to install."));
		Json request = Json::makeObject();
		request.set("type", Json::fromString("direct"));
		Json packages = Json::makeArray();
		for(const std::string &url : packageUrls)
			packages.push(Json::fromString(url));
		request.set("packages", packages);
		return install(request, handle);
	}

	InstallerResult installFromReferenceJson(const std::string &url, InstallTaskHandle *handle) override
	{
		Json request = Json::makeObject();
		request.set("type", Json::fromString("ref_pkg_url"));
		request.set("url", Json::fromString(url));
		return install(request, handle);
	}

	InstallerResult isExists(const std::string &titleId, bool *exists, int64_t *size) override
	{
		Json request = Json::makeObject();
		request.set("title_id", Json::fromString(titleId));
		std::string body;
		InstallerResult result = call("/api/is_exists", request.dump(), &body);
		if(result.ok)
		{
			const Json json = Json::parse(body);
			if(exists)
				*exists = json["exists"].toLooseBool(false);
			if(size)
				*size = json.contains("size") ? json["size"].toInt(-1) : -1;
		}
		return result;
	}

	InstallerResult taskProgress(int taskId, TaskProgress *progress) override
	{
		Json request = Json::makeObject();
		request.set("task_id", Json::fromInt(taskId));
		std::string body;
		InstallerResult result = call("/api/get_task_progress", request.dump(), &body);
		if(result.ok && progress)
		{
			const Json json = Json::parse(body);
			progress->bits = static_cast<uint32_t>(json["bits"].toInt());
			progress->errorResult = static_cast<int32_t>(json["error"].toInt());
			progress->length = json["length"].toInt();
			progress->transferred = json["transferred"].toInt();
			progress->lengthTotal = json["length_total"].toInt();
			progress->transferredTotal = json["transferred_total"].toInt();
			progress->numIndex = static_cast<uint32_t>(json["num_index"].toInt());
			progress->numTotal = static_cast<uint32_t>(json["num_total"].toInt());
			progress->restSec = static_cast<uint32_t>(json["rest_sec"].toInt());
			progress->restSecTotal = static_cast<uint32_t>(json["rest_sec_total"].toInt());
			progress->preparingPercent = static_cast<int32_t>(json["preparing_percent"].toInt());
			progress->localCopyPercent = static_cast<int32_t>(json["local_copy_percent"].toInt());
		}
		return result;
	}

	InstallerResult findTask(const std::string &contentId, TaskSubType subType, int *taskId) override
	{
		Json request = Json::makeObject();
		request.set("content_id", Json::fromString(contentId));
		request.set("sub_type", Json::fromInt(static_cast<int64_t>(subType)));
		std::string body;
		InstallerResult result = call("/api/find_task", request.dump(), &body);
		if(result.ok && taskId)
			*taskId = static_cast<int>(Json::parse(body)["task_id"].toInt(-1));
		return result;
	}

	InstallerResult startTask(int taskId) override { return taskCommand("/api/start_task", taskId); }
	InstallerResult stopTask(int taskId) override { return taskCommand("/api/stop_task", taskId); }
	InstallerResult pauseTask(int taskId) override { return taskCommand("/api/pause_task", taskId); }
	InstallerResult resumeTask(int taskId) override { return taskCommand("/api/resume_task", taskId); }
	InstallerResult unregisterTask(int taskId) override { return taskCommand("/api/unregister_task", taskId); }

	InstallerResult uninstallGame(const std::string &titleId) override
	{
		return byId("/api/uninstall_game", "title_id", titleId);
	}
	InstallerResult uninstallPatch(const std::string &titleId) override
	{
		return byId("/api/uninstall_patch", "title_id", titleId);
	}
	InstallerResult uninstallAdditionalContent(const std::string &contentId) override
	{
		return byId("/api/uninstall_ac", "content_id", contentId);
	}
	InstallerResult uninstallTheme(const std::string &contentId) override
	{
		return byId("/api/uninstall_theme", "content_id", contentId);
	}

	// A PS5 payload with the same API takes a path on the console too.
	bool installsFromConsole() const override { return target_.ps5; }

private:
	InstallerResult install(const Json &request, InstallTaskHandle *handle)
	{
		std::string body;
		InstallerResult result = call("/api/install", request.dump(), &body, handle ? handle->moved : nullptr);
		if(result.ok && handle)
		{
			const Json json = Json::parse(body);
			handle->taskId = static_cast<int>(json["task_id"].toInt(-1));
			handle->title = json["title"].toString();
		}
		return result;
	}

	InstallerResult byId(const std::string &path, const std::string &field, const std::string &value)
	{
		Json request = Json::makeObject();
		request.set(field, Json::fromString(value));
		return call(path, request.dump(), nullptr);
	}

	InstallerResult taskCommand(const std::string &path, int taskId)
	{
		Json request = Json::makeObject();
		request.set("task_id", Json::fromInt(taskId));
		return call(path, request.dump(), nullptr);
	}

	// Sends the POST with retries, while what it asks for is not `outdated`, and returns the already validated body.
	InstallerResult call(const std::string &path, const std::string &jsonBody, std::string *body,
		const std::function<bool()> &outdated = {})
	{
		HttpClient client(target_.timeoutMs);
		const std::string url = endpoint() + path;
		const int attempts = target_.maxAttempts < 1 ? 1 : target_.maxAttempts;
		HttpResponse response;
		for(int attempt = 0; attempt < attempts; ++attempt)
		{
			if(attempt > 0)
			{
				if(thisThreadsWorkIsOver())
					break;
				const int delayMs = target_.backoffBaseMs * (1 << (attempt - 1)); // 1 s, 2 s, 4 s
				logWarning("Remote installer not answering (" + response.error + "); retrying in "
					+ std::to_string(delayMs) + " ms.");
				std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
				if(outdated && outdated())
					break;
			}
			response = client.post(url, jsonBody);
			if(response.transportOk)
				break;
		}
		if(!response.transportOk)
			return InstallerResult::error(ErrorKind::Unreachable,
				std::string(QT_TRANSLATE_NOOP("Messages",
					"Remote installer unavailable. Open Remote Package Installer on the console."))
					+ " (" + response.error + ")");
		if(body)
			*body = response.body;

		std::string parseError;
		const Json json = Json::parse(response.body, &parseError);
		if(json.isNull() || !json.isObject())
		{
			// Not this API (a 404/405 page, plain text): something else answers
			// there now. The parser's words only go to the log.
			logError("Remote installer: " + path + " -> HTTP " + std::to_string(response.status)
				+ ", not JSON (" + parseError + "): " + response.body.substr(0, 200));
			InstallerResult result = InstallerResult::error(ErrorKind::ProviderChanged,
				std::string(QT_TRANSLATE_NOOP("Messages", "What answers on the installer port does not offer the "
					"Remote Package Installer API. Load GoldHEN's or etaHEN's installer, or upload the package over "
					"FTP and install it on the console"))
					+ " (HTTP " + std::to_string(response.status) + ").");
			result.httpStatus = response.status;
			result.rawBody = response.body;
			return result;
		}

		InstallerResult result;
		result.httpStatus = response.status;
		result.rawBody = response.body;
		if(json["status"].toString() == "success")
		{
			result.ok = true;
			return result;
		}
		// Two failure formats: { "error_code": 0x... } from the API and
		// { "error": "text" } from malformed request errors.
		if(json.contains("error_code"))
		{
			result.errorCode = static_cast<uint32_t>(json["error_code"].toInt());
			result.message = describeConsoleError(result.errorCode);
		}
		else if(json["error"].isString())
			result.message = json["error"].toString();
		else
			result.message = QT_TRANSLATE_NOOP("Messages", "The remote installer rejected the request.");
		logError("Remote installer: " + path + " not accepted (HTTP " + std::to_string(response.status) + "): " + result.message);
		return result;
	}

	ProviderTarget target_;
};

class GoldHenRpiProvider : public ConsoleProvider
{
public:
	explicit GoldHenRpiProvider(const ProviderTarget &target) : target_(target), installer_(target) {}

	std::string id() const override { return "goldhen"; }
	std::string displayName() const override { return "GoldHEN · Remote Package Installer"; }
	std::string versionsChecked() const override
	{
		return "Remote Package Installer f128341 · GoldHEN 2.3";
	}
	IInstallerBackend *installer() override { return &installer_; }
	bool tellsJailbreak() const override { return !target_.ps5 && !target_.host.empty(); }

	ProviderReport detect(const ProviderFacts &facts) override
	{
		ProviderReport report = emptyReport(id(), displayName());
		const bool api = facts.jailbreak.installer == id();
		// It may answer where nexHEN's queue takes the installs: it uninstalls there.
		const auto asked = facts.installers.find(id());
		const bool answers = api || (asked != facts.installers.end() && asked->second.ok);
		const bool goldHen = facts.jailbreak.name == "GoldHEN";
		report.present = answers || goldHen;
		if(!report.present)
			return report;
		if(!goldHen)
			report.name = "Remote Package Installer";
		report.version = goldHen ? facts.jailbreak.version : std::string();
		report.detectedBy = answers ? QT_TRANSLATE_NOOP("Messages", "Its installer's API answered.")
			: facts.jailbreak.answered() ? QT_TRANSLATE_NOOP("Messages", "Its FTP server's greeting.")
										 : QT_TRANSLATE_NOOP("Messages", "Its folder in /data, over FTP.");

		// No version to check: the API answering with its own JSON is what
		// was checked (tests/fixtures/providers/goldhen_rpi.json).
		std::string silent = answeredInstead(facts, id());
		if(silent.empty())
			silent = QT_TRANSLATE_NOOP("Messages", "The Remote Package Installer did not answer: open it on the console.");
		for(Capability capability : { Capability::Install, Capability::Uninstall, Capability::InstallQueue })
		{
			CapabilityInfo &item = report.capabilities[capability];
			const bool here = capability == Capability::Uninstall ? answers : api;
			item.support = Support::Supported;
			item.port = target_.askedPort();
			item.reach = here ? Reach::Answered : Reach::Silent;
			item.note = here ? std::string() : silent;
		}
		// A folder may be left from before: it does not say what runs now.
		if(goldHen && facts.jailbreak.answered())
		{
			CapabilityInfo &klog = report.capabilities[Capability::Klog];
			klog.support = Support::Supported;
			klog.port = kGoldHenKlogPort;
			CapabilityInfo &files = report.capabilities[Capability::Files];
			files.support = Support::Supported;
			files.port = facts.ftpPort;
			files.reach = facts.ftpOk ? Reach::Answered : Reach::Silent;
		}
		return report;
	}

private:
	ProviderTarget target_;
	RpiInstaller installer_;
};

} // namespace

std::unique_ptr<ConsoleProvider> makeGoldHenRpiProvider(const ProviderTarget &target)
{
	return std::make_unique<GoldHenRpiProvider>(target);
}

} // namespace orbislink::provider
