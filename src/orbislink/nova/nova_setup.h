// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/nova/nova_credentials.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbislink {

// "Connect NOVA": puts the NOVA Runtime on a console that already has a
// jailbreak (nexHEN, GoldHEN, etaHEN…) and pairs this PC with it, in one go
// (docs/NOVA_INTEGRATION.md, "Connect NOVA"). The maintainer's rules:
// - L3: NOVA pairs only through the loader's output. The ELF goes to the
//   jailbreak's ELF loader, which hands the payload's stdout back on the same
//   connection; the pairing code is read there. A Bridge started some other
//   way cannot show this PC a code: the console has to be restarted and NOVA
//   connected from the app.
// - A downloaded ELF comes only from NOVA-HEN's GitHub Releases, at the URL
//   and SHA-256 pinned in nova_setup.cpp; a download whose hash was not
//   checked is never sent. Until NOVA-HEN publishes a release (none is pinned
//   yet), the user picks a NOVA ELF on this PC instead: it must start like an
//   ELF, is sent as it is, and its SHA-256 goes to the log (testing builds
//   only, marked experimental).
// - LAN access is turned on by merging `bridge.lan_enabled` into the
//   console's /data/nova/config.json over FTP (backup first, validated before
//   the upload, never the whole file replaced), and only once the user has
//   accepted that the traffic is not encrypted (home network only).
// Every call blocks: run it off the GUI thread.

// The NOVA ELF the app sends: NOVA-HEN's release pinned in this build (empty
// until NOVA-HEN publishes one), or a file the user picked on this PC.
struct NovaElfRelease
{
	std::string url;     // https://github.com/NosferatuZodd7/NOVA-HEN/releases/download/<tag>/<file>.elf
	std::string sha256;  // 64 lowercase hex digits of that file
	std::string version; // the Bridge version it reports in its hello ("0.1.0")
	std::string localFile; // a NOVA ELF on this PC (UTF-8 path): used instead of url, no pinned hash
	bool pinned() const;   // url and sha256 are a NOVA-HEN release
	bool usable() const;   // pinned, or a local file was picked
};
NovaElfRelease pinnedNovaElf(bool ps5);

enum class NovaSetupError
{
	None,
	NotPublished,     // no NOVA-HEN release pinned in this build, and no file picked
	LocalFile,        // the picked file could not be read or is not an ELF: not sent
	Download,         // the ELF could not be downloaded
	HashMismatch,     // it was, but its SHA-256 is not the pinned one: not sent
	LanNotConfirmed,  // the unencrypted-traffic warning was not accepted
	JailbreakInactive,// the console's FTP server does not answer
	ConfigRefused,    // /data/nova/config.json is not one the app may merge into
	Files,            // FTP read, backup or upload failed
	PortClosed,       // the ELF loader's port is closed or the console does not answer
	WrongLoader,      // the loader took the file but NOVA did not start
	StartedElsewhere, // a Bridge answers that this PC is not paired with (L3)
	OldElf,           // the Bridge running is older than the pinned release
	NoCode,           // NOVA did not print a pairing code on the loader connection
	Pairing,          // the Bridge refused the pairing or the login
	NotConfirmed,     // removing NOVA needs the user's confirmation
};

struct NovaSetupResult
{
	NovaSetupError error = NovaSetupError::None;
	std::string detail;        // for the log (English); never a secret or the code
	std::string bridgeVersion; // the hello's, when a Bridge answered
	bool ok() const { return error == NovaSetupError::None; }
};

enum class NovaSetupStage { Checking, Downloading, EnablingLan, Sending, Starting, Pairing, LoggingIn, Removing };

// Files on the console, over the jailbreak's FTP server. A missing file is
// not an error: read() says *exists = false, remove() succeeds.
struct NovaConsoleFiles
{
	std::function<bool(const std::string &path, std::string *text, bool *exists, std::string *why)> read;
	std::function<bool(const std::string &path, const std::string &text, std::string *why)> write;
	std::function<bool(const std::string &path, std::string *why)> remove;
};

struct NovaSetupTarget
{
	std::string consoleId; // the console list's host-id, "" when not known
	std::string host;
	uint16_t loaderPort = 9021; // the jailbreak's ELF loader (nexHEN's elfldr)
	uint16_t bridgePort = 7710;
	std::string clientName = "OrbisLink";
	int connectTimeoutMs = 3000;
	int bridgeWaitMs = 20000; // for NOVA to answer once the ELF is in
	int codeWaitMs = 10000;   // for the pairing code on the loader connection
};

struct NovaSetupDeps
{
	NovaConsoleFiles files;
	// Downloads `url` (following redirects); false and *why on failure.
	std::function<bool(const std::string &url, std::vector<uint8_t> *bytes, std::string *why)> download;
	std::string credentialsPath; // nova-devices.json
	std::function<void(NovaSetupStage)> stage; // optional
	const std::atomic<bool> *cancel = nullptr; // optional
};

// The real ones: the console's FTP server (the jailbreak's), and an HTTPS
// download that follows GitHub's redirects.
NovaConsoleFiles novaFtpFiles(const std::string &host, uint16_t ftpPort);
bool novaDownload(const std::string &url, std::vector<uint8_t> *bytes, std::string *why);

// The paths NOVA-HEN keeps on the console.
constexpr const char *kNovaConfigPath = "/data/nova/config.json";
constexpr const char *kNovaConfigBackupPath = "/data/nova/config.json.orbislink-backup";
constexpr const char *kNovaDevicesPath = "/data/nova/devices.json";

// Merges bridge.lan_enabled into a NOVA-HEN config (schema 2) and keeps
// everything else as it was. `current` empty: no file yet, a minimal one is
// made. False (and *why) when it is not a JSON object of schema 2, or when
// the result does not read back as intended: nothing is uploaded then.
bool mergeNovaLanSetting(const std::string &current, bool lanEnabled, std::string *merged, std::string *why);

// "NOVA pairing code for '<client>': 123456" (NOVA-HEN's ps4/ps5 platform),
// only for this client's name. The code, or "".
std::string novaPairingCodeFrom(const std::string &line, const std::string &clientName);

// -1, 0 or 1, comparing dotted numbers ("0.1.10" > "0.1.9"); text after the
// numbers is ignored.
int compareNovaVersions(const std::string &a, const std::string &b);

// Connect NOVA: checks, downloads and checks the ELF, turns LAN access on,
// sends the ELF, pairs through the loader's output and saves the pairing.
// Already paired and answering: logs in and stops there.
NovaSetupResult connectNova(const NovaSetupTarget &target, const NovaElfRelease &release, bool lanConfirmed,
	const NovaSetupDeps &deps);

// Reconnect NOVA after the console restarted: sends the pinned ELF again
// (when no Bridge answers) and logs in with the saved pairing; no new pairing.
NovaSetupResult reconnectNova(const NovaSetupTarget &target, const NovaElfRelease &release,
	const NovaSetupDeps &deps);

// Remove NOVA and forget devices: deletes the console's devices.json, turns
// LAN access off (merged, with a backup) and forgets this PC's pairing.
NovaSetupResult removeNova(const NovaSetupTarget &target, bool confirmed, const NovaSetupDeps &deps);

} // namespace orbislink
