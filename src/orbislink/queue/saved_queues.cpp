// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/queue/saved_queues.h"

#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/net/console_locator.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

namespace orbislink {

namespace {

Json readJson(const std::string &path)
{
	std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
	if(!file)
		return Json();
	std::string error;
	const Json root = Json::parse(std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>()), &error);
	if(!root.isObject())
		logWarning("Unreadable saved queue: " + path + " " + error);
	return root;
}

bool sameConsole(const ConsoleEntry &saved, const ConsoleEntry &console)
{
	if(!saved.hostId.empty() && !console.hostId.empty())
		return normaliseHardwareId(saved.hostId) == normaliseHardwareId(console.hostId);
	if(!saved.mac.empty() && !console.mac.empty())
		return normaliseHardwareId(saved.mac) == normaliseHardwareId(console.mac);
	return saved.address == console.address;
}

bool ended(const Json &task)
{
	const std::string state = task["state"].toString();
	return state == "completed" || state == "error" || state == "cancelled";
}

// `more`'s tasks and history added to `queue`'s, its history first: it is the newer one. What `known` has stays out.
Json joined(const Json &queue, const Json &more, const std::set<std::string> &known)
{
	Json both = Json::makeObject();
	both.set("version", Json::fromInt(1));
	for(const char *list : { "tasks", "history" })
	{
		const bool past = list[0] == 'h';
		Json items = Json::makeArray();
		const auto add = [&](const Json &from, bool check) {
			for(const Json &task : from[list].items())
				if(!check || !known.count(task["id"].toString()))
					items.push(task);
		};
		if(past)
			add(more, true);
		add(queue, false);
		if(!past)
			add(more, true);
		both.set(list, items);
	}
	return both;
}

// What had not ended goes to the history, saying why it will not run.
Json stopped(const Json &queue)
{
	Json past = Json::makeArray();
	for(const Json &task : queue["tasks"].items())
	{
		Json closed = task;
		if(!ended(task))
		{
			closed.set("state", Json::fromString("error"));
			closed.set("finished_at", Json::fromInt(nowUnixSeconds()));
			closed.set("message", Json::fromString(QT_TRANSLATE_NOOP("Messages",
				"The console this was for is no longer in the list: nothing was sent to another one")));
		}
		past.push(closed);
	}
	for(const Json &task : queue["history"].items())
		past.push(task);
	Json none = Json::makeObject();
	none.set("version", Json::fromInt(1));
	none.set("tasks", Json::makeArray());
	none.set("history", past);
	return none;
}

} // namespace

std::vector<SavedQueue> loadQueues(const std::string &path, const std::string &oldPath, const Settings &settings)
{
	std::vector<SavedQueue> queues;
	size_t inUse = settings.consoles.size();
	for(const ConsoleEntry &console : settings.consoles)
	{
		if(console.address == settings.consoleAddress)
			inUse = queues.size();
		queues.push_back({ console, false, std::string() });
	}
	if(inUse == queues.size()) // before there is any console: what is queued then is of the first one
		queues.push_back({});
	const size_t listed = queues.size();
	std::vector<Json> jobs(listed, Json::makeObject());
	std::vector<bool> found(listed, false);

	const Json consoles = readJson(path)["consoles"];
	std::set<std::string> known;
	std::vector<std::pair<ConsoleEntry, Json>> others;
	for(const auto &[id, saved] : consoles.members())
	{
		for(const char *list : { "tasks", "history" })
			for(const Json &task : saved[list].items())
				known.insert(task["id"].toString());
		ConsoleEntry entry;
		entry.id = id;
		entry.name = saved["name"].toString();
		entry.hostId = saved["host_id"].toString();
		entry.mac = saved["mac"].toString();
		entry.address = saved["address"].toString();
		const auto its = std::find_if(queues.begin(), queues.end(), [&entry](const SavedQueue &queue) { return queue.console.id == entry.id; });
		if(its == queues.end())
			others.emplace_back(entry, saved);
		else
		{
			jobs[static_cast<size_t>(its - queues.begin())] = saved;
			found[static_cast<size_t>(its - queues.begin())] = true;
		}
	}
	for(const auto &[entry, saved] : others)
	{
		size_t i = 0;
		while(i < listed && (entry.id.empty() ? i != inUse : found[i] || !sameConsole(entry, queues[i].console)))
			++i;
		if(i < listed)
		{
			jobs[i] = joined(jobs[i], saved, {});
			found[i] = true;
			continue;
		}
		queues.push_back({ entry, true, std::string() });
		jobs.push_back(stopped(saved));
	}

	if(const Json old = readJson(oldPath); old.isObject() && !old["taken"].toBool(false))
		jobs[inUse] = joined(jobs[inUse], old, known);
	for(size_t i = 0; i < queues.size(); ++i)
		queues[i].jobs = jobs[i].dump();
	return queues;
}

bool saveQueues(const std::string &path, const std::vector<SavedQueue> &queues)
{
	Json consoles = Json::makeObject();
	for(const SavedQueue &queue : queues)
	{
		const Json jobs = Json::parse(queue.jobs);
		if(jobs["tasks"].items().empty() && jobs["history"].items().empty())
			continue;
		Json saved = Json::makeObject();
		saved.set("name", Json::fromString(queue.console.name));
		saved.set("host_id", Json::fromString(queue.console.hostId));
		saved.set("mac", Json::fromString(queue.console.mac));
		saved.set("address", Json::fromString(queue.console.address));
		saved.set("tasks", jobs["tasks"]);
		saved.set("history", jobs["history"]);
		consoles.set(queue.console.id, saved);
	}
	Json root = Json::makeObject();
	root.set("version", Json::fromInt(2));
	root.set("consoles", consoles);
	const size_t slash = path.find_last_of("/\\");
	if(slash != std::string::npos)
		SettingsStore::ensureDirectory(path.substr(0, slash));
	if(writeFileReplacing(path, root.dump()))
		return true;
	logError("Could not save the queues to " + path);
	return false;
}

bool takeOldQueue(const std::string &oldPath)
{
	Json old = readJson(oldPath);
	if(!old.isObject() || old["taken"].toBool(false))
		return true;
	// Its history stays for the version before this one, which saves the file anew, and so without this.
	old.set("tasks", Json::makeArray());
	old.set("taken", Json::fromBool(true));
	return writeFileReplacing(oldPath, old.dump());
}

} // namespace orbislink
