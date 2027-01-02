// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/providers/console_provider.h"

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace orbislink::provider {

// Which provider each action on a console goes through, behind the one
// installer interface the queue and the pages use.
//
// "auto" (the default): for each action, the first provider that offers it,
// in makeConsoleProviders' order (NOVA first, Generic last). A provider that
// cannot do it after all (not supported, version untested, not paired, no
// longer there) hands over to the next; a refusal by the console does not.
// Another id: that provider only. Nothing that can do it: a readable reason,
// and for an install what to do by hand (FTP). Progress and task commands go
// to the provider that started the install. Thread-safe.
class ProviderRouter : public IInstallerBackend
{
public:
	explicit ProviderRouter(const ProviderTarget &target, const std::string &choice = "auto");
	// These providers instead of makeConsoleProviders(target) (tests).
	ProviderRouter(std::vector<std::unique_ptr<ConsoleProvider>> providers, bool ps5,
		const std::string &choice = "auto");

	// "auto", or a provider's id; an unknown id is "auto". Takes effect at the
	// next action; an install under way keeps its provider.
	void setChoice(const std::string &choice);
	std::string choice() const;
	void setFacts(const ProviderFacts &facts);
	// What the status check found, from the same providers in the same
	// order: used instead of asking the console again.
	void adopt(const std::vector<ProviderReport> &reports);
	// The reports, detected first when there are none yet.
	std::vector<ProviderReport> reports();
	// Which jailbreak those reports were made for.
	Jailbreak jailbreak() const;
	// The id of the provider an action would go through now, from the
	// reports it has (it asks the console nothing); "" when none, with why in
	// `why` (English, marked for translation).
	std::string pick(Capability capability, std::string *why = nullptr);

	std::string name() const override { return "console providers"; }
	std::string endpoint() const override { return std::string(); }
	// Asks every provider again; true when one installs. `detail` says which
	// (or why none).
	bool probe(std::string *detail = nullptr) override;

	InstallerResult installDirect(const std::vector<std::string> &packageUrls, InstallTaskHandle *handle) override;
	InstallerResult installFromReferenceJson(const std::string &url, InstallTaskHandle *handle) override;
	// Asked of the providers that uninstall (they say what is installed).
	InstallerResult isExists(const std::string &titleId, bool *exists, int64_t *size) override;
	InstallerResult taskProgress(int taskId, TaskProgress *progress) override;
	InstallerResult findTask(const std::string &contentId, TaskSubType subType, int *taskId) override;
	InstallerResult startTask(int taskId) override;
	InstallerResult stopTask(int taskId) override;
	InstallerResult pauseTask(int taskId) override;
	InstallerResult resumeTask(int taskId) override;
	InstallerResult unregisterTask(int taskId) override;
	InstallerResult followAgain(int taskId, const std::string &uri) override;
	InstallerResult uninstallGame(const std::string &titleId) override;
	InstallerResult uninstallPatch(const std::string &titleId) override;
	InstallerResult uninstallAdditionalContent(const std::string &contentId) override;
	InstallerResult uninstallTheme(const std::string &contentId) override;

	bool followsTasks() const override;
	bool installsFromConsole() const override { return target_.ps5; }
	bool onlyFromConsole() override;

private:
	using Action = std::function<InstallerResult(IInstallerBackend &)>;
	bool ensureDetected(); // whether it had to ask the console
	// Indices to try for an action, in order.
	std::vector<size_t> order() const;
	InstallerResult route(Capability capability, const Action &action, bool starts = false);
	// What the action that started the install uses, else route().
	InstallerResult followUp(const Action &action);
	InstallerResult none(Capability capability) const;

	std::vector<std::unique_ptr<ConsoleProvider>> providers_;
	ProviderTarget target_;
	mutable std::mutex mutex_;
	std::string choice_ = "auto";
	ProviderFacts facts_;
	std::vector<ProviderReport> reports_;
	bool stale_ = true;
	int sticky_ = -1; // the provider that started the install under way
};

} // namespace orbislink::provider
