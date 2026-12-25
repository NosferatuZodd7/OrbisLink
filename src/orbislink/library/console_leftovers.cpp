// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/console_leftovers.h"

#include "orbislink/common/installation.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/remote_move.h"

#include <algorithm>
#include <set>

namespace orbislink::library {

namespace {

using Kind = ConsoleLeftover::Kind;
using Job = LeftoverWork::Job;

const FtpEntry *entryOf(const std::vector<FtpEntry> &entries, const std::string &name)
{
	const auto it = std::find_if(entries.begin(), entries.end(), [&](const FtpEntry &entry) { return entry.name == name; });
	return it == entries.end() ? nullptr : &*it;
}

// How much is in it, and the first name inside.
FtpResult measure(FtpClient &ftp, const LeftoverWork &work, const std::string &path, int64_t *size, std::string *first)
{
	std::vector<RemoteTreeFile> files;
	std::vector<std::string> folders;
	const FtpResult listed = listTreeOnConsole(ftp, path, &files, &folders, work.stopped);
	*size = 0;
	std::set<std::string> names;
	for(const RemoteTreeFile &file : files)
	{
		*size += file.size;
		names.insert(file.relative.substr(0, file.relative.find('/')));
	}
	for(const std::string &folder : folders)
		if(!folder.empty())
			names.insert(folder.substr(0, folder.find('/')));
	*first = names.empty() ? std::string() : *names.begin();
	return listed;
}

bool isJobFolder(const std::string &name) // the queue's, up to 1.4.5: 16 hex characters
{
	return name.size() == 16 && isInstallationId(name.substr(0, 8)) && isInstallationId(name.substr(8));
}

// "<name>.orbislink-<installation>-<job>-new": a file on its way to that name, beside it. "….orbislink-<installation>-old", or
// "-<number>-old": the one that had the name.
struct Beside
{
	std::string name; // none: neither
	std::string whose;
	std::string job; // none: the old one
};

Beside besideFrom(const std::string &entry)
{
	const std::string mark = ".orbislink-";
	const size_t at = entry.rfind(mark);
	if(at == std::string::npos || at == 0)
		return {};
	const std::string whose = entry.substr(at + mark.size(), installationId().size()), rest = entry.substr(at + mark.size() + whose.size());
	const std::string job = rest.size() > 5 && rest[0] == '-' && endsWith(rest, "-new") ? rest.substr(1, rest.size() - 5) : std::string();
	const bool old = endsWith(rest, "-old") && rest.find_first_not_of("-0123456789") == rest.size() - 3;
	if(!isInstallationId(whose) || !(old || isJobFolder(job)))
		return {};
	return { entry.substr(0, at), whose, job };
}

Job stateOf(const LeftoverWork &work, const std::string &folder)
{
	const Job job = work.job ? work.job(folder) : Job::Unknown;
	// The store's jobs are not in the queue.
	return job == Job::Unknown && work.store && work.store() ? Job::Active : job;
}

class Search
{
public:
	Search(FtpClient &ftp, const LeftoverWork &work, const std::function<bool(const ConsoleLeftover &)> &found)
		: ftp_(ftp), work_(work), found_(found) {}

	FtpResult run()
	{
		std::vector<std::string> drives { "/data" };
		for(int i = 0; i < 8; ++i)
			drives.push_back("/mnt/usb" + std::to_string(i));
		for(int i = 0; i < 2; ++i)
			drives.push_back("/mnt/ext" + std::to_string(i));
		for(const std::string &drive : drives)
		{
			std::vector<FtpEntry> top, ours;
			const FtpResult there = ftp_.list(drive, &top);
			if(!there.ok && drive == "/data")
				return there;
			const FtpEntry *own = there.ok ? entryOf(top, "orbislink") : nullptr;
			if(!own || !own->isDirectory || !read(drive + "/orbislink", &ours))
				continue;
			if(entryOf(ours, "staging"))
				staging(drive + "/orbislink/staging");
			if(drive == "/data" && !(work_.store && work_.store()))
			{
				if(entryOf(ours, "previous") && entryOf(top, "homebrew"))
					read("/data/homebrew", &inPlace_);
				for(const auto &[name, kind] : { std::pair("previous", Kind::Previous), std::pair("removed", Kind::Removed) })
					if(entryOf(ours, name))
						apps(drive + "/orbislink/" + name, kind);
			}
			if(stopped_)
				break;
		}
		for(const std::string &folder : std::set<std::string>(work_.besides.begin(), work_.besides.end()))
		{
			std::vector<FtpEntry> entries;
			if(!stopped_ && ftp_.list(folder, &entries).ok) // the user's own folder: gone by now is no failure
				for(const FtpEntry &entry : entries)
				{
					const Beside one = besideFrom(entry.name);
					const bool mine = one.whose == installationId();
					if(entry.isDirectory || one.name.empty())
						continue;
					if(!one.job.empty())
						job(mine, one.job, entry, one.name);
					else if(entryOf(entries, one.name)) // without the new one it is the only copy
						add(mine ? Kind::Forgotten : Kind::Other, entry, one.name);
				}
		}
		return failure_;
	}

private:
	bool read(const std::string &folder, std::vector<FtpEntry> *entries)
	{
		if(stopped_)
			return false;
		const FtpResult listed = ftp_.list(folder, entries);
		if(!listed.ok && failure_.ok)
			failure_ = listed;
		// A name with a folder in it is of no listing: what it is of is elsewhere.
		entries->erase(std::remove_if(entries->begin(), entries->end(), [](const FtpEntry &entry) {
			return entry.name.find('/') != std::string::npos || entry.name == "..";
		}), entries->end());
		return listed.ok;
	}

	void staging(const std::string &root)
	{
		std::vector<FtpEntry> entries;
		if(!read(root, &entries))
			return;
		for(const FtpEntry &entry : entries)
		{
			if(!isInstallationId(entry.name) || !entry.isDirectory)
			{
				if(stateOf(work_, entry.name) != Job::Active) // one begun before this version
					add(Kind::OldNames, entry, isJobFolder(entry.name) ? std::string() : entry.name);
				continue;
			}
			std::vector<FtpEntry> jobs;
			if(!read(root + "/" + entry.name, &jobs))
				continue;
			for(const FtpEntry &one : jobs)
				job(entry.name == installationId(), one.name, one, "");
		}
	}

	void job(bool mine, const std::string &id, const FtpEntry &entry, const std::string &name)
	{
		const Job state = mine ? stateOf(work_, id) : Job::Unknown;
		if(state != Job::Active)
			add(state == Job::Handed ? Kind::Handed : state == Job::Ended ? Kind::Mine : mine ? Kind::Forgotten : Kind::Other, entry, name);
	}

	void apps(const std::string &root, Kind kind)
	{
		std::vector<FtpEntry> entries;
		if(read(root, &entries))
			for(const FtpEntry &entry : entries)
			{
				const std::string app = entry.name.substr(0, entry.name.find('-'));
				add(kind == Kind::Previous && !entryOf(inPlace_, app) ? Kind::Only : kind, entry, app);
			}
	}

	void add(Kind kind, const FtpEntry &entry, const std::string &name)
	{
		if(stopped_ || entry.isSymlink) // no app of ours makes one
			return;
		ConsoleLeftover one;
		one.kind = kind;
		one.path = entry.path;
		one.name = name;
		one.folder = entry.isDirectory;
		one.size = entry.size;
		one.modified = entry.modified;
		if(entry.isDirectory)
		{
			std::string first;
			const FtpResult measured = measure(ftp_, work_, entry.path, &one.size, &first);
			if(!measured.ok)
			{
				if(failure_.ok)
					failure_ = measured;
				return;
			}
			const std::string part = ".orbislink-part";
			if(name.empty())
				one.name = first.empty() ? entry.name : endsWith(first, part) ? first.substr(0, first.size() - part.size()) : first;
		}
		stopped_ = !found_(one);
	}

	FtpClient &ftp_;
	const LeftoverWork &work_;
	const std::function<bool(const ConsoleLeftover &)> &found_;
	std::vector<FtpEntry> inPlace_; // the apps that are; none when that could not be read
	FtpResult failure_ = FtpResult::success();
	bool stopped_ = false;
};

} // namespace

LeftoverWork::Job leftoverJob(const std::vector<QueueTask> &tasks, const std::string &folder)
{
	const auto in = [&](const std::string &path) {
		return path.find("/orbislink/staging/") != std::string::npos && (path + "/").find("/" + folder + "/") != std::string::npos;
	};
	Job state = Job::Unknown;
	for(const QueueTask &task : tasks)
	{
		const bool uses = task.id == folder
			|| in(task.remotePath) || in(task.stagedFolder) || in(task.cleanupRemotePath);
		if(!uses)
			continue;
		if(!task.isTerminal())
			return Job::Active;
		if(task.installedFromConsole)
			state = Job::Handed;
		else if(state == Job::Unknown)
			state = Job::Ended;
	}
	return state;
}

FtpResult findLeftovers(FtpClient &ftp, const LeftoverWork &work, const std::function<bool(const ConsoleLeftover &)> &found)
{
	return Search(ftp, work, found).run();
}

FtpResult removeLeftover(FtpClient &ftp, const LeftoverWork &work, const ConsoleLeftover &one, LeftoverBusy *busy)
{
	*busy = LeftoverBusy::No;
	const std::string folder = one.path.substr(0, one.path.rfind('/')), name = one.path.substr(folder.size() + 1);
	const bool mine = endsWith(folder, "/orbislink/staging/" + installationId());
	const Beside beside = one.folder ? Beside() : besideFrom(name);
	const bool kept = one.kind == Kind::Previous || one.kind == Kind::Only || one.kind == Kind::Removed;
	const auto refuse = [busy](LeftoverBusy why) {
		*busy = why;
		return FtpResult::failure("in use");
	};
	if(kept ? work.store && work.store() : !beside.job.empty() ? beside.whose == installationId() && stateOf(work, beside.job) == Job::Active
			: (mine || one.kind == Kind::OldNames) && stateOf(work, name) == Job::Active)
		return refuse(LeftoverBusy::ThisApp);
	// Something still being written to is not what was listed any more.
	std::vector<FtpEntry> entries;
	if(const FtpResult listed = ftp.list(folder, &entries); !listed.ok)
		return listed.final ? refuse(LeftoverBusy::Changed) : listed; // the folder it was in went too
	const FtpEntry *const now = entryOf(entries, name);
	int64_t size = now ? now->size : 0;
	std::string first;
	if(now && now->isDirectory)
		if(const FtpResult measured = measure(ftp, work, one.path, &size, &first); !measured.ok)
			return measured;
	if(!now || now->isDirectory != one.folder || size != one.size || (!one.folder && now->modified != one.modified)
		|| (!beside.name.empty() && beside.job.empty() && !entryOf(entries, beside.name)))
		return refuse(LeftoverBusy::Changed);
	// Without its app by now it is the only copy, and that is asked in other words.
	if(std::vector<FtpEntry> apps; one.kind == Kind::Previous)
	{
		if(const FtpResult listed = ftp.list("/data/homebrew", &apps); !listed.ok && !listed.final)
			return listed;
		if(!entryOf(apps, one.name))
			return refuse(LeftoverBusy::Changed);
	}
	// Each has something in it, so that asking deletes nothing. A folder of the user's is not asked: it is mounted, or a link by choice.
	for(std::string at = folder; beside.name.empty() && !endsWith(at, "/orbislink") && at.size() > 1; at.resize(at.rfind('/')))
		if(FtpResult why; ftp.askFolder(at, &why) != FtpClient::FolderIs::Full)
			return why;
	const FtpResult removed = removeOnConsole(ftp, one.path, one.folder);
	if(removed.ok && mine)
		ftp.removeDirectory(folder); // refused while another job is in it
	return removed;
}

} // namespace orbislink::library
