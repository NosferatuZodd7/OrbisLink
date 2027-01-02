// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/providers/console_provider.h"

#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/console/console_manager.h"
#include "orbislink/ftp/ftp_client.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace orbislink::provider {
namespace {

constexpr int64_t kFoldersReadEveryMs = 60000;

// GoldHEN keeps /data/GoldHEN, and etaHEN, nexHEN and OnionHEN theirs.
// Read at most once a minute per console, and again when its FTP comes back
// (`port` 0: it does not answer). What was read is told to consoleHasFolders;
// a listing that failed says nothing of what is there.
std::vector<std::string> jailbreakFolders(const std::string &host, uint16_t port)
{
	static std::mutex mutex;
	struct Read
	{
		int64_t at;
		uint16_t port;
		std::vector<std::string> folders;
		bool listed;
	};
	static std::map<std::string, Read> known; // by host
	const int64_t now = monotonicMillis();
	std::vector<std::string> folders;
	{
		std::lock_guard<std::mutex> lock(mutex);
		if(port == 0)
		{
			known.erase(host);
			return folders;
		}
		const auto found = known.find(host);
		if(found != known.end() && found->second.port == port)
		{
			folders = found->second.folders;
			if(now - found->second.at < kFoldersReadEveryMs)
			{
				if(found->second.listed)
					consoleHasFolders(host, folders);
				return folders;
			}
		}
	}
	FtpClient::Config config;
	config.host = host;
	config.port = port;
	config.connectTimeoutSeconds = 3;
	config.idleTimeoutSeconds = 5;
	config.maxRetries = 0;
	FtpClient ftp(config);
	std::vector<FtpEntry> entries;
	const bool listed = ftp.list("/data/", &entries).ok;
	if(listed)
	{
		folders.clear();
		for(const char *hen : { "GoldHEN", "etaHEN", "nexHEN", "OnionHEN" })
			if(std::any_of(entries.begin(), entries.end(),
				   [hen](const FtpEntry &entry) {
					   return (entry.isDirectory || entry.isSymlink) && toLower(entry.name) == toLower(hen);
				   }))
				folders.push_back(hen);
		consoleHasFolders(host, folders);
	}
	std::lock_guard<std::mutex> lock(mutex);
	known[host] = { now, port, folders, listed };
	return folders;
}

} // namespace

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

const char *const kNotAccepted = QT_TRANSLATE_NOOP("Messages",
	"Something answers on the installer port, but the request was not accepted");

std::string answeredInstead(const ProviderFacts &facts, const std::string &id)
{
	for(const auto &[asked, answer] : facts.installers)
	{
		const size_t code = answer.detail.find("HTTP ");
		if((!id.empty() && asked != id) || answer.ok || code == std::string::npos)
			continue;
		const int status = std::atoi(answer.detail.c_str() + code + 5);
		return status == 200 ? std::string(QT_TRANSLATE_NOOP("Messages", "Another installer answers on its port."))
							 : std::string(kNotAccepted) + " (HTTP " + std::to_string(status) + ")";
	}
	return std::string();
}

void findJailbreak(const ProviderTarget &target, const std::vector<std::unique_ptr<ConsoleProvider>> &providers,
	ProviderFacts &facts)
{
	facts.installers.clear();
	// Only a greeting: with none here, its FTP may not have been looked at yet, or be busy. Who looked says so (consoleGreeted).
	if(facts.ftpGreeting.compare(0, 3, "220") == 0)
		consoleGreeted(target.host, facts.ftpGreeting);
	// GoldHEN's folder is looked for before 9090 is asked, not after.
	if(target.ps5 && target.installerPort == 9090 && facts.ftpOk && facts.ftpPort != 0 && consoleSaid(target.host).kind.empty())
		jailbreakFolders(target.host, facts.ftpPort);
	// etaHEN's DPI v1 is on 9090: where it greets, nexHEN's is not looked for there.
	const bool others = target.installerPort == 9090 && ftpServerFromGreeting(facts.ftpGreeting).name == "etaHEN";
	std::vector<std::thread> threads;
	for(const auto &provider : providers)
		if(provider->tellsJailbreak() && !(others && provider->id() == "nexhen"))
			threads.emplace_back([installer = provider->installer(), &answer = facts.installers[provider->id()]]() {
				answer.ok = installer->probe(&answer.detail);
			});
	for(std::thread &thread : threads)
		thread.join();
	JailbreakSigns signs;
	signs.ps5 = target.ps5;
	signs.nexHen = facts.installers["nexhen"].ok;
	signs.etaHen = facts.installers["etahen"].ok;
	signs.onionHen = facts.installers["etahen"].detail == kOnionHenPage;
	signs.rpi = facts.installers["goldhen"].ok;
	signs.greeting = facts.ftpGreeting;
	signs.ftpPort = facts.ftpOk ? facts.ftpPort : 0;
	signs.nova = enablersThatRun(target.host);
	facts.jailbreak = tellJailbreak(signs);
	// 1337 is OnionHEN's FTP port too: its folder in /data tells.
	if(signs.ftpPort == 0 || !facts.jailbreak.answered() || facts.jailbreak.by == JailbreakBy::Port)
	{
		signs.folders = jailbreakFolders(target.host, signs.ftpPort);
		facts.jailbreak = tellJailbreak(signs);
	}
}

std::vector<ProviderReport> detectAll(const ProviderTarget &target,
	const std::vector<std::unique_ptr<ConsoleProvider>> &providers, ProviderFacts &facts)
{
	findJailbreak(target, providers, facts);
	std::vector<ProviderReport> reports(providers.size());
	std::vector<std::thread> threads;
	for(size_t i = 0; i < providers.size(); ++i)
		threads.emplace_back([&, i]() { reports[i] = providers[i]->detect(facts); });
	for(std::thread &thread : threads)
		thread.join();
	return reports;
}

} // namespace orbislink::provider
