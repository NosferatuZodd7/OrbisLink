// SPDX-License-Identifier: AGPL-3.0-or-later
//
// etaHEN on a PS5: its DPI v2 installer on the installer port (12800,
// DPI_v2=1), which only starts installs: a form POST to "/" with "url" (an
// http:// address, or a path on the console such as /data/pkg/game.pkg) that
// answers "SUCCESS: …" or "FAILED: … (0x8099…)" in plain text, and its page
// at "/" titled "etaHEN DPIv2" (etaHEN's DirectPKGInstaller.cpp). Its kernel
// log is on 9081 (klog.c). Its DPI v1 (9090), /cleartmp and the files DPI v2
// serves are never used. See docs/PROVIDERS.md.

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/console/console_manager.h"
#include "orbislink/installer/error_codes.h"
#include "orbislink/net/http_client.h"
#include "orbislink/net/klog_client.h"
#include "orbislink/providers/console_provider.h"

#include <cstdlib>

namespace orbislink::provider {
namespace {

const char *const kNotOffered = QT_TRANSLATE_NOOP("Messages",
	"etaHEN's DPI v2 only starts installs: this is not something it does.");

class DpiV2Installer : public InstallOnlyBackend
{
public:
	explicit DpiV2Installer(ProviderTarget target) : InstallOnlyBackend(kNotOffered), target_(std::move(target))
	{
		// 9090 is nexHEN's on a PS5 (or etaHEN's DPI v1): DPI v2 is never there.
		if(target_.installerPort == 9090)
			target_.installerPort = 12800;
	}
	uint16_t port() const { return target_.installerPort; }

	std::string name() const override { return "etaHEN DPI v2"; }
	std::string endpoint() const override
	{
		return "http://" + target_.host + ":" + std::to_string(target_.installerPort);
	}

	bool probe(std::string *detail) override
	{
		HttpClient client(target_.probeTimeoutMs);
		const HttpResponse page = client.get(endpoint() + "/");
		// OnionHEN's plugin has a page there too, but takes files only, not addresses.
		const bool onionHen = page.transportOk && page.status == 200
			&& page.body.find("<title>OnionHEN Package Installer</title>") != std::string::npos;
		if(detail)
			*detail = onionHen ? kOnionHenPage : page.transportOk ? "HTTP " + std::to_string(page.status) : page.error;
		return page.transportOk && page.status == 200 && page.body.find("DPIv2") != std::string::npos
			&& page.body.find("OnionHEN") == std::string::npos;
	}

	InstallerResult installDirect(const std::vector<std::string> &packageUrls, InstallTaskHandle *handle) override
	{
		if(packageUrls.empty())
			return InstallerResult::failure(QT_TRANSLATE_NOOP("Messages", "No package given to install."));
		InstallerResult result = InstallerResult::success();
		for(const std::string &url : packageUrls)
		{
			result = installOne(url);
			if(!result.ok)
				break;
		}
		if(handle)
			handle->taskId = -1;
		return result;
	}

	// It does not report on an install: what the console takes from this PC says it.
	bool followsTasks() const override { return false; }
	bool installsFromConsole() const override { return true; }

private:
	InstallerResult installOne(const std::string &url)
	{
		HttpClient client(target_.timeoutMs);
		const HttpResponse response =
			client.post(endpoint() + "/", "url=" + urlEncodePath(url), "application/x-www-form-urlencoded");
		if(!response.transportOk)
			return InstallerResult::error(ErrorKind::Unreachable,
				std::string(QT_TRANSLATE_NOOP("Messages",
					"etaHEN's DPI v2 is not answering: turn it on in etaHEN's toolbox, under Services."))
					+ " (" + response.error + ")");
		InstallerResult result;
		result.httpStatus = response.status;
		result.rawBody = response.body;
		if(startsWith(response.body, "SUCCESS"))
		{
			result.ok = true;
			return result;
		}
		// "FAILED: Install failed with error <name>, code <n> (0x<hex>) for …"
		const size_t hex = response.body.find("(0x");
		if(hex != std::string::npos)
		{
			result.errorCode = static_cast<uint32_t>(std::strtoul(response.body.c_str() + hex + 3, nullptr, 16));
			result.message = describeConsoleError(result.errorCode);
		}
		else if(!startsWith(response.body, "FAILED"))
		{
			// Not DPI v2's words: something else answers there now.
			result.kind = ErrorKind::ProviderChanged;
			result.message = QT_TRANSLATE_NOOP("Messages", "What answers on the installer port is no longer "
				"etaHEN's DPI v2.");
		}
		else
			result.message = QT_TRANSLATE_NOOP("Messages", "The remote installer rejected the request.");
		logError("Remote installer (DPI v2): " + url + " not accepted (HTTP " + std::to_string(response.status) + "): "
			+ response.body.substr(0, 200));
		return result;
	}

	ProviderTarget target_;
};

class EtaHenProvider : public ConsoleProvider
{
public:
	explicit EtaHenProvider(const ProviderTarget &target) : target_(target), installer_(target) {}

	std::string id() const override { return "etahen"; }
	std::string displayName() const override { return "etaHEN"; }
	std::string versionsChecked() const override { return "DPI v2 of etaHEN 2.5B (dafa13b)"; }
	IInstallerBackend *installer() override { return &installer_; }
	bool tellsJailbreak() const override { return target_.ps5 && !target_.host.empty(); }

	ProviderReport detect(const ProviderFacts &facts) override
	{
		ProviderReport report = emptyReport(id(), displayName());
		report.present = facts.jailbreak.name == "etaHEN";
		if(!report.present)
			return report;
		const bool dpi = facts.jailbreak.installer == id();
		report.version = facts.jailbreak.version;
		report.detectedBy = dpi ? QT_TRANSLATE_NOOP("Messages", "Its DPI v2 installer answered.")
			: facts.jailbreak.by == JailbreakBy::Greeting ? QT_TRANSLATE_NOOP("Messages", "Its FTP server's greeting.")
			: facts.jailbreak.by == JailbreakBy::Port ? QT_TRANSLATE_NOOP("Messages", "Its FTP server, on port 1337.")
			: facts.jailbreak.by == JailbreakBy::Nova ? QT_TRANSLATE_NOOP("Messages", "NOVA sees it running.")
													  : QT_TRANSLATE_NOOP("Messages", "Its folder in /data, over FTP.");
		// No version over the network: DPI v2's page is what was checked.
		CapabilityInfo &install = report.capabilities[Capability::Install];
		install.support = Support::Supported;
		install.port = installer_.port();
		install.reach = dpi ? Reach::Answered : Reach::Silent;
		install.note = dpi ? std::string() : answeredInstead(facts, id());
		if(!dpi && install.note.empty())
			install.note = QT_TRANSLATE_NOOP("Messages", "etaHEN's DPI v2 installer did not answer: turn it on "
				"in etaHEN's toolbox, under Services.");
		report.capabilities[Capability::Uninstall].note = kNotOffered;
		report.capabilities[Capability::InstallQueue].note = kNotOffered;
		// A folder may be left from before: it does not say what runs now.
		if(!facts.jailbreak.answered())
			return report;
		CapabilityInfo &klog = report.capabilities[Capability::Klog];
		klog.support = Support::Supported;
		klog.port = kKlogEtaHenPort;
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
	DpiV2Installer installer_;
};

} // namespace

std::unique_ptr<ConsoleProvider> makeEtaHenProvider(const ProviderTarget &target)
{
	return std::make_unique<EtaHenProvider>(target);
}

} // namespace orbislink::provider
