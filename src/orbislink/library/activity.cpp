// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/activity.h"
#include "orbislink/common/installation.h"
#include "orbislink/common/json.h"
#include "orbislink/common/util.h"

#include <algorithm>
#include <initializer_list>
#include <set>

namespace orbislink::library {

const char *const kActivityFolder = "/data/orbislink/activity";

namespace {

constexpr int kFormat = 1;
constexpr size_t kJobs = 24, kHistory = 20, kWriteBytes = 32 * 1024;
constexpr size_t kTitleChars = 120, kPaths = 2, kPathChars = 255;
constexpr int64_t kMaxCount = (int64_t(1) << 53) - 1; // what every JSON reader keeps whole

bool oneOf(const std::string &text, std::initializer_list<const char *> known)
{
	return std::any_of(known.begin(), known.end(), [&text](const char *one) { return text == one; });
}

bool isOperation(const std::string &op)
{
	return oneOf(op, { "install_on_console", "install_pkg", "copy_to_console", "copy_to", "convert", "uninstall", "uninstall_update",
		"delete_pkg", "store_app", "store_app_remove", "store_pkg", "store_tool", "cheat_put", "cheat_remove", "patch_on", "patch_off",
		"payload_run", "payload_boot_on", "payload_boot_off", "capture_delete", "nova_connect", "nova_update", "nova_remove",
		"leftover_delete", "aside_restore" });
}

bool isHex(const std::string &text, size_t length)
{
	return text.size() == length && text.find_first_not_of("0123456789abcdef") == std::string::npos;
}

// The reasons of operation_cases.tsv, a space on each side of each.
const char *const kReasons = " "
	"address_refused another_console app_changed boot boot_off cancel cancel_all cancel_game cheat close_first "
	"console_not_saved convert delete extra_address firmware_low history in_use install installed installer_cannot_stop "
	"installer_cannot_uninstall installer_silent leftover leftover_handed list_changed list_not_read may_not_read name_taken "
	"needs_pc needs_pc_or_phone needs_ps4 needs_ps5 never_by_ftp no_cheats_here no_game no_loader no_space no_update "
	"not_a_package not_a_payload nova nova_remove nova_settings older open_rpi other other_no_news other_version over_older "
	"own_task patch patch_off payload payload_too_big place_unknown playing previous_copy ps5_original_stays put_back_other "
	"queued remove replace restart_first task_of_nobody unconfirmed uninstall uninstall_update where_it_was_started ";

bool isReason(const std::string &text)
{
	return text.find(' ') == std::string::npos && std::string(kReasons).find(" " + text + " ") != std::string::npos;
}

bool isTitleId(const std::string &text)
{
	return text.empty() || (text.size() == 9 && text.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == std::string::npos);
}

bool isPath(const std::string &path)
{
	return path.size() > 1 && startsWith(path, "/") && path == shownText(path, kPathChars) && path == normalizeRemotePath(path);
}

// As it is shown, of at most kTitleChars as it came. Half a surrogate pair (three bytes, the first ED, which is not UTF-8)
// becomes U+FFFD.
bool cleanTitle(std::string *title)
{
	for(size_t i = 0; i + 2 < title->size(); ++i)
		if(static_cast<unsigned char>((*title)[i]) == 0xED && static_cast<unsigned char>((*title)[i + 1]) >= 0xA0)
			title->replace(i, 3, "\xEF\xBF\xBD");
	std::vector<uint32_t> characters;
	if(!decodeUtf8(*title, &characters) || characters.size() > kTitleChars)
		return false;
	*title = shownText(*title, kTitleChars);
	return true;
}

bool makesSense(const ActivityJob &job, bool ended)
{
	return isHex(job.id, 16) && isOperation(job.op) && oneOf(job.from, { "pc", "tv", "phone-pc", "phone-tv" })
		&& (ended ? oneOf(job.state, { "done", "failed", "cancelled", "unconfirmed" })
			: oneOf(job.state, { "waiting", "paused", "sending", "installing", "handed", "removing", "asking" }))
		&& isTitleId(job.titleId)
		&& job.percent >= -1 && job.percent <= 100 && job.bytes >= -1 && job.bytes <= kMaxCount
		&& job.paths.size() <= kPaths && std::all_of(job.paths.begin(), job.paths.end(), isPath)
		&& (job.target.empty() || isHex(job.target, 16));
}

Json toJson(const ActivityJob &job)
{
	Json one = Json::makeObject();
	one.set("id", Json::fromString(job.id));
	one.set("op", Json::fromString(job.op));
	one.set("from", Json::fromString(job.from));
	one.set("state", Json::fromString(job.state));
	if(!job.why.empty())
		one.set("why", Json::fromString(job.why));
	one.set("title", Json::fromString(job.title));
	one.set("titleId", Json::fromString(job.titleId));
	one.set("percent", Json::fromInt(job.percent));
	one.set("bytes", Json::fromInt(job.bytes));
	Json paths = Json::makeArray();
	for(const std::string &path : job.paths)
		paths.push(Json::fromString(path));
	one.set("paths", paths);
	one.set("target", Json::fromString(job.target));
	return one;
}

bool fromJson(const Json &one, bool ended, ActivityJob *job)
{
	for(const char *text : { "id", "op", "from", "state", "title", "titleId", "target" })
		if(!one[text].isString())
			return false;
	if(one["percent"].type() != Json::Type::Int || one["bytes"].type() != Json::Type::Int || !one["paths"].isArray()
		|| one["paths"].size() > kPaths)
		return false;
	job->id = one["id"].toString();
	job->op = one["op"].toString();
	job->from = one["from"].toString();
	job->state = one["state"].toString();
	job->why = isReason(one["why"].toString()) ? one["why"].toString() : std::string();
	job->title = one["title"].toString();
	job->titleId = one["titleId"].toString();
	job->bytes = one["bytes"].toInt();
	const int64_t percent = one["percent"].toInt();
	job->percent = percent < -1 || percent > 100 ? 101 : static_cast<int>(percent);
	for(const Json &path : one["paths"].items())
		job->paths.push_back(path.toString()); // what is no text is empty, and no path
	job->target = one["target"].toString();
	return cleanTitle(&job->title) && makesSense(*job, ended);
}

std::string dump(const Activity &activity)
{
	Json file = Json::makeObject();
	file.set("format", Json::fromInt(kFormat));
	file.set("by", Json::fromString(activity.by));
	file.set("run", Json::fromString(activity.run));
	file.set("count", Json::fromInt(activity.count));
	file.set("more", Json::fromInt(activity.more));
	Json jobs = Json::makeArray(), history = Json::makeArray();
	for(const ActivityJob &job : activity.jobs)
		jobs.push(toJson(job));
	for(const ActivityJob &job : activity.history)
		history.push(toJson(job));
	file.set("jobs", jobs);
	file.set("history", history);
	return file.dump();
}

} // namespace

std::string writeActivity(Activity activity)
{
	for(auto *list : { &activity.jobs, &activity.history })
		for(ActivityJob &job : *list)
		{
			job.title = shownText(job.title, kTitleChars);
			const size_t before = job.paths.size();
			job.paths.erase(std::remove_if(job.paths.begin(), job.paths.end(), [](const std::string &path) { return !isPath(path); }), job.paths.end());
			if(job.paths.size() > kPaths)
				job.paths.resize(kPaths);
			if(list == &activity.jobs)
				activity.more += static_cast<int64_t>(before - job.paths.size());
		}
	if(activity.history.size() > kHistory)
		activity.history.resize(kHistory);
	// The last of those that are not running, or the last.
	const auto dropJob = [&activity]() {
		const auto still = std::find_if(activity.jobs.rbegin(), activity.jobs.rend(), [](const ActivityJob &job) { return !job.running(); });
		activity.jobs.erase(still == activity.jobs.rend() ? activity.jobs.end() - 1 : std::next(still).base());
		++activity.more;
	};
	while(activity.jobs.size() > kJobs)
		dropJob();
	std::string text = dump(activity);
	while(text.size() > kWriteBytes && (!activity.history.empty() || !activity.jobs.empty()))
	{
		if(!activity.history.empty())
			activity.history.pop_back();
		else
			dropJob();
		text = dump(activity);
	}
	return text;
}

ActivityRead readActivity(const std::string &text, const std::string &by, Activity *activity)
{
	*activity = Activity();
	std::vector<uint32_t> characters;
	if(text.size() > kActivityReadBytes || !decodeUtf8(text, &characters))
		return ActivityRead::Damaged;
	const Json file = Json::parseStrict(text);
	if(!file.isObject() || file["format"].type() != Json::Type::Int || file["format"].toInt() < kFormat || file["format"].toInt() > kMaxCount)
		return ActivityRead::Damaged;
	if(file["format"].toInt() > kFormat)
		return ActivityRead::Newer;
	const int64_t count = file["count"].toInt(-1), more = file["more"].toInt(-1);
	if(file["by"].toString() != by || !isInstallationId(by) || !isHex(file["run"].toString(), 8) || file["count"].type() != Json::Type::Int
		|| count < 0 || count > kMaxCount || file["more"].type() != Json::Type::Int || more < 0 || more > kMaxCount
		|| !file["jobs"].isArray() || !file["history"].isArray())
		return ActivityRead::Damaged;
	activity->by = by;
	activity->run = file["run"].toString();
	activity->count = count;
	activity->more = more;
	std::set<std::string> known;
	const auto take = [&known](const Json &list, size_t most, bool ended, std::vector<ActivityJob> *out) {
		for(size_t i = 0; i < list.size() && i < most; ++i)
			if(ActivityJob job; fromJson(list.at(i), ended, &job) && known.insert(job.id).second)
				out->push_back(std::move(job));
	};
	take(file["jobs"], kJobs, false, &activity->jobs);
	activity->more += static_cast<int64_t>(file["jobs"].size() - activity->jobs.size());
	take(file["history"], kHistory, true, &activity->history);
	return ActivityRead::Good;
}

std::string activityOf(const std::string &fileName)
{
	const std::string by = fileName.substr(0, 8);
	return fileName == by + ".json" && isInstallationId(by) ? by : std::string();
}

namespace {

// An account (16 figures: SAVEDATA/<account>/…), wherever it is in a name ("0011223344556677_save.zip"), or a user of the
// console (8: /user/home/<user>/…), which is the whole name ("12345678 (1).zip", not "12345678 Game").
bool somebody(const std::string &whole, const std::string &in)
{
	const std::string figures = "0123456789abcdefABCDEF", letters = "ghijklmnopqrstuvwxyzGHIJKLMNOPQRSTUVWXYZ";
	for(size_t from = whole.find_first_of(figures + letters), to; from != std::string::npos; from = whole.find_first_of(figures + letters, to))
	{
		to = std::min(whole.find_first_not_of(figures + letters, from), whole.size());
		if(to - from == 16 && whole.find_first_not_of(figures, from) >= to)
			return true;
	}
	const std::string name = whole.substr(0, std::min(whole.find('.'), whole.find(" (")));
	if(name.size() != 8 || name.find_first_not_of(figures) != std::string::npos)
		return false;
	// A date, where nobody has a folder of their own.
	const bool date = name.find_first_not_of("0123456789") == std::string::npos && (startsWith(name, "19") || startsWith(name, "20"))
		&& name.substr(4, 2) >= "01" && name.substr(4, 2) <= "12" && name.substr(6) >= "01" && name.substr(6) <= "31";
	return !date || in == "home" || in == "SAVEDATA";
}

bool namesSomebody(const std::string &path)
{
	std::string in;
	int ours = 0; // in our folder for what is on its way: the names of this installation and of the job
	for(size_t from = 0; from <= path.size();)
	{
		const size_t to = std::min(path.find('/', from), path.size());
		const std::string name = path.substr(from, to - from);
		if(ours > 0)
			--ours;
		else if(somebody(name, in))
			return true;
		else if(in == "orbislink" && name == "staging")
			ours = 2;
		in = name;
		from = to + 1;
	}
	return false;
}

} // namespace

void forgetNames(ActivityJob *job)
{
	if(namesSomebody(job->title))
		job->title.clear();
	job->paths.erase(std::remove_if(job->paths.begin(), job->paths.end(), namesSomebody), job->paths.end());
}

bool activityTouches(const ActivityJob &job, const std::string &titleId, const std::vector<std::string> &paths)
{
	if(!titleId.empty() && job.titleId == titleId)
		return true;
	const auto holds = [](const std::string &folder, const std::string &path) { return path == folder || startsWith(path, folder + "/"); };
	return std::any_of(paths.begin(), paths.end(), [&](const std::string &mine) {
		return std::any_of(job.paths.begin(), job.paths.end(), [&](const std::string &its) { return holds(mine, its) || holds(its, mine); });
	});
}

void ActivityNews::read(const Activity &activity, int64_t nowMs)
{
	const auto found = last_.find(activity.by);
	if(found != last_.end() && found->second.run == activity.run && activity.count <= found->second.count)
	{
		++found->second.same;
		found->second.sameMs = nowMs;
		return;
	}
	last_[activity.by] = { activity.run, activity.count, nowMs, nowMs, 0 };
}

bool ActivityNews::silent(const std::string &by) const
{
	const auto found = last_.find(by);
	return found != last_.end() && found->second.same >= 2 && found->second.sameMs - found->second.roseMs >= silentMs_;
}

} // namespace orbislink::library
