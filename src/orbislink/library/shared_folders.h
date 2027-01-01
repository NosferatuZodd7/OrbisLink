// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The folders of this PC the user chose, one by one, for the phone page and
// the TV app: what is in them that can be installed, each thing by an
// identifier. Who asks never sees a path, and never gives one.

#include "orbislink/common/json.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace orbislink {
namespace library {

struct SharedItem
{
	std::string id;       // random, the same for as long as the file is; says nothing of the path
	std::string path;     // on this PC: never sent to anybody
	std::string folder;   // the chosen folder it is in: never sent to anybody
	std::string name;     // the file's name
	std::string title;    // what it says it is; the file's name when it does not say
	std::string titleId;
	std::string version;
	std::string platform; // "ps4", "ps5", "ps1", "ps2"
	std::string kind;     // "game", "update", "addon", "theme", "disc", "package" (does not say)
	std::string action;   // "install"; "convert" for a disc, which only this PC converts
	std::string label;    // an add-on's, which tells it from the others: contentLabel()
	int64_t size = 0;
	int64_t modified = 0; // as the file system gives it, only to see a change
	std::string cover;    // its picture's version, another when the picture changes; empty: it has none
	std::string problem;  // why a disc that is there cannot be used, without any path; it is then only told of
};

// What a package file (.pkg) says it is: fills all of `item` but its identifier,
// folder and cover. False when it is none, or only a part of one.
bool inspectFile(const std::string &path, SharedItem *item);

class SharedFolders
{
public:
	// What a PS1 or PS2 disc (.iso, .bin, .img, .cue) says of itself: fills title,
	// titleId and platform, and `path` with the file to convert. False when it is none,
	// or when it is a track of a .cue beside it: that one stands for the disc. False with
	// a `problem` is a disc that is there and cannot be used.
	// It opens what a .cue names, so it must refuse one that names an absolute
	// path or another computer before that.
	using DiscReader = std::function<bool(const std::string &path, SharedItem *item)>;
	// `mostEntries`: how many files and folders of each chosen folder are looked
	// at, so that a whole disk chosen by mistake still ends.
	explicit SharedFolders(DiscReader discs = {}, size_t mostEntries = 50000);
	// A bigger picture is no cover.
	static constexpr int64_t kMostCoverBytes = 2 * 1024 * 1024;

	// The chosen folders. What was found in one no longer chosen is gone at once.
	void setFolders(const std::vector<std::string> &folders);
	// Looks in them again. False when stopped by `cancel`, and the list stays as it was.
	bool scan(const std::atomic<bool> *cancel = nullptr);
	std::vector<SharedItem> items() const;
	// The chosen folders the last scan could not see whole, so that a short
	// list does not pass for all there is.
	enum class Seen
	{
		Unreadable, // it, or a folder in it, could not be opened or read to its end
		TooMany, // it has more than is looked at
	};
	std::map<std::string, Seen> notWhole() const;
	// Both, as GET /api/library gives them: { "rev", "items": [{ id, name, title,
	// titleId, version, platform, kind, action, size, cover }], "notWhole": [{ "folder":
	// its own name, "why": "unreadable" or "too_many" }], "unusable": [{ "name", "folder":
	// the own name of the one it is in, "why": in the PC's language }] }. No path in it.
	// `rev` is another text whenever the rest of it is.
	Json listing() const;
	// What GET /api/state says of it, every second, with the disk left alone:
	// { "folders": how many are chosen, "reading": one of them was not looked in yet,
	// "rev", "counts": { "pc" } }.
	Json summary() const;
	// The picture of the thing with that identifier, as its file is now: an image
	// beside it, or its package's own. Read from the disk; false when there is
	// none, it is over kMostCoverBytes or a link is on the way. The bytes may be
	// anything: who sends them on looks at what they are.
	bool cover(const std::string &id, std::string *bytes, std::string *version) const;
	// Pictures the app keeps itself (id, file), for what came without one. They stay
	// through the next scans, until the thing has its own.
	void setCovers(const std::vector<std::pair<std::string, std::string>> &covers);
	// The thing with that identifier, looked at again now: still in a chosen
	// folder, through no link, and the same file. Else false, and `error` says why.
	bool resolve(const std::string &id, SharedItem *item, std::string *error) const;

private:
	// One file as found in one chosen folder. A file in two folders that
	// overlap has an entry, with the same identifier, for each: it stays
	// shared when only one of them goes.
	struct Entry
	{
		SharedItem item;
		std::string listed; // the file found; item.path but for a .cue, where that is its image
		int64_t listedSize = 0;
		int64_t listedModified = 0;
		std::string real;     // `listed` with no links, to know the same file again
		std::string realPath; // the same of item.path
		std::string picture;  // the image beside `listed`; empty when the cover is the package's own
		std::string kept;     // the app's own picture, in no chosen folder; empty but after setCovers()
	};
	using Pictures = std::map<std::string, std::string>; // images seen, by folder and name in lower case
	bool chosen(const std::string &folder) const; // with mutex_ held
	std::vector<SharedItem> current() const; // items(), with mutex_ held
	void relist(); // after any change to the list, with mutex_ held
	bool identify(Entry *entry, const Pictures &pictures) const;
	std::string keptCover(const std::string &file) const; // the version of a picture of the app's own; empty: not a fit one

	const DiscReader discs_;
	const size_t mostEntries_;
	mutable std::mutex mutex_; // never held while the disk is read
	std::vector<std::string> folders_;
	std::vector<Entry> entries_;
	std::map<std::string, Seen> notWhole_;
	struct Unusable
	{
		std::string folder; // the chosen one
		std::string path;
		std::string why;
		bool operator<(const Unusable &other) const { return path < other.path; }
	};
	std::set<Unusable> unusable_;
	std::set<std::string> looked_; // the folders some scan has ended with
	// Made once for each change, not for each device that asks, and copied with no lock held.
	std::shared_ptr<const Json> listing_;
	std::string rev_;
	int64_t count_ = 0;
	const std::string salt_; // so that a cover's version does not tell the time of a file
};

} // namespace library
} // namespace orbislink
