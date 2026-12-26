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
	const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	const Json root = Json::parse(text, &error);
	if(!root.isObject() && !text.empty())
	{
		// Out of the way of the one written next, for whoever wants to see what it had.
		file.close();
		std::error_code ignored;
		std::filesystem::rename(std::filesystem::u8path(path), std::filesystem::u8path(path + ".damaged"), ignored);
		logWarning("Unreadable saved queue: " + path + " " + error + " (kept as .damaged)");
	}
	return root;
}

// By what the two are the same console: 0 the host-id, 1 the MAC, 2 only the address; -1, they are not. One added to the list
// at the address of one that left it has not said which it is yet: it gets nothing of that one's.
int sameConsole(const ConsoleEntry &saved, const ConsoleEntry &console)
{
	if(!saved.hostId.empty() && !console.hostId.empty())
		return normaliseHardwareId(saved.hostId) == normaliseHardwareId(console.hostId) ? 0 : -1;
	if(!saved.mac.empty() && !console.mac.empty())
		return normaliseHardwareId(saved.mac) == normaliseHardwareId(console.mac) ? 1 : -1;
	return saved.hostId.empty() && saved.mac.empty() && saved.address == console.address ? 2 : -1;
}

bool ended(const Json &task)
{
	const std::string state = task["state"].toString();
	return state == "completed" || state == "error" || state == "cancelled";
}

// `more`'s tasks and history added to `queue`'s, the history from the newest on. What `known` has stays out.
Json joined(const Json &queue, const Json &more, const std::set<std::string> &known)
{
	Json both = Json::makeObject();
	both.set("version", Json::fromInt(1));
	for(const char *list : { "tasks", "history" })
	{
		const bool past = list[0] == 'h';
		std::vector<Json> all;
		const auto add = [&](const Json &from, bool check) {
			for(const Json &task : from[list].items())
				if(!check || !known.count(task["id"].toString()))
					all.push_back(task);
		};
		if(past)
			add(more, true);
		add(queue, false);
		if(!past)
			add(more, true);
		if(past)
			std::stable_sort(all.begin(), all.end(),
				[](const Json &a, const Json &b) { return a["finished_at"].toInt() > b["finished_at"].toInt(); });
		Json items = Json::makeArray();
		for(const Json &task : all)
			items.push(task);
		both.set(list, items);
	}
	return both;
}

// What had not ended says why it waits: nothing of it runs until its console is back in the list.
Json stopped(const Json &queue)
{
	Json waiting = Json::makeArray();
	for(const Json &task : queue["tasks"].items())
	{
		Json said = task;
		if(!ended(task))
			said.set("message", Json::fromString(QT_TRANSLATE_NOOP("Messages",
				"The console this was for is no longer in the list: nothing was sent to another one")));
		waiting.push(said);
	}
	Json kept = Json::makeObject();
	kept.set("version", Json::fromInt(1));
	kept.set("tasks", waiting);
	kept.set("history", queue["history"]);
	return kept;
}

Json queuesJson(const std::vector<SavedQueue> &queues)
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
	return root;
}

} // namespace

std::vector<SavedQueue> loadQueues(const std::string &path, const std::string &oldPath, const Settings &settings,
	const std::vector<SavedQueue> &open)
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

	const Json consoles = (open.empty() ? readJson(path) : queuesJson(open))["consoles"];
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
	// Those known by their host-id first: one of which only the address is known does not take another's place.
	for(int by = 0; by < 3; ++by)
		for(auto other = others.begin(); other != others.end();)
		{
			const auto &[entry, saved] = *other;
			size_t i = 0;
			while(i < listed && (entry.id.empty() ? i != inUse : found[i] || sameConsole(entry, queues[i].console) != by))
				++i;
			if(i == listed)
			{
				++other;
				continue;
			}
			jobs[i] = joined(jobs[i], saved, {});
			found[i] = found[i] || !entry.id.empty();
			other = others.erase(other);
		}
	for(const auto &[entry, saved] : others)
	{
		queues.push_back({ entry, true, std::string() });
		jobs.push_back(stopped(saved));
	}

	// Those still open here had it taken when they were loaded.
	if(const Json old = open.empty() ? readJson(oldPath) : Json(); old.isObject() && !old["taken"].toBool(false))
	{
		// What failed here and was asked for again in that version is still to do.
		std::set<std::string> again;
		for(const Json &task : old["tasks"].items())
			if(!ended(task))
				again.insert(task["id"].toString());
		for(Json &queue : jobs)
		{
			Json past = Json::makeArray();
			for(const Json &task : queue["history"].items())
				if(again.count(task["id"].toString()) && task["state"].toString() != "completed")
					known.erase(task["id"].toString());
				else
					past.push(task);
			queue.set("history", past);
		}
		jobs[inUse] = joined(jobs[inUse], old, known);
	}
	for(size_t i = 0; i < queues.size(); ++i)
		queues[i].jobs = jobs[i].dump();
	return queues;
}

bool saveQueues(const std::string &path, const std::vector<SavedQueue> &queues)
{
	const size_t slash = path.find_last_of("/\\");
	if(slash != std::string::npos)
		SettingsStore::ensureDirectory(path.substr(0, slash));
	if(writeFileReplacing(path, queuesJson(queues).dump()))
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
