// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/queue/queue_activity.h"
#include "orbislink/common/tr.h"
#include "orbislink/library/activity_keeper.h"

#include <algorithm>
#include <map>

namespace orbislink {

namespace {

// A folder of that name may be an account's (SAVEDATA/<account>/…) or a user's of the console.
bool namesSomebody(const std::string &whole)
{
	// Ours, for what is on its way, has the names of this installation and of the job.
	const std::string path = whole.substr(0, whole.find("/orbislink/staging/"));
	for(size_t from = 0; from <= path.size();)
	{
		const size_t to = std::min(path.find('/', from), path.size());
		if((to - from == 16 || to - from == 8) && path.find_first_not_of("0123456789abcdefABCDEF", from) >= to)
			return true;
		from = to + 1;
	}
	return false;
}

// What is there by the time it ended, for a folder: done only when all of it is.
std::string worse(const std::string &one, const std::string &other)
{
	for(const char *state : { "failed", "cancelled", "unconfirmed" })
		if(one == state || other == state)
			return state;
	return one;
}

} // namespace

library::ActivityJob activityJobOf(const QueueTask &task, bool paused)
{
	library::ActivityJob job;
	job.id = task.id;
	job.op = task.mode == TransferMode::ConsoleInstall ? "install_on_console"
		: task.mode == TransferMode::DirectInstall || task.installAfter ? "install_pkg" : "copy_to_console";
	job.from = "pc"; // shortcut: also for what the phone page asked this PC for; the queue does not keep who asked
	switch(task.state)
	{
		case TaskState::Pending: job.state = paused ? "paused" : "waiting"; break;
		case TaskState::Validating:
		case TaskState::Sending: job.state = "sending"; break;
		case TaskState::Installing: job.state = "installing"; break;
		// "done" says it is there. What was only sent is not installed yet: that is another job's, or the console's own.
		case TaskState::Completed: job.state = job.op == "copy_to_console" || task.installed() ? "done" : "unconfirmed"; break;
		case TaskState::Error: job.state = "failed"; break;
		case TaskState::Cancelled: job.state = "cancelled"; break;
	}
	job.title = task.title;
	job.titleId = task.titleId;
	job.percent = task.totalBytes > 0 ? static_cast<int>(task.percent()) : -1;
	job.bytes = task.totalBytes > 0 ? task.totalBytes : -1;
	if(!task.finalFolder.empty())
	{
		job.title = task.finalFolder.substr(task.finalFolder.find_last_of('/') + 1);
		job.paths = { task.stagedFolder, task.finalFolder };
	}
	else if(!task.remotePath.empty() && !task.titleId.empty()) // a loose file is nobody else's: where it goes is not their business
		job.paths = { task.remotePath };
	if(namesSomebody(job.title) || std::any_of(job.paths.begin(), job.paths.end(), namesSomebody))
	{
		job.title.clear();
		job.paths.clear();
	}
	return job;
}

library::Activity activityOfQueue(const std::vector<QueueTask> &tasks, const std::vector<QueueTask> &history, bool paused)
{
	library::Activity activity;
	std::map<std::string, size_t> folders; // each one's job, by where it goes
	std::map<std::string, int64_t> sent;
	for(const QueueTask &task : tasks)
	{
		library::ActivityJob job = activityJobOf(task, paused);
		if(task.finalFolder.empty())
		{
			activity.jobs.push_back(std::move(job));
			continue;
		}
		sent[task.finalFolder] += task.doneBytes - task.totalBytes; // what is still to go, below zero
		const auto [folder, first] = folders.emplace(task.finalFolder, activity.jobs.size());
		if(first)
			activity.jobs.push_back(job);
		library::ActivityJob &whole = activity.jobs[folder->second];
		if(job.running())
			whole.state = job.state;
		whole.bytes = task.folderBytes > 0 ? task.folderBytes : -1;
		whole.percent = task.folderBytes > 0
			? static_cast<int>(std::clamp<int64_t>(100 * (task.folderBytes + sent[task.finalFolder]) / task.folderBytes, 0, 100)) : -1;
	}
	std::map<std::string, size_t> ended;
	for(const QueueTask &task : history)
	{
		library::ActivityJob job = activityJobOf(task, false);
		if(task.finalFolder.empty())
			activity.history.push_back(std::move(job));
		else if(!folders.count(task.finalFolder)) // what arrived of one still going
		{
			const auto [folder, first] = ended.emplace(task.finalFolder, activity.history.size());
			if(first)
				activity.history.push_back(job);
			library::ActivityJob &whole = activity.history[folder->second];
			whole.state = worse(whole.state, job.state);
			whole.bytes = task.folderBytes > 0 ? task.folderBytes : -1;
			whole.percent = whole.state == "done" ? 100 : -1;
		}
	}
	return activity;
}

std::function<HeldByOther(const QueueTask &)> askOthers(std::shared_ptr<library::ActivityKeeper> keeper)
{
	// Which job of theirs each of this queue's waits for, and what is said from its end on, if that put there what this one would.
	struct Waits
	{
		std::string whose;
		HeldByOther since;
	};
	return [keeper, waits = std::make_shared<std::map<std::string, Waits>>()](const QueueTask &task) {
		const auto putThere = [&]() {
			const auto its = waits->find(task.id);
			if(its == waits->end() || task.category != PkgCategory::Game || (task.mode == TransferMode::FtpUpload && !task.installAfter))
				return HeldByOther(); // a copy is not put there by an install
			if(const auto there = keeper->installed(its->second.whose); there && its->second.since.againMs == 0)
				// The file does not say which package it was: of the same size, this one; else perhaps only an update.
				its->second.since = there->bytes > 0 && there->bytes == task.totalBytes
					? HeldByOther { 60 * 1000, QT_TRANSLATE_NOOP("Messages", "Another device installed this game on this console meanwhile."), true, true }
					: HeldByOther { 60 * 1000, QT_TRANSLATE_NOOP("Messages", "Another device installed something of this game on this console "
						"meanwhile. If the game itself is not there, install it anyway."), false, true };
			return its->second.since;
		};
		if(HeldByOther there = putThere(); there.againMs > 0)
			return there;
		const library::ActivityJob mine = activityJobOf(task, false);
		library::ActivityJob whose;
		const bool free = keeper->mayBegin(mine.id, mine.titleId, mine.paths, &whose);
		if(HeldByOther there = putThere(); there.againMs > 0) // it ended as it was asked about
			return there;
		if(free)
		{
			waits->erase(task.id);
			return HeldByOther();
		}
		(*waits)[task.id] = { whose.id, {} };
		return HeldByOther { library::ActivityKeeper::askAgainMs(),
			whose.from == "tv" ? QT_TRANSLATE_NOOP("Messages", "The TV is working on this game on this console: it waits until that ends.")
			: whose.from == "pc" ? QT_TRANSLATE_NOOP("Messages", "Another PC is working on this game on this console: it waits until that ends.")
			: QT_TRANSLATE_NOOP("Messages", "Somebody is working on this game on this console from the phone: it waits until that ends."), false };
	};
}

} // namespace orbislink
