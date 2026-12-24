// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/shared_folders.h"

#include "orbislink/common/util.h"
#include "orbislink/pkg/pkg_inspector.h"
#include "orbislink/pkg/pkg_parts.h"

#include <algorithm>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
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

// How deep a chosen folder is looked in, and how many files and folders of
// it are looked at: a whole disk chosen by mistake still ends.
constexpr int kMaxDepth = 4;
constexpr size_t kMaxEntries = 50000;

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

// The .pkg, .iso and .cue files of `folder`, the ones nearest to it first.
std::vector<std::string> collect(const std::string &folder, const std::atomic<bool> *cancel)
{
	std::vector<std::string> found;
	std::deque<std::pair<fs::path, int>> dirs = { { fs::u8path(folder), 0 } };
	size_t seen = 0;
	for(; !dirs.empty(); dirs.pop_front())
	{
		const int depth = dirs.front().second;
		std::error_code ec;
		fs::directory_iterator it(dirs.front().first, fs::directory_options::skip_permission_denied, ec);
		for(; !ec && it != fs::directory_iterator(); it.increment(ec))
		{
			if(++seen > kMaxEntries || (cancel && cancel->load()))
				return found;
			const fs::path &path = it->path();
			std::error_code entryError;
			if(isLink(path))
				continue;
			if(it->is_directory(entryError))
			{
				if(depth < kMaxDepth)
					dirs.push_back({ path, depth + 1 });
				continue;
			}
			try
			{
				const std::string extension = toLower(path.extension().u8string());
				if(extension == ".pkg" || extension == ".iso" || extension == ".cue")
					found.push_back(path.u8string());
			}
			catch(const std::exception &)
			{
				// A Windows name that is not valid Unicode has no UTF-8 form.
			}
		}
	}
	return found;
}

// Opened here, not by the inspector: on Windows its narrow path would be
// read in the ANSI code page.
PkgInfo inspectPackage(const std::string &path, int64_t size)
{
	PkgInspector::Options options;
	options.extractIcon = false;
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

} // namespace

SharedFolders::SharedFolders(DiscReader discs) : discs_(std::move(discs)) {}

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
}

// Fills the entry of the file `listed` in `item.folder`; false when it is
// nothing to install.
bool SharedFolders::identify(Entry *entry) const
{
	SharedItem &item = entry->item;
	const std::string folder = item.folder;
	if(!lookAt(folder, entry->listed, &entry->listedSize, &entry->listedModified, &entry->real))
		return false;
	const fs::path path = fs::u8path(entry->listed);
	if(toLower(path.extension().u8string()) == ".pkg")
	{
		const PkgInfo info = inspectPackage(entry->listed, entry->listedSize);
		if(!info.valid || isPkgPart(info, entry->listedSize))
			return false;
		item.title = info.title;
		item.titleId = info.titleId;
		item.version = info.appVersion.empty() ? info.version : info.appVersion;
		item.platform = info.ps5 ? "ps5" : "ps4";
		item.kind = kindOf(info.kind);
		item.action = "install";
		item.path = entry->listed;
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
	std::set<std::string> images; // of the .cue files listed
	for(const std::string &folder : folders)
	{
		std::vector<std::string> files;
		try
		{
			files = collect(folder, cancel);
		}
		catch(const std::exception &)
		{
			// A folder that is no path here: nothing in it.
		}
		for(const std::string &file : files)
		{
			if(cancel && cancel->load())
				return false;
			Entry entry;
			entry.item.folder = folder;
			entry.listed = file;
			try
			{
				if(!identify(&entry))
					continue;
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

	const std::lock_guard<std::mutex> lock(mutex_);
	// Folders may have been taken away meanwhile.
	found.erase(std::remove_if(found.begin(), found.end(),
		[this](const Entry &entry) { return !chosen(entry.item.folder); }), found.end());
	auto sameFile = [](const Entry &entry) {
		return std::make_tuple(entry.real, entry.listedSize, entry.listedModified, entry.realPath, entry.item.size,
			entry.item.modified);
	};
	std::map<decltype(sameFile(Entry())), std::string> ids;
	for(const Entry &entry : entries_)
		ids[sameFile(entry)] = entry.item.id;
	for(Entry &entry : found)
	{
		std::string &id = ids[sameFile(entry)];
		if(id.empty())
			id = randomToken();
		entry.item.id = id;
	}
	entries_ = std::move(found);
	return true;
}

std::vector<SharedItem> SharedFolders::items() const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	std::vector<SharedItem> items;
	std::set<std::string> listed;
	for(const Entry &entry : entries_)
		if(listed.insert(entry.item.id).second)
			items.push_back(entry.item);
	return items;
}

bool SharedFolders::resolve(const std::string &id, SharedItem *item, std::string *error) const
{
	auto fail = [error](const char *why) {
		if(error)
			*error = why;
		return false;
	};
	auto find = [this, &id](Entry *entry) {
		const std::lock_guard<std::mutex> lock(mutex_);
		const auto it = std::find_if(entries_.begin(), entries_.end(),
			[&id](const Entry &known) { return known.item.id == id; });
		if(it == entries_.end())
			return false;
		*entry = *it;
		return true;
	};
	Entry entry;
	if(!find(&entry))
		return fail(kNotShared);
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
	// Its folder may have been taken away while the disk was read.
	Entry now;
	if(!find(&now) || now.item.folder != entry.item.folder)
		return fail(kNotShared);
	if(item)
		*item = entry.item;
	return true;
}

} // namespace library
} // namespace orbislink
