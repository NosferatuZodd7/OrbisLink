// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/nova/nova_credentials.h"
#include "orbislink/nova/nova_release.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace orbislink {

// "Connect NOVA": puts the NOVA Runtime on a console that already has a
// jailbreak (nexHEN, GoldHEN, etaHEN…) and pairs this PC with it, in one go
// (docs/NOVA_INTEGRATION.md, "Connect NOVA"). The maintainer's rules:
// - L3: the ELF goes to the jailbreak's ELF loader, which hands the payload's
//   stdout back on the same connection; the pairing code is read there.
// - One NOVA for every app: a Bridge that already answers is used, never sent
//   a second one, unless the user sends a newer release and the one that runs
//   makes room for it (its hello's `replaceable`); it is looked for first and
//   again right before sending, and when that cannot be told nothing is sent. This
//   PC, if not paired with it, pairs by the code that NOVA shows on the
//   console's screen (NovaLink::codeOnScreen()).
// - The ELF is NOVA-HEN's newest pre-release for that console, found, checked
//   and kept by nova_release.h, or a file the user picks on this PC: that one
//   must start like an ELF, is sent as it is, and its SHA-256 goes to the log.
// - LAN access is turned on by merging `bridge.lan_enabled` into the
//   console's /data/nova/config.json over FTP (backup first, validated before
//   the upload, never the whole file replaced).
// - All of it only once the user said yes, for that console, to where NOVA
//   comes from, its licence and traffic that is not encrypted.
// Every call blocks: run it off the GUI thread.

enum class NovaSetupStage { Checking, Downloading, EnablingLan, TurningOn, Confirming, Sending, Starting, Pairing, LoggingIn,
	Removing };

// Files on the console, over the jailbreak's FTP server. A missing file is
// not an error: read() says *exists = false, remove() succeeds. A read() that
// fails says in *exists whether the console answered at all. write()
// replaces the file whole or leaves it as it was; with `was`, only while it
// still holds that text ("" for none).
struct NovaConsoleFiles
{
	std::function<bool(const std::string &path, std::string *text, bool *exists, std::string *why)> read;
	std::function<bool(const std::string &path, const std::string &text, const std::string *was, std::string *why)> write;
	std::function<bool(const std::string &path, std::string *why)> remove;
	// Optional: the paths of what an app that stopped between two renames left aside of `path`; this installation's first.
	std::function<bool(const std::string &path, std::vector<std::string> *found, std::string *why)> leftAside;
};

// NOVA's functions that are off on the console until its settings turn them
// on: true turns one on, false leaves it as it is. This app never turns one
// off there, as another app may use it. Reading the console's files
// (features.files) is blocked by the maintainer: not here, and never written.
struct NovaFunctions
{
	bool diskSpace = false; // features.disk_space: the disks' free space
	bool notices = false;   // features.notify: notices on the console's screen
	// Registering this PC for Remote Play with no PIN typed (a PS5's) takes both (PROTOCOL.md §10.8).
	bool screenApproval = false; // features.screen_approval: a code on the screen may give a privileged permission
	bool remotePlay = false;     // features.remote_play
	bool enablers = false;       // features.enablers: which jailbreak runs
	bool temperatures = false;   // features.temperatures: the console's own sensors, read-only
	// Turning the console off or restarting it, and its own queue of installs: each takes screenApproval too.
	bool power = false;    // features.power
	bool installs = false; // features.installs
	bool any() const { return diskSpace || notices || screenApproval || remotePlay || enablers || temperatures || power || installs; }
};

// The settings on the console are not the ones the apps last saved a copy of (SettingsDiffer): which ones stay.
enum class NovaSettingsChoice { Ask, KeepThere, BringBack };

struct NovaSetupTarget
{
	std::string consoleId; // the console list's host-id, "" when not known
	std::string host;
	std::string console; // "ps4" or "ps5", its own type; "" when it never said
	uint16_t loaderPort = 9021; // the jailbreak's ELF loader (nexHEN's elfldr)
	uint16_t bridgePort = 7710;
	std::string clientName = "OrbisLink";
	// Pair again, asking for the notices permission too, although this PC is
	// paired: the pairing it has is replaced only once the new one is complete.
	bool notices = false;
	// Written with the LAN access just before NOVA is sent, so they work at once.
	NovaFunctions functions;
	int connectTimeoutMs = 3000;
	int helloWaitMs = 3000;   // for one that may run already, asked twice; Windows takes 2 s to say that a port refuses
	int bridgeWaitMs = 20000; // for NOVA to answer once the ELF is in
	int replaceWaitMs = 30000; // the same, when one that runs leaves first: NOVA itself gives up after 17 s
	int codeWaitMs = 10000;   // for the pairing code on the loader connection
	std::function<bool(std::string *why)> mayChange; // optional; PayloadSender::Options
	std::function<bool()> inUse; // optional: what the app has open with that console, so a NOVA that runs is not replaced (InUse)
};

struct NovaSetupDeps
{
	NovaConsoleFiles files;
	NovaReleaseDeps release;
	std::string credentialsPath; // nova-devices.json
	std::function<void(NovaSetupStage)> stage; // optional
	NovaSettingsChoice settings = NovaSettingsChoice::Ask;
	// How long after a change of the settings they are read again: another app, or NOVA, may have written its own over it.
	int settleMs = 5000;
	// Optional: true stops Connect and Reconnect (Cancelled) while they check and
	// download. Once the console is about to be touched they go on to their end:
	// stopping there would leave LAN access on, or a NOVA no one is paired with.
	const std::atomic<bool> *cancel = nullptr;
};

// The real one: the console's FTP server (the jailbreak's).
NovaConsoleFiles novaFtpFiles(const std::string &host, uint16_t ftpPort,
	std::function<bool(std::string *why)> mayChange); // FtpClient::Config; never left out: another console may answer there by now

// The paths NOVA-HEN keeps on the console.
constexpr const char *kNovaConfigPath = "/data/nova/config.json";
constexpr const char *kNovaConfigBackupPath = "/data/nova/config.json.orbislink-backup"; // one, whichever app
constexpr const char *kNovaConfigTvBackupPath = "/data/nova/config.json.orbislink-tv-backup"; // OrbisLink TV's, until 0.1.2
constexpr const char *kNovaDevicesPath = "/data/nova/devices.json";

// Merges bridge.lan_enabled (when given) and `functions` into a NOVA-HEN config
// (schema 2) and keeps everything else as it was. `current` empty: no file yet,
// a minimal one is made. False (and *why) when it is not a JSON object of
// schema 2, or when the result does not read back as intended: nothing is
// uploaded then.
bool mergeNovaConfig(const std::string &current, std::optional<bool> lanEnabled, const NovaFunctions &functions,
	std::string *merged, std::string *why);

// "NOVA pairing code for '<client>': 123456" (NOVA-HEN's ps4/ps5 platform),
// only for this client's name. The code, or "".
std::string novaPairingCodeFrom(const std::string &line, const std::string &clientName);

// -1, 0 or 1, comparing dotted numbers ("0.1.10" > "0.1.9"); text after the
// numbers is ignored.
int compareNovaVersions(const std::string &a, const std::string &b);

// Connect NOVA: checks, gets the ELF, turns LAN access on, sends the ELF,
// pairs through the loader's output and saves the pairing. With no ELF loader
// answering it stops before the download. `agreed`: the user's yes. The ELF is
// `pickedFile` (a UTF-8 path on this PC) or, when that is "", the newest
// release; the one kept on this PC stands in for it only when GitHub cannot
// be reached (the result says so). An older release that runs and can leave for
// it is replaced, the pairing stays; one that cannot is RestartFirst, and a
// picked file replaces none (FileUnknown). Already paired and answering: logs in and
// stops there (with target.notices: StillRunning, as that pairing is made by
// the code on the console's screen).
NovaSetupResult connectNova(const NovaSetupTarget &target, const std::string &pickedFile, bool agreed,
	const NovaSetupDeps &deps);

// Only looks: logs in to one that runs and is paired with this PC, and says what
// else it found; NotRunning when none does. Nothing is sent or written.
NovaSetupResult lookForNova(const NovaSetupTarget &target, const NovaSetupDeps &deps);

// Reconnect NOVA after the console restarted: sends the last good ELF kept on
// this PC (when no Bridge answers) and logs in with the saved pairing; no new
// pairing, no internet. With the console's LAN access off, LanOff: nothing is
// written or sent. Its files are changed only for `functions`, after that check.
NovaSetupResult reconnectNova(const NovaSetupTarget &target, const NovaSetupDeps &deps);

// Sends NOVA's toolbox to a PS5 whose NOVA answers and is paired with this PC, and waits until it says that it started;
// nothing when it runs already. Never beside another enabler: NOVA is asked which ones run, before the download and again
// right before sending, and the toolbox looks by itself as it starts. One that NOVA cannot tell is EnablerUnknown, unless
// `whileUnknown`, the user's yes (HyperHEN never shows, so it alone asks nothing).
NovaSetupResult sendNovaToolbox(const NovaSetupTarget &target, bool whileUnknown, const NovaSetupDeps &deps);

// Turns NOVA's functions on in the console's config.json, whether NOVA
// runs or not, with all that changing the LAN access takes. NOVA reads
// its settings only as it starts, so one that runs changes nothing before the
// console is restarted and NOVA connected again.
NovaSetupResult setNovaFunctions(const NovaFunctions &functions, const NovaSetupDeps &deps);

// Remove NOVA and forget devices: deletes the console's devices.json, turns
// LAN access off (merged, with a backup) and forgets this PC's pairing.
NovaSetupResult removeNova(const NovaSetupTarget &target, bool confirmed, const NovaSetupDeps &deps);

} // namespace orbislink
