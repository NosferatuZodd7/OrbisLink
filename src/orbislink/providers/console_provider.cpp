// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/providers/console_provider.h"

#include <thread>

namespace orbislink::provider {

const char *toString(Capability capability)
{
	switch(capability)
	{
		case Capability::Install: return "install";
		case Capability::Uninstall: return "uninstall";
		case Capability::InstallQueue: return "installQueue";
		case Capability::Status: return "status";
		case Capability::Events: return "events";
		case Capability::RestMode: return "restMode";
		case Capability::Klog: return "klog";
		case Capability::Saves: return "saves";
		case Capability::Files: return "files";
		case Capability::Notify: break;
	}
	return "notify";
}

const char *toString(Support support)
{
	switch(support)
	{
		case Support::Supported: return "supported";
		case Support::Untested: return "untested";
		case Support::Unsupported: break;
	}
	return "unsupported";
}

const char *toString(ErrorKind kind)
{
	switch(kind)
	{
		case ErrorKind::NotSupported: return "notSupported";
		case ErrorKind::VersionUntested: return "versionUntested";
		case ErrorKind::Unreachable: return "unreachable";
		case ErrorKind::AuthRequired: return "authRequired";
		case ErrorKind::ProviderChanged: return "providerChanged";
		case ErrorKind::Failed: break;
	}
	return "failed";
}

const char *toString(Reach reach)
{
	switch(reach)
	{
		case Reach::Answered: return "answered";
		case Reach::Silent: return "silent";
		case Reach::NotChecked: break;
	}
	return "not-checked";
}

const CapabilityInfo &ProviderReport::info(Capability capability) const
{
	static const CapabilityInfo none;
	const auto found = capabilities.find(capability);
	return found == capabilities.end() ? none : found->second;
}

CapabilityMap ProviderReport::supportMap() const
{
	CapabilityMap map;
	for(Capability capability : kAllCapabilities)
		map[capability] = info(capability).support;
	return map;
}

bool ProviderReport::offers(Capability capability) const
{
	const CapabilityInfo &item = info(capability);
	return present && item.support == Support::Supported && item.reach != Reach::Silent;
}

ProviderReport emptyReport(const std::string &id, const std::string &name)
{
	ProviderReport report;
	report.id = id;
	report.name = name;
	for(Capability capability : kAllCapabilities)
		report.capabilities[capability] = CapabilityInfo();
	return report;
}

bool versionChecked(const std::string &version, const std::vector<std::string> &checked)
{
	for(const std::string &known : checked)
		if(known == version)
			return true;
	return false;
}

std::vector<std::unique_ptr<ConsoleProvider>> makeConsoleProviders(const ProviderTarget &target)
{
	std::vector<std::unique_ptr<ConsoleProvider>> providers;
	providers.push_back(makeNovaProvider(target));
	providers.push_back(makeGoldHenRpiProvider(target));
	providers.push_back(makeNexHenProvider(target));
	providers.push_back(makeEtaHenProvider(target));
	providers.push_back(makeProsperoProvider(target));
	providers.push_back(makeGenericProvider(target));
	return providers;
}

std::vector<ProviderListing> listConsoleProviders()
{
	std::vector<ProviderListing> listing;
	for(const auto &provider : makeConsoleProviders(ProviderTarget()))
		listing.push_back({ provider->id(), provider->displayName(), provider->versionsChecked() });
	return listing;
}

std::vector<ProviderReport> detectAll(const std::vector<std::unique_ptr<ConsoleProvider>> &providers,
	const ProviderFacts &facts)
{
	std::vector<ProviderReport> reports(providers.size());
	std::vector<std::thread> threads;
	for(size_t i = 0; i < providers.size(); ++i)
		threads.emplace_back([&, i]() { reports[i] = providers[i]->detect(facts); });
	for(std::thread &thread : threads)
		thread.join();
	return reports;
}

} // namespace orbislink::provider
