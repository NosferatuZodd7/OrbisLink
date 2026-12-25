// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/store/store_installer.h"

#include "orbislink/common/installation.h"
#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/store/store_catalog.h"
#include "orbislink/store/zip_reader.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace fs = std::filesystem;

namespace orbislink::store {

namespace {

bool fail(std::string *error, const std::string &why)
{
	if(error)
		*error = why;
	return false;
}

std::string parentOf(const std::string &path)
{
	const size_t slash = path.find_last_of('/');
	return slash == 0 || slash == std::string::npos ? std::string("/") : path.substr(0, slash);
}

std::string nameOf(const std::string &path)
{
	return path.substr(path.find_last_of('/') + 1);
}

// Whether the folder or file is in its parent's listing; nothing when the
// console did not list it.
std::optional<bool> there(StoreRemote &remote, const std::string &path, std::string *error = nullptr)
{
	std::vector<FtpEntry> entries;
	std::string why;
	if(!remote.list(parentOf(path), &entries, error ? error : &why))
		return std::nullopt;
	return std::any_of(entries.begin(), entries.end(), [&](const FtpEntry &entry) { return entry.name == nameOf(path); });
}

bool exists(StoreRemote &remote, const std::string &path)
{
	return there(remote, path).value_or(false);
}

// A rename whose answer was lost may well have been done: what is there now
// tells it from a refusal.
bool moved(StoreRemote &remote, const std::string &from, const std::string &to, std::string *error)
{
	return remote.rename(from, to, error) || (exists(remote, to) && there(remote, from) == false);
}

// Makes a folder unless it is there: making one that exists is an error
// the FTP client would retry.
void ensureDir(StoreRemote &remote, const std::string &dir)
{
	if(!exists(remote, dir))
		remote.makeDirectory(dir);
}

// The permissions in a LIST line: "drwxrwxrwx 1 …".
bool openToAll(const FtpEntry &entry)
{
	return entry.rawLine.size() >= 10 && entry.rawLine.compare(1, 9, "rwxrwxrwx") == 0;
}

bool readJsonFile(const std::string &path, Json *out)
{
	std::ifstream in(fs::u8path(path), std::ios::binary);
	if(!in)
		return false;
	const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	*out = Json::parse(text);
	return out->isObject();
}

// What the new version has, and what the earlier copies put beside it.
struct NewFolder
{
	std::string path;
	std::set<std::string> folders;
	std::set<std::string> files;
	std::vector<std::string> carried;
	// Names a newer copy has, moved on or not, and folders of it that could
	// not be looked into: an older copy never takes their place.
	std::set<std::string> taken;
	// The console stopped answering: each more request would wait half a minute.
	bool gone = false;

	bool isTaken(std::string name) const
	{
		while(!taken.count(name))
		{
			if(name.empty())
				return false;
			const size_t slash = name.find_last_of('/');
			name.resize(slash == std::string::npos ? 0 : slash);
		}
		return true;
	}
};

// What the user put in the app's folder — games, saves, settings: what the
// new archive does not have — goes on into the new folder, as copying the
// new version over the old one would keep it. What cannot be moved, or
// looked at, or is behind a link, stays where it is, and is named in `left`.
// So does what has a file of its name in the new folder by now, looked for
// right before each move: some servers rename over it without a word.
void carryOver(StoreRemote &remote, const std::string &from, const std::string &relative, NewFolder *to,
	std::vector<std::string> *left)
{
	const std::string here = relative.empty() ? from : from + "/" + relative;
	std::vector<FtpEntry> entries;
	std::string why;
	if(!remote.list(here, &entries, &why) || (!entries.empty() && !remote.isRealFolder(here)))
	{
		left->push_back(relative);
		to->taken.insert(relative);
		to->gone = !there(remote, from);
		return;
	}
	for(const FtpEntry &entry : entries)
	{
		if(to->gone)
			return;
		if(entry.name.empty() || entry.name == "." || entry.name == "..")
			continue;
		const std::string child = relative.empty() ? entry.name : relative + "/" + entry.name;
		const bool folder = to->folders.count(child) > 0;
		if(folder && entry.isDirectory)
			carryOver(remote, from, child, to, left);
		else if(!folder && !entry.isDirectory && !entry.isSymlink && to->files.count(child))
			continue; // the new version's own
		else if(!folder && !to->files.count(child) && !to->isTaken(child))
		{
			to->taken.insert(child);
			const std::string target = to->path + "/" + child;
			const bool on = there(remote, target) == false && moved(remote, from + "/" + child, target, &why);
			(on ? to->carried : *left).push_back(child);
			to->gone = !on && !there(remote, from);
		}
		else
			left->push_back(child);
	}
}

// The number in "<prefix><number>", 0 when the name is not that.
int numberAfter(const std::string &name, const std::string &prefix)
{
	const std::string digits = startsWith(name, prefix) ? name.substr(prefix.size()) : std::string();
	const bool number = !digits.empty() && digits.size() < 7 && digits[0] != '0'
		&& std::all_of(digits.begin(), digits.end(), [](unsigned char c) { return std::isdigit(c); });
	return number ? std::stoi(digits) : 0;
}

// Everything under `dir`, down to the bottom: its path, and a file's size and
// date. False when some folder could not be listed.
// shortcut: 12 folders deep, as a link back to its own folder has no end for a
// server that shows links as folders; more when an app has real ones deeper.
bool contents(StoreRemote &remote, const std::string &dir, std::set<std::string> *out, std::string *error, int depth = 0)
{
	std::vector<FtpEntry> entries;
	if(!remote.list(dir, &entries, error))
		return false;
	for(const FtpEntry &entry : entries)
	{
		if(entry.name.empty() || entry.name == "." || entry.name == "..")
			continue;
		const std::string path = dir + "/" + entry.name;
		out->insert(entry.isDirectory ? path + "/" : path + " " + std::to_string(entry.size) + " " + entry.modified);
		if(entry.isDirectory && !entry.isSymlink && depth < 12 && !contents(remote, path, out, error, depth + 1))
			return false;
	}
	return true;
}

// The number for the next "<title ID>-<n>" in `dir`, above every one there; 0
// when `dir` could not be listed.
int freeNumber(StoreRemote &remote, const std::string &dir, const std::string &titleId, std::string *error)
{
	std::vector<FtpEntry> entries;
	if(!remote.list(dir, &entries, error))
		return 0;
	int highest = 0;
	for(const FtpEntry &entry : entries)
		highest = std::max(highest, numberAfter(entry.name, titleId + "-"));
	return highest + 1;
}

} // namespace

bool removeRemoteTree(StoreRemote &remote, const std::string &path, std::string *error, bool *some)
{
	bool full = false, any = false;
	if(remote.removeFolderOrLink(path, error, &full, false))
	{
		if(some)
			*some = true;
		return true;
	}
	std::vector<FtpEntry> entries;
	if(!full || !remote.list(path, &entries, error))
		return false;
	for(const FtpEntry &entry : entries)
	{
		if(entry.name == "." || entry.name == ".." || entry.name.empty())
			continue;
		const std::string child = path + "/" + entry.name;
		bool *const gone = some ? some : &any;
		if(entry.isDirectory ? !removeRemoteTree(remote, child, error, gone) : !remote.removeFile(child, error))
		{
			if(!some && error)
				*error = deletedSoFar(any) + *error;
			return false;
		}
		*gone = true;
	}
	return remote.removeFolderOrLink(path, error, &full, true);
}

StoreInstaller::StoreInstaller(std::string installRoot) : installRoot_(std::move(installRoot)) {}

std::vector<InstalledApp> StoreInstaller::installed(StoreRemote &remote, const std::string &scratchDir,
	std::string *error)
{
	std::vector<InstalledApp> out;
	std::vector<FtpEntry> entries;
	if(!remote.list(installRoot_, &entries, error))
		return out;
	std::error_code ignored;
	fs::create_directories(fs::u8path(scratchDir), ignored);
	for(const FtpEntry &entry : entries)
	{
		if(!entry.isDirectory || !plainTitleId(entry.name))
			continue;
		InstalledApp app;
		app.titleId = entry.name;
		app.folder = installRoot_ + "/" + entry.name;
		const std::string local = joinPath(scratchDir, entry.name + "-param.json");
		std::string why;
		Json param;
		if(remote.download(app.folder + "/sce_sys/param.json", local, &why) && readJsonFile(local, &param))
			app.contentVersion = param["contentVersion"].toString();
		fs::remove(fs::u8path(local), ignored);
		out.push_back(app);
	}
	return out;
}

namespace {

// The app folder in a ZIP and its param.json. Developers pack it in different
// ways: at the top, in <TITLEID>/ as the catalog asks, inside a release
// folder beside a data folder and the licences. The app is the folder with
// sce_sys/param.json and eboot.bin, up to three folders deep; the shallowest
// wins, then the one named after `titleId`. Two that tie are refused, as is
// none at all ("" with `ambiguous` set tells the two apart). What lies outside
// it is not installed — as ProsperoStore does.
const ZipEntry *findAppIn(const std::vector<ZipEntry> &entries, const std::string &titleId, std::string *prefix,
	bool *ambiguous = nullptr)
{
	static const std::string kParam = "sce_sys/param.json";
	std::set<std::string> programs;
	for(const ZipEntry &entry : entries)
		if(!entry.directory && (entry.name == "eboot.bin" || endsWith(entry.name, "/eboot.bin")))
			programs.insert(entry.name.substr(0, entry.name.size() - std::string("eboot.bin").size()));

	const ZipEntry *best = nullptr;
	int bestScore = -1;
	bool tie = false;
	for(const ZipEntry &entry : entries)
	{
		if(entry.directory || !(entry.name == kParam || endsWith(entry.name, "/" + kParam)))
			continue;
		const std::string folder = entry.name.substr(0, entry.name.size() - kParam.size());
		if(!programs.count(folder))
			continue;
		const int depth = static_cast<int>(std::count(folder.begin(), folder.end(), '/'));
		if(depth > 3)
			continue;
		const bool named = !titleId.empty() && endsWith(folder, titleId + "/");
		const int score = 4 * (8 - depth) + (named ? 1 : 0);
		if(score < bestScore)
			continue;
		tie = score == bestScore;
		bestScore = score;
		best = &entry;
		*prefix = folder;
	}
	if(ambiguous)
		*ambiguous = tie;
	if(!best || tie)
	{
		prefix->clear();
		return nullptr;
	}
	return best;
}

const char *kNoApp = "the archive holds no app folder (eboot.bin and sce_sys/param.json)";
const char *kTwoApps = "the archive holds more than one app folder";

} // namespace

bool readArchiveApp(const std::string &zipPath, const std::string &scratchDir, ArchiveApp *out, std::string *error)
{
	std::vector<ZipEntry> entries;
	if(!readZipDirectory(zipPath, &entries, error))
		return false;
	std::string prefix;
	bool ambiguous = false;
	const ZipEntry *param = findAppIn(entries, std::string(), &prefix, &ambiguous);
	if(!param)
		return fail(error, ambiguous ? kTwoApps : kNoApp);
	std::error_code ignored;
	fs::create_directories(fs::u8path(scratchDir), ignored);
	const std::string localParam = joinPath(scratchDir, "param-" + std::to_string(nowUnixSeconds()) + ".json");
	if(!extractZipEntry(zipPath, *param, localParam, nullptr, error))
		return false;
	Json json;
	const bool readable = readJsonFile(localParam, &json);
	fs::remove(fs::u8path(localParam), ignored);
	if(!readable)
		return fail(error, "the app's sce_sys/param.json is not readable");
	*out = ArchiveApp();
	out->titleId = json["titleId"].toString();
	out->contentVersion = json["contentVersion"].toString();
	const Json &local = json["localizedParameters"];
	const std::string language = local["defaultLanguage"].toString("en-US");
	out->name = local[language]["titleName"].toString();
	if(out->name.empty())
		for(const auto &pair : local.members())
			if(pair.second.isObject() && !pair.second["titleName"].toString().empty())
			{
				out->name = pair.second["titleName"].toString();
				break;
			}
	// Some homebrew says it at the top.
	if(out->name.empty())
		out->name = json["titleName"].toString();
	if(!plainTitleId(out->titleId))
		return fail(error, "the app's sce_sys/param.json names no title ID");
	return true;
}

bool StoreInstaller::install(StoreRemote &remote, const std::string &zipPath, const std::string &titleId,
	const std::string &scratchDir, const Progress &progress, std::string *error, InstallReport *report)
{
	InstallReport ignoredReport;
	if(!report)
		report = &ignoredReport;
	*report = InstallReport();
	if(!plainTitleId(titleId))
		return fail(error, "not a title ID: " + titleId);
	std::vector<ZipEntry> entries;
	if(!readZipDirectory(zipPath, &entries, error))
		return false;

	// The app folder (findAppIn); the rest of the archive stays out.
	std::string prefix;
	bool ambiguous = false;
	const ZipEntry *param = findAppIn(entries, titleId, &prefix, &ambiguous);
	if(!param)
		return fail(error, ambiguous ? kTwoApps : kNoApp);

	std::error_code ignored;
	fs::create_directories(fs::u8path(scratchDir), ignored);
	// The app it says it is: what is unpacked must be the title asked for.
	const std::string localParam = joinPath(scratchDir, "param.json");
	if(!extractZipEntry(zipPath, *param, localParam, nullptr, error))
		return false;
	Json paramJson;
	const bool readable = readJsonFile(localParam, &paramJson);
	fs::remove(fs::u8path(localParam), ignored);
	if(!readable)
		return fail(error, "the app's sce_sys/param.json is not readable");
	const std::string declared = paramJson["titleId"].toString();
	if(!declared.empty() && declared != titleId)
		return fail(error, "the archive is " + declared + ", not " + titleId);

	// The app as it is now: open on the console, it may write while this goes on.
	const std::string app = installRoot_ + "/" + titleId;
	std::set<std::string> before, now;
	const std::optional<bool> replacing = there(remote, installRoot_) == false ? false : there(remote, app, error);
	if(!replacing || (*replacing && !contents(remote, app, &before, error)))
		return false;

	// Into a staging folder outside what ShadowMountPlus scans.
	ensureDir(remote, "/data/orbislink");
	ensureDir(remote, stagingRoot());
	// This installation's, and this install's: another app at work on the same
	// title has its own, and nothing here touches it.
	const std::string own = stagingRoot() + "/" + installationId();
	const std::string job = randomToken(8);
	const std::string staging = own + "/" + job;
	ensureDir(remote, own);
	remote.makeDirectory(staging);
	// Always false, for the returns below. Only files of the archive are in it.
	auto drop = [&]() {
		std::string ignored;
		bool full = false;
		removeRemoteTree(remote, staging, &ignored);
		remote.removeFolderOrLink(own, &ignored, &full, false); // full: another install is in it
		return false;
	};

	std::set<std::string> folders;
	std::vector<const ZipEntry *> files;
	uint64_t total = 0;
	for(const ZipEntry &entry : entries)
	{
		if(!startsWith(entry.name, prefix) || entry.name.size() == prefix.size())
			continue;
		const std::string relative = entry.name.substr(prefix.size());
		std::string dir = entry.directory ? relative.substr(0, relative.size() - 1) : parentOf("/" + relative).substr(1);
		while(!dir.empty())
		{
			folders.insert(dir);
			const size_t slash = dir.find_last_of('/');
			dir = slash == std::string::npos ? std::string() : dir.substr(0, slash);
		}
		if(!entry.directory)
		{
			files.push_back(&entry);
			total += entry.size;
		}
	}
	// Parents before children: sorted, "a" comes before "a/b".
	for(const std::string &dir : folders)
		remote.makeDirectory(staging + "/" + dir);

	const std::string temporary = joinPath(scratchDir, "unpacking.tmp");
	uint64_t done = 0;
	for(const ZipEntry *entry : files)
	{
		const std::string relative = entry->name.substr(prefix.size());
		const uint64_t before = done;
		// Unpacking here is quick; what takes the time, and what is counted,
		// is the copy to the console. Unpacking only listens for a cancel.
		auto step = [&](uint64_t) { return !progress || progress("unpack", before, total); };
		auto sending = [&](int64_t sent, int64_t) {
			const uint64_t now = sent > 0 ? std::min<uint64_t>(static_cast<uint64_t>(sent), entry->size) : 0;
			return !progress || progress("unpack", before + now, total);
		};
		std::string why;
		if(!extractZipEntry(zipPath, *entry, temporary, step, &why)
			|| !remote.upload(temporary, staging + "/" + relative, &why, sending))
		{
			fs::remove(fs::u8path(temporary), ignored);
			drop();
			return fail(error, why == "cancelled" ? why : relative + ": " + why);
		}
		done += entry->size;
	}
	fs::remove(fs::u8path(temporary), ignored);

	// Open to everyone, folders and files: the console starts an app only
	// then (CE-107750-0 otherwise). Many servers write them so already.
	if(progress)
		progress("finish", 0, 0);
	bool chmodWorks = true;
	std::vector<std::string> pending = { staging };
	std::vector<FtpEntry> top;
	std::string why;
	if(remote.list(own, &top, &why))
		for(const FtpEntry &entry : top)
			if(entry.name == job && !openToAll(entry))
				chmodWorks = remote.chmod(staging, "777", &why);
	while(chmodWorks && !pending.empty())
	{
		const std::string dir = pending.back();
		pending.pop_back();
		std::vector<FtpEntry> listing;
		if(!remote.list(dir, &listing, &why))
		{
			chmodWorks = false;
			break;
		}
		for(const FtpEntry &entry : listing)
		{
			if(entry.name == "." || entry.name == "..")
				continue;
			const std::string child = dir + "/" + entry.name;
			if(entry.isDirectory)
				pending.push_back(child);
			if(!openToAll(entry) && !remote.chmod(child, "777", &why))
			{
				chmodWorks = false;
				break;
			}
		}
	}
	report->permissionsSet = chmodWorks;

	// In place: the copy it replaces goes to previous/, then the new one in.
	// A copy there is <TITLEID>-moving-<n> until all the user had in it moved
	// on (a cut update leaves it so, and the next one goes on with it), and
	// then <TITLEID>-<n>. No update deletes one: a file of the app that the
	// user changed is only there.
	ensureDir(remote, installRoot_);
	ensureDir(remote, previousRoot());
	NewFolder target;
	target.path = app;
	target.folders = folders;
	for(const ZipEntry *entry : files)
		target.files.insert(entry->name.substr(prefix.size()));
	// The app first, then previous/: what left the one by now is in the other.
	const std::optional<bool> still = there(remote, app, error);
	if(!still || (*still && !contents(remote, app, &now, error)))
		return drop();
	if(*still != *replacing || now != before)
	{
		drop();
		return fail(error, QT_TRANSLATE_NOOP("Messages", "This app changed on the console meanwhile. Nothing was "
			"replaced. Close it there and try again."));
	}
	const std::string kept = previousRoot() + "/" + titleId;
	std::vector<FtpEntry> earlier;
	if(!remote.list(previousRoot(), &earlier, error))
		return drop();
	std::set<int> moving; // the copies still to go through
	bool old = false;     // up to 1.4.4 a copy had no more than the title ID
	for(const FtpEntry &entry : earlier)
	{
		if(const int n = numberAfter(entry.name, titleId + "-moving-"))
			moving.insert(n);
		old = old || entry.name == titleId;
	}
	// Whole still, right before the change: the user of another device may have deleted it in Storage since it was sent.
	std::set<std::string> sent;
	if(!contents(remote, staging, &sent, error, -20) && there(remote, staging) != false) // as deep as the queue looks
		return drop();
	std::map<std::string, uint64_t> sizes; // of a name the archive has twice, the last one is there
	for(const ZipEntry *entry : files)
		sizes[entry->name.substr(prefix.size())] = entry->size;
	for(const auto &[name, size] : sizes)
	{
		const std::string line = staging + "/" + name + " " + std::to_string(size) + " ";
		const auto found = sent.lower_bound(line);
		if(found != sent.end() && startsWith(*found, line))
			continue;
		drop();
		return fail(error, QT_TRANSLATE_NOOP("Messages", "What was sent is not whole on the console any more: it may have "
			"been deleted there, or from another device. Nothing was replaced. Try again."));
	}
	auto movingName = [&](int n) { return kept + "-moving-" + std::to_string(n); };
	auto cut = [&](int n) {
		if(error && there(remote, app) != true)
			*error += "; if the app is gone, what was in its folder is in " + movingName(n)
				+ ", and installing it again brings your files back";
		return false;
	};
	if(*replacing)
	{
		const int next = moving.empty() ? 1 : *moving.rbegin() + 1;
		if(!moved(remote, app, movingName(next), error))
		{
			drop();
			return cut(next);
		}
		moving.insert(next);
	}
	if(!moved(remote, staging, app, error))
	{
		// The app back first: the console may be going away.
		const bool back = *replacing && moved(remote, movingName(*moving.rbegin()), app, &why);
		drop();
		return back || moving.empty() ? false : cut(*moving.rbegin());
	}
	report->replaced = *replacing;
	bool full = false;
	remote.removeFolderOrLink(own, &why, &full, false);

	// The newest first: of two files with one name, that is the one in use.
	std::vector<std::pair<std::string, std::vector<std::string>>> copies;
	for(auto n = moving.rbegin(); n != moving.rend(); ++n)
		copies.push_back({ movingName(*n), {} });
	if(old)
		copies.push_back({ kept, {} });
	for(auto &copy : copies)
	{
		if(!target.gone)
			carryOver(remote, copy.first, std::string(), &target, &copy.second);
		if(target.gone)
			copy.second = { std::string() }; // the whole copy: nobody knows what is still in it
	}
	// Last of all their numbers, the oldest first, so that no later update
	// finds one without the newer ones. When only the answer is lost it is
	// told by its number: a copy that kept its name is told again next time.
	// With a newer copy there by now, another update is taking from these too:
	// they keep their names, for that one to end.
	earlier.clear();
	bool mine = !target.gone && remote.list(previousRoot(), &earlier, &why);
	for(const FtpEntry &entry : earlier)
		mine = mine && numberAfter(entry.name, titleId + "-moving-") <= (moving.empty() ? 0 : *moving.rbegin());
	for(auto copy = copies.rbegin(); copy != copies.rend(); ++copy)
	{
		const int number = mine ? freeNumber(remote, previousRoot(), titleId, &why) : 0;
		const std::string own = kept + "-" + std::to_string(number);
		const bool numbered = number > 0 && (moved(remote, copy->first, own, &why) || !exists(remote, copy->first));
		for(const std::string &name : copy->second)
			report->left.push_back((numbered ? own : copy->first) + (name.empty() ? "" : "/" + name));
	}
	report->carried = target.carried;
	earlier.clear();
	if(target.gone || !remote.list(previousRoot(), &earlier, &why))
		for(const auto &copy : copies)
			report->earlierCopies.push_back(nameOf(copy.first));
	for(const FtpEntry &entry : earlier)
		if(entry.name == titleId || startsWith(entry.name, titleId + "-"))
			report->earlierCopies.push_back(entry.name);
	if(progress)
		progress("finish", 1, 1);
	logInfo("Store: installed " + titleId + " in " + app + (*replacing ? " (previous copy kept)" : ""));
	return true;
}

bool StoreInstaller::uninstall(StoreRemote &remote, const std::string &titleId, std::string *kept, std::string *error)
{
	kept->clear();
	if(!plainTitleId(titleId))
		return fail(error, "not a title ID: " + titleId);
	const std::string target = installRoot_ + "/" + titleId;
	const std::optional<bool> installed = there(remote, target, error);
	if(!installed || !*installed)
		return installed.has_value();
	ensureDir(remote, parentOf(removedRoot()));
	ensureDir(remote, removedRoot());
	const int number = freeNumber(remote, removedRoot(), titleId, error);
	const std::string aside = removedRoot() + "/" + titleId + "-" + std::to_string(number);
	if(number == 0 || !moved(remote, target, aside, error))
		return false;
	*kept = aside;
	logInfo("Store: moved " + target + " to " + aside);
	return true;
}

} // namespace orbislink::store
