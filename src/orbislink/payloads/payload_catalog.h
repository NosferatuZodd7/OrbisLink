// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/net/http_client.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace orbislink {
namespace payloads {

// The community list of PS5 payloads PLK's Payload Manager reads
// (itsPLK/ps5-payloads-mirror): each one's latest release, mirrored, with
// its SHA-256 and where it really comes from.
constexpr const char *kCatalogUrl = "https://itsplk.github.io/ps5-payloads-mirror/payloads.json";

struct CatalogPayload
{
	std::string name;
	std::string filename;
	std::string url;          // the mirrored file
	std::string source;       // its author's releases page
	std::string sourceDirect; // the same file at its author's
	std::string description;
	std::string lastUpdate;
	std::string version;
	std::string category;
	std::string checksum;     // SHA-256, lower-case hex
	// Only for a tool taken from its author's own release (below): its
	// repository, and its licence as the repository states it ("" for none).
	std::string origin;
	std::string licence;
	std::string tag; // its release's tag, as published
	// The newest PS5 firmware it is for, as its author gives it (0x1360 is
	// 13.60); 0 when that is not known.
	uint16_t newestFirmware = 0;
	bool newerThanList = false; // from its author's release: the list has an older one (below)
};

// The list as published; entries without a name, file or address are
// left out, and so is anything but a plain file name, and anything
// barredFromList says.
std::vector<CatalogPayload> parseCatalog(const std::string &json, std::string *error);

// What the community list is never used for, whatever it lists: the bypass
// tools (kstuff in every form, Titan Core) and etaHEN (each only from its
// author's own releases, below), the firmware-library sideloaders (fakelibs,
// BackPork), HyperHEN (it carries them and a hypervisor exploit), the exploits, and the
// hypervisor exploit and the Linux and Windows loaders. Found anywhere in the
// entry's name, file and addresses, whatever the case and separators; only
// "lapse" must stand as a word of its own.
bool barredFromList(const CatalogPayload &payload);

// Its page, for the library's button: "" for the few whose own page links to
// exploits (they stay in the list, unlinked).
std::string pageOf(const CatalogPayload &payload);

// ── The list is made once a day: what came out since is taken from its author.

// Which version is the newer, as far as their text tells: 1 for `a`, -1 for `b`, 0 when they are the same. Nothing when
// it cannot be told: "0.4" and "0.4a", "2.0.8" and "2.0.8-sdk-src", or numbers and letters that disagree, as
// "1.17beta13b" and the "1.7beta14a" that came out after it.
std::optional<int> versionOrder(const std::string &a, const std::string &b);

// `listed` as its author's latest release (GitHub's API) has it: the same file, from the same repository, with the
// SHA-256 GitHub gives of it. False (with why) when the release is not newer, that cannot be told, or its file cannot be
// told or checked.
bool newerFromAuthor(const CatalogPayload &listed, const std::string &releaseJson, CatalogPayload *out, std::string *why);

// Asks each entry's author (GitHub) for their latest release, and puts the newer ones in the list. Only those with
// another version than the list's cost a request to GitHub's API, which answers 60 an hour. Back: "name version (the
// list's)" of what their authors have, not known to be older, and was not taken. `allAsked` is false when GitHub was out
// of reach or refused: those it said nothing of keep what `before` had from their author. The next call begins after them.
using AskAuthor = std::function<HttpResponse(const std::string &url, bool followRedirects)>;
std::vector<std::string> takeNewerFromAuthors(std::vector<CatalogPayload> *list, const AskAuthor &ask,
	bool *allAsked = nullptr, const std::vector<CatalogPayload> &before = {});

// The list read again keeps what it had from an author that is newer still, for as long as the author is not asked.
void keepNewer(std::vector<CatalogPayload> *list, const std::vector<CatalogPayload> &before);

// A tool taken from its author's own GitHub release, never from the list.
struct OfficialTool
{
	const char *name;       // as the library shows it
	const char *repository; // its author's repository
	const char *latest;     // its latest release, from GitHub's API
	const char *newest;     // the newest, pre-releases too (when "latest" has none)
	const char *licence;    // as its repository states it; "" when it states none
	const char *description;
	// Optional: the SHA-256 of a release's asset, hashed by hand from that
	// release, in SHA256SUMS form; its tag. Used where the release publishes
	// no SHA-256; where it does, the two must agree.
	const char *pinnedTag;
	const char *pinnedSums;
	uint16_t newestFirmware = 0; // CatalogPayload's
};

#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
// The tools offered, in builds with ORBISLINK_WITH_PAYLOAD_FETCH only: a
// build without it has none of their addresses, whatever its build type.

// Titan Core (devchmod/TITAN-CORE, GPL-3.0): starts installed PS5 fake
// packages on firmware 12.00–13.60. kstuff-ng 1.00 or newer does too: one or
// the other, not both.
constexpr OfficialTool kTitanCore { "TITAN-CORE", "https://github.com/devchmod/TITAN-CORE",
	"https://api.github.com/repos/devchmod/TITAN-CORE/releases/latest",
	"https://api.github.com/repos/devchmod/TITAN-CORE/releases?per_page=1", "GPL-3.0",
	"Starts installed PS5 fake packages on firmware up to 13.60 (kstuff-lite and ShadowMountPlus inside). "
	"Experimental.",
	"", "", 0x1360 };
// kstuff-lite (EchoStretch/kstuff-lite): the kernel patches that let PS5 fake
// packages run. Its repository has no licence file (checked at v1.11). Like
// Titan Core, offered only when its release gives a SHA-256 (a checksums
// file, or GitHub's digest of the asset); never unchecked.
constexpr OfficialTool kKstuffLite { "kstuff-lite", "https://github.com/EchoStretch/kstuff-lite",
	"https://api.github.com/repos/EchoStretch/kstuff-lite/releases/latest",
	"https://api.github.com/repos/EchoStretch/kstuff-lite/releases?per_page=1", "",
	"Kernel patches that let PS5 fake packages (fPKG) run. Not for firmware 14.10 or newer (checked at v1.11). Do not "
	"load it together with another kstuff. Experimental.",
	"", "", 0x1400 };
// etaHEN (etaHEN/etaHEN, GPL-3.0 as its README says): its releases hold a
// .bin ("etaHEN-2.5B.bin", tag "2.5B").
constexpr OfficialTool kEtaHen { "etaHEN", "https://github.com/etaHEN/etaHEN",
	"https://api.github.com/repos/etaHEN/etaHEN/releases/latest",
	"https://api.github.com/repos/etaHEN/etaHEN/releases?per_page=1", "GPL-3.0",
	"etaHEN: a PS5 homebrew enabler.",
	"", "" };
constexpr const OfficialTool *kOfficialTools[] = { &kTitanCore, &kKstuffLite, &kEtaHen };
#endif

// The release as GitHub describes it, and its checksums file ("" when it
// has none): the entry for its payload (the .elf or .bin named after the
// tool, else its .elf), checksum included — from the checksums
// file when the release has one (refused if it is not at the release's own
// address, empty or does not list the file), else from GitHub's digest of
// the asset ("sha256:<hex>"), else from a hash pinned for that release. False (with why) when none gives one, the
// digest is not a SHA-256, a pin disagrees, or a file is not at the tool's
// own repository: a payload whose checksum is not known is never offered.
bool fromRelease(const OfficialTool &tool, const std::string &releaseJson, const std::string &sha256sums,
	CatalogPayload *out, std::string *error);
// Whether a release file's address is exactly
// <repository>/releases/download/<tag>/<name>, with nothing in the tag or
// name that a URL reads as another place ("..", "%", "?", "#", slashes).
// Scheme, host, owner and repository in any case (as GitHub reads them);
// the tag and the name exactly.
bool fromItsRepository(const OfficialTool &tool, const std::string &tag, const std::string &name,
	const std::string &url);
// The address of the release's checksums file ("" when it has none, or it
// is not at the tool's own repository).
std::string checksumsUrl(const OfficialTool &tool, const std::string &releaseJson);

// Whether downloaded bytes are the file the entry vouches for: their
// SHA-256 is its checksum. An entry of the list without one is taken as it
// is; a tool from its author's release never is. Else why, for the log.
bool matchesChecksum(const CatalogPayload &payload, const std::string &bytes, std::string *why);

// Trust on first use, per release: `pins` keeps, for each tool and release
// tag, the SHA-256 first verified for it. A release's file should never
// change, so that tag — or one that reads as the same version ("v1.0",
// "V1.0", "1.0") — is never taken with another one: false (with why) when
// the entry's checksum is not the one kept. Entries of the list: always true.
bool keepsItsPin(const std::map<std::string, std::map<std::string, std::string>> &pins,
	const CatalogPayload &payload, std::string *why);
// After a verified download: keeps the entry's SHA-256 for its tool and tag,
// unless one is kept already (never replaced).
void pinOnFirstUse(std::map<std::string, std::map<std::string, std::string>> *pins, const CatalogPayload &payload);

// Whether a tool's release may be downloaded without asking first: the user
// agreed to that exact tag, or to an earlier one and let it update by itself
// (an older one, as when the one agreed to was taken down, asks).
bool fetchAgreed(const std::string &agreedTag, bool autoUpdate, const std::string &tag);

// What PLK's Payload Manager keeps beside each payload it installs
// ("<file>.json"), so a payload put there by OrbisLink reads the same in it.
std::string detailsJson(const CatalogPayload &payload, const std::string &downloadedAt);

// The name and version in such a file ("" when it has none).
void readDetails(const std::string &json, std::string *name, std::string *version);

// Whether a file on the console is this payload: its catalog file name,
// or its name followed by a version or the extension
// ("kstuff-lite_v1.10.elf", "ftpsrv.elf"), whatever the case.
bool isFileOf(const CatalogPayload &payload, const std::string &fileName);

// ── An autoload list (the autoloader's and PLDMGR's autoload.txt) as a
// sequence: each file with the wait before it.
struct AutoloadStep
{
	std::string name;
	int delayMs = 0;
};
std::vector<AutoloadStep> autoloadSteps(const std::string &text);
// Written back: "!<ms>" before each that waits, one name per line. Comments
// and instructions to the autoloader ("@sync") are kept at the top.
std::string autoloadText(const std::vector<AutoloadStep> &steps, const std::string &previous);

} // namespace payloads
} // namespace orbislink
