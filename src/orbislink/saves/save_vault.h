// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace orbislink {

struct FtpEntry;

// What the vault needs from the console: an FTP server with the console's
// file system (GoldHEN, etaHEN…). An interface so the tests can use a folder.
class SaveRemote
{
public:
	virtual ~SaveRemote() = default;
	// Empty and true for a folder that the console says is not there; false for one that could not be read.
	virtual bool list(const std::string &dir, std::vector<FtpEntry> *entries, std::string *error) = 0;
	virtual bool download(const std::string &remote, const std::string &local, std::string *error) = 0;
	virtual bool upload(const std::string &local, const std::string &remote, std::string *error) = 0;
	virtual bool makeDirectory(const std::string &dir) = 0;
	// Renames a file (RNFR/RNTO). A server may refuse to rename over a
	// file that is there: putting a save back then takes the old file aside
	// first.
	virtual bool rename(const std::string &from, const std::string &to, std::string *error) = 0;
	virtual bool removeFile(const std::string &path, std::string *error) = 0;
	// Asked of the file itself, not of its folder's listing. Without a clear answer, true: what is there could be lost.
	virtual bool isThere(const std::string &path) = 0;
};

// The console's own file of a save, left aside during a restore, whose name
// nothing has now: the app stopped half way, or a person deleted the save.
struct SaveAside
{
	std::string path;
	std::string name; // the save's: "sdimg_…", "….bin"
	int64_t size = 0;
	std::string modified;
};

// The row the PS4 keeps for a save in its list of saves
// (/system_data/savedata/<user>/db/user/savedata.db, table "savedata"): a
// save whose files are there but has no row is not shown by the console.
// What Apollo Save Tool writes when it creates a save.
struct SaveDbEntry
{
	std::string titleId;
	std::string dir;
	std::string mainTitle;
	std::string subTitle;
	std::string detail;
	int64_t blocks = 0;     // of 32 KiB: the image's size / 32768
	int64_t accountId = 0;  // the owner's PSID, as a number
	uint32_t userId = 0;    // the console user's folder, as a number
};

// One file of a save, as the console lists it. `relative` is
// "savedata/<file>" (the encrypted image and its key) or "meta/<file>"
// (param.sfo, icon0.png…).
struct SaveFile
{
	std::string relative;
	int64_t size = 0;
	std::string modified;
	bool operator==(const SaveFile &o) const
	{
		return relative == o.relative && size == o.size && modified == o.modified;
	}
};

enum class SaveSync
{
	Same,        // the console's save is the one in the vault
	Changed,     // both have it, but the console's changed since the backup
	Older,       // the console has an earlier backup of it: the vault's is newer
	ConsoleOnly, // never backed up
	VaultOnly,   // in the vault, not on this console
	UsbOnly,     // only on a USB drive: neither on this console nor backed up
};

// A copy of a backup known to be on a console: put there from the vault
// (or backed up from there). Its files as that console lists them say
// whether it is still that copy.
struct SaveCopy
{
	std::string user;  // the console user's folder it is in
	std::string stamp; // the backup it is a copy of
	std::vector<SaveFile> files;
	bool kept = true;  // whether the vault still has that backup
};

// A backup kept of a save.
struct SaveVersion
{
	std::string name;  // an earlier one's folder; "" for the latest
	std::string stamp; // when it was made: "20261003-184200", or its name when that says more
	int64_t size = 0;
	// Dated after the latest: the console's own save, kept when a backup went over it.
	bool fromConsole = false;
	bool onConsole = false; // the one the console is known to have now
};

// A user of a console: its folder under /user/home, its name and its PSID.
struct ConsoleUser
{
	std::string folder; // "1a2b3c4d"
	std::string name;   // from the console's username.dat; "" if it has none
	std::string psid;   // 16 hex digits; "" while not known
	bool linked = false; // the PSID is the user's link to an Account ID
};

// Which console's games a save is of. A PS5 keeps its PS4 games' saves as
// the PS4 does; only a PS5 game's own saves are Ps5.
enum class SavePlatform
{
	Ps4,
	Ps5,
};

// A save of a game, on the console, in the vault, or both.
//
// PS5 games' layout: /user/home/<user>/savedata_prospero/<TITLE_ID>/ holds
// one encrypted image per save, "sdimg_<dir>", with its key inside (no
// "<dir>.bin"); the console lists them in
// /system_data/savedata_prospero/<user>/db/user/savedata.db. The save's
// param.sfo is inside the image, so its names are the game's.
//
// PS4 layout: /user/home/<user>/savedata/<TITLE_ID>/ holds "sdimg_<dir>"
// (the encrypted image, with the save's own param.sfo inside) and
// "<dir>.bin" (its key), plus the system's backup copy of both as
// "sce_bu_<dir>"; /user/home/<user>/savedata_meta/user/<TITLE_ID>/ holds
// entries named after each save (its listing data and icon, where the
// server lets them be read).
struct SaveInfo
{
	SavePlatform platform = SavePlatform::Ps4;
	std::string account; // the console user's folder, "1a2b3c4d"; "" when not known
	std::string titleId; // "CUSA00001", or "PPSA01234" for a PS5 game
	std::string dir;     // "SAVEDATA00"
	std::string gameTitle;
	std::string saveTitle;
	std::string detail;  // what the game wrote about it: chapter, level…
	// The PSN account it belongs to: param.sfo's ACCOUNT_ID, its 8 bytes in
	// hex as stored (little-endian, like the Account ID of Remote Play).
	std::string accountId;
	// The owner's PSID as the PS4 names its folders of saves (16 hex digits,
	// the number written the usual way): from the console user's link to an
	// Account ID, else from the save's ACCOUNT_ID. "" while not known.
	std::string psid;
	bool onConsole = false;
	bool inVault = false;
	std::vector<SaveFile> consoleFiles;
	// Its entries in the game's savedata_meta folder on the console
	// ("meta/<file>" or "meta/<folder>/<file>"): the listing data (its own
	// param.sfo) and icon the console shows the save with. A save put on a
	// console without them is listed as "Unknown", with no icon.
	std::vector<SaveFile> consoleMeta;
	std::vector<SaveFile> vaultFiles; // as they were at the latest backup
	std::string backedUpAt;           // "2026-10-03 18:42"
	std::string stamp;                // the latest backup's, "20261003-184200"
	int versions = 0;                 // backups kept
	std::string version;              // the one that goes to a console (SaveVault::choose); "" for the latest
	std::string iconPath;             // local copy of the save's icon, if any
	// For a save made from a decrypted one: the console that encrypted it,
	// "<its name> (<its address>)", as info.json's "encrypted_by" says.
	std::string encryptedBy;
	// Where copies of its backups went, and every console user it has been on.
	std::vector<SaveCopy> copies;
	std::vector<std::string> users;
	// A copy on a USB drive, as the PS4 copies saves to one
	// (PS4/SAVEDATA/<PSID>/<TITLE_ID>/<dir> and <dir>.bin): the folder it is
	// in, on this PC ("E:/PS4/SAVEDATA/…") or on the console
	// ("/mnt/usb0/PS4/SAVEDATA/…"). Only read: backing it up copies it into
	// the vault.
	bool onUsb = false;
	bool usbOnConsole = false;
	std::string usbFolder;
	std::vector<SaveFile> usbFiles;

	// One save whichever console it is on: its owner's PSID, the game and
	// its name (the console user's folder while the PSID is not known). A PS5
	// game's save starts with "ps5:", so it is never taken for a PS4 game's
	// save of the same names; a PS4 game's key is as it always was.
	std::string key() const
	{
		return (platform == SavePlatform::Ps5 ? "ps5:" : "") + (psid.empty() ? account : psid) + "/" + titleId + "/"
			+ dir;
	}
	bool isPs5() const { return platform == SavePlatform::Ps5; }
	int64_t consoleBytes() const;
	int64_t vaultBytes() const;
	int64_t usbBytes() const;
	SaveSync sync() const;
	// The copy this console user was last known to have, when the console's files are still it; else null.
	const SaveCopy *consoleCopy() const;
};

// The vault: a folder on this PC with every save backed up, laid out as
// the PS4 lays out the saves it copies to a USB drive.
//
// <root>/PS4/SAVEDATA/<PSID>/<TITLE_ID>/<dir>      the latest backup's image
// <root>/PS4/SAVEDATA/<PSID>/<TITLE_ID>/<dir>.bin  and its key
// <root>/.vault/<PSID>/<TITLE_ID>/<dir>/info.json  names, dates, sizes, users
// <root>/.vault/<PSID>/<TITLE_ID>/<dir>/<YYYYMMDD-HHMMSS>/  earlier backups
// <root>/.cache/                                   game icons and names
//
// A PS5 game's saves have their own folders, so they never meet a PS4
// game's save of the same names: the image alone (its key is inside it).
//
// <root>/PS5/SAVEDATA/<PSID>/<TITLE_ID>/<dir>          the latest backup's image
// <root>/.vault/PS5/<PSID>/<TITLE_ID>/<dir>/info.json  as for a PS4 game's save
// <root>/.vault/PS5/<PSID>/<TITLE_ID>/<dir>/<YYYYMMDD-HHMMSS>/  earlier backups
//
// A PS5 game's save only goes back over that same save (same user, game and
// name) already on the console, with its game closed: copying the image
// back over it is known to be safe; putting one where the console has none
// (no row in its list of saves) is not, and is refused.
//
// A save is its owner's (the PSID), not a console's: the same PSN account
// on a PS4 and a PS5 has one save of a game, which goes to either. A PS5
// keeps a PS4 game's saves as the PS4 does (/user/home/<user>/savedata, and
// its list of them in /system_data/savedata), and reads them.
//
// Backing up only reads the console. Putting a save back writes its image
// and key where the console keeps them (never while its game runs); a save
// the console does not list also needs its row in the console's list of
// saves (see SaveDbEntry), which the caller adds.
class SaveVault
{
public:
	using Progress = std::function<void(const std::string &what, double fraction)>;
	// Backups kept of a save, the latest included: up to this many backed up
	// from a console, and apart from them up to this many made on this PC
	// (re-signed, or encrypted from a decrypted save).
	static constexpr int kVersionsKept = 5;

	explicit SaveVault(std::string root);
	const std::string &root() const { return root_; }

	// Console user folder → PSID (16 hex digits): whose saves are whose.
	// Folders of every console: each console's are its own.
	void setLinks(std::map<std::string, std::string> psidOfUser);
	// Drives of this PC that hold saves copied by a PS4 (a PS4/SAVEDATA
	// folder at their root): their saves are shown too, and backing one up
	// copies it into the vault. The console's own USB drives are looked at
	// in scan().
	void setUsbDrives(std::vector<std::string> roots);

	// The vault alone, from the PC.
	std::vector<SaveInfo> vaultSaves();
	// The console's saves merged with the vault's. A save of the vault not on
	// this console takes the console user it would go to (the one with its
	// PSID), or none.
	std::vector<SaveInfo> scan(SaveRemote &remote, std::string *error, const Progress &progress = {});
	// The console's users, with their names and PSIDs (linked, else known
	// from their saves): as the last scan found them.
	const std::vector<ConsoleUser> &users() const { return users_; }
	// The last scan's: the copies left aside of a save's missing files, which only a person puts back.
	const std::vector<SaveAside> &asides() const { return asides_; }
	// The last scan's: the folders of saves that could not be read, so what is in them is not known.
	int unread() const { return unread_; }
	// Runs `change` on a folder of saves while no other device changes it. FTP has no lock: so each app first puts its mark there,
	// and only then looks for another's. Of two at once, at least one sees the other, and leaves all as it is. What an app that was
	// stopped left counts for ten minutes after it was written, by the console's own dates, or since it was first seen here.
	// shortcut: a device that stops answering for longer than that, and then goes on, is not seen; only a lock the console holds is.
	bool alone(SaveRemote &remote, const std::string &folder, std::string *error, const std::function<bool()> &change) const;
	// Such a file back to its name, while that is still free.
	bool putBack(SaveRemote &remote, const std::string &aside, std::string *error);
	std::function<std::chrono::steady_clock::time_point()> now = [] { return std::chrono::steady_clock::now(); }; // the tests have their own
	// The console's users, read now: their names, and the PSIDs linked.
	std::vector<ConsoleUser> readUsers(SaveRemote &remote, std::string *error);

	// Copies the save's image and key from the console (or, when the console
	// does not have it, from the USB drive it is on) into the vault (the
	// backup before goes with the earlier ones; beyond kVersionsKept, the
	// oldest go). Needs the save's PSID. The info is updated. The console's
	// copy of an earlier backup that is no longer kept, as it was sent
	// there, goes with the earlier ones again, never over the latest.
	bool backup(SaveRemote &remote, SaveInfo &save, std::string *error, const Progress &progress = {});
	// The backups kept of a save that are whole: the latest, then the earlier ones, newest first.
	std::vector<SaveVersion> versions(const SaveInfo &save) const;
	// Makes `save` its earlier backup `name` (SaveVersion::name), for restore() and dbEntry(): false when it is not there
	// whole.
	bool choose(SaveInfo &save, const std::string &name) const;
	// Puts the backup's image and key (the latest's, unless choose() said another) on the console, in the folder of
	// `account` (the console user it goes to; the save's own when empty), and
	// checks that both arrived whole. The console may be another one than
	// the save was backed up from: its user with the same PSID. The save that
	// console has is first copied into the vault as one more earlier backup,
	// unless one kept is the very same; when that cannot be done, nothing is
	// replaced. `kept` says that it was copied. An earlier backup stays an
	// earlier one, and takes none of the others away.
	bool restore(SaveRemote &remote, const SaveInfo &save, const std::string &account, std::string *error,
		const Progress &progress = {}, bool *kept = nullptr);
	// Re-signing a save for another PSN account: `resigner` writes, from the
	// latest backup's image and key, the re-signed image and key to
	// outImage and outKey (the PS5's save helper does it; the tests fake it).
	using Resigner = std::function<bool(const std::string &image, const std::string &key,
		const std::string &outImage, const std::string &outKey, std::string *error)>;
	// A new save in the vault: the latest backup of `save`, re-signed for the
	// account `accountId` (16 hex digits as param.sfo stores them, the form
	// of SaveInfo::accountId) and kept under its PSID, as the PS4 keeps it on
	// a USB drive (PS4/SAVEDATA/<PSID>/<TITLE_ID>/<dir> and <dir>.bin). The
	// original is only read. Its listing data goes with it, each param.sfo's
	// ACCOUNT_ID set to the new account. When that account already has this
	// save in the vault, the one kept becomes an earlier backup, as a backup
	// does. `copy` gets the new save. Only a PS4 game's save: a PS5 game's is
	// refused.
	bool resignCopy(const SaveInfo &save, const std::string &accountId, const Resigner &resigner, SaveInfo *copy,
		std::string *error);

	// A save encrypted by a console from a decrypted one (the PS5's save
	// helper does it), into the vault as the latest backup of that save of
	// the PSID `psid`: PS4/SAVEDATA/<PSID>/<TITLE_ID>/<dir> and <dir>.bin,
	// or for a PS5 game's save PS5/SAVEDATA/<PSID>/<TITLE_ID>/<dir> alone.
	// The backup it replaces, when there is one, becomes an earlier one (as
	// a backup does), never overwritten. The files are copied; the caller
	// removes its own.
	struct EncryptedImport
	{
		SavePlatform platform = SavePlatform::Ps4;
		std::string psid;
		std::string titleId;
		std::string dir;
		std::string image;
		std::string key; // "<dir>.bin"; a PS4 game's save only
		// The decrypted folder it was made from: its sce_sys/param.sfo
		// names the save, and with sce_sys/icon0.png is kept as the save's
		// listing data, which a console it is put on lists it by.
		std::string decryptedFolder;
		// Which console encrypted it: "<name> (<address>)".
		std::string encryptedBy;
	};
	bool importEncrypted(const EncryptedImport &import, SaveInfo *made, std::string *error);

	// The row for the console's list of saves, for a save just put back (a
	// PS4 game's: a PS5 game's save only goes back where it is listed).
	SaveDbEntry dbEntry(const SaveInfo &save, const std::string &account) const;
	static std::string saveDbPath(const std::string &account);
	bool removeFromVault(const SaveInfo &save, std::string *error);

	// The game's own name (from its param.sfo, read once), or "".
	std::string gameTitle(SaveRemote *remote, const std::string &titleId);
	// What the console was asked for and does not have (a game's metadata,
	// a folder of save metadata), not what it failed to give: kept by the
	// caller between reads of the same console, so it is asked once.
	void setMissingMeta(std::set<std::string> missing) { missingMeta_ = std::move(missing); }
	const std::set<std::string> &missingMeta() const { return missingMeta_; }
	// Local copy of a game's icon (downloaded once), or "" if there is none.
	std::string gameIcon(SaveRemote *remote, const std::string &titleId);

	static std::string consoleSaveDir(const std::string &account, const std::string &titleId);
	// Where a PS5 game's saves are: /user/home/<user>/savedata_prospero/<TITLE_ID>.
	static std::string consoleProsperoDir(const std::string &account, const std::string &titleId);
	// The game's folder in savedata_meta; each save's entries in it are
	// named after it (files, or folders on some systems).
	static std::string consoleMetaRoot(const std::string &account, const std::string &titleId);
	// ACCOUNT_ID as stored (little-endian hex) → the PSID folder name.
	static std::string psidOfAccountId(const std::string &storedHex);
	// A title id as consoles name games: four capital letters and five
	// digits ("CUSA00001", "PPSA01234"). Only such a name, from a param.sfo
	// or a folder, is ever made part of a path.
	static bool validTitleId(const std::string &titleId);

private:
	// Puts this device's mark in the folder, anew, and looks for another's.
	bool takeTurn(SaveRemote &remote, const std::string &folder, std::string *error) const;
	void leaveNote(SaveRemote &remote, const std::string &folder) const; // that what was aside goes back (putAsideBack)
	bool leave(SaveRemote &remote, const std::string &path, std::string *why) const; // a mark or a note
	bool listUsers(SaveRemote &remote, std::vector<ConsoleUser> *users, std::string *error);
	bool listSaves(SaveRemote &remote, const std::string &dir, std::vector<FtpEntry> *files, std::string *error);
	std::string psidFor(const SaveInfo &save) const;
	std::string userOf(const std::string &psid) const;
	std::string imageDir(const std::string &psid, const std::string &titleId,
		SavePlatform platform = SavePlatform::Ps4) const;
	std::string infoDir(const std::string &psid, const std::string &titleId, const std::string &dir,
		SavePlatform platform = SavePlatform::Ps4) const;
	// Where the backup that goes to a console is, and its listing data.
	std::string versionDir(const SaveInfo &save) const;
	std::string metaDir(const SaveInfo &save) const;
	void readVault(std::map<std::string, SaveInfo> &out);
	// The PS5 games' saves of the vault (PS5/SAVEDATA).
	void readVaultPs5(std::map<std::string, SaveInfo> &out);
	// The save's files, as the console or its USB drive has them now, whole, into `incoming`; `haveMeta`: its listing data too.
	bool copyIn(SaveRemote &remote, SaveInfo &save, const std::string &incoming, bool *haveMeta, std::string *error,
		const Progress &progress) const;
	// The console's own save, about to be replaced by `save`, into the vault (see restore); with `stamp`, the
	// earlier backup it is known to be a copy of (see backup).
	bool keepConsoles(SaveRemote &remote, const SaveInfo &save, const std::string &user, std::string *error,
		const Progress &progress, bool *kept, const std::string &stamp = std::string()) const;
	// restore(), from the first file sent on: only while no other device changes that folder.
	bool putOnConsole(SaveRemote &remote, const SaveInfo &save, const std::string &user, std::string *error,
		const Progress &progress, bool *kept);
	// A PS5 game's save goes back only over that same save on the console.
	bool restorePs5(SaveRemote &remote, const SaveInfo &save, const std::string &user, std::string *error,
		const Progress &progress, bool *kept);
	void readLegacy(std::map<std::string, SaveInfo> &out) const;
	// The saves on USB drives: this PC's, and the console's when `remote`.
	void readUsb(std::map<std::string, SaveInfo> &out, SaveRemote *remote);
	void migrateLegacy();
	// Drops the oldest earlier backups beyond kVersionsKept of each kind
	// (from a console, made on this PC), `latestMadeOnPc` saying the kind
	// of the latest. Never `justMade`, which a clock set back would date before the others.
	void prune(const std::string &infoFolder, bool latestMadeOnPc, const std::string &justMade = std::string()) const;

	std::string root_;
	std::map<std::string, std::string> links_;
	std::vector<std::string> usbDrives_;
	std::vector<ConsoleUser> users_;
	std::vector<SaveAside> asides_;
	int unread_ = 0;
	// Game metadata the console was asked for and does not have (a game
	// whose saves stayed after it was deleted): asked once, not per save.
	std::set<std::string> missingMeta_;
};

// For the tests only.
namespace save_vault_testing {
// Makes each rename the vault does in its own folder fail when `fault`
// returns true for it, as one the file system refused would. Empty: none.
void setRenameFault(std::function<bool(const std::string &from, const std::string &to)> fault);
} // namespace save_vault_testing

} // namespace orbislink
