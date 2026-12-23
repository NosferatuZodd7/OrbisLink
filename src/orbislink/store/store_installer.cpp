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
#include <cstdlib>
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
// new version over the old one would keep it. What cannot be moved, or
// looked at, is left where it is, and named.
void carryOver(StoreRemote &remote, const std::string &from, const std::string &to, const std::string &relative,
	const std::set<std::string> &shipped, InstallReport *report)
{
	std::vector<FtpEntry> entries;
	std::string why;
	if(!remote.list(relative.empty() ? from : from + "/" + relative, &entries, &why))
	{
		report->left.push_back(relative + "/");
		return;
	}
	for(const FtpEntry &entry : entries)
	{
		if(entry.name.empty() || entry.name == "." || entry.name == "..")
			continue;
		const std::string child = relative.empty() ? entry.name : relative + "/" + entry.name;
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

// What `from` has and `to` does not (or could not be told), by name.
void missingIn(StoreRemote &remote, const std::string &from, const std::string &to, const std::string &relative,
	std::vector<std::string> *missing)
{
	const std::string inside = relative.empty() ? relative : "/" + relative;
	std::vector<FtpEntry> theirs, ours;
	std::string why;
	if(!remote.list(from + inside, &theirs, &why) || !remote.list(to + inside, &ours, &why))
	{
		missing->push_back(relative + "/");
		return;
	}
	for(const FtpEntry &entry : theirs)
	{
		if(entry.name.empty() || entry.name == "." || entry.name == "..")
			continue;
		const std::string child = relative.empty() ? entry.name : relative + "/" + entry.name;
		const auto same = std::find_if(ours.begin(), ours.end(), [&](const FtpEntry &our) {
			return our.name == entry.name && our.isDirectory == entry.isDirectory;
		});
		if(same == ours.end())
			missing->push_back(child);
		else if(entry.isDirectory)
			missingIn(remote, from, to, child, missing);
	}
}

// The copies of an app set aside, by number: previous/<TITLEID>-1, -2…; the
// highest there, 0 for none.
int lastAside(StoreRemote &remote, const std::string &titleId)
{
	std::vector<FtpEntry> entries;
	std::string why;
	remote.list(StoreInstaller::previousRoot(), &entries, &why);
	int last = 0;
	for(const FtpEntry &entry : entries)
		if(startsWith(entry.name, titleId + "-"))
			last = std::max(last, std::atoi(entry.name.c_str() + titleId.size() + 1));
	return last;
}

} // namespace

bool removeRemoteTree(StoreRemote &remote, const std::string &path, std::string *error)
{
	std::vector<FtpEntry> entries;
	if(!remote.list(path, &entries, error))
		return false;
	for(const FtpEntry &entry : entries)
	{
		if(entry.name == "." || entry.name == ".." || entry.name.empty())
			continue;
		const std::string child = path + "/" + entry.name;
		if(entry.isDirectory ? !removeRemoteTree(remote, child, error) : !remote.removeFile(child, error))
			return false;
	}
	return remote.removeDirectory(path, error);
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

	// In place: the copy it replaces goes aside, then the new one in. A copy
	// takes the name the next update deletes, previous/<TITLEID>, only once
	// all the user had in it has moved on; until then its number keeps it.
	ensureDir(remote, installRoot_);
	ensureDir(remote, previousRoot());
	const std::string target = installRoot_ + "/" + titleId;
	const std::string kept = previousRoot() + "/" + titleId;
	int number = lastAside(remote, titleId);
	const bool replacing = exists(remote, target);
	// Without the app's folder, a copy aside is of an update cut in half.
	std::string aside = number > 0 ? kept + "-" + std::to_string(number) : std::string();
	if(replacing)
	{
		aside = kept + "-" + std::to_string(++number);
		if(!remote.rename(target, aside, error))
			return false;
	}
	if(!remote.rename(staging, target, error))
	{
		if(replacing)
		{
			std::string back;
			remote.rename(aside, target, &back);
		}
		return false;
	}
	report->replaced = replacing;
	if(!aside.empty())
	{
		report->earlierCopy = aside;
		std::set<std::string> shipped(folders.begin(), folders.end());
		for(const ZipEntry *entry : files)
			shipped.insert(entry->name.substr(prefix.size()));
		carryOver(remote, aside, target, std::string(), shipped, report);
	}
	if(!aside.empty() && report->left.empty())
	{
		// Up to 1.4.4 a copy under this name may hold files left behind.
		std::vector<std::string> only;
		const bool earlier = exists(remote, kept);
		if(earlier)
			missingIn(remote, kept, target, std::string(), &only);
		if(!only.empty())
		{
			const std::string own = kept + "-" + std::to_string(number + 1);
			const bool moved = remote.rename(kept, own, &why);
			report->left = only;
			report->earlierCopy = moved ? own : kept;
			if(moved)
				remote.rename(aside, kept, &why);
		}
		else if((!earlier || removeRemoteTree(remote, kept, &why)) && remote.rename(aside, kept, &why))
			report->earlierCopy = kept;
	}
	if(progress)
		progress("finish", 1, 1);
	logInfo("Store: installed " + titleId + " in " + target + (aside.empty() ? "" : " (earlier copy in " + report->earlierCopy + ")"));
	return true;
}

bool StoreInstaller::uninstall(StoreRemote &remote, const std::string &titleId, std::string *error)
{
	if(!plainTitleId(titleId))
		return fail(error, "not a title ID: " + titleId);
	const std::string target = installRoot_ + "/" + titleId;
	if(!exists(remote, target))
		return true;
	if(!removeRemoteTree(remote, target, error))
		return false;
	logInfo("Store: removed " + target);
	return true;
}

} // namespace orbislink::store
