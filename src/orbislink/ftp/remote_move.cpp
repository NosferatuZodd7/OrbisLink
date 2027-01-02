// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/ftp/remote_move.h"

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <optional>
#include <vector>

namespace fs = std::filesystem;

namespace orbislink {

namespace {

std::string parentOf(const std::string &path)
{
	const size_t slash = path.find_last_of('/');
	return slash == 0 || slash == std::string::npos ? std::string("/") : path.substr(0, slash);
}

std::string nameOf(const std::string &path)
{
	return path.substr(path.find_last_of('/') + 1);
}

// What is at `path`: found in its parent's listing.
bool lookUp(FtpClient &ftp, const std::string &path, FtpEntry *found)
{
	std::vector<FtpEntry> entries;
	if(!ftp.list(parentOf(path), &entries).ok)
		return false;
	for(const FtpEntry &entry : entries)
		if(entry.name == nameOf(path))
		{
			if(found)
				*found = entry;
			return true;
		}
	return false;
}

// The drive of a PS5 that `path` is on, by its first folders; empty when they do not say.
std::string ps5DriveOf(const std::string &path)
{
	const std::string top = path.substr(0, path.find('/', 1));
	if(top == "/data" || top == "/user")
		return "internal";
	return startsWith(path, "/mnt/usb") || startsWith(path, "/mnt/ext") ? path.substr(0, path.find('/', 5)) : std::string();
}

struct Item
{
	std::string relative; // "" for the top
	bool directory = false;
	int64_t size = 0;
};

// What a walk does at a listed folder that may be a link, or a mounted folder
// (FtpClient::askFolder). In doubt, and at a mounted one, all but the first stop.
enum class Links
{
	AsFolders, // goes through them all: nothing in them is changed
	Asked,     // goes through links, and only links
	LeftOut,   // leaves links, and what they lead to, out of `items`
};

// Everything under a folder, folders before what is in them; `items` ends with
// the folder itself.
bool walk(FtpClient &ftp, const std::string &root, const std::string &relative, std::vector<Item> *items,
	std::string *error, Links links = Links::AsFolders, const std::function<bool()> &stopped = nullptr)
{
	if(stopped && stopped())
	{
		*error = QT_TRANSLATE_NOOP("Messages", "Cancelled by the user.");
		return false;
	}
	const std::string folder = relative.empty() ? root : root + "/" + relative;
	std::vector<FtpEntry> entries;
	const FtpResult listed = ftp.list(folder, &entries);
	if(!listed.ok)
	{
		*error = listed.message;
		return false;
	}
	// Not of an empty one: the question would delete it.
	if(links != Links::AsFolders && !entries.empty())
	{
		FtpResult why;
		const FtpClient::FolderIs is = ftp.askFolder(folder, &why);
		if(is == FtpClient::FolderIs::Unsure)
		{
			*error = why.message;
			return false;
		}
		if(is == FtpClient::FolderIs::Link && links == Links::LeftOut)
		{
			items->pop_back();
			return true;
		}
	}
	for(const FtpEntry &entry : entries)
	{
		if(entry.name.empty() || entry.name == "." || entry.name == "..")
			continue;
		const std::string child = relative.empty() ? entry.name : relative + "/" + entry.name;
		items->push_back({ child, entry.isDirectory, entry.isDirectory ? 0 : entry.size });
		if(entry.isDirectory && !walk(ftp, root, child, items, error, links, stopped))
			return false;
	}
	return true;
}

} // namespace

namespace {

// What the files on their way through this PC still need of its disk, all the copies together.
std::atomic<int64_t> stillNeeded { 0 };
constexpr int64_t kSpare = 64LL * 1024 * 1024;

int64_t roomIn(const std::string &folder)
{
	const int64_t room = freeBytesOn(folder);
	return room < 0 ? INT64_MAX : room;
}

// What a copy cut by a crash left there, of no use to anybody.
void sweep(const std::string &scratchDir)
{
	std::error_code ec;
	for(const fs::directory_entry &entry : fs::directory_iterator(fs::u8path(scratchDir), ec))
		if(const auto written = entry.last_write_time(ec); !ec && startsWith(entry.path().filename().u8string(), "moving")
			&& fs::file_time_type::clock::now() - written > std::chrono::hours(24))
			fs::remove(entry.path(), ec);
}

// Copies `from` (a file, or a folder and everything in it) to `to` through
// this PC: each file downloaded into `scratchDir`, sent to its place and its
// size checked there. `items` is what `from` holds (see walk). After a failure
// no other file begins. What was made before it, or before a cancel, is left as
// it is, the half-sent files aside.
FtpResult copyThroughPc(FtpClient &ftp, const std::string &from, const std::string &to,
	const std::vector<Item> &items, const std::string &scratchDir, const FtpProgressCallback &progress,
	const ManyFiles &many)
{
	int64_t bytes = 0;
	int64_t largest = 0;
	for(const Item &item : items)
	{
		bytes += item.size;
		largest = std::max(largest, item.size);
	}
	std::error_code ec;
	fs::create_directories(fs::u8path(scratchDir), ec);
	sweep(scratchDir);
	if(roomIn(scratchDir) - stillNeeded < largest + kSpare)
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages",
			"Not enough free space on this PC to copy it")) + " (" + humanBytes(largest) + ")");

	const int64_t total = bytes * 2;
	auto at = [&](const Item &item, const std::string &root) {
		return item.relative.empty() ? root : root + "/" + item.relative;
	};
	std::mutex mutex; // of all that follows
	int64_t done = 0;
	size_t next = 0;
	int under = 0;
	FtpResult result = FtpResult::success(); // the first that was not
	std::string half; // what could not be taken off the console again

	// Down, up, and its size asked there. `told`: how far it is, of twice its size.
	const auto copyFile = [&](const Item &item, const std::string &local, const std::function<bool(int64_t)> &told) {
		const std::string target = at(item, to);
		int64_t needs = item.size;
		FtpResult step = ftp.download(at(item, from), local, [&](int64_t got, int64_t) {
			const int64_t left = std::max<int64_t>(0, item.size - got);
			stillNeeded += left - needs;
			needs = left;
			return told(got);
		});
		stillNeeded -= needs;
		const bool sent = step.ok;
		if(step.ok)
			step = ftp.upload(local, target, [&](int64_t sent, int64_t) { return told(item.size + sent); });
		int64_t landed = -1;
		if(step.ok)
			if(const FtpResult asked = ftp.remoteSize(target, &landed, true); !asked.ok || landed != item.size)
				step = asked.turnedAway ? asked : FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages",
					"The copy on the console is not the same size")) + ": " + target);
		std::error_code ignored;
		fs::remove(fs::u8path(local), ignored);
		// The half-made copy goes; the original was never touched.
		if(!step.ok)
			if(const FtpResult removed = ftp.removeFile(target); sent && !removed.ok && !removed.final)
			{
				std::lock_guard<std::mutex> lock(mutex);
				half += (half.empty() ? "" : ", ") + target;
			}
		return step;
	};
	const auto oneFile = [&](const Item &item, const std::string &local) {
		int64_t mine = 0;
		const auto told = [&](int64_t now) {
			std::lock_guard<std::mutex> lock(mutex);
			done += now - mine;
			mine = now;
			if(many.eachFile)
				many.eachFile(at(item, from), now, item.size * 2);
			return !progress || progress(done, total);
		};
		FtpResult step = copyFile(item, local, told);
		if(step.ok && !told(item.size * 2))
		{
			step = FtpResult::failure("cancelled");
			step.cancelled = true;
		}
		std::lock_guard<std::mutex> lock(mutex);
		--under;
		if(many.eachFile)
			many.eachFile(at(item, from), -1, item.size * 2);
		if(!step.ok && result.ok)
			result = step;
	};
	// Folders are made here, one thread at a time, and so before the files in them.
	const auto begin = [&]() -> AtOnce::Work {
		std::unique_lock<std::mutex> lock(mutex);
		while(result.ok && next < items.size())
		{
			const Item &item = items[next];
			if(!item.directory)
			{
				// One always goes; another beside it only with room here for both.
				if(under > 0 && roomIn(scratchDir) - stillNeeded < item.size + kSpare)
					return {};
				++next;
				++under;
				stillNeeded += item.size;
				return [&oneFile, &item, local = joinPath(scratchDir, "moving-" + randomToken(6) + ".part")]() {
					oneFile(item, local);
				};
			}
			++next;
			lock.unlock();
			const FtpResult made = ftp.makeDirectory(at(item, to));
			lock.lock();
			if(!made.ok && result.ok)
				result = made;
		}
		return {};
	};
	if(many.atOnce)
		many.atOnce->run(begin, true);
	else
		while(const AtOnce::Work work = begin())
			work();
	if(FtpClient::filesAtOnce(ftp.config()) > 1)
	{
		ftp.dropIdleHandles(); // as many as files went: the console may have no other place
		if(!half.empty() && !result.cancelled)
			result.message = std::string(QT_TRANSLATE_NOOP("Messages", "These may be there only in part, and the app could "
				"not delete them: look at them on the console")) + ": " + half + ": " + result.message;
	}
	return result;
}

// What `from` is and holds, top first.
FtpResult itemsOf(FtpClient &ftp, const std::string &from, std::vector<Item> *items, Links links)
{
	FtpEntry top;
	if(!lookUp(ftp, from, &top))
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages", "It is not on the console any more"))
			+ ": " + from);
	items->assign({ { std::string(), top.isDirectory, top.isDirectory ? 0 : top.size } });
	std::string why;
	if(top.isDirectory && !walk(ftp, from, std::string(), items, &why, links))
		return FtpResult::failure(why);
	return FtpResult::success();
}

} // namespace

FtpResult moveOnConsole(FtpClient &ftp, const std::string &fromPath, const std::string &toPath,
	const std::string &scratchDir, const FtpProgressCallback &progress, bool *throughPc, FtpClient *stored,
	const ManyFiles &many)
{
	if(throughPc)
		*throughPc = false;
	const std::string from = normalizeRemotePath(fromPath);
	const std::string to = normalizeRemotePath(toPath);
	if(from == to)
		return FtpResult::success();
	// Checked before anything is done: otherwise the refused rename falls
	// back to the copy, and only the delete of the original is refused.
	if(!ftp.isWriteAllowed(from) || !ftp.isWriteAllowed(to))
		return FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "Protected system area: turn on Advanced "
			"mode in the settings."));
	// Into itself: no rename does it, and a copy would be deleted with the original.
	if(startsWith(to, from + "/"))
		return FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "A folder cannot be moved into itself."));
	if(lookUp(ftp, to, nullptr))
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages",
			"There is already something with that name there")) + ": " + to);

	const std::string drive = stored ? ps5DriveOf(from) : std::string(), other = stored ? ps5DriveOf(to) : std::string();
	std::string why = "another drive of a PS5";
	if(drive.empty() || other.empty() || drive == other)
	{
		const FtpResult renamed = ftp.rename(from, to);
		if(renamed.ok || renamed.cancelled)
			return renamed;
		// Not renamed: most likely another disk. Through this PC, then — if it is
		// still there to copy.
		if(!lookUp(ftp, from, nullptr))
			return renamed;
		why = renamed.message;
	}

	// The sizes are read by the client that copies: a server that decrypts says others.
	FtpClient &copier = stored ? *stored : ftp;
	if(stored && FtpClient::filesAtOnce(ftp.config()) > 1)
		ftp.dropIdleHandles(); // each has its own connections, and the console may have few places
	if(const FtpResult ready = copier.ready(progress); !ready.ok)
		return ready;
	std::vector<Item> items;
	const FtpResult listed = itemsOf(copier, from, &items, Links::Asked);
	if(!listed.ok)
		return listed;

	logInfo("FTP: " + from + " cannot be renamed to " + to + " (" + why
		+ "); copying it through this PC.");
	if(throughPc)
		*throughPc = true;
	const FtpResult copied = copyThroughPc(copier, from, to, items, scratchDir, progress, many);
	if(!copied.ok)
		return copied;

	// All of it is in place: the original goes, what is in folders first. The
	// links before that, so that nothing is deleted through one.
	bool some = false;
	auto failed = [&](const Item &item, const FtpResult &removed) {
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages",
			"Copied, but the original could not be deleted")) + ": "
			+ (item.relative.empty() ? std::string() : deletedSoFar(some)) + removed.message);
	};
	auto at = [&](const Item &item) { return item.relative.empty() ? from : from + "/" + item.relative; };
	std::vector<Item> left;
	std::optional<std::string> gone; // the last to go: what `items` has in it comes right after
	for(const Item &item : items)
	{
		if(gone && startsWith(at(item), *gone + "/"))
			continue;
		bool full = true;
		if(item.directory)
		{
			const FtpResult removed = ftp.removeFolderOrLink(at(item), &full);
			if(!removed.ok && !full)
				return failed(item, removed);
			some = some || removed.ok;
		}
		if(full)
			left.push_back(item);
		else
			gone = at(item);
	}
	for(auto it = left.rbegin(); it != left.rend(); ++it)
	{
		FtpResult removed;
		if(it->directory)
			ftp.askFolder(at(*it), &removed, true);
		else
			removed = ftp.removeFile(at(*it));
		if(!removed.ok)
			return failed(*it, removed);
		some = true;
	}
	return FtpResult::success();
}

FtpResult copyOnConsole(FtpClient &ftp, const std::string &fromPath, const std::string &toPath,
	const std::string &scratchDir, const FtpProgressCallback &progress, const ManyFiles &many)
{
	const std::string from = normalizeRemotePath(fromPath);
	const std::string to = normalizeRemotePath(toPath);
	if(from == to || startsWith(to, from + "/"))
		return FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "A folder cannot be copied into itself."));
	if(const FtpResult ready = ftp.ready(progress); !ready.ok)
		return ready;
	if(lookUp(ftp, to, nullptr))
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages",
			"There is already something with that name there")) + ": " + to);
	std::vector<Item> items;
	const FtpResult listed = itemsOf(ftp, from, &items, Links::AsFolders);
	if(!listed.ok)
		return listed;
	// The consoles' servers have no copy command: it goes through this PC.
	return copyThroughPc(ftp, from, to, items, scratchDir, progress, many);
}

FtpResult chmodOnConsole(FtpClient &ftp, const std::string &pathIn, bool isDirectory, const std::string &mode,
	bool everythingInside, const std::function<bool(int done, int total)> &progress)
{
	const std::string path = normalizeRemotePath(pathIn);
	std::vector<Item> items { { std::string(), isDirectory, 0 } };
	std::string why;
	if(isDirectory && everythingInside && !walk(ftp, path, std::string(), &items, &why, Links::LeftOut))
		return FtpResult::failure(why);
	if(items.empty())
		return FtpResult::failure(std::string(QT_TRANSLATE_NOOP("Messages", "It is a link to another folder: change "
			"the permissions there")) + " (" + path + ")");
	const int total = static_cast<int>(items.size());
	int done = 0;
	for(const Item &item : items)
	{
		if(progress && !progress(done, total))
		{
			FtpResult cancelled = FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "Operation cancelled."));
			cancelled.cancelled = true;
			return cancelled;
		}
		const std::string target = item.relative.empty() ? path : path + "/" + item.relative;
		const FtpResult changed = ftp.setPermissions(target, mode);
		if(!changed.ok)
		{
			FtpResult refused = FtpResult::failure(changed.message + " (" + target + ")");
			refused.final = true;
			return refused;
		}
		++done;
	}
	if(progress)
		progress(total, total);
	return FtpResult::success();
}

namespace {

// `some`: whether anything went. The folder first asked for passes none.
FtpResult removeTree(FtpClient &ftp, const std::string &path, bool isDirectory, bool *some)
{
	auto named = [&](const FtpResult &result) {
		return result.ok ? result : FtpResult::failure(result.message + " (" + path + ")");
	};
	bool full = false;
	const FtpResult removed = isDirectory ? ftp.removeFolderOrLink(path, &full) : named(ftp.removeFile(path));
	if(!full)
	{
		if(some && removed.ok)
			*some = true;
		return removed;
	}
	bool any = false;
	auto stopped = [&](FtpResult why) {
		if(!some)
			why.message = deletedSoFar(any) + why.message;
		return why;
	};
	std::vector<FtpEntry> entries;
	const FtpResult listed = ftp.list(path, &entries);
	if(!listed.ok)
		return stopped(named(listed));
	for(const FtpEntry &entry : entries)
	{
		if(entry.name.empty() || entry.name == "." || entry.name == "..")
			continue;
		const FtpResult inside = removeTree(ftp, path + "/" + entry.name, entry.isDirectory, some ? some : &any);
		if(!inside.ok)
			return stopped(inside);
	}
	FtpResult emptied;
	ftp.askFolder(path, &emptied, true);
	return emptied;
}

} // namespace

FtpResult removeOnConsole(FtpClient &ftp, const std::string &path, bool isDirectory)
{
	return removeTree(ftp, normalizeRemotePath(path), isDirectory, nullptr);
}

FtpResult listTreeOnConsole(FtpClient &ftp, const std::string &rootIn, std::vector<RemoteTreeFile> *files,
	std::vector<std::string> *folders, const std::function<bool()> &stopped)
{
	const std::string root = normalizeRemotePath(rootIn);
	std::vector<Item> items;
	std::string why;
	if(!walk(ftp, root, std::string(), &items, &why, Links::AsFolders, stopped))
		return FtpResult::failure(why);
	if(folders)
		folders->push_back(std::string());
	for(const Item &item : items)
	{
		if(item.directory)
		{
			if(folders)
				folders->push_back(item.relative);
			continue;
		}
		files->push_back({ root + "/" + item.relative, item.relative, item.size });
	}
	return FtpResult::success();
}

} // namespace orbislink
