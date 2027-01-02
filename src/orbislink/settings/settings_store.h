// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <vector>
#include <string>

namespace orbislink {

// Transfer mode chosen in the DropOverlay (§5.7).
// DirectInstall: the console downloads the package from this PC and
// installs it. FtpUpload: a copy to a folder of the console. ConsoleInstall:
// a package already on the console (a PS5), installed from where it is.
enum class TransferMode { DirectInstall, FtpUpload, ConsoleInstall };

const char *transferModeName(TransferMode mode);
TransferMode transferModeFromName(const std::string &name, TransferMode fallback);

// All OrbisLink settings that do not belong to chiaki-ng.
// Stream settings (resolution, fps, bitrate) are still managed
// by chiaki-ng and are not duplicated here.
// A saved look: the base theme and the colours changed on top of it.
struct ThemePreset
{
	std::string name;
	std::string theme;                         // one of knownTheme()
	std::map<std::string, std::string> colors; // key → "#RRGGBB"
};

// A console saved in the list.
struct ConsoleEntry
{
	std::string name;
	std::string address;
	// "ps4", "ps5", or empty while the console has never answered.
	std::string type;
	// The Account ID this console accepted at registration, in base64. Each
	// console keeps its own: a PS4 whose account was activated by hand may
	// have the bytes in a different order from the PS5 of the same account.
	std::string accountId;
	// The host-id the console reported in discovery (its MAC). It is what
	// ties the entry to its Remote Play registration on this PC; empty until
	// the console has answered once.
	std::string hostId;
	// What a click on its card starts: "remoteplay" (Remote Play, with FTP
	// and the installer alongside) or "ftp" (only the file browser, as an
	// alternative to FileZilla). Empty means "remoteplay".
	std::string startMode;
	// This console's own Remote Play PIN: eight digits are the pairing PIN
	// it shows, filled in when registering this PC; four are the passcode it
	// asks for while connecting. Empty: the account's own PIN, if it has one.
	std::string remotePlayPin;
	// The hardware address (MAC) this PC saw the console answer from, kept
	// once it answered as itself (Remote Play or FTP). With the host-id, it
	// is how the console is found again when the router gives it another
	// address (net/console_locator.h).
	std::string mac;
	// It took a direct Remote Play connection without answering the
	// network search (some PS4s never answer it): its card says it connects
	// directly instead of "not responding".
	bool connectsDirectly = false;
	// The last system software it reported (Remote Play's search; 0x0900 is
	// 9.00), kept so it shows while the console does not answer.
	int firmware = 0;
	// The console provider its installs go through: a provider's id
	// (providers/console_provider.h), or empty for Automatic.
	std::string provider;
	// The one yes to sending NOVA to this console: where it comes from, its licence, and traffic that is not encrypted.
	bool novaAgreed = false;
	// Whether the ends of this app's transfers and installs are told on the
	// console's screen through NOVA (NOVA builds only; off until turned on).
	bool novaNotices = false;
	// Turned on here, and the console's NOVA has not started with it yet.
	bool novaNoticesAsked = false;
	// Whether this PC shows the free space NOVA says. Unset: when the console
	// has it on. On while it does not run: turned on here, as above.
	std::optional<bool> novaDiskSpace;
	bool novaDiskSpaceRuns = false; // on the console, as the last login saw it
	// NOVA's toolbox (a PS5's) does not go with NOVA there: the person said so.
	bool novaNoToolbox = false;

	// It may be another console, or NOVA was removed from it.
	void forgetNova()
	{
		novaAgreed = novaNotices = novaNoticesAsked = novaDiskSpaceRuns = novaNoToolbox = false;
		novaDiskSpace.reset();
	}
	// Its own ports; 0: the general ones (Settings).
	uint16_t ftpPort = 0;
	uint16_t installerPort = 0;
	// How many files of it are copied at the same time over FTP (1 to 10); 0: the general number.
	int ftpMaxConnections = 0;
	// Made by this app, at random, and never changed: what its jobs are kept
	// under. The only name of the console that may leave this PC.
	std::string id;
};

// A place on the games page's shelf: a folder of this PC (a drive's root
// too) or of the console in use. Taking one off the shelf never touches
// the folder itself.
struct LibraryLocation
{
	std::string id;
	// What the shelf calls it; the folder's own name when empty.
	std::string name;
	std::string path;
	// "pc" or "console".
	std::string where = "pc";
	bool favorite = false;
	// Whether the shelf's search looks in it.
	bool inSearch = true;
};

// A store the homebrew store page shows the apps of, all of them together.
struct StoreSource
{
	// What its tag on each app says.
	std::string name;
	std::string url;
	// "catalog": prosperostore.net's signed catalog (PS5 app folders), built in;
	// "hb-store": a Homebrew Store's database (store.db) and its packages,
	// as PKG-Zone has them (built in) and anyone can host.
	std::string kind;
	bool enabled = true;
};

// A PSN Account ID saved under a name of the user's choosing, so it can be
// picked for any console instead of being typed again.
struct SavedAccount
{
	std::string label;
	// In base64, the only form Remote Play accepts.
	std::string accountId;
	// This account's Remote Play PIN, only ever used for this account: four
	// digits are its passcode, answered when the console asks for it while
	// connecting (unless the console has its own, ConsoleEntry); eight are
	// the pairing PIN, filled in when registering it.
	std::string remotePlayPin;
};

// A named controller layout: the physical controller's buttons, and
// optionally the keyboard's keys too. Like the live maps, only what differs
// from the defaults is kept.
struct ControllerProfile
{
	std::string name;
	std::map<std::string, std::string> padBindings;
	// Without it the profile leaves the keyboard alone when picked.
	bool withKeyboard = false;
	std::map<std::string, int> keyboardBindings;
};

struct Settings
{
	// Console: the one in use (FTP, the installer and Remote Play talk to
	// it) and the list of added consoles, which also contains it.
	std::string consoleName = "PS4";
	std::string consoleAddress;
	std::vector<ConsoleEntry> consoles;
	uint16_t ftpPort = 2121;
	// A jailbroken PS5 (etaHEN) has FTP on another port; it is stored
	// separately so people with both consoles do not keep swapping the port.
	uint16_t ftpPortPs5 = 1337;
	uint16_t installerPort = 12800;
	// The console's kernel log server (klogsrv and GoldHEN: 3232, etaHEN: 9081).
	uint16_t klogPort = 3232;

	// Installation
	TransferMode defaultMode = TransferMode::DirectInstall;
	std::string ftpUploadDirectory = "/data/pkg/";
	// The folders pinned at the top of the Files tab, in order: a PS4's
	// and a PS5's, which keep things in different places.
	std::vector<std::string> ftpPinnedFolders { "/data/", "/data/pkg/", "/data/GoldHEN/", "/user/app/",
		"/mnt/usb0/" };
	std::vector<std::string> ftpPinnedFoldersPs5 { "/data/", "/data/etaHEN/", "/data/homebrew/",
		"/mnt/usb0/", "/mnt/ext0/" };
	bool checkAlreadyInstalled = true;
	bool installAfterUpload = false;
	// After uploading via FTP and installing, delete the copy on the
	// console: only meaningful with installAfterUpload enabled.
	bool deleteFromConsoleAfterInstall = false;

	// Servidor HTTP local
	uint16_t httpPort = 8765;
	std::string httpBindAddress;       // empty = choose by the console's subnet
	bool restrictToConsoleIp = true;

	// The phone page (WebRemoteServer): its own port, off until turned on.
	bool webRemoteEnabled = false;
	uint16_t webRemotePort = 8800;
	// Where files from the phone land; empty = "OrbisLink phone uploads" in
	// the user's Downloads folder.
	std::string webIncomingDirectory;
	// The largest file the phone may send, in MiB.
	int64_t webMaxUploadMiB = 64 * 1024;
	// What a paired phone or TV may do, by WebRemoteServer's codes; one a newer
	// version wrote is kept.
	std::vector<std::string> webPermissions = { "library" };
	// The folders of this PC they see, chosen one by one.
	std::vector<std::string> webSharedFolders;

	// FTP
	int ftpMaxConnections = 1; // files at the same time; each console may have its own
	bool ftpAdvancedMode = false;

	// Remote Play
	int streamResolution = 720;      // 360, 540, 720 or 1080
	int streamFps = 60;              // 30 or 60
	int streamBitrateKbps = 0;       // 0 = whatever chiaki's preset sets
	bool streamHardwareDecode = true;
	bool streamFullscreenOnConnect = false;
	// How the picture fills the window: "fit" (as sent), "4:3" or "fill".
	std::string streamAspect = "fit";
	// Two Remote Play sessions at once: "side" (side by side), "stacked" (one
	// over the other) or "pip" (the second small over the first).
	std::string streamLayout = "side";
	bool streamRumble = true;
	// A DualSense on a PS5: the adaptive triggers follow the game, and the
	// PS5's haptics are felt as rumble.
	bool streamTriggerEffects = true;
	bool streamHaptics = true;
	bool streamTouchpadFromMouse = true;
	// Screenshots and recordings of the Remote Play picture on this PC
	// (empty: Pictures/OrbisLink).
	std::string streamCapturesFolder;
	// This PC's name as a TV shows it when the registration is sent to it
	// (orbislink-transfer/1, spec 7: 1..96 bytes, no digits).
	std::string pcName = "OrbisLink PC";
	std::string streamAccountId;     // the last accepted Account ID, in base64 (for new consoles)
	// The saved Account IDs. Each console's accountId is one of these.
	std::vector<SavedAccount> accounts;
	// Keyboard as controller: action → key (Qt::Key). Only what was changed;
	// the rest keep their default key.
	std::map<std::string, int> keyboardBindings;
	// Physical controller button (SDL name) → action, only what was changed.
	std::map<std::string, std::string> padBindings;
	// Saved layouts, and the one in use ("" for none). While one is in use,
	// changes to the maps above are kept in it too (recordPadBindings).
	std::vector<ControllerProfile> controllerProfiles;
	std::string activeControllerProfile;

	// Application
	std::string theme = "dark";      // a name knownTheme() takes
	// Colours changed on top of the theme (accent, hen, ok, warn, error,
	// background, panel, text → "#RRGGBB"), and the saved looks.
	std::map<std::string, std::string> themeColors;
	std::vector<ThemePreset> themePresets;
	// The custom look the "custom" button brings back: a saved look by name,
	// or else the last colours set aside when a plain theme was picked.
	std::string activePreset;
	std::map<std::string, std::string> lastCustomColors;
	std::string lastCustomTheme;
	// A picture of one's own behind the glass: the copy kept in the data
	// folder (empty: the room the app comes with), how out of focus it is
	// shown (0..100), whether the colours are taken from it, and what it is
	// made of (average, primary, secondary → "#RRGGBB").
	std::string backgroundImage;
	int backgroundBlur = 60;
	bool backgroundPalette = true;
	std::map<std::string, std::string> backgroundTones;
	// Light moving slowly over the background, as through water.
	bool backgroundMotion = true;
	// With Remote Play, a light in the background that follows the game's sound.
	bool soundLight = true;
	// The Orbit theme's animated background: "on" (30 fps), "reduced"
	// (15 fps) or "off" (one still frame).
	std::string backgroundAnimation = "on";
	// The scene drawn with letters of the themes that have one (Ember's
	// bonfire, Bloom's rose): shown or not, its sparks, glow and speed in percent of its
	// own (0..200), and drawn with less for a slow computer.
	struct Scene {
		bool shown = true;
		int sparks = 100;
		int glow = 100;
		int speed = 100;
		bool light = false;
		std::string theme = "ember"; // the last one in use: what the quick switch goes back to
	} scene;
	std::string language = "en";    // "en" or "pt_PT"
	bool debugLogging = false;
	// "Updates over the internet". On by default: with a public repository
	// and a build per push, an app that never asks falls behind without
	// anyone noticing. It can still be turned off (§9) — when off, the app
	// never goes online for updates — and it never installs without
	// asking.
	bool checkForUpdates = true;
	// The card under the consoles about OrbisLink TV, the same author's app
	// for Android TV. Its "×" turns it off; Settings › General turns it back on.
	bool showSiblingTip = true;
	// Settings › Console in use: the technical details shown unfolded.
	bool showTechnicalDetails = false;
	// Where to look for releases, as "owner/name". It is a setting and not
	// a constant in the code: a copy of the project in another repository
	// points the app at itself without recompiling.
	// See ORBISLINK_REPOSITORY in CMakeLists.txt: CI fills it in.
	std::string updateRepository = ORBISLINK_REPOSITORY_STRING;
	// "stable" only sees final releases; "testing" also sees the
	// prereleases that CI publishes for every build.
	std::string updateChannel = "stable";
	// The newer stable version already told of on the testing channel: each
	// one is said once at the start, not every time.
	std::string stableUpdateTold;
	// With 1.4.0 the stable channel became everyone's default once: a
	// "testing" saved by an older version goes back to "stable" the first
	// time this one reads it (the file then carries "stable_channel_defaulted").
	// Choosing "testing" again afterwards stays.
	// The first-run wizard only appears once; after that it is opened
	// from the settings.
	bool firstRunDone = false;
	// The ShadowMountPlus moves this app started and has not seen end, one
	// per console address (job, title, name, from, to, state, port). Kept so a
	// reboot, an app restart, a lost reply or a switch to another console
	// never leaves one unexplained.
	std::map<std::string, std::map<std::string, std::string>> shadowMountMoves;

	// PS1/PS2 games: where the discs are and where converted packages go.
	std::string gamesFolder;
	std::string convertOutputFolder;
	// The converter that makes PS5 fake packages and images from game folders
	// and images, as the user chose it: Packwright (itsmemac/Packwright) or
	// ps5upload's (phantomptr/ps5upload), both GPL-3.0. Empty: looked for.
	std::string packwrightPath;
	// ps5upload's own, downloaded here, was asked for after that choice, and is used before it.
	bool ownConverterFirst = false;
	// A package the converter made (from a disc, or a folder) stays in the
	// output folder once it is on the console; off, it is deleted then
	// (installed, or sent when not installing).
	bool keepConvertedPackages = false;
	// The saves of the console in use backed up to the vault by themselves
	// when its FTP answers (what is new or changed, at most every few hours);
	// never sent anywhere.
	bool autoSaveBackup = false;
	// Where on the console a game goes to be installed: "internal"
	// (/data), "usb" (/mnt/usb0) or "ext" (the extended storage, /mnt/ext0).
	std::string installStorage = "internal";
	// The save vault on this PC (empty: Documents/OrbisLink/Saves).
	std::string saveVaultFolder;
	// The PS5 save helper used to re-sign saves (GarlicTransfer's
	// garlic-local-worker.elf), once downloaded with the user's agreement and
	// checked: where its copy is kept. Empty: never downloaded. Its size and
	// SHA-256 are checked again before each use.
	std::string saveHelperFile;
	// The tools the payload library takes from their authors' own releases
	// (Titan Core, the kstuffs, etaHEN, nexHEN; ORBISLINK_WITH_PAYLOAD_FETCH): the release tag
	// the user agreed to download, exactly, by name (none until asked), and whether a newer
	// one may be downloaded without asking again (off until turned on).
	std::map<std::string, std::string> payloadFetchAgreed;
	std::map<std::string, bool> payloadAutoUpdate;
	// And the SHA-256 first verified for each of their releases, by name and
	// tag: that release is never taken with another one.
	std::map<std::string, std::map<std::string, std::string>> payloadPins;
	// The nexHEN for a PS5 last sent from a file of this PC: where that file is.
	std::string nexHenFile;
	// The games page's shelf: the places added to it, and whether the usual
	// ones (the Desktop, Downloads, Documents, the console's data/pkg) were
	// put there once — taken off, they stay off.
	std::vector<LibraryLocation> libraryLocations;
	bool libraryLocationsSeeded = false;
	// "Send the registration to a TV" showed its experimental notice once.
	bool transferNoticeSeen = false;
	// Only games (and the folders that lead to them), or everything.
	bool libraryOnlyGames = true;
	// How opaque a page shown over Remote Play is (kOverlayMinOpacity to
	// 1: below that, a busy picture under it makes it hard to read).
	static constexpr double kOverlayMinOpacity = 0.7;
	double overlayOpacity = 0.9;
	// Where games installed on the console are copied to on this PC (empty:
	// Documents/OrbisLink/From the console).
	std::string consoleCopyFolder;
	// The homebrew store: a catalog address of the user's own (a mirror),
	// tried first ("" for the built-in ones), and the folder of this PC
	// whose app archives the store shows under "On this PC".
	std::string storeCatalogAddress;
	std::string storeLocalFolder;
	// The stores whose apps the store page shows: the built-in ones (which
	// can be turned off, not taken away) and those the user added.
	std::vector<StoreSource> stores = defaultStores();
	static std::vector<StoreSource> defaultStores();
	static bool builtInStore(const StoreSource &source);
	// Console user folder ("1a2b3c4d") → its owner's Account ID (base64),
	// which gives the PSID its backups are filed under.
	std::map<std::string, std::string> saveAccountLinks;

	std::string toJson() const;
	static Settings fromJson(const std::string &text, bool *ok = nullptr);
};

// The update repository that results from reading the settings.
//
// The stored repository is the default of the build that stored it. If the
// project moves to another repository, that would leave the new app looking
// for versions in the old one. So the default at the time is stored too
// ("storedDefault"): if the stored value equals it, nobody chose it and the
// one from this build applies; if it differs, it was written by hand and
// stays. Files without storedDefault (nullptr) cannot tell the difference,
// and this build's value applies.
// The themes the window knows (THEMES of qml/orbislink/Tokens.mjs): "dark",
// "glass", "light", "orbit-graphite", "orbit-indigo", "tactical", "ember" and
// "bloom".
bool knownTheme(const std::string &theme);
bool sceneTheme(const std::string &theme); // one with a scene drawn with letters
void useTheme(Settings &settings, const std::string &theme); // the last one with a scene is remembered as it is left

// Makes sure the console in use is in the list (at the front, if it is not)
// and that the list has no empty or repeated addresses. This is what carries
// over settings from before the list existed, which only had one console.
// Each gets an identifier here, if it has none of its own.
void normaliseConsoles(Settings &settings);

// The settings as the console at `address` needs them: its name, its ports in `ftpPort` and `installerPort`, and its `ftpMaxConnections`.
Settings settingsFor(Settings settings, const std::string &address);
// The firmware last reported by the console at `address` (0x1442 is 14.42) when
// it is known to be a PS5; else 0.
uint16_t ps5FirmwareOf(const Settings &settings, const std::string &address);
// Its own ports; one that is the same as the general one follows it.
void setPortsFor(Settings &settings, const std::string &address, uint16_t ftpPort, uint16_t installerPort);
// How many of its files are copied at the same time, from 1 to FtpClient::kMostAtOnce.
void setFtpMaxConnectionsFor(Settings &settings, const std::string &address, int most);

// The provider chosen for the console in use: its id, or "auto".
std::string activeProviderChoice(const Settings &settings);

// Makes sure every Account ID a console uses, and the last accepted one,
// is in the saved list, with no empty or repeated entries. Settings from
// before the list existed get one entry per ID, named after its console.
void normaliseAccounts(Settings &settings);

// Controller profiles. Names are trimmed and must be unique (ignoring
// case); every function returns false, changing nothing, when what it is
// asked is not possible.
//
// Saves the maps in use as a new profile, which becomes the one in use.
bool createControllerProfile(Settings &settings, const std::string &name, bool withKeyboard);
bool renameControllerProfile(Settings &settings, const std::string &from, const std::string &to);
// The maps in use stay as they are; a deleted profile in use leaves none in use.
bool deleteControllerProfile(Settings &settings, const std::string &name);
// Puts a profile's maps in use: the pad map always, the keyboard only if the
// profile has one. "" stops using a profile and keeps the maps as they are.
bool useControllerProfile(Settings &settings, const std::string &name);
// The maps edited (the key map window): kept as the ones in use and, while
// a profile is in use, in it too (the keyboard only if it has one).
void recordPadBindings(Settings &settings, const std::map<std::string, std::string> &bindings);
void recordKeyboardBindings(Settings &settings, const std::map<std::string, int> &bindings);
// The default buttons back: the pad map, and the keyboard too when the
// profile in use has one (with no profile in use, only the pad map).
void restoreControllerDefaults(Settings &settings);

std::string resolveUpdateRepository(const std::string &stored, const std::string *storedDefault,
	const std::string &compiledDefault);

// JSON persistence in the application's data folder.
class SettingsStore
{
public:
	explicit SettingsStore(std::string path);

	const std::string &path() const { return path_; }
	bool load(Settings *settings) const;
	bool save(const Settings &settings) const;

	// %APPDATA%/OrbisLink no Windows, ~/.config/orbislink no resto.
	static std::string defaultDirectory();
	static std::string defaultSettingsPath();
	static std::string defaultQueuesPath();
	static std::string defaultQueuePath(); // the versions before queues.json
	static std::string defaultLogPath();
	static bool ensureDirectory(const std::string &path);

private:
	std::string path_;
};

} // namespace orbislink
