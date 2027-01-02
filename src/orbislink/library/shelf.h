// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The shelf: the games page's library, where every place games can be — a
// folder of this PC, a drive, a folder of the console — is shown as a
// collection of covers instead of a file list. This is the part that has no
// interface: reading a folder (of this PC, or of the console over FTP),
// telling what each thing in it is, finding a picture for it, and keeping
// what was found so a folder opened again is shown at once.
//
// A picture is looked for in this order (the first one found wins):
//   1. one the app already has for the game (by title ID or serial);
//   2. an image beside it, or in its folder: "<name>.jpg", "cover.png"…;
//   3. its own metadata: a package's ICON0, an app's sce_sys/icon0.png;
//   4. a cover collection, by the disc's serial (done by the caller, which
//      has the network);
//   5. none: the interface draws a disc in its place.

#include "orbislink/library/console_library.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace orbislink {

class FtpClient;

namespace library {

// One name in a folder.
struct ShelfEntry
{
	std::string name;
	std::string path;
	bool directory = false;
	int64_t size = 0;
	// Seconds since 1970 (UTC); 0 when it is not known.
	int64_t modified = 0;
};

// Where a folder is read from.
class FileSource
{
public:
	virtual ~FileSource() = default;
	virtual bool list(const std::string &dir, std::vector<ShelfEntry> *entries, std::string *error) = 0;
	// Up to `length` bytes from `offset` (fewer at the end of the file).
	virtual bool read(const std::string &path, int64_t offset, size_t length, std::vector<uint8_t> *bytes) = 0;
	virtual std::string join(const std::string &dir, const std::string &name) const = 0;
	// A folder of this PC: its pictures are used where they are.
	virtual bool local() const = 0;
};

// A folder of this PC (paths in UTF-8).
class LocalSource : public FileSource
{
public:
	bool list(const std::string &dir, std::vector<ShelfEntry> *entries, std::string *error) override;
	bool read(const std::string &path, int64_t offset, size_t length, std::vector<uint8_t> *bytes) override;
	std::string join(const std::string &dir, const std::string &name) const override;
	bool local() const override { return true; }
};

// A folder of the console, over its FTP.
class FtpSource : public FileSource
{
public:
	explicit FtpSource(FtpClient &ftp) : ftp_(ftp) {}
	bool list(const std::string &dir, std::vector<ShelfEntry> *entries, std::string *error) override;
	bool read(const std::string &path, int64_t offset, size_t length, std::vector<uint8_t> *bytes) override;
	std::string join(const std::string &dir, const std::string &name) const override;
	bool local() const override { return false; }
	// Something was not answered: not a "no" of the server, which is an answer.
	bool lost() const { return lost_; }

private:
	FtpClient &ftp_;
	bool lost_ = false;
};

// The date of an FTP listing line ("Oct 10 20:17", "Oct 10  2025"), in
// seconds since 1970; 0 when it cannot be read. `nowUnix` gives the year of
// the first form (the last twelve months).
int64_t ftpListingTime(const std::string &text, int64_t nowUnix);

// What a PS1/PS2 disc is, from the converter (which this core does not
// link): the images a cue sheet names, and the disc's platform and serial.
struct DiscId
{
	std::string platform; // "ps1"/"ps2", empty when it is not a disc the converter reads
	std::string serial;   // "SLUS-20946"
	std::string titleId;  // "SLUS20946"
	std::string title;    // from the file name, tidied
};
struct DiscProbe
{
	std::function<std::vector<std::string>(const std::string &cueText)> cueTracks;
	std::function<DiscId(const std::string &fileName, int64_t size,
		const std::function<bool(uint64_t offset, uint8_t *out, size_t size)> &read)> inspect;
	// A known title for the serial ("Neon Drift"), when there is one.
	std::function<std::string(const std::string &platform, const std::string &titleId)> knownTitle;
	// What an archive of this PC holds, from 7-Zip (the interface's): the
	// package in it and its first bytes (enough for its header, details
	// and icon), without extracting the rest.
	struct ArchiveLook
	{
		bool listed = false;
		// Its names or its contents need a password.
		bool locked = false;
		std::string package;      // the package's name inside ("" none / not known)
		int64_t packageSize = 0;
		std::vector<uint8_t> head;
		std::string problem;      // English, for translateMessage
	};
	std::function<ArchiveLook(const std::string &path)> archive;
};

// One thing on the shelf.
// What a package's item holds since official/fake and its firmware are read
// (2), since PS5 packages are read too (3), and since a package split into
// parts is told apart (4), since archives are looked into (5), since only
// 7-Zip itself is asked about them (6), and since a PS5's updates and add-ons
// are told from its games (7).
constexpr int kPackageRead = 7;

struct ShelfItem
{
	std::string path;
	std::string name;
	std::string ext;          // ".pkg", ".iso"… (lower case); empty for a folder
	bool directory = false;
	int64_t size = 0;
	int64_t modified = 0;
	Kind kind = Kind::Other;
	// "folders" (to open), "games" (games and apps), "extras" (updates,
	// add-ons, themes), "payloads", "other" (archives, what cannot be read).
	std::string group;
	std::string title;
	std::string titleId;
	std::string version;
	std::string platform;     // "ps4", "ps5", "ps1", "ps2" or empty
	std::string serial;
	std::string category;     // a package's: "gd", "gp", "ac"…
	std::string contentId;
	bool appFolder = false;   // a folder with sce_sys: an app, not a folder to open
	bool readable = true;     // a .pkg or a disc that could not be read
	// A package's: a store (official) one, and the firmware it needs
	// (0x0900 is 9.00; 0 unknown). `packageRead` says how much of a package
	// was read (kPackageRead): a cached one read before is read again.
	bool official = false;
	int requiredFirmware = 0;
	int packageRead = 0;
	// The picture: a file to show as it is, or bytes still to be kept.
	std::string pictureFile;
	std::vector<uint8_t> picture;
	std::string pictureExt;   // ".png"/".jpg" for `picture`
	// Where it came from: "app", "folder", "metadata", "collection" or "".
	std::string pictureFrom;
	// For a cue sheet: the track it plays, shown as one with it.
	std::string trackPath;
	// The first part of a package split into parts (<name>_0.pkg, _1.pkg…,
	// in a folder of this PC): how many parts are there, the whole
	// package's size, and what is wrong with them (empty: they join).
	int parts = 0;
	int64_t partsSize = 0;
	std::string partsProblem;
	// An archive (one file, or the first of its volumes): how many volumes
	// are there, the one missing (still downloading, or lost), whether it
	// needs a password, the package in it and what is wrong with it.
	int volumes = 0;
	std::string volumeMissing;
	bool archiveLocked = false;
	std::string archivePackage;
	std::string archiveProblem;
};

// A folder's names, to find one (in lower case) without walking the list.
class FolderIndex
{
public:
	explicit FolderIndex(const std::vector<ShelfEntry> &entries);
	const ShelfEntry *find(const std::string &lowerName) const;

private:
	std::map<std::string, const ShelfEntry *> byName_;
};

// The tracks the folder's cue sheets name (in lower case), not shown apart;
// `tracksOf` gets each cue sheet's tracks by the sheet's name.
std::set<std::string> cueTracks(FileSource &source, const std::vector<ShelfEntry> &entries, const DiscProbe &probe,
	std::map<std::string, std::vector<std::string>> *tracksOf);

// The names (in lower case) of an image beside a file or folder that is its
// picture, the first one wanted most: named after it, or after its title ID.
std::vector<std::string> pictureNames(const std::string &stem, const std::string &titleId);

// The things worth showing in a listing, told apart and named, in the order
// they came: a cue sheet's track is folded into it, images and anything the
// app has no use for are left out. Reads what each one needs to be named
// (a package's header, a disc's SYSTEM.CNF, an app's param file) and finds
// its picture (steps 2 and 3). `cancel` stops it between items.
std::vector<ShelfItem> readShelf(FileSource &source, const std::vector<ShelfEntry> &entries,
	const DiscProbe &probe, const std::atomic<bool> *cancel = nullptr);
// The same for one entry, with the rest of the folder around it.
ShelfItem identify(FileSource &source, const ShelfEntry &entry, const std::vector<ShelfEntry> &siblings,
	const DiscProbe &probe);
// As above, with the folder already indexed (and a cue sheet's tracks).
ShelfItem identify(FileSource &source, const ShelfEntry &entry, const FolderIndex &folder, const DiscProbe &probe,
	const std::vector<std::string> &cueTracks);
// Only the kind, title and group, from the name: what is shown before
// anything is read.
ShelfItem quickItem(const ShelfEntry &entry);
// Whether the shelf shows this entry at all (and what it is).
bool shownOnShelf(const ShelfEntry &entry);
// A later part of a split package (<name>_1.pkg, _2.pkg…) whose first part
// is in the same folder: shown as one with it, not on its own.
bool isLaterPkgPart(const ShelfEntry &entry, const FolderIndex &folder);
// A split package's parts looked at again (one added or removed since the
// item was kept): its count and what is wrong with them now.
void checkPkgParts(ShelfItem *item);
// A later volume of an archive (game.part2.rar, game.7z.002, game.r00…)
// whose first volume is in the same folder: shown as one with it.
bool isLaterArchiveVolume(const ShelfEntry &entry, const FolderIndex &folder);
// An archive's volumes counted again (one downloaded since it was kept).
void checkArchiveVolumes(ShelfItem *item);

// A folder's look: up to `max` things in it to show on its card — the first
// games (with their pictures, or a disc where they have none) and, when it
// has folders of its own, one of them last, shown as a folder tile — and how
// many things there are to show. Reads at most `budget` items to find them.
struct FolderPreview
{
	int count = 0;
	std::vector<ShelfItem> pictures;
};
FolderPreview previewFolder(FileSource &source, const std::string &dir, const DiscProbe &probe,
	size_t max = 4, size_t budget = 16, const std::atomic<bool> *cancel = nullptr);

// Whether `dir` leads to a game: a package, a disc, a PS5 image or an app
// folder in it or in its folders, `depth` levels down at most, reading at
// most `budget` folders. Stops at the first one found.
bool folderHasGames(FileSource &source, const std::string &dir, int depth = 3, size_t budget = 200,
	const std::atomic<bool> *cancel = nullptr);

// What was found, kept on disk: the metadata of each item by a key that
// changes with the file (its path, size and date), the pictures as files,
// and the pictures already found for a title ID or serial (step 1).
class ShelfCache
{
public:
	explicit ShelfCache(std::string folder);

	static std::string keyOf(const std::string &place, const ShelfItem &item);
	bool find(const std::string &key, ShelfItem *item) const;
	// Keeps the item; picture bytes go to a file, which `item` then points to.
	void store(const std::string &key, ShelfItem *item);
	// A picture for a title ID or serial, when one was kept.
	std::string pictureFor(const std::string &id) const;
	void remember(const std::string &id, const std::string &file);
	// Writes a picture's bytes to the cache and returns its file.
	std::string keep(const std::vector<uint8_t> &bytes, const std::string &ext);
	// Whether that file is one of them: a picture may also be known where it is, beside a game.
	bool keeps(const std::string &file) const;
	// Folder previews, by a key of the folder (its path and date).
	bool findPreview(const std::string &key, FolderPreview *preview) const;
	void storePreview(const std::string &key, FolderPreview *preview);
	// Whether a folder leads to games, by a key of the folder.
	bool findLeadsToGames(const std::string &key, bool *leads) const;
	void storeLeadsToGames(const std::string &key, bool leads);
	// Writes the index when something changed, whole or not at all; the cache may be used meanwhile.
	void save();
	const std::string &folder() const { return folder_; }

private:
	void load();

	std::string folder_;
	std::mutex saveMutex_; // taken before mutex_
	mutable std::mutex mutex_; // never held while the index is written
	std::map<std::string, ShelfItem> items_;
	std::map<std::string, std::string> byId_;
	std::map<std::string, FolderPreview> previews_;
	std::map<std::string, bool> leads_;
	bool dirty_ = false;
};

} // namespace library
} // namespace orbislink
