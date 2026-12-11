// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The NOVA Bridge, from its read-only hello (nova_probe.h), and the
// NovaProvider rules of NOVA-SDK's docs/PROVIDER.md (nova_rules.h): protocol
// v1 maps `status` (system.status) and `events` (events.*) and has no
// package-install method, so the other eight are unsupported. Whether the
// two are supported is the Bridge's manifest, read at login (§6.2): until
// this PC logs in, they are not known. Pairing and login go through
// NOVA-SDK's client (nova/nova_link.h, in builds with ORBISLINK_WITH_NOVA);
// this adapter carries no protocol or crypto of its own and gives way to the
// SDK's NovaProvider at the SDK's v1 freeze.

#include "orbislink/common/tr.h"
#include "orbislink/providers/console_provider.h"
#include "orbislink/providers/nova_rules.h"

#include <cctype>

namespace orbislink::provider {
namespace {

class NovaProvider : public ConsoleProvider
{
public:
	std::string id() const override { return "nova"; }
	std::string displayName() const override { return "NOVA Bridge"; }
	std::string versionsChecked() const override { return "protocol 1.x (NOVA-SDK 608526d)"; }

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
		const char *noInstall = QT_TRANSLATE_NOOP("Messages", "NOVA protocol v1 has no package-install method.");
		for(Capability capability : { Capability::Install, Capability::Uninstall, Capability::InstallQueue })
			report.capabilities[capability].note = noInstall;
		return report;
	}
};

} // namespace

std::unique_ptr<ConsoleProvider> makeNovaProvider(const ProviderTarget &)
{
	return std::make_unique<NovaProvider>();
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
