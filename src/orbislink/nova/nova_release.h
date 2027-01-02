// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/net/http_client.h"
#include "orbislink/payloads/payload_catalog.h"

#include <atomic>
#include <functional>
#include <map>
#include <string>

namespace orbislink {

// The NOVA ELF Connect NOVA sends: NOVA-HEN's newest pre-release for the
// console in use, or the last good one kept on this PC (docs/NOVA_INTEGRATION.md,
// "Connect NOVA"). Only in builds with ORBISLINK_WITH_NOVA. The rules are
// those of the tools taken from their authors' releases (payload_catalog.h):
// the official repository only, HTTPS all the way, and the SHA-256 checked and
// kept per release. The user's yes is one per console (nova_setup.h).
// A failed check sends nothing and never falls back to another file.

// Where every release comes from, and its licence: the user says yes to both first.
constexpr const char *kNovaOrigin = "https://github.com/NosferatuZodd7/NOVA-HEN";
constexpr const char *kNovaLicence = "GPL-3.0-or-later";

// In the place of a console's type: NOVA's toolbox for a PS5 (nova-toolbox-ps5.elf), the part that installs and has its menu
// in the console's Settings. The same releases have it, and it is checked, pinned and kept the same way.
constexpr const char *kNovaToolbox = "toolbox-ps5";

// Every way Connect NOVA (this and nova_setup.h) can end.
enum class NovaSetupError
{
	None,
	UnknownConsole,   // the console never said whether it is a PS4 or a PS5
	Cancelled,        // stopped by the user before anything on the console was touched
	Unreachable,      // GitHub could not be reached, and no good file is kept on this PC
	RateLimited,      // GitHub asks to wait
	NotPublished,     // no NOVA-HEN pre-release with the file for this console
	Download,         // GitHub answered, but the list, manifest or ELF could not be downloaded
	BadRelease,       // the release, its manifest and its files do not agree
	AppTooOld,        // its manifest or protocol is newer than this app knows
	NovaTooOld,       // its protocol is older than this app speaks
	HashMismatch,     // size or SHA-256: not the file the manifest, or GitHub's digest, gives
	ReleaseChanged,   // that release was first downloaded with another SHA-256
	NotAgreed,        // the user has not said yes to sending NOVA to this console yet
	NoKeptFile,       // Reconnect: no good file for this console on this PC (any more)
	LocalFile,        // the picked file could not be read or is not an ELF: not sent
	LanOff,           // Reconnect NOVA: turned off on the console since, and turning it on is for Connect NOVA
	JailbreakInactive,// the console's FTP server does not answer
	ConfigRefused,    // /data/nova/config.json is not one the app may merge into
	SettingsDiffer,   // config.json has not the values last saved: nothing changed, the user says which stay
	SettingsNotKept,  // it was changed, and something else changed it back each time
	Files,            // FTP read, backup or upload failed
	PortClosed,       // the ELF loader's port is closed or the console does not answer
	SendDropped,      // the connection to the loader dropped with the ELF on its way
	WrongLoader,      // the loader took the file but NOVA did not answer
	Unclear,          // NOVA's port takes the connection and does not say the hello this app knows: nothing was sent
	NotRunning,       // only looked for, and none runs
	AnotherConsole,   // another console answers at that address now (WhoAnswers): nothing was sent
	AnotherRuns,      // the one sent ended, as another runs there, and that one does not answer this PC
	StartedElsewhere, // a Bridge answers that this PC is not paired with: nothing was sent
	StillRunning,     // to pair again, and a Bridge answers: nothing was sent
	RestartFirst,     // an older one runs that cannot make room for a newer: nothing was sent
	FileUnknown,      // one runs, and the picked file does not say whether it is newer: not sent
	InUse,            // an older one runs, and Remote Play is on with that console: nothing was sent, the user says whether to
	NotReplaced,      // the one sent is newer, and the older one goes on
	OldElf,           // the Bridge running is older than the release sent
	NoCode,           // NOVA gave no pairing code: refused to, or not on the loader connection
	Pairing,          // the Bridge refused the pairing or the login
	NotConfirmed,     // removing NOVA needs the user's confirmation
	OtherEnabler,     // the toolbox never runs beside another one (nexHEN…), which is `other`: nothing was sent
	EnablerUnknown,   // NOVA cannot tell whether another one runs: nothing was sent, the user says whether to
	ToolboxRefused,   // the toolbox was sent and did not start
};

struct NovaSetupResult
{
	NovaSetupError error = NovaSetupError::None;
	std::string detail;        // for the log (English); never a secret or the code
	std::string bridgeVersion; // the hello's, when a Bridge answered
	// NOVA-HEN's release found or sent (its tag empty: none, or a picked file).
	payloads::CatalogPayload release;
	bool wroteConfig = false; // config.json was changed: false when it had it all already
	bool replaced = false; // the one sent took the place of an older one
	bool stays = false; // it failed, and the NOVA that ran goes on as it was
	bool kept = false; // `release` is the one kept on this PC: GitHub could not be reached
	std::string other; // the enabler that runs (OtherEnabler)
	bool ok() const { return error == NovaSetupError::None; }
};
// That failure, said in the log too.
NovaSetupResult novaSetupFail(NovaSetupError error, const std::string &detail);

struct NovaReleaseDeps
{
	// Downloads `url`, at most `maxBytes`; every redirect stays on HTTPS.
	std::function<HttpResponse(const std::string &url, size_t maxBytes)> download;
	// What the settings hold (Settings::payloadPins, under "nova-hen-ps4" and "nova-hen-ps5"), and how a release's hash gets there.
	std::map<std::string, std::map<std::string, std::string>> pins;
	std::function<void(const payloads::CatalogPayload &)> keepPin;
	std::string keptFolder; // where the last good file of each console type is kept
};

// The real download (HttpClient); `cancel` turning true stops it.
HttpResponse novaDownload(const std::string &url, size_t maxBytes, const std::atomic<bool> *cancel = nullptr);
std::string defaultNovaKeptFolder();

// `console` is "ps4" or "ps5", the console's own type; anything else is
// UnknownConsole. The newest release: found, checked against its manifest
// (nova-hen-manifest.json, schema 1) and GitHub's digest, downloaded, checked
// again, pinned and kept. Blocks: off the GUI thread.
NovaSetupResult newestNovaElf(const std::string &console, const NovaReleaseDeps &deps, std::string *elf);

// That release, found and checked the same way, to say which one it is: the
// ELF is not downloaded, and nothing is kept.
NovaSetupResult newestNovaRelease(const std::string &console, const NovaReleaseDeps &deps);

// The tag of the file this app can use that is kept for that console type,
// without reading the file itself; "" when none is.
std::string keptNovaTag(const std::string &console, const std::string &folder);
bool novaElfKept(const std::string &console, const std::string &folder);
// That file, its size and SHA-256 checked again, and that SHA-256 against the one
// pinned for its release (`deps.pins`). One that fails is forgotten.
NovaSetupResult keptNovaElf(const std::string &console, const NovaReleaseDeps &deps, std::string *elf);

} // namespace orbislink
