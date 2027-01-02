// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What each app is doing on a console, told in a file of its own there:
// /data/orbislink/activity/<installation>.json. Another app shows it and asks
// before touching the same game; it never starts, stops, deletes or picks
// anything because of it. OrbisLink TV writes and reads the same.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace orbislink::library {

extern const char *const kActivityFolder; // on the console
constexpr size_t kActivityReadBytes = 64 * 1024;

struct ActivityJob
{
	std::string id;    // 16 hex characters
	std::string op;    // install_pkg, store_app, uninstall…
	std::string from;  // pc, tv, phone-pc, phone-tv
	std::string state; // waiting, paused, sending, installing, handed, removing, asking; ended: done, failed, cancelled, unconfirmed
	std::string why;   // a code, never a sentence
	std::string title, titleId;
	int percent = -1;  // -1: not known
	int64_t bytes = -1;
	std::vector<std::string> paths; // in use on the console now
	std::string target; // the first 16 of the SHA-256 of what nexHEN was given

	// On its way now; the others wait, are paused or are the console's.
	bool running() const { return state == "sending" || state == "installing" || state == "removing"; }
};

struct Activity
{
	std::string by;  // the installation that wrote it
	std::string run; // new each time that app starts
	int64_t count = 0; // one more at each write
	int64_t more = 0;  // unfinished jobs it does not show
	std::vector<ActivityJob> jobs, history; // history: newest first
};

// Takes out of a job what has the number of an account or of one of the console's users in it: the file is for every device.
void forgetNames(ActivityJob *job);

// The file, within its limits: what does not fit goes from the history first,
// then from the jobs that are not running, counted in `more`.
std::string writeActivity(Activity activity);

enum class ActivityRead
{
	Good,
	Newer,   // of a later version: nothing of it is used
	Damaged, // cut, too big, or not its writer's
};
// `by`: the installation its name says. A job that makes no sense is left out,
// counted in `more`, and the others stay.
ActivityRead readActivity(const std::string &text, const std::string &by, Activity *activity);

// The installation a name in the folder is of; empty when it is not one of these files.
std::string activityOf(const std::string &fileName);

// Both would touch the same: one game, or a path that is the other's, inside it or around it.
bool activityTouches(const ActivityJob &job, const std::string &titleId, const std::vector<std::string> &paths);

// Whether the others still give news, by this app's own running clock alone:
// the clocks of the devices and the dates of the files are never compared.
class ActivityNews
{
public:
	explicit ActivityNews(int64_t silentMs = 40 * 1000) : silentMs_(silentMs) {}
	// At each reading of the folder, with what its file says now or, when the listing shows it unchanged, said before.
	void read(const Activity &activity, int64_t nowMs);
	// By the last reading: nothing new in two of them and that long, four writes missed. Time alone says nothing of it.
	bool silent(const std::string &by) const;

private:
	struct Last
	{
		std::string run;
		int64_t count = 0;
		int64_t roseMs = 0;
		int64_t sameMs = 0; // the last reading with nothing new
		int same = 0;
	};
	int64_t silentMs_;
	std::map<std::string, Last> last_;
};

} // namespace orbislink::library
