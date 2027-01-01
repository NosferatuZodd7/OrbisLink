// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/shared_folders.h"

#include "orbislink/common/util.h"
#include "orbislink/library/installed_titles.h"
#include "orbislink/library/shelf.h"
#include "orbislink/pkg/pkg_inspector.h"
#include "orbislink/pkg/pkg_parts.h"
#include "orbislink/update/sha256.h"

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <system_error>
#include <tuple>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace orbislink {
namespace library {

namespace {

// How deep a chosen folder is looked in.
constexpr int kMaxDepth = 4;

fs::path homeFolder()
{
#ifdef _WIN32
	const wchar_t *home = _wgetenv(L"USERPROFILE");
#else
	const char *home = std::getenv("HOME");
#endif
	const fs::path path = home ? fs::path(home).lexically_normal() : fs::path();
	return path.has_filename() ? path : path.parent_path(); // it may end in a slash
}

// The folder's own name, for who must not see a path: none for the folder of
// a person of this PC, which has that person's name.
std::string shownName(fs::path path)
{
	if(!path.has_filename()) // it ends in a slash
		path = path.parent_path();
	const std::string in = toLower(path.parent_path().filename().u8string());
	return in != "users" && in != "home" && path.lexically_normal() != homeFolder() ? path.filename().u8string() : std::string();
}

const char *const kNotShared = "This is no longer shared.";
const char *const kGone = "The file is no longer in its folder.";
const char *const kChanged = "The file has changed: look in the folders again.";

// A symbolic link; on Windows anything that leads elsewhere (a junction too,
// which std::filesystem does not call a link). What cannot be told is one.
// A folder OneDrive keeps is none, but what is only in the cloud is left out:
// reading its header would download the whole game.
bool isLink(const fs::path &path)
{
#ifdef _WIN32
	constexpr DWORD kOnlyInTheCloud = 0x00040000 | 0x00400000; // FILE_ATTRIBUTE_RECALL_ON_OPEN, _ON_DATA_ACCESS
	WIN32_FIND_DATAW data;
	const HANDLE found = FindFirstFileW(path.c_str(), &data);
	if(found == INVALID_HANDLE_VALUE)
		return true;
	FindClose(found);
	if(data.dwFileAttributes & kOnlyInTheCloud)
		return true;
	return (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && IsReparseTagNameSurrogate(data.dwReserved0);
#else
	std::error_code ec;
	const fs::file_status status = fs::symlink_status(path, ec);
	return ec || fs::is_symlink(status);
#endif
}

// As the file system tells names apart.
std::string nameKey(const fs::path &path)
{
#ifdef _WIN32
	return toLower(path.u8string());
#else
	return path.u8string();
#endif
}

// Whether `path` is a regular file inside `folder` with no link on the way
// from it (the folder itself may be one: the user picked it), and what it is now.
bool lookAt(const std::string &folder, const std::string &file, int64_t *size, int64_t *modified, std::string *real)
{
	const fs::path root = fs::u8path(folder);
	const fs::path path = fs::u8path(file);
	const fs::path below = path.lexically_normal().lexically_relative(root.lexically_normal());
	if(below.empty())
		return false;
	fs::path at = root;
	for(const fs::path &part : below)
	{
		at /= part;
		if(part == ".." || isLink(at))
			return false;
	}

	std::error_code ec;
	const fs::path realRoot = fs::canonical(root, ec);
	if(ec)
		return false;
	const fs::path realFile = fs::canonical(path, ec);
	if(ec)
		return false;
	auto part = realFile.begin();
	for(const fs::path &expected : realRoot)
	{
		if(part == realFile.end() || nameKey(*part) != nameKey(expected))
			return false;
		++part;
	}

	if(!fs::is_regular_file(realFile, ec))
		return false;
	*size = static_cast<int64_t>(fs::file_size(realFile, ec));
	if(ec)
		return false;
	*modified = static_cast<int64_t>(fs::last_write_time(realFile, ec).time_since_epoch().count());
	if(ec)
		return false;
	if(real)
		*real = nameKey(realFile);
	return true;
}

// A folder of the system's own, like the recycle bin: what was deleted is not offered.
bool isSystemFolder(const fs::path &path)
{
#ifdef _WIN32
	constexpr DWORD kBoth = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM;
	return (GetFileAttributesW(path.c_str()) & kBoth) == kBoth;
#else
	const std::string name = path.filename().string();
	return name[0] == '.' || name == "lost+found";
#endif
}

// How an image is found by its folder and its name in lower case.
std::string pictureKey(const fs::path &folder, const std::string &lowerName)
{
	return folder.u8string() + '/' + lowerName;
}

// Says nothing but that another picture is another one: what it is made of is
// the size and time of the file.
std::string coverVersion(const std::string &salt, int64_t size, int64_t modified)
{
	return sha256Hex(salt + "/" + std::to_string(size) + "/" + std::to_string(modified)).substr(0, 16);
}

// What is read as a disc: the formats the PC converts.
bool isDiscImage(const std::string &extension)
{
	return extension == ".iso" || extension == ".bin" || extension == ".img" || extension == ".cue";
}

// The packages and disc images of `folder`, the ones nearest to it first;
// `pictures` gets the images on the way, by pictureKey(), and `unreadable` and
// `tooMany` say what kept it from seeing them all.
std::vector<std::string> collect(const std::string &folder, size_t mostEntries, const std::atomic<bool> *cancel,
	std::map<std::string, std::string> *pictures, bool *unreadable, bool *tooMany)
{
	std::vector<std::string> found;
	std::deque<std::pair<fs::path, int>> dirs = { { fs::u8path(folder), 0 } };
	size_t seen = 0;
	for(; !dirs.empty(); dirs.pop_front())
	{
		const int depth = dirs.front().second;
		std::error_code ec;
		fs::directory_iterator it(dirs.front().first, ec);
		for(; !ec && it != fs::directory_iterator(); it.increment(ec))
		{
			if(cancel && cancel->load())
				return found;
			if(++seen > mostEntries)
			{
				*tooMany = true;
				return found;
			}
			const fs::path &path = it->path();
			std::error_code entryError;
			if(isLink(path))
				continue;
			if(it->is_directory(entryError))
			{
				if(depth < kMaxDepth && !isSystemFolder(path))
					dirs.push_back({ path, depth + 1 });
				continue;
			}
			try
			{
				const std::string extension = toLower(path.extension().u8string());
				if(extension == ".pkg" || isDiscImage(extension))
					found.push_back(path.u8string());
				else if(extension == ".png" || extension == ".jpg" || extension == ".jpeg")
					(*pictures)[pictureKey(path.parent_path(), toLower(path.filename().u8string()))] = path.u8string();
			}
			catch(const std::exception &)
			{
				// A Windows name that is not valid Unicode has no UTF-8 form.
			}
		}
		if(ec)
			*unreadable = true;
	}
	return found;
}

// Opened here, not by the inspector: on Windows its narrow path would be
// read in the ANSI code page.
PkgInfo inspectPackage(const std::string &path, int64_t size, bool icon = false)
{
	PkgInspector::Options options;
	options.extractIcon = icon;
	options.maxIconBytes = static_cast<size_t>(SharedFolders::kMostCoverBytes);
	std::ifstream file(fs::u8path(path), std::ios::binary);
	return PkgInspector(options).inspect(path, size, [&file](int64_t offset, void *buffer, size_t length) {
		file.clear();
		file.seekg(static_cast<std::streamoff>(offset));
		file.read(static_cast<char *>(buffer), static_cast<std::streamsize>(length));
		return file.gcount() == static_cast<std::streamsize>(length);
	});
}

// A package cut short (a split one's first part, or a download not finished)
// or a later part that reads as a package by itself: a console refuses either.
bool isPkgPart(const PkgInfo &info, int64_t size)
{
	if(info.declaredSize > static_cast<uint64_t>(size))
		return true;
	const fs::path path = fs::u8path(info.path);
	std::string base;
	int index = -1;
	if(!parsePkgPartName(path.filename().u8string(), &base, &index))
		return false;
	if(index == kPkgContainerPart)
		return true;
	if(index == 0) // a PS5 package does not say its size: its other parts beside it tell
		return info.declaredSize == 0 && planPkgParts(info.path).found >= 2;
	std::error_code ec;
	return fs::exists(path.parent_path() / fs::u8path(base + "_0" + path.extension().u8string()), ec);
}

const char *kindOf(PkgCategory category)
{
	switch(category)
	{
		case PkgCategory::Game: return "game";
		case PkgCategory::Patch:
		case PkgCategory::DeltaPatch: return "update";
		case PkgCategory::Dlc: return "addon";
		case PkgCategory::Theme: return "theme";
		case PkgCategory::Unknown: break;
	}
	return "package";
}

bool describe(const PkgInfo &info, int64_t size, SharedItem *item)
{
	if(!info.valid || isPkgPart(info, size))
		return false;
	item->title = info.title;
	item->titleId = info.titleId;
	item->version = info.appVersion.empty() ? info.version : info.appVersion;
	item->platform = info.ps5 ? "ps5" : "ps4";
	item->kind = kindOf(info.kind);
	if(item->kind == "addon")
		item->label = contentLabel(info.contentId);
	item->action = "install";
	return true;
}

} // namespace

bool inspectFile(const std::string &path, SharedItem *item)
{
	std::error_code ec;
	const fs::path file = fs::u8path(path);
	const uintmax_t size = fs::file_size(file, ec);
	if(ec || toLower(file.extension().u8string()) != ".pkg")
		return false;
	item->size = static_cast<int64_t>(size);
	item->path = path;
	item->name = file.filename().u8string();
	if(!describe(inspectPackage(path, item->size), item->size, item))
		return false;
	if(item->title.empty())
		item->title = item->name;
	return true;
}

SharedFolders::SharedFolders(DiscReader discs, size_t mostEntries)
	: discs_(std::move(discs)), mostEntries_(mostEntries), salt_(randomToken())
{
	relist();
}

bool SharedFolders::chosen(const std::string &folder) const
{
	return std::find(folders_.begin(), folders_.end(), folder) != folders_.end();
}

void SharedFolders::setFolders(const std::vector<std::string> &folders)
{
	const std::lock_guard<std::mutex> lock(mutex_);
	folders_.clear();
	for(const std::string &folder : folders)
		if(!trim(folder).empty())
			folders_.push_back(folder);
	entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
		[this](const Entry &entry) { return !chosen(entry.item.folder); }), entries_.end());
	for(auto it = looked_.begin(); it != looked_.end();)
		it = chosen(*it) ? std::next(it) : looked_.erase(it);
	relist();
}

// Fills the entry of the file `listed` in `item.folder`; false when it is
// nothing to install.
bool SharedFolders::identify(Entry *entry, const Pictures &pictures) const
{
	SharedItem &item = entry->item;
	const std::string folder = item.folder;
	if(!lookAt(folder, entry->listed, &entry->listedSize, &entry->listedModified, &entry->real))
		return false;
	const fs::path path = fs::u8path(entry->listed);
	int64_t iconSize = 0;
	if(toLower(path.extension().u8string()) == ".pkg")
	{
		const PkgInfo info = inspectPackage(entry->listed, entry->listedSize);
		if(!describe(info, entry->listedSize, &item))
			return false;
		item.path = entry->listed;
		iconSize = info.iconSize;
	}
	else
	{
		item.path = entry->listed;
		if(!discs_ || !discs_(entry->listed, &item))
			return false;
		// A .cue may name its image with "..": what is checked is what is used.
		item.path = fs::u8path(item.path).lexically_normal().u8string();
		item.kind = "disc";
		item.action = "convert";
	}
	item.folder = folder;
	item.name = path.filename().u8string();
	if(item.title.empty())
		item.title = item.name;
	// The picture, as the shelf picks it, without opening it: the folder's names
	// and the package's header were already read, so an item with an image beside
	// it costs one more look at a file, and any other nothing.
	if(iconSize > 0 && iconSize <= kMostCoverBytes)
		item.cover = coverVersion(salt_, entry->listedSize, entry->listedModified);
	for(const std::string &name : pictureNames(path.stem().u8string(), item.titleId))
	{
		const auto beside = pictures.find(pictureKey(path.parent_path(), name));
		int64_t size = 0, modified = 0;
		if(beside == pictures.end() || !lookAt(folder, beside->second, &size, &modified, nullptr) || size <= 0
			|| size > kMostCoverBytes)
			continue;
		entry->picture = beside->second;
		item.cover = coverVersion(salt_, size, modified);
		break;
	}
	return lookAt(folder, item.path, &item.size, &item.modified, &entry->realPath);
}

bool SharedFolders::scan(const std::atomic<bool> *cancel)
{
	std::vector<std::string> folders;
	{
		const std::lock_guard<std::mutex> lock(mutex_);
		folders = folders_;
	}

	std::vector<Entry> found;
	std::map<std::string, Seen> notWhole;
	std::set<Unusable> unusable;
	std::set<std::string> images; // of the .cue files listed
	for(const std::string &folder : folders)
	{
		std::vector<std::string> files;
		Pictures pictures;
		bool unreadable = false, tooMany = false;
		try
		{
			files = collect(folder, mostEntries_, cancel, &pictures, &unreadable, &tooMany);
		}
		catch(const std::exception &)
		{
			unreadable = true; // it is no path here
		}
		if(unreadable || tooMany)
			notWhole[folder] = unreadable ? Seen::Unreadable : Seen::TooMany;
		// Cue sheets first: the reader then knows their tracks.
		std::stable_partition(files.begin(), files.end(),
			[](const std::string &file) { return toLower(fs::u8path(file).extension().u8string()) == ".cue"; });
		for(const std::string &file : files)
		{
			if(cancel && cancel->load())
				return false;
			Entry entry;
			entry.item.folder = folder;
			entry.listed = file;
			try
			{
				if(!identify(&entry, pictures))
				{
					if(!entry.item.problem.empty())
						unusable.insert({ folder, file, entry.item.problem });
					continue;
				}
			}
			catch(const std::exception &)
			{
				continue;
			}
			if(entry.realPath != entry.real)
				images.insert(entry.realPath);
			found.push_back(std::move(entry));
		}
	}
	if(cancel && cancel->load())
		return false;
	found.erase(std::remove_if(found.begin(), found.end(),
		[&images](const Entry &entry) { return images.count(entry.real) != 0; }), found.end());

	auto sameFile = [](const Entry &entry) {
		return std::make_tuple(entry.real, entry.listedSize, entry.listedModified, entry.realPath, entry.item.size,
			entry.item.modified);
	};
	std::map<decltype(sameFile(Entry())), std::pair<std::string, std::string>> known; // identifier, kept picture
	{
		const std::lock_guard<std::mutex> lock(mutex_);
		for(const Entry &entry : entries_)
			known[sameFile(entry)] = { entry.item.id, entry.kept };
	}
	for(Entry &entry : found)
	{
		auto &[id, kept] = known[sameFile(entry)];
		if(id.empty())
			id = randomToken();
		entry.item.id = id;
		if(entry.item.cover.empty())
		{
			entry.item.cover = keptCover(kept);
			entry.kept = entry.item.cover.empty() ? std::string() : kept;
		}
	}

	const std::lock_guard<std::mutex> lock(mutex_);
	// Folders may have been taken away meanwhile.
	found.erase(std::remove_if(found.begin(), found.end(),
		[this](const Entry &entry) { return !chosen(entry.item.folder); }), found.end());
	entries_ = std::move(found);
	notWhole_ = std::move(notWhole);
	unusable_ = std::move(unusable);
	looked_ = std::set<std::string>(folders.begin(), folders.end());
	relist();
	return true;
}

std::string SharedFolders::keptCover(const std::string &file) const
{
	int64_t size = 0, modified = 0;
	if(file.empty() || !lookAt(fs::u8path(file).parent_path().u8string(), file, &size, &modified, nullptr) || size <= 0
		|| size > kMostCoverBytes)
		return {};
	return coverVersion(salt_, size, modified);
}

void SharedFolders::setCovers(const std::vector<std::pair<std::string, std::string>> &covers)
{
	std::map<std::string, std::pair<std::string, std::string>> fit; // of each identifier, the file and its version
	for(const auto &[id, file] : covers)
		if(const std::string version = keptCover(file); !version.empty())
			fit[id] = { file, version };
	const std::lock_guard<std::mutex> lock(mutex_);
	for(Entry &entry : entries_)
		if(const auto one = fit.find(entry.item.id); one != fit.end() && entry.item.cover.empty())
			std::tie(entry.kept, entry.item.cover) = one->second;
	relist();
}

std::map<std::string, SharedFolders::Seen> SharedFolders::notWhole() const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	std::map<std::string, Seen> now;
	for(const auto &entry : notWhole_)
		if(chosen(entry.first))
			now.insert(entry);
	return now;
}

std::vector<SharedItem> SharedFolders::items() const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	return current();
}

std::vector<SharedItem> SharedFolders::current() const
{
	std::vector<SharedItem> items;
	std::set<std::string> listed;
	for(const Entry &entry : entries_)
		if(listed.insert(entry.item.id).second)
			items.push_back(entry.item);
	return items;
}

Json SharedFolders::listing() const
{
	std::shared_ptr<const Json> list;
	{
		const std::lock_guard<std::mutex> lock(mutex_);
		list = listing_;
	}
	return *list;
}

Json SharedFolders::summary() const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	Json counts = Json::makeObject();
	counts.set("pc", Json::fromInt(count_));
	Json value = Json::makeObject();
	value.set("folders", Json::fromInt(static_cast<int64_t>(folders_.size())));
	value.set("reading", Json::fromBool(std::any_of(folders_.begin(), folders_.end(),
		[this](const std::string &folder) { return !looked_.count(folder); })));
	value.set("rev", Json::fromString(rev_));
	value.set("counts", counts);
	return value;
}

void SharedFolders::relist()
{
	std::vector<SharedItem> found = current();
	std::sort(found.begin(), found.end(), [](const SharedItem &a, const SharedItem &b) {
		return std::make_pair(toLower(a.title), a.name) < std::make_pair(toLower(b.title), b.name);
	});
	static constexpr std::pair<const char *, std::string SharedItem::*> kTexts[] = { { "id", &SharedItem::id },
		{ "name", &SharedItem::name }, { "title", &SharedItem::title }, { "titleId", &SharedItem::titleId },
		{ "version", &SharedItem::version }, { "platform", &SharedItem::platform }, { "kind", &SharedItem::kind },
		{ "action", &SharedItem::action }, { "cover", &SharedItem::cover } };
	Json list = Json::makeArray();
	for(const SharedItem &item : found)
	{
		Json one = Json::makeObject();
		for(const auto &[key, member] : kTexts)
			one.set(key, Json::fromString(item.*member));
		one.set("size", Json::fromInt(item.size));
		list.push(one);
	}
	Json partial = Json::makeArray();
	for(const auto &[folder, why] : notWhole_)
	{
		if(!chosen(folder))
			continue;
		std::string name;
		try
		{
			name = shownName(fs::u8path(folder));
		}
		catch(const std::exception &)
		{
			// It is no path here.
		}
		Json one = Json::makeObject();
		one.set("folder", Json::fromString(name));
		one.set("why", Json::fromString(why == Seen::Unreadable ? "unreadable" : "too_many"));
		partial.push(one);
	}
	Json unusable = Json::makeArray();
	for(const Unusable &disc : unusable_)
	{
		if(!chosen(disc.folder))
			continue;
		const fs::path path = fs::u8path(disc.path);
		Json one = Json::makeObject();
		one.set("name", Json::fromString(path.filename().u8string()));
		one.set("folder", Json::fromString(shownName(path.parent_path())));
		one.set("why", Json::fromString(disc.why));
		unusable.push(one);
	}
	Json value = Json::makeObject();
	value.set("items", list);
	value.set("notWhole", partial);
	value.set("unusable", unusable);
	// Of what the list says, so that looking again and finding the same changes nothing.
	rev_ = sha256Hex(value.dump()).substr(0, 16);
	value.set("rev", Json::fromString(rev_));
	count_ = static_cast<int64_t>(found.size());
	listing_ = std::make_shared<const Json>(std::move(value));
}

bool SharedFolders::cover(const std::string &id, std::string *bytes, std::string *version) const
{
	Entry entry;
	{
		const std::lock_guard<std::mutex> lock(mutex_);
		const auto known = std::find_if(entries_.begin(), entries_.end(),
			[&id](const Entry &one) { return one.item.id == id; });
		if(known == entries_.end() || known->item.cover.empty())
			return false;
		entry = *known;
	}
	try
	{
		const bool own = entry.picture.empty() && entry.kept.empty();
		const std::string &file = own ? entry.listed : !entry.picture.empty() ? entry.picture : entry.kept;
		// The app's own picture is in no chosen folder.
		const std::string folder = entry.kept.empty() ? entry.item.folder : fs::u8path(file).parent_path().u8string();
		int64_t size = 0, modified = 0;
		if(!lookAt(folder, file, &size, &modified, nullptr))
			return false;
		*version = coverVersion(salt_, size, modified);
		if(own)
		{
			if(*version != entry.item.cover) // another package by now
				return false;
			const PkgInfo info = inspectPackage(file, size, true);
			bytes->assign(info.iconPng.begin(), info.iconPng.end());
			if(bytes->empty())
				return false;
		}
		else
		{
			if(size <= 0 || size > kMostCoverBytes)
				return false;
			bytes->resize(static_cast<size_t>(size));
			std::ifstream in(fs::u8path(file), std::ios::binary);
			if(!in.read(&(*bytes)[0], static_cast<std::streamsize>(size)))
				return false;
		}
		// Still that file: written or put in its place meanwhile, what was read is not it.
		int64_t after = 0, changed = 0;
		return lookAt(folder, file, &after, &changed, nullptr) && after == size && changed == modified;
	}
	catch(const std::exception &)
	{
		return false;
	}
}

bool SharedFolders::resolve(const std::string &id, SharedItem *item, std::string *error) const
{
	auto fail = [error](const char *why) {
		if(error)
			*error = why;
		return false;
	};
	Entry entry;
	{
		const std::lock_guard<std::mutex> lock(mutex_);
		const auto known = std::find_if(entries_.begin(), entries_.end(),
			[&id](const Entry &one) { return one.item.id == id; });
		if(known == entries_.end())
			return fail(kNotShared);
		entry = *known;
	}
	try
	{
		int64_t listedSize = 0, listedModified = 0, size = 0, modified = 0;
		if(!lookAt(entry.item.folder, entry.listed, &listedSize, &listedModified, nullptr)
			|| !lookAt(entry.item.folder, entry.item.path, &size, &modified, nullptr))
			return fail(kGone);
		if(listedSize != entry.listedSize || listedModified != entry.listedModified || size != entry.item.size
			|| modified != entry.item.modified)
			return fail(kChanged);
	}
	catch(const std::exception &)
	{
		return fail(kGone);
	}
	if(item)
		*item = entry.item;
	return true;
}

} // namespace library
} // namespace orbislink
