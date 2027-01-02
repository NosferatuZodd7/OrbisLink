// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/providers/provider_router.h"

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/net/curl_global.h"

namespace orbislink::provider {

ProviderRouter::ProviderRouter(const ProviderTarget &target, const std::string &choice)
	: ProviderRouter(makeConsoleProviders(target), target.ps5, choice)
{
	target_ = target;
}

ProviderRouter::ProviderRouter(std::vector<std::unique_ptr<ConsoleProvider>> providers, bool ps5,
	const std::string &choice)
	: providers_(std::move(providers))
{
	target_.ps5 = ps5;
	setChoice(choice);
}

void ProviderRouter::setChoice(const std::string &choice)
{
	std::lock_guard<std::mutex> lock(mutex_);
	choice_ = "auto";
	for(const auto &provider : providers_)
		if(provider->id() == choice)
			choice_ = choice;
}

std::string ProviderRouter::choice() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return choice_;
}

void ProviderRouter::setFacts(const ProviderFacts &facts)
{
	std::lock_guard<std::mutex> lock(mutex_);
	facts_ = facts;
}

void ProviderRouter::adopt(const std::vector<ProviderReport> &reports)
{
	if(reports.size() != providers_.size())
		return;
	for(size_t i = 0; i < reports.size(); ++i)
		if(reports[i].id != providers_[i]->id())
			return;
	std::lock_guard<std::mutex> lock(mutex_);
	reports_ = reports;
	stale_ = false;
}

bool ProviderRouter::ensureDetected()
{
	ProviderFacts facts;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(!stale_ && reports_.size() == providers_.size())
			return false;
		facts = facts_;
		facts.choice = choice_;
	}
	const std::vector<ProviderReport> found = detectAll(target_, providers_, facts);
	std::lock_guard<std::mutex> lock(mutex_);
	facts_.jailbreak = facts.jailbreak;
	facts_.installers = std::move(facts.installers);
	reports_ = found;
	stale_ = false;
	return true;
}

std::vector<ProviderReport> ProviderRouter::reports()
{
	ensureDetected();
	std::lock_guard<std::mutex> lock(mutex_);
	return reports_;
}

Jailbreak ProviderRouter::jailbreak() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return facts_.jailbreak;
}

std::vector<size_t> ProviderRouter::order() const
{
	std::vector<size_t> indices;
	for(size_t i = 0; i < providers_.size(); ++i)
		if(choice_ == "auto" || providers_[i]->id() == choice_)
			indices.push_back(i);
	return indices;
}

std::string ProviderRouter::pick(Capability capability, std::string *why)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if(reports_.size() != providers_.size())
	{
		if(why)
			*why = QT_TRANSLATE_NOOP("Messages", "The console has not been checked yet.");
		return std::string();
	}
	for(size_t i : order())
		if(reports_[i].offers(capability) && providers_[i]->installer())
			return providers_[i]->id();
	if(why)
		*why = none(capability).message;
	return std::string();
}

InstallerResult ProviderRouter::none(Capability capability) const
{
	// Something that offers it but did not answer: the queue waits for it.
	// Then a version not checked; then what the providers say of it.
	const std::vector<size_t> indices = order();
	for(size_t i : indices)
	{
		const ProviderReport &report = reports_[i];
		const CapabilityInfo &item = report.info(capability);
		if(report.present && item.support == Support::Supported && item.reach == Reach::Silent)
			return InstallerResult::error(ErrorKind::Unreachable, report.name + ": " + item.note);
	}
	for(size_t i : indices)
	{
		const ProviderReport &report = reports_[i];
		const CapabilityInfo &item = report.info(capability);
		if(report.present && item.support == Support::Untested)
			return InstallerResult::error(ErrorKind::VersionUntested,
				report.name + (report.version.empty() ? "" : " " + report.version) + ": " + item.note);
	}
	// Something took the connection and refused: not "no installer answers".
	const std::string instead = answeredInstead(facts_, choice_ == "auto" ? std::string() : choice_);
	const bool refused = capability == Capability::Install && startsWith(instead, kNotAccepted);
	if(choice_ != "auto" && refused)
		return InstallerResult::error(ErrorKind::Unreachable, instead);
	if(choice_ != "auto")
		for(size_t i : indices)
		{
			const ProviderReport &report = reports_[i];
			if(!report.present)
				return InstallerResult::error(ErrorKind::Unreachable, report.name + ": "
					+ QT_TRANSLATE_NOOP("Messages", "Chosen for this console, and it did not answer: choose "
						"Automatic in the console's settings, or check that it runs."));
			if(!report.info(capability).note.empty())
				return InstallerResult::error(ErrorKind::NotSupported, report.name + ": " + report.info(capability).note);
		}
	for(size_t i : indices)
	{
		const ProviderReport &report = reports_[i];
		if(report.present && report.id != "generic" && !report.info(capability).note.empty())
			return InstallerResult::error(ErrorKind::NotSupported, report.name + ": " + report.info(capability).note);
	}
	if(refused)
		return InstallerResult::error(ErrorKind::Unreachable, instead);
	if(capability == Capability::Install)
		return InstallerResult::error(ErrorKind::Unreachable, QT_TRANSLATE_NOOP("Messages",
			"No installer answers on the console: send the package over FTP and install it on the console, or "
			"start an installer there."));
	return InstallerResult::error(ErrorKind::NotSupported, QT_TRANSLATE_NOOP("Messages",
		"Nothing on this console offers it."));
}

InstallerResult ProviderRouter::route(Capability capability, const Action &action, bool starts)
{
	InstallerResult last;
	std::vector<bool> tried(providers_.size());
	bool any = false;
	// What someone asked for, not a poll.
	const bool asked = starts || capability == Capability::Uninstall;
	bool check = asked, fresh = !asked;
	for(;;)
	{
		// Asked again when one is found gone: another may answer in its place.
		fresh = ensureDetected() || fresh;
		size_t i = providers_.size();
		{
			std::lock_guard<std::mutex> lock(mutex_);
			for(size_t one : order())
				if(!tried[one] && reports_[one].offers(capability) && providers_[one]->installer())
				{
					i = one;
					break;
				}
			if(i == providers_.size())
			{
				if(any || fresh)
					return any ? last : none(capability);
				stale_ = true; // it may have been opened since the last check
				continue;
			}
		}
		// The console may have restarted with another jailbreak since the last
		// check, and nexHEN takes part of the Remote Package Installer's
		// request: an install, or an uninstall, goes only to one that still answers
		// as itself.
		if(check)
		{
			check = false;
			if(!providers_[i]->installer()->probe(nullptr))
			{
				std::lock_guard<std::mutex> lock(mutex_);
				stale_ = true;
				continue;
			}
		}
		tried[i] = any = true;
		InstallerResult result = action(*providers_[i]->installer());
		if(result.ok)
		{
			if(starts)
			{
				std::lock_guard<std::mutex> lock(mutex_);
				sticky_ = static_cast<int>(i);
				logInfo("Installer: " + providers_[i]->displayName() + " took the install.");
			}
			return result;
		}
		if(result.kind == ErrorKind::Failed)
			return result; // the console or the payload refused: not another provider's to try
		if(result.kind == ErrorKind::Unreachable || result.kind == ErrorKind::ProviderChanged)
		{
			std::lock_guard<std::mutex> lock(mutex_);
			stale_ = true;
		}
		logWarning("Installer: " + providers_[i]->displayName()
			+ (result.httpStatus > 0 ? " answered, not accepted (HTTP " + std::to_string(result.httpStatus)
									 : std::string(" could not (") + toString(result.kind))
			+ "), trying the next provider.");
		last = result;
	}
}

InstallerResult ProviderRouter::followUp(const Action &action)
{
	int sticky;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		sticky = sticky_;
	}
	if(sticky < 0)
		return route(Capability::InstallQueue, action);
	InstallerResult result = action(*providers_[static_cast<size_t>(sticky)]->installer());
	if(result.unavailable() || result.kind == ErrorKind::ProviderChanged)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		stale_ = true;
	}
	return result;
}

bool ProviderRouter::probe(std::string *detail)
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		stale_ = true;
	}
	ensureDetected();
	std::string why;
	const std::string id = pick(Capability::Install, &why);
	if(detail)
	{
		*detail = why;
		std::lock_guard<std::mutex> lock(mutex_);
		for(size_t i = 0; i < providers_.size(); ++i)
			if(providers_[i]->id() == id)
				*detail = reports_[i].name + ", port " + std::to_string(reports_[i].info(Capability::Install).port);
	}
	return !id.empty();
}

InstallerResult ProviderRouter::installDirect(const std::vector<std::string> &packageUrls, InstallTaskHandle *handle)
{
	return route(Capability::Install,
		[&](IInstallerBackend &installer) {
			// Cancelled while the installer was looked for: one asked to install from the console's own disk may have no way to stop.
			if(!packageUrls.empty() && startsWith(packageUrls.front(), "/") && thisThreadsWorkIsOver())
				return InstallerResult::failure("cancelled");
			return installer.installDirect(packageUrls, handle);
		}, true);
}

InstallerResult ProviderRouter::installFromReferenceJson(const std::string &url, InstallTaskHandle *handle)
{
	return route(Capability::Install,
		[&](IInstallerBackend &installer) { return installer.installFromReferenceJson(url, handle); }, true);
}

InstallerResult ProviderRouter::isExists(const std::string &titleId, bool *exists, int64_t *size)
{
	return route(Capability::Uninstall,
		[&](IInstallerBackend &installer) { return installer.isExists(titleId, exists, size); });
}

InstallerResult ProviderRouter::taskProgress(int taskId, TaskProgress *progress)
{
	return followUp([&](IInstallerBackend &installer) { return installer.taskProgress(taskId, progress); });
}

InstallerResult ProviderRouter::findTask(const std::string &contentId, TaskSubType subType, int *taskId)
{
	return route(Capability::InstallQueue,
		[&](IInstallerBackend &installer) { return installer.findTask(contentId, subType, taskId); });
}

InstallerResult ProviderRouter::startTask(int taskId)
{
	return followUp([&](IInstallerBackend &installer) { return installer.startTask(taskId); });
}

InstallerResult ProviderRouter::stopTask(int taskId)
{
	return followUp([&](IInstallerBackend &installer) { return installer.stopTask(taskId); });
}

InstallerResult ProviderRouter::pauseTask(int taskId)
{
	return followUp([&](IInstallerBackend &installer) { return installer.pauseTask(taskId); });
}

InstallerResult ProviderRouter::resumeTask(int taskId)
{
	return followUp([&](IInstallerBackend &installer) { return installer.resumeTask(taskId); });
}

InstallerResult ProviderRouter::unregisterTask(int taskId)
{
	return followUp([&](IInstallerBackend &installer) { return installer.unregisterTask(taskId); });
}

InstallerResult ProviderRouter::followAgain(int taskId, const std::string &uri)
{
	return route(Capability::Install,
		[&](IInstallerBackend &installer) { return installer.followAgain(taskId, uri); }, true);
}

InstallerResult ProviderRouter::uninstallGame(const std::string &titleId)
{
	return route(Capability::Uninstall, [&](IInstallerBackend &installer) { return installer.uninstallGame(titleId); });
}

InstallerResult ProviderRouter::uninstallPatch(const std::string &titleId)
{
	return route(Capability::Uninstall, [&](IInstallerBackend &installer) { return installer.uninstallPatch(titleId); });
}

InstallerResult ProviderRouter::uninstallAdditionalContent(const std::string &contentId)
{
	return route(Capability::Uninstall,
		[&](IInstallerBackend &installer) { return installer.uninstallAdditionalContent(contentId); });
}

InstallerResult ProviderRouter::uninstallTheme(const std::string &contentId)
{
	return route(Capability::Uninstall,
		[&](IInstallerBackend &installer) { return installer.uninstallTheme(contentId); });
}

bool ProviderRouter::followsTasks() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	if(sticky_ >= 0)
		return providers_[static_cast<size_t>(sticky_)]->installer()->followsTasks();
	for(size_t i : order())
		if(i < reports_.size() && reports_[i].offers(Capability::Install) && providers_[i]->installer())
			return providers_[i]->installer()->followsTasks();
	return true;
}

bool ProviderRouter::onlyFromConsole()
{
	ensureDetected();
	std::lock_guard<std::mutex> lock(mutex_);
	for(size_t i : order())
		if(i < reports_.size() && reports_[i].offers(Capability::Install) && providers_[i]->installer())
			return providers_[i]->installer()->onlyFromConsole();
	return false;
}

} // namespace orbislink::provider
