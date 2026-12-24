// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/store/store_installer.h"

#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/store/store_catalog.h"
#include "orbislink/store/zip_reader.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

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

// Whether the folder or file is in its parent's listing.
bool exists(StoreRemote &remote, const std::string &path, bool *isDirectory = nullptr)
{
	std::vector<FtpEntry> entries;
	std::string error;
	if(!remote.list(parentOf(path), &entries, &error))
		return false;
	for(const FtpEntry &entry : entries)
		if(entry.name == nameOf(path))
		{
			if(isDirectory)
				*isDirectory = entry.isDirectory;
			return true;
		}
	return false;
}

// Makes a folder unless it is there: making one that exists is an error
// the FTP client would retry.
void ensureDir(StoreRemote &remote, const std::string &dir)
{
	if(!exists(remote, dir))
		remote.makeDirectory(dir);
}

// The number in "<prefix><number>", 0 when the name is not that.
int numberAfter(const std::string &name, const std::string &prefix)
{
	const std::string digits = startsWith(name, prefix) ? name.substr(prefix.size()) : std::string();
	const bool number = !digits.empty() && digits.size() < 7
		&& std::all_of(digits.begin(), digits.end(), [](unsigned char c) { return std::isdigit(c); });
	return number ? std::stoi(digits) : 0;
}

// The number for the next "<title ID>-<n>" or "<title ID>-moving-<n>" in
// `dir`, above every one there. False when `dir` could not be listed.
bool freeNumber(StoreRemote &remote, const std::string &dir, const std::string &titleId, std::string *number,
	std::string *error)
{
	ensureDir(remote, parentOf(dir));
	ensureDir(remote, dir);
	std::vector<FtpEntry> entries;
	if(!remote.list(dir, &entries, error))
		return false;
	int highest = 0;
	for(const FtpEntry &entry : entries)
		highest = std::max({ highest, numberAfter(entry.name, titleId + "-"),
			numberAfter(entry.name, titleId + "-moving-") });
	*number = std::to_string(highest + 1);
	return true;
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

// What the user put in the app's folder — games, saves, settings: what the
// new archive does not have — goes on into the new folder, as copying the
// new version over the old one would keep it. What cannot be moved, or is
// behind a link, is left where it is, and named.
void carryOver(StoreRemote &remote, const std::string &from, const std::string &to, const std::string &relative,
	const std::set<std::string> &shipped, InstallReport *report)
{
	std::vector<FtpEntry> entries;
	std::string why;
	const std::string here = relative.empty() ? from : from + "/" + relative;
	if(!remote.list(here, &entries, &why))
		return;
	const bool real = entries.empty() || remote.isRealFolder(here);
	for(const FtpEntry &entry : entries)
	{
		if(entry.name.empty() || entry.name == "." || entry.name == "..")
			continue;
		const std::string child = relative.empty() ? entry.name : relative + "/" + entry.name;
		if(!real)
		{
			report->left.push_back(child);
			continue;
		}
		if(shipped.count(child))
		{
			// The new version has it: a folder of both is gone through, a
			// file is the new one's.
			if(entry.isDirectory)
				carryOver(remote, from, to, child, shipped, report);
			continue;
		}
		if(remote.rename(from + "/" + child, to + "/" + child, &why))
			report->carried.push_back(child);
		else
			report->left.push_back(child);
	}
}

} // namespace

bool removeRemoteTree(StoreRemote &remote, const std::string &path, std::string *error)
{
	bool full = false;
	if(remote.removeFolderOrLink(path, error, &full, false))
		return true;
	std::vector<FtpEntry> entries;
	if(!full || !remote.list(path, &entries, error))
		return false;
	for(const FtpEntry &entry : entries)
	{
		if(entry.name == "." || entry.name == ".." || entry.name.empty())
			continue;
		const std::string child = path + "/" + entry.name;
		if(entry.isDirectory ? !removeRemoteTree(remote, child, error) : !remote.removeFile(child, error))
			return false;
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

	// Into a staging folder outside what ShadowMountPlus scans.
	ensureDir(remote, "/data/orbislink");
	ensureDir(remote, stagingRoot());
	const std::string staging = stagingRoot() + "/" + titleId;
	if(exists(remote, staging) && !removeRemoteTree(remote, staging, error))
		return false;
	remote.makeDirectory(staging);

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
			std::string cleanup;
			removeRemoteTree(remote, staging, &cleanup);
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
	if(remote.list(stagingRoot(), &top, &why))
		for(const FtpEntry &entry : top)
			if(entry.name == titleId && !openToAll(entry))
				chmodWorks = remote.chmod(staging, "777", &why);
	while(chmodWorks && !pending.empty())
	{
		const std::string dir = pending.back();
		pending.pop_back();
		std::vector<FtpEntry> listing;
		if(!remote.list(dir, &listing, &why))
			break;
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
	// No copy there is ever deleted: one may hold the only save, of an update
	// that was cut. Its name says "moving" until the user's files went on.
	ensureDir(remote, installRoot_);
	const std::string target = installRoot_ + "/" + titleId;
	const bool replacing = exists(remote, target);
	std::string number;
	if(replacing && !freeNumber(remote, previousRoot(), titleId, &number, error))
		return false;
	std::string kept = previousRoot() + "/" + titleId + "-moving-" + number;
	if(replacing && !remote.rename(target, kept, error))
		return false;
	if(!remote.rename(staging, target, error))
	{
		if(replacing)
		{
			std::string back;
			remote.rename(kept, target, &back);
		}
		return false;
	}
	if(replacing)
	{
		report->replaced = true;
		std::set<std::string> shipped(folders.begin(), folders.end());
		for(const ZipEntry *entry : files)
			shipped.insert(entry->name.substr(prefix.size()));
		carryOver(remote, kept, target, std::string(), shipped, report);
		const std::string own = previousRoot() + "/" + titleId + "-" + number;
		report->earlierCopy = remote.rename(kept, own, &why) ? own : kept;
	}
	std::vector<FtpEntry> copies;
	if(remote.list(previousRoot(), &copies, &why))
		for(const FtpEntry &entry : copies)
			if(entry.name == titleId || startsWith(entry.name, titleId + "-"))
				report->earlierCopies.push_back(entry.name);
	if(progress)
		progress("finish", 1, 1);
	logInfo("Store: installed " + titleId + " in " + target + (replacing ? " (previous copy kept)" : ""));
	return true;
}

bool StoreInstaller::uninstall(StoreRemote &remote, const std::string &titleId, std::string *kept, std::string *error)
{
	kept->clear();
	if(!plainTitleId(titleId))
		return fail(error, "not a title ID: " + titleId);
	const std::string target = installRoot_ + "/" + titleId;
	if(!exists(remote, target))
		return true;
	std::string number;
	if(!freeNumber(remote, removedRoot(), titleId, &number, error))
		return false;
	const std::string aside = removedRoot() + "/" + titleId + "-" + number;
	if(!remote.rename(target, aside, error))
		return false;
	*kept = aside;
	logInfo("Store: moved " + target + " to " + aside);
	return true;
}

} // namespace orbislink::store
