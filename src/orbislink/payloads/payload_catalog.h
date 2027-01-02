// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/common/tr.h"
#include "orbislink/net/http_client.h"

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace orbislink {
namespace payloads {

// The community list of PS5 payloads PLK's Payload Manager reads
// (itsPLK/ps5-payloads-mirror): each one's latest release, mirrored, with
// its SHA-256 and where it really comes from.
constexpr const char *kCatalogUrl = "https://itsplk.github.io/ps5-payloads-mirror/payloads.json";
// Its pictures: { "icons": { "<icon_key>": "data:image/…;base64,…" } }. A key is a SHA-256: its picture never changes.
constexpr const char *kIconsUrl = "https://itsplk.github.io/ps5-payloads-mirror/icons.json";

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
	uint16_t oldestFirmware = 0; // and the oldest, 0 when nothing says
	bool newerThanList = false; // from its author's release: the list has an older one (below)
	// Its picture's key, 64 hex digits: the list's icon_key, or the SHA-256 of where its author has it. "" for none.
	std::string picture;
	// The name its release gives the file, when it is saved under another and nothing else goes by that one.
	std::string releaseFile;
};

// The list as published; entries without a name, file, address or SHA-256
// are left out, and so is anything but a plain file name, and anything
// barredFromList says.
std::vector<CatalogPayload> parseCatalog(const std::string &json, std::string *error);

// Whether the list's own file is at its author's too, to be taken from there first: not one the list unpacks from an
// archive, and only with a SHA-256 that tells it is the same.
bool authorHasIt(const CatalogPayload &payload);

// The payload's file, from its author's when authorHasIt, and from the list's mirror when the author's does not answer or
// has another SHA-256; the log says which. Back: the last answer, its body the file; empty, with `why`, when its SHA-256 is another one.
using Fetch = std::function<HttpResponse(const std::string &url)>;
HttpResponse downloadPayload(const CatalogPayload &payload, const Fetch &fetch, std::string *why);

// The pictures of `keys` in icons.json: key → its bytes in base64, as they come. One over the limit, or given as anything
// but a PNG, a JPEG or an SVG, is left out.
constexpr size_t kMaxIcons = 4u << 20;
constexpr size_t kMaxPicture = 512u << 10;
std::map<std::string, std::string> picturesOf(const std::string &iconsJson, const std::vector<std::string> &keys);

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

// Where GitHub's API gives the latest release of `listed`'s author; "" when that is not on GitHub.
std::string latestReleaseUrl(const CatalogPayload &listed);

// Asks each entry's author (GitHub) for their latest release, and puts the newer ones in the list. Only those with
// another version than the list's cost a request to GitHub's API, which answers 60 an hour. Back: "name version (the
// list's)" of what their authors have, not known to be older, and was not taken. `allAsked` is false when GitHub was out
// of reach or refused: those it said nothing of keep what `before` had from their author. The next call begins after them.
using AskAuthor = std::function<HttpResponse(const std::string &url, bool followRedirects)>;
std::vector<std::string> takeNewerFromAuthors(std::vector<CatalogPayload> *list, const AskAuthor &ask,
	bool *allAsked = nullptr, const std::vector<CatalogPayload> &before = {});

// What GitHub said of each release, by the address asked, kept on this PC.
struct KeptAnswer
{
	std::string body;
	int64_t at = 0; // seconds since 1970
};
using KeptAnswers = std::map<std::string, KeptAnswer>;
std::string keptAnswersText(const KeptAnswers &kept);
KeptAnswers readKeptAnswers(const std::string &text);

// Asks GitHub through `ask` and keeps what it says. Its API answers 60 an hour: what it said less than an hour ago is not
// asked again, unless the page of the latest release (asked first, not counted) names another tag since; and when it
// refuses, what was kept of that same tag stands.
class AuthorAsker
{
public:
	AuthorAsker(AskAuthor ask, KeptAnswers kept, int64_t now) : ask_(std::move(ask)), kept_(std::move(kept)), now_(now) {}
	HttpResponse operator()(const std::string &url, bool followRedirects);
	// What was kept of that address, however old; "" for nothing.
	std::string keptBody(const std::string &url) const;
	// Without what nobody asked about for a month.
	KeptAnswers kept() const;

private:
	AskAuthor ask_;
	mutable std::mutex mutex_;
	KeptAnswers kept_;
	std::map<std::string, std::string> tags_; // repository → its latest release's tag, as its page said now
	int64_t now_;
};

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
	uint16_t oldestFirmware = 0;
	// How its file's name begins, for a release with several; "": its .elf.
	const char *file = "";
	// A file of the same release that takes over from firmware 14.00 on: with it there, this one is for 13.60 at most.
	const char *file14 = "";
	// Saved as "<name>_<tag>.elf", as the list names its own: the release's name has no version, and
	// "kstuff.elf" is what several different ones are called.
	bool renamed = false;
	// The version is the one in the file's name: its tags read otherwise ("v1.06-p2k.5" is 1.06.5).
	bool versionInFile = false;
	// Its picture in its author's repository ("" for none), and the square of it to show (x, y, side; side 0: all of it).
	const char *picture = "";
	int pictureX = 0, pictureY = 0, pictureSide = 0;
};

// The key a tool's picture is kept under; "" when it has none.
std::string pictureKey(const OfficialTool &tool);

#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
// The tools offered, in builds with ORBISLINK_WITH_PAYLOAD_FETCH only: a
// build without it has none of their addresses, whatever its build type.

// Titan Core (devchmod/TITAN-CORE, GPL-3.0): starts installed PS5 fake
// packages on firmware 12.00–13.60. kstuff-ng 1.00 or newer does too: one or
// the other, not both.
constexpr OfficialTool kTitanCore { "TITAN-CORE", "https://github.com/devchmod/TITAN-CORE",
	"https://api.github.com/repos/devchmod/TITAN-CORE/releases/latest",
	"https://api.github.com/repos/devchmod/TITAN-CORE/releases?per_page=1", "GPL-3.0",
	QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Starts installed PS5 fake packages on firmware up to 13.60 "
		"(kstuff-lite and ShadowMountPlus inside). Load it alone, with no kstuff. Experimental."),
	"", "", 0x1360, 0, "", "", false, false, "https://raw.githubusercontent.com/devchmod/TITAN-CORE/HEAD/ps5/icon0.png" };
// The kstuffs are different payloads, each from its own author: none is the update of another, and one only is to be loaded.
// kstuff-lite (EchoStretch/kstuff-lite): the kernel patches that let PS5 fake
// packages run. Its repository has no licence file (checked at v1.11), nor a picture. Like
// Titan Core, offered only when its release gives a SHA-256 (a checksums
// file, or GitHub's digest of the asset); never unchecked.
constexpr OfficialTool kKstuffLite { "kstuff-lite", "https://github.com/EchoStretch/kstuff-lite",
	"https://api.github.com/repos/EchoStretch/kstuff-lite/releases/latest",
	"https://api.github.com/repos/EchoStretch/kstuff-lite/releases?per_page=1", "",
	QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Kernel patches that let PS5 fake packages (fPKG) run. Not for "
		"firmware 14.10 or newer (checked at v1.11). Load only one kstuff. Experimental."),
	"", "", 0x1400, 0, "", "", true };
// kstuff-ng (EchoStretch/kstuff-ng): its README at v1.06 gives kstuff.elf for 13.60 and below and kstuff-14xx.elf for
// 14.00 to 14.42, neither in place of the other; after it, one kstuff.elf for 1.00 to 14.42.
constexpr const char *kKstuffNgPicture = "https://raw.githubusercontent.com/EchoStretch/kstuff-ng/HEAD/.github/assets/kstuff-ng.svg";
constexpr OfficialTool kKstuffNg { "kstuff-ng", "https://github.com/EchoStretch/kstuff-ng",
	"https://api.github.com/repos/EchoStretch/kstuff-ng/releases/latest",
	"https://api.github.com/repos/EchoStretch/kstuff-ng/releases?per_page=1", "GPL-3.0",
	QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Kernel patches that let fake packages (fPKG) run. In version 1.06 "
		"this is the file for firmware 13.60 and older; firmware 14.00 to 14.42 needs kstuff-14xx. Some users report that 1.06 crashes "
		"their console on 13.60 and older, and that 1.05 does not. Load only one kstuff."),
	"", "", 0x1442, 0, "kstuff.elf", "kstuff-14xx.elf", true, false, kKstuffNgPicture, 984, 53, 320 };
constexpr OfficialTool kKstuffNg14 { "kstuff-14xx", kKstuffNg.repository, kKstuffNg.latest, kKstuffNg.newest, kKstuffNg.licence,
	QT_TRANSLATE_NOOP("orbislink::PayloadsController", "kstuff-ng for firmware 14.00 to 14.42 only: on 13.60 and older, take "
		"kstuff-ng. Load only one kstuff."),
	"", "", 0x1442, 0x1400, "kstuff-14xx.elf", "", true, false, kKstuffNgPicture, 984, 53, 320 };
// kstuff-ng-p2k (Pharaoh2k/kstuff-ng-p2k): a build of kstuff-ng with changes of its own, one file for 1.00 to 14.42.
constexpr OfficialTool kKstuffNgP2k { "kstuff-ng-p2k", "https://github.com/Pharaoh2k/kstuff-ng-p2k",
	"https://api.github.com/repos/Pharaoh2k/kstuff-ng-p2k/releases/latest",
	"https://api.github.com/repos/Pharaoh2k/kstuff-ng-p2k/releases?per_page=1", "GPL-3.0",
	QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Pharaoh2k's build of kstuff-ng: one file for firmware 1.00 to 14.42. "
		"Load only one kstuff."),
	"", "", 0x1442, 0, "kstuff-ng-p2k-", "", false, true,
	"https://raw.githubusercontent.com/Pharaoh2k/kstuff-ng-p2k/HEAD/.github/assets/kstuff-ng.svg", 984, 53, 320 };
// etaHEN (etaHEN/etaHEN, GPL-3.0 as its README says): its releases hold a
// .bin ("etaHEN-2.5B.bin", tag "2.5B").
constexpr OfficialTool kEtaHen { "etaHEN", "https://github.com/etaHEN/etaHEN",
	"https://api.github.com/repos/etaHEN/etaHEN/releases/latest",
	"https://api.github.com/repos/etaHEN/etaHEN/releases?per_page=1", "GPL-3.0",
	QT_TRANSLATE_NOOP("orbislink::PayloadsController", "etaHEN: a PS5 homebrew enabler."),
	"", "", 0, 0, "", "", false, false, "https://raw.githubusercontent.com/etaHEN/etaHEN/HEAD/etaHEN-Icon.jpg" };
// nexHEN (ItsJokerZz/nexHEN): its release has a file for the PS4 too. By its changelog and docs/features.md at v1.50,
// firmware 14.00 to 14.42 is supported, and kstuff-ng is bundled and loaded with it on a PS5; the one in 1.50 is for
// 13.60 and below all the same: its file has nothing of the part made for 14.x (wrongKstuff()). 2.00 has both files of
// kstuff-ng 1.06 and starts the one for the console's firmware (its source, January 2027).
constexpr OfficialTool kNexHen { "nexHEN", "https://github.com/ItsJokerZz/nexHEN",
	"https://api.github.com/repos/ItsJokerZz/nexHEN/releases/latest",
	"https://api.github.com/repos/ItsJokerZz/nexHEN/releases?per_page=1", "GPL-3.0-or-later",
	QT_TRANSLATE_NOOP("orbislink::PayloadsController", "A homebrew enabler with a toolbox in the settings (payloads, plugins, "
		"cheats, FTP, package installer). It has kstuff-ng inside and loads it: load no other. Only version 1.50 "
		"and older, on firmware 14.00 to 14.42, need kstuff-14xx too: from 2.00 on it has the one for that firmware."),
	"", "", 0x1442, 0, "nexHEN-PS5.elf", "", true, false,
	"https://raw.githubusercontent.com/ItsJokerZz/nexHEN/HEAD/source/bootstrapper/assets/images/icons/logo.png" };
constexpr const OfficialTool *kOfficialTools[] = { &kTitanCore, &kKstuffLite, &kKstuffNg, &kKstuffNg14, &kKstuffNgP2k, &kEtaHen, &kNexHen };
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

// The version in a file named after the payload ("kstuff-lite_v1.10.elf": "v1.10"); "" when its name has none.
std::string versionInName(const std::string &payload, const std::string &fileName);

// Whether a file on the console is this payload: its catalog file name, the one of its release (releaseFile),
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
