// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/installer/installer_backend.h"
#include "orbislink/providers/console_said.h"
#include "orbislink/providers/nova_probe.h"
#include "orbislink/providers/provider_vocabulary.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace orbislink::provider {

// The console the providers talk to. Each payload's own ports, routes and
// formats are known only to its adapter (docs/PROVIDERS.md).
struct ProviderTarget
{
	std::string host;
	bool ps5 = false;
	// The user's installer port: where flatz's installer, etaHEN's DPI v2
	// and nexHEN's package server are asked.
	uint16_t installerPort = 12800;
	int timeoutMs = 10000;     // one request
	int probeTimeoutMs = 4000; // one detection request
	int maxAttempts = 3;       // a request nothing answers is sent again after 1 s, 2 s, 4 s
	int backoffBaseMs = 1000;

	// The setting is one for every console: on a PS4, a payload loader may
	// listen on the PS5's 9090, so it is never asked there, nor on one saved
	// as a PS5 that turns out to be a PS4. May wait for the console to say it.
	uint16_t askedPort() const { return installerPort != 9090 || (ps5 && takesPs5Port(host)) ? installerPort : 12800; }
};

// What says which jailbreak runs.
enum class JailbreakBy : uint8_t { Unknown, Api, Greeting, Port, RpiAndFolder, Folder, Nova };

// Which jailbreak a console runs, and which installer answers (tellJailbreak
// decides).
struct Jailbreak
{
	std::string name;    // "GoldHEN", "etaHEN", "nexHEN", "OnionHEN"; "" when it is not known which
	std::string version; // its own, from its greeting; "" when it does not say it
	JailbreakBy by = JailbreakBy::Unknown;
	std::string installer; // the id of the provider whose installer answers; "" when none does
	std::vector<std::string> folders; // the known ones in /data, looked for when nothing names it
	std::vector<std::string> together; // more than one runs at once: all of them, which can get in each other's way

	// It named itself, or NOVA sees it run; otherwise `name` is from the folder it once left in /data.
	bool answered() const
	{
		return by == JailbreakBy::Api || by == JailbreakBy::Greeting || by == JailbreakBy::Port || by == JailbreakBy::Nova;
	}
	// The same, or more than one and no name.
	bool seen() const { return answered() || !together.empty(); }

	// "ps4" or "ps5", for a console whose type is not known; "" for a nexHEN
	// known only by its folder or by NOVA: it runs on both (the Remote Package
	// Installer, on a PS4 alone).
	const char *kind() const
	{
		const auto is = [this](const char *hen) {
			return name == hen || std::find(folders.begin(), folders.end(), hen) != folders.end()
				|| std::find(together.begin(), together.end(), hen) != together.end();
		};
		if(is("etaHEN") || is("OnionHEN"))
			return "ps5";
		return name == "nexHEN" && (by == JailbreakBy::Folder || (by == JailbreakBy::Nova && installer != "goldhen")) ? "" : "ps4";
	}

	bool operator==(const Jailbreak &other) const
	{
		return name == other.name && version == other.version && by == other.by && installer == other.installer
			&& folders == other.folders && together == other.together;
	}
	bool operator!=(const Jailbreak &other) const { return !(*this == other); }
};

// What is said of the answer on DPI v2's port when it is OnionHEN's package
// installer plugin: it names who runs, and takes no addresses to install.
constexpr const char *kOnionHenPage = "OnionHEN's package installer";

// What an installer said when it was asked.
struct InstallerAnswer
{
	bool ok = false;
	std::string detail;
};

// What the app's other checks found; no provider asks for it again.
struct ProviderFacts
{
	bool ftpOk = false;
	uint16_t ftpPort = 0;
	std::string ftpGreeting;
	// Both filled by findJailbreak: the installers that tell the jailbreaks
	// apart, by provider id.
	Jailbreak jailbreak;
	std::map<std::string, InstallerAnswer> installers;
	NovaHello nova;
	std::string choice = "auto";   // the provider set for this console
	uint16_t klogPort = 3232;      // the Logs page's port
};

// What is said of an installer port that answers and refuses; the code follows, " (HTTP 403)".
extern const char *const kNotAccepted;
// What answered on the port where `id`'s installer was asked ("": any's), without being it or refusing. Empty: nothing did.
std::string answeredInstead(const ProviderFacts &facts, const std::string &id);

// Whether what stands behind a capability answered when it was detected.
enum class Reach : uint8_t { Answered, Silent, NotChecked };
const char *toString(Reach reach); // "answered", "silent", "not-checked"

struct CapabilityInfo
{
	Support support = Support::Unsupported;
	Reach reach = Reach::NotChecked;
	uint16_t port = 0;
	std::string note; // why not, or how (English, marked for translation)
};

struct ProviderReport
{
	std::string id;   // "nova", "goldhen", "nexhen", "etahen", "prospero", "generic"
	std::string name; // what the panel calls it
	bool present = false;
	std::string version;    // as the payload reports it; "" when it does not
	std::string detectedBy; // English, marked for translation
	std::map<Capability, CapabilityInfo> capabilities; // all ten
	// Set when some cannot be known yet, and why (NOVA before this PC logs
	// in: PROVIDER.md §6.2); those stay Unsupported here until then.
	std::string capabilitiesUnknown;

	const CapabilityInfo &info(Capability capability) const;
	CapabilityMap supportMap() const;
	// Present, supported, and not known to be silent.
	bool offers(Capability capability) const;
};

class ConsoleProvider
{
public:
	virtual ~ConsoleProvider() = default;
	virtual std::string id() const = 0;
	virtual std::string displayName() const = 0;
	// The payload versions this adapter was checked against, as the docs
	// give them (docs/PROVIDERS.md, "Supported versions").
	virtual std::string versionsChecked() const = 0;
	// Knocks on its own ports only, never with credentials, and reads the
	// facts it knows. Blocks: call it off the GUI thread.
	virtual ProviderReport detect(const ProviderFacts &facts) = 0;
	// Whether its installer, when this console is asked for it, says which
	// jailbreak runs: findJailbreak asks it once, and detect() reads that.
	virtual bool tellsJailbreak() const { return false; }
	// Its install, uninstall and installQueue operations; nullptr when it
	// has none.
	virtual IInstallerBackend *installer() { return nullptr; }
};

// For an installer that only installs: every other call answers
// NotSupported with `notOffered` (English, marked for translation), without
// asking the console.
class InstallOnlyBackend : public IInstallerBackend
{
public:
	explicit InstallOnlyBackend(std::string notOffered) : notOffered_(std::move(notOffered)) {}

	InstallerResult installFromReferenceJson(const std::string &, InstallTaskHandle *) override { return no(); }
	InstallerResult isExists(const std::string &, bool *, int64_t *) override { return no(); }
	InstallerResult taskProgress(int, TaskProgress *) override { return no(); }
	InstallerResult findTask(const std::string &, TaskSubType, int *) override { return no(); }
	InstallerResult startTask(int) override { return no(); }
	InstallerResult stopTask(int) override { return no(); }
	InstallerResult pauseTask(int) override { return no(); }
	InstallerResult resumeTask(int) override { return no(); }
	InstallerResult unregisterTask(int) override { return no(); }
	InstallerResult uninstallGame(const std::string &) override { return no(); }
	InstallerResult uninstallPatch(const std::string &) override { return no(); }
	InstallerResult uninstallAdditionalContent(const std::string &) override { return no(); }
	InstallerResult uninstallTheme(const std::string &) override { return no(); }

protected:
	InstallerResult no() const { return InstallerResult::error(ErrorKind::NotSupported, notOffered_); }

private:
	std::string notOffered_;
};

// A report with all ten capabilities unsupported, for an adapter to fill.
ProviderReport emptyReport(const std::string &id, const std::string &name);
// Whether `version` is in `checked` (exact match).
bool versionChecked(const std::string &version, const std::vector<std::string> &checked);

// The queue of installs of the NOVA at `host`, once this PC logged in to one that has it and may use it (nova/nova_installer.h);
// null: none any more. makeNovaProvider's installer is whichever is there at each call.
void setNovaInstaller(const std::string &host, std::shared_ptr<IInstallerBackend> installer);
std::shared_ptr<IInstallerBackend> novaInstaller(const std::string &host);

std::unique_ptr<ConsoleProvider> makeNovaProvider(const ProviderTarget &target);
std::unique_ptr<ConsoleProvider> makeGoldHenRpiProvider(const ProviderTarget &target);
std::unique_ptr<ConsoleProvider> makeNexHenProvider(const ProviderTarget &target);
std::unique_ptr<ConsoleProvider> makeEtaHenProvider(const ProviderTarget &target);
// Prospero Manager listens on 7070; `waitMs`: how long an install may take
// to be queued by the console.
std::unique_ptr<ConsoleProvider> makeProsperoProvider(const ProviderTarget &target, uint16_t port = 7070,
	int waitMs = 120000);
std::unique_ptr<ConsoleProvider> makeGenericProvider(const ProviderTarget &target);

// Every provider, in the order the router tries them: NOVA first; then by
// how much of an install each follows (task control, then progress, then
// started only); Generic last.
std::vector<std::unique_ptr<ConsoleProvider>> makeConsoleProviders(const ProviderTarget &target);

// Each provider's id, name and checked versions, in the same order, for
// choosing one and for the credits. Asks the console nothing.
struct ProviderListing
{
	std::string id;
	std::string name;
	std::string versionsChecked;
};
std::vector<ProviderListing> listConsoleProviders();

// Asks the installers that tell the jailbreaks apart, side by side, and
// decides (tellJailbreak); /data is listed over FTP, at most once a minute,
// only when no answer names one, or only port 1337 does. Fills `facts` for detect().
void findJailbreak(const ProviderTarget &target, const std::vector<std::unique_ptr<ConsoleProvider>> &providers,
	ProviderFacts &facts);

// findJailbreak, then every provider's detect(), side by side, in the same order.
std::vector<ProviderReport> detectAll(const ProviderTarget &target,
	const std::vector<std::unique_ptr<ConsoleProvider>> &providers, ProviderFacts &facts);

} // namespace orbislink::provider
