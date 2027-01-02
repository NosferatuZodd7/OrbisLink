// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The NOVA Bridge, from its read-only hello (nova_probe.h), and the
// NovaProvider rules of NOVA-SDK's docs/PROVIDER.md (nova_rules.h): protocol
// v1 maps `status` (system.status) and `events` (events.*). Whether the
// two are supported is the Bridge's manifest, read at login (§6.2): until
// this PC logs in, they are not known. Installing is draft 1.2's queue on a
// PS5 (setNovaInstaller()); the other six have no method. Pairing and login go through
// NOVA-SDK's client (nova/nova_link.h, in builds with ORBISLINK_WITH_NOVA);
// this adapter carries no protocol or crypto of its own and gives way to the
// SDK's NovaProvider at the SDK's v1 freeze.

#include "orbislink/common/tr.h"
#include "orbislink/providers/console_provider.h"
#include "orbislink/providers/nova_rules.h"

#include <cctype>
#include <map>
#include <mutex>

namespace orbislink::provider {
namespace {

std::mutex installersMutex;
std::map<std::string, std::shared_ptr<IInstallerBackend>> installers; // by host

const char *const kNotOffered = QT_TRANSLATE_NOOP("Messages", "NOVA only installs here: this is not something it does.");

// Whichever is there at the time: a login puts another in its place, while the app's queue follows an install.
class NovaQueue : public InstallOnlyBackend
{
public:
	explicit NovaQueue(std::string host) : InstallOnlyBackend(kNotOffered), host_(std::move(host)) {}

	std::string name() const override { return "NOVA"; }
	std::string endpoint() const override { return host_; }
	bool installsFromConsole() const override { return true; }
	bool onlyFromConsole() override { return true; }
	bool probe(std::string *detail) override
	{
		const auto there = novaInstaller(host_);
		return there && there->probe(detail);
	}
	InstallerResult installDirect(const std::vector<std::string> &packages, InstallTaskHandle *handle) override
	{
		return with([&](IInstallerBackend &queue) { return queue.installDirect(packages, handle); });
	}
	InstallerResult taskProgress(int id, TaskProgress *progress) override
	{
		return with([&](IInstallerBackend &queue) { return queue.taskProgress(id, progress); });
	}
	InstallerResult stopTask(int id) override
	{
		return with([&](IInstallerBackend &queue) { return queue.stopTask(id); });
	}
	InstallerResult unregisterTask(int) override { return InstallerResult::success(); }
	InstallerResult followAgain(int id, const std::string &path) override
	{
		return with([&](IInstallerBackend &queue) { return queue.followAgain(id, path); });
	}

private:
	InstallerResult with(const std::function<InstallerResult(IInstallerBackend &)> &ask)
	{
		const auto there = novaInstaller(host_);
		return there ? ask(*there) : InstallerResult::error(ErrorKind::Unreachable,
			QT_TRANSLATE_NOOP("Messages", "This PC is not connected to NOVA on that console."));
	}
	std::string host_;
};

class NovaProvider : public ConsoleProvider
{
public:
	explicit NovaProvider(const ProviderTarget &target) : target_(target), queue_(target.host) {}

	IInstallerBackend *installer() override { return &queue_; }
	std::string id() const override { return "nova"; }
	std::string displayName() const override { return "NOVA Bridge"; }
	std::string versionsChecked() const override { return "protocol 1.x (NOVA-SDK 688a9f8)"; }

	ProviderReport detect(const ProviderFacts &facts) override
	{
		ProviderReport report = emptyReport(id(), displayName());
		const NovaHello &hello = facts.nova;
		if(!hello.found)
			return report;
		report.present = true;
		report.version = hello.bridgeVersion;
		report.detectedBy = std::string(QT_TRANSLATE_NOOP("Messages", "Its hello event")) + " (port "
			+ std::to_string(hello.port) + (hello.provider.empty() ? "" : ", " + hello.provider) + ")";
		report.capabilitiesUnknown = QT_TRANSLATE_NOOP("Messages",
			"Status and events are known once this PC is paired with the Bridge and logs in (its manifest).");
		report.capabilities[Capability::Uninstall].note = kNotOffered;
		const bool installs = target_.ps5 && queue_.probe(nullptr);
		for(Capability capability : { Capability::Install, Capability::InstallQueue })
		{
			CapabilityInfo &item = report.capabilities[capability];
			if(installs)
			{
				item.support = Support::Supported;
				item.reach = Reach::Answered;
				item.port = hello.port;
			}
			else
				item.note = QT_TRANSLATE_NOOP("Messages", "NOVA installs on a PS5 only, where its own queue of installs runs and this "
					"PC was paired with the permission for it.");
		}
		return report;
	}

private:
	ProviderTarget target_;
	NovaQueue queue_;
};

} // namespace

void setNovaInstaller(const std::string &host, std::shared_ptr<IInstallerBackend> installer)
{
	std::lock_guard<std::mutex> lock(installersMutex);
	if(installer)
		installers[host].swap(installer); // the one before ends outside the lock
	else if(const auto there = installers.find(host); there != installers.end())
	{
		installer = std::move(there->second);
		installers.erase(there);
	}
}

std::shared_ptr<IInstallerBackend> novaInstaller(const std::string &host)
{
	std::lock_guard<std::mutex> lock(installersMutex);
	const auto there = installers.find(host);
	return there == installers.end() ? nullptr : there->second;
}

std::unique_ptr<ConsoleProvider> makeNovaProvider(const ProviderTarget &target)
{
	return std::make_unique<NovaProvider>(target);
}

CapabilityMap novaSupport(const std::map<std::string, bool> &manifest, const std::string &bridgeVersion,
	const std::vector<std::string> &tested)
{
	CapabilityMap map;
	for(Capability capability : kAllCapabilities)
		map[capability] = Support::Unsupported;
	const bool untested = !tested.empty() && !versionChecked(bridgeVersion, tested);
	const std::pair<Capability, const char *> mapped[] = { { Capability::Status, "system.status" },
		{ Capability::Events, "events" } };
	for(const auto &[capability, bridge] : mapped)
	{
		const auto it = manifest.find(bridge);
		if(it != manifest.end() && it->second)
			map[capability] = untested ? Support::Untested : Support::Supported;
	}
	return map;
}

ErrorKind novaErrorKind(const std::string &code)
{
	if(code == "METHOD_NOT_FOUND" || code == "CAPABILITY_UNSUPPORTED")
		return ErrorKind::NotSupported;
	if(code == "UNAUTHENTICATED" || code == "PERMISSION_DENIED" || code == "SESSION_EXPIRED")
		return ErrorKind::AuthRequired;
	if(code == "TRANSPORT_ERROR" || code == "CANCELLED")
		return ErrorKind::Unreachable;
	if(code == "PROTOCOL_ERROR" || code == "UNSUPPORTED_VERSION" || code == "REPLAY_DETECTED")
		return ErrorKind::ProviderChanged;
	return ErrorKind::Failed;
}

int novaVersionMajor(const std::string &version)
{
	size_t digits = 0;
	while(digits < version.size() && digits < 6 && std::isdigit(static_cast<unsigned char>(version[digits])))
		++digits;
	if(digits == 0 || (digits < version.size() && version[digits] != '.'))
		return 0;
	return std::stoi(version.substr(0, digits));
}

std::string novaIdentityChange(const NovaIdentity &was, const NovaIdentity &now)
{
	if(was.helloProvider != now.helloProvider)
		return "hello provider \"" + was.helloProvider + "\" became \"" + now.helloProvider + "\"";
	if(!was.infoProvider.empty() && !now.infoProvider.empty() && was.infoProvider != now.infoProvider)
		return "provider.id \"" + was.infoProvider + "\" became \"" + now.infoProvider + "\"";
	if(was.protocolMajor > 0 && now.protocolMajor > 0 && was.protocolMajor != now.protocolMajor)
		return "protocol major " + std::to_string(was.protocolMajor) + " became " + std::to_string(now.protocolMajor);
	return std::string();
}

} // namespace orbislink::provider
