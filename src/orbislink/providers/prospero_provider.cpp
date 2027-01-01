// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The Prospero Manager payload on a PS5 (port 7070): GET /api/status says its
// name and version; POST /api/pkg/install takes {"path"} or {"url"}, one
// install at a time (409 while another is being handed over); GET
// /api/pkg/status says when the console has queued it (ProsperoMgr's
// api_routes.cpp, the same in 1.1, 1.2 and 1.2.1). It is the only payload
// here that says its version, so only the versions checked are used.
// Nothing else it serves is used. See docs/PROVIDERS.md.

#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/installer/error_codes.h"
#include "orbislink/net/http_client.h"
#include "orbislink/providers/console_provider.h"

#include <chrono>
#include <cstdlib>
#include <thread>

namespace orbislink::provider {
namespace {

const std::vector<std::string> kChecked = { "1.1", "1.2", "1.2.1" };

const char *const kNotOffered = QT_TRANSLATE_NOOP("Messages",
	"Prospero Manager only starts installs here: this is not something it does.");

class ProsperoInstaller : public InstallOnlyBackend
{
public:
	ProsperoInstaller(ProviderTarget target, uint16_t port, int waitMs)
		: InstallOnlyBackend(kNotOffered), target_(std::move(target)), port_(port), waitMs_(waitMs)
	{
	}

	std::string name() const override { return "Prospero Manager"; }
	std::string endpoint() const override { return "http://" + target_.host + ":" + std::to_string(port_); }
	uint16_t port() const { return port_; }

	bool probe(std::string *detail) override
	{
		HttpClient client(target_.probeTimeoutMs);
		const HttpResponse response = client.get(endpoint() + "/api/pkg/status");
		if(detail)
			*detail = "Prospero Manager, port " + std::to_string(port_);
		return response.transportOk && Json::parse(response.body)["phase"].isString();
	}

	// Its name and version (GET /api/status); false when it is not it.
	bool status(std::string *version) const
	{
		HttpClient client(target_.probeTimeoutMs);
		const HttpResponse response = client.get(endpoint() + "/api/status");
		const Json json = Json::parse(response.body);
		if(!response.transportOk || json["name"].toString() != "Prospero Manager")
			return false;
		*version = json["version"].toString();
		return true;
	}

	InstallerResult installDirect(const std::vector<std::string> &packageUrls, InstallTaskHandle *handle) override
	{
		if(packageUrls.empty())
			return InstallerResult::failure(QT_TRANSLATE_NOOP("Messages", "No package given to install."));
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

	bool followsTasks() const override { return false; }
	bool installsFromConsole() const override { return true; }

private:
	// One package (a path on the console or an http:// address), followed
	// until the console has queued it.
	InstallerResult installOne(const std::string &target)
	{
		HttpClient client(target_.timeoutMs);
		const std::string base = endpoint();
		const bool remote = startsWith(target, "http://") || startsWith(target, "https://");
		Json request = Json::makeObject();
		request.set(remote ? "url" : "path", Json::fromString(target));
		auto unavailable = [](const std::string &why) {
			return InstallerResult::error(ErrorKind::Unreachable,
				std::string(QT_TRANSLATE_NOOP("Messages",
					"Prospero Manager is not answering: load its payload on the console."))
					+ " (" + why + ")");
		};
		auto failed = [&target](const std::string &error) {
			InstallerResult result;
			result.rawBody = error;
			const size_t hex = error.find("0x");
			if(hex != std::string::npos)
				result.errorCode = static_cast<uint32_t>(std::strtoul(error.c_str() + hex + 2, nullptr, 16));
			result.message = result.errorCode != 0 ? describeConsoleError(result.errorCode) : error;
			logError("Remote installer (Prospero Manager): " + target + " not accepted: " + error.substr(0, 200));
			return result;
		};

		// One install at a time there: while another is being handed over, it
		// says so (409) and is asked again.
		const int64_t deadline = monotonicMillis() + waitMs_;
		HttpResponse started;
		for(;;)
		{
			started = client.post(base + "/api/pkg/install", request.dump());
			if(!started.transportOk)
				return unavailable(started.error);
			if(started.status != 409 || monotonicMillis() > deadline)
				break;
			std::this_thread::sleep_for(std::chrono::milliseconds(500));
		}
		if(started.status < 200 || started.status >= 300)
		{
			const std::string error = Json::parse(started.body)["error"].toString();
			return failed(error.empty() ? "HTTP " + std::to_string(started.status) : error);
		}

		// Followed until the console has the install queued (it then shows in
		// its notifications); a package it downloads from the PC is followed
		// by what the PC serves once the bytes start going.
		while(monotonicMillis() <= deadline)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(400));
			const HttpResponse status = client.get(base + "/api/pkg/status");
			if(!status.transportOk)
				return unavailable(status.error);
			const Json json = Json::parse(status.body);
			const std::string phase = json["phase"].toString();
			if(phase == "queued")
			{
				logInfo("Prospero Manager queued the install of " + target + ".");
				InstallerResult result = InstallerResult::success();
				result.rawBody = status.body;
				return result;
			}
			if(phase == "error")
				return failed(json["error"].toString());
			if(remote && phase == "downloading" && json["loaded"].toInt(0) > 0)
				return InstallerResult::success();
		}
		return InstallerResult::failure(QT_TRANSLATE_NOOP("Messages",
			"Prospero Manager did not say whether the console took the install."));
	}

	ProviderTarget target_;
	uint16_t port_;
	int waitMs_;
};

class ProsperoProvider : public ConsoleProvider
{
public:
	ProsperoProvider(const ProviderTarget &target, uint16_t port, int waitMs)
		: target_(target), installer_(target, port, waitMs)
	{
	}

	std::string id() const override { return "prospero"; }
	std::string displayName() const override { return "Prospero Manager"; }
	std::string versionsChecked() const override { return "1.1, 1.2, 1.2.1"; }
	IInstallerBackend *installer() override { return &installer_; }

	ProviderReport detect(const ProviderFacts &facts) override
	{
		ProviderReport report = emptyReport(id(), displayName());
		// A PS5 payload: a PS4 is not asked. Nor a PS5 where another installer
		// answers, unless this one is chosen: the check runs every few seconds.
		if(!target_.ps5 || target_.host.empty() || (!facts.jailbreak.installer.empty() && facts.choice != id()))
			return report;
		if(!installer_.probe(nullptr))
			return report;
		std::string version;
		installer_.status(&version);
		report.present = true;
		report.version = version;
		report.detectedBy = QT_TRANSLATE_NOOP("Messages", "Its package API answered.");
		CapabilityInfo &install = report.capabilities[Capability::Install];
		install.port = installer_.port();
		install.reach = Reach::Answered;
		// Its answer is in the form the install relies on: that is what counts.
		install.support = Support::Supported;
		if(!versionChecked(version, kChecked))
			install.note = version.empty()
				? QT_TRANSLATE_NOOP("Messages", "It does not say its version, so it is not one OrbisLink was "
					"checked against (1.1, 1.2, 1.2.1).")
				: QT_TRANSLATE_NOOP("Messages", "Not a version OrbisLink was checked against (1.1, 1.2, 1.2.1).");
		report.capabilities[Capability::Uninstall].note = kNotOffered;
		report.capabilities[Capability::InstallQueue].note = kNotOffered;
		return report;
	}

private:
	ProviderTarget target_;
	ProsperoInstaller installer_;
};

} // namespace

std::unique_ptr<ConsoleProvider> makeProsperoProvider(const ProviderTarget &target, uint16_t port, int waitMs)
{
	return std::make_unique<ProsperoProvider>(target, port, waitMs);
}

} // namespace orbislink::provider
