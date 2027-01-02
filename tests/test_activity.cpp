// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What another app is doing on a console, as its file there tells it
// (library/activity.h): the limits, what is not believed, and its silence.
#include "orbislink/common/json.h"
#include "orbislink/common/util.h"
#include "orbislink/library/activity.h"
#include "orbislink/update/sha256.h"
#include "test_support.h"

#include <fstream>
#include <functional>
#include <iterator>

using namespace orbislink;
using namespace orbislink::library;

namespace {

const std::string kMe = "3f9a1c07";

ActivityJob job(int number, const std::string &state)
{
	ActivityJob one;
	char id[17];
	std::snprintf(id, sizeof(id), "%016x", number);
	one.id = id;
	one.op = "install_pkg";
	one.from = "pc";
	one.state = state;
	one.title = "Jogo de Exemplo";
	one.titleId = "CUSA00000";
	return one;
}

Activity mine()
{
	Activity activity;
	activity.by = kMe;
	activity.run = "c41b09e2";
	activity.count = 412;
	return activity;
}

// The same file with one thing changed in its only job.
std::string with(const std::function<void(Json &)> &change)
{
	Activity activity = mine();
	activity.jobs = { job(1, "sending") };
	Json file = Json::parse(writeActivity(activity));
	Json one = file["jobs"].at(0), jobs = Json::makeArray();
	change(one);
	jobs.push(one);
	file.set("jobs", jobs);
	return file.dump();
}

} // namespace

ORBISLINK_TEST(what_is_written_is_what_the_other_app_reads)
{
	Activity activity = mine(), read;
	ActivityJob one = job(1, "sending");
	one.percent = 42;
	one.bytes = 48318382080;
	one.paths = { "/data/orbislink/staging/3f9a1c07/0000000000000001", "/data/homebrew/PPSA00000" };
	one.target = "9d3f0c2ab1746e58";
	activity.jobs = { one };
	ActivityJob ended = job(2, "failed");
	ended.why = "list_changed";
	activity.history = { ended };
	CHECK(readActivity(writeActivity(activity), kMe, &read) == ActivityRead::Good);
	CHECK_EQ(read.run, activity.run);
	CHECK_EQ(read.count, int64_t(412));
	CHECK_EQ(read.more, int64_t(0));
	CHECK_EQ(read.jobs.size(), size_t(1));
	CHECK_EQ(read.jobs[0].percent, 42);
	CHECK_EQ(read.jobs[0].bytes, int64_t(48318382080));
	CHECK_EQ(read.jobs[0].paths.size(), size_t(2));
	CHECK_EQ(read.jobs[0].target, one.target);
	CHECK_EQ(read.history.size(), size_t(1));
	CHECK_EQ(read.history[0].why, std::string("list_changed"));
}

ORBISLINK_TEST(what_does_not_fit_goes_from_the_history_and_then_from_what_waits)
{
	Activity activity = mine(), read;
	for(int i = 0; i < 40; ++i)
		activity.jobs.push_back(job(i, i == 39 ? "sending" : "waiting"));
	for(int i = 0; i < 30; ++i)
		activity.history.push_back(job(100 + i, "done"));
	CHECK(readActivity(writeActivity(activity), kMe, &read) == ActivityRead::Good);
	CHECK_EQ(read.jobs.size(), size_t(24));
	CHECK_EQ(read.jobs.back().state, std::string("sending")); // the one on its way is never the one left out
	CHECK_EQ(read.more, int64_t(16));
	CHECK_EQ(read.history.size(), size_t(20));
	CHECK_EQ(read.history.front().id, activity.history.front().id); // newest first

	// Long titles and paths, over the file's size.
	for(ActivityJob &one : activity.jobs)
	{
		std::string wide;
		for(int i = 0; i < 200; ++i)
			wide += "漢";
		one.title = wide;
		one.paths = { "/data/" + wide, "/user/" + wide };
	}
	const std::string text = writeActivity(activity);
	CHECK(text.size() <= 32 * 1024);
	CHECK(readActivity(text, kMe, &read) == ActivityRead::Good);
	CHECK(read.history.empty());
	CHECK(read.jobs.size() < 24);
	CHECK_EQ(read.jobs.size() + size_t(read.more), size_t(40));
	CHECK_EQ(read.jobs.back().state, std::string("sending"));

	// A path that is too long is not shown, and that is said.
	activity = mine();
	activity.jobs = { job(1, "sending") };
	activity.jobs[0].paths = { "/data/" + std::string(300, 'a') };
	CHECK(readActivity(writeActivity(activity), kMe, &read) == ActivityRead::Good);
	CHECK(read.jobs[0].paths.empty());
	CHECK_EQ(read.more, int64_t(1));
}

ORBISLINK_TEST(a_file_that_is_not_right_is_not_used)
{
	Activity activity = mine(), read;
	activity.jobs = { job(1, "sending") };
	const std::string good = writeActivity(activity);
	CHECK(readActivity(good, "00000000", &read) == ActivityRead::Damaged); // another one's name
	CHECK(readActivity(good.substr(0, good.size() / 2), kMe, &read) == ActivityRead::Damaged);
	CHECK(readActivity(std::string(), kMe, &read) == ActivityRead::Damaged);
	CHECK(readActivity(good + std::string(64 * 1024, ' '), kMe, &read) == ActivityRead::Damaged);
	for(const char *key : { "format", "run", "count", "more", "jobs", "history" })
	{
		Json file = Json::parse(good);
		file.set(key, Json::fromString("x"));
		CHECK(readActivity(file.dump(), kMe, &read) == ActivityRead::Damaged);
		CHECK(read.jobs.empty());
	}
	Json newer = Json::parse(good);
	newer.set("format", Json::fromInt(2));
	CHECK(readActivity(newer.dump(), kMe, &read) == ActivityRead::Newer);
	CHECK(read.jobs.empty());
}

namespace {

// The table's own writing: %HH is that byte, %*N(x) is x N times.
std::string unfold(const std::string &text)
{
	std::string out;
	for(size_t i = 0; i < text.size(); ++i)
		if(text[i] != '%')
			out += text[i];
		else if(text[i + 1] == '*')
		{
			const size_t open = text.find('(', i), close = text.find(')', open);
			const std::string one = unfold(text.substr(open + 1, close - open - 1));
			for(int left = std::atoi(text.c_str() + i + 2); left > 0; --left)
				out += one;
			i = close;
		}
		else
		{
			out += static_cast<char>(std::stoi(text.substr(i + 1, 2), nullptr, 16));
			i += 2;
		}
	return out;
}

std::string idsOf(const std::vector<ActivityJob> &jobs)
{
	std::string ids;
	for(const ActivityJob &job : jobs)
		ids += (ids.empty() ? "" : ",") + job.id;
	return ids.empty() ? "-" : ids;
}

std::string readOf(const std::string &name, const std::string &content)
{
	const std::string by = activityOf(name);
	if(by.empty())
		return "never\t-\t-\t-\t-\t-\t-";
	Activity read;
	const ActivityRead how = readActivity(content, by, &read);
	if(how != ActivityRead::Good)
		return std::string(how == ActivityRead::Newer ? "newer" : "damaged") + "\t-\t-\t-\t-\t-\t-";
	std::string first = "-";
	if(!read.jobs.empty())
	{
		const ActivityJob &job = read.jobs.front();
		first = job.op + "|" + job.from + "|" + job.state + "|" + job.why + "|" + job.title + "|" + job.titleId + "|"
			+ std::to_string(job.percent) + "|" + std::to_string(job.bytes) + "|" + job.target;
		for(const std::string &path : job.paths)
			first += "|" + path;
	}
	return "ok\t" + read.run + "\t" + std::to_string(read.count) + "\t" + std::to_string(read.more) + "\t" + idsOf(read.jobs)
		+ "\t" + idsOf(read.history) + "\t" + first;
}

} // namespace

// The same table as the TV app's, byte for byte.
ORBISLINK_TEST(every_case_of_the_table)
{
	std::ifstream file(RULES_FIXTURES "/activity_cases.tsv", std::ios::binary);
	const std::string table((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	CHECK_EQ(sha256Hex(table), std::string("4bf4d00a504a41b23253b8c1d3a9de60d6ad6657c3179564ce594d6e1b49f840"));
	int cases = 0;
	for(const std::string &line : split(table, '\n', false))
	{
		if(startsWith(line, "#") || startsWith(line, "case\t"))
			continue;
		const std::vector<std::string> row = split(line, '\t', true);
		CHECK_EQ(row.size(), size_t(10));
		std::string expected;
		for(size_t i = 3; i < row.size(); ++i)
			expected += (i > 3 ? "\t" : "") + (i == 9 ? unfold(row[i]) : row[i]);
		const std::string got = readOf(unfold(row[1]), unfold(row[2]));
		if(got != expected)
			orbislink_test::failCheck(row[0].c_str(), __FILE__, __LINE__, "got: " + got.substr(0, 300) + "\n        expected: " + expected.substr(0, 300));
		++cases;
	}
	CHECK_EQ(cases, 170);
}

// What hides in a title is taken out of it, and a reason nobody knows is none: the job stays (the table says it).
ORBISLINK_TEST(a_job_that_makes_no_sense_is_left_out_and_counted)
{
	Activity read;
	CHECK(readActivity(with([](Json &) {}), kMe, &read) == ActivityRead::Good);
	CHECK_EQ(read.jobs.size(), size_t(1));
	const std::function<void(Json &)> hostile[] = {
		[](Json &one) { one.set("title", Json::fromString(std::string(121, 'a'))); },
		[](Json &one) { one.set("titleId", Json::fromString("../../../")); },
		[](Json &one) { one.set("op", Json::fromString("format_disk")); },
		[](Json &one) { one.set("state", Json::fromString("done")); }, // ended, among those that are not
		[](Json &one) { one.set("percent", Json::fromInt(int64_t(1) << 40)); },
		[](Json &one) { one.set("bytes", Json::fromInt(INT64_MAX)); },
		[](Json &one) { one.set("id", Json::fromString("1")); },
		[](Json &one) { one.set("target", Json::fromString("1")); },
		[](Json &one) { Json paths = Json::makeArray(); paths.push(Json::fromString("/data/../user")); one.set("paths", paths); },
		[](Json &one) { Json paths = Json::makeArray(); paths.push(Json::fromInt(1)); one.set("paths", paths); },
		[](Json &one) { one = Json::fromInt(1); },
	};
	for(const auto &change : hostile)
	{
		CHECK(readActivity(with(change), kMe, &read) == ActivityRead::Good);
		CHECK(read.jobs.empty());
		CHECK_EQ(read.more, int64_t(1));
	}
	CHECK_EQ(activityOf("3f9a1c07.json"), kMe);
	for(const char *name : { "3F9A1C07.json", "3f9a1c07.json.new", "3f9a1c0.json", "../a1c07.json", "3f9a1c07", "" })
		CHECK(activityOf(name).empty());
}

// What every device can read names nobody: an account's folder, or a user's of the console.
ORBISLINK_TEST(nobody_is_named)
{
	ActivityJob one = job(1, "sending");
	const auto kept = [&one](const std::string &title, const std::string &path) {
		one.title = title;
		one.paths = { path, "/data/homebrew/PPSA00000-app" };
		forgetNames(&one);
		return std::string(one.title.empty() ? "" : "title ") + (one.paths.size() == 2 ? "path" : "");
	};
	for(const char *path : { "/data/SAVEDATA/0123456789abcdef/CUSA00000", "/data/SAVEDATA/0123456789abcdef", "/user/home/1000ab0c/game.pkg",
			"/user/home/20240101/game.pkg", "/mnt/usb0/PS4/SAVEDATA/0011223344556677.zip",
			"/data/orbislink/staging/3f9a1c07/0123456789abcdef/8899aabbccddeeff", "/data/orbislink/staging/3f9a1c07/0123456789abcdef/a/1000ab0c" })
		CHECK_EQ(kept("Jogo de Exemplo", path), std::string("title "));
	for(const char *title : { "1000ab0c", "0011223344556677", "0011223344556677.zip", "1000ab0c.pkg", "0011223344556677.tar.gz",
			"0011223344556677 (1).zip", "1000ab0c (1).zip", "8899aabbccddeeff_save.zip", "Save 8899aabbccddeeff", "save-8899AABBCCDDEEFF.tar.gz" })
		CHECK_EQ(kept(title, "/data/pkg/a.pkg"), std::string("path"));
	// A date is nobody, nor is where this app puts what is on its way.
	for(const char *path : { "/mnt/usb0/20240101/Jogo de Exemplo", "/data/orbislink/staging/3f9a1c07/0123456789abcdef/PPSA00000-app",
			"/data/orbislink/staging/3f9a1c07/0123456789abcdef" })
		CHECK_EQ(kept("Jogo de Exemplo", path), std::string("title path"));
	for(const char *title : { "20240101", "12345678 Game", "00112233445566778 Game", "0011223344556677x" })
		CHECK_EQ(kept(title, "/data/pkg/a.pkg"), std::string("title path"));
}

ORBISLINK_TEST(the_same_game_or_place_is_touched)
{
	ActivityJob its = job(1, "sending");
	its.paths = { "/data/homebrew/PPSA00000" };
	CHECK(activityTouches(its, "CUSA00000", {}));
	CHECK(!activityTouches(its, "CUSA00001", {}));
	CHECK(activityTouches(its, "", { "/data/homebrew/PPSA00000" }));
	CHECK(activityTouches(its, "", { "/data/homebrew/PPSA00000/eboot.bin" }));
	CHECK(activityTouches(its, "", { "/data/homebrew" }));
	CHECK(!activityTouches(its, "", { "/data/homebrew/PPSA000001" }));
	its.titleId.clear();
	CHECK(!activityTouches(its, "", {}));
}

ORBISLINK_TEST(no_news_only_after_two_readings_and_40_seconds)
{
	ActivityNews news;
	Activity its = mine();
	CHECK(!news.silent(kMe));
	news.read(its, 1000);
	news.read(its, 60000);
	CHECK(!news.silent(kMe)); // one reading alone: this app itself may have been asleep
	++its.count;
	news.read(its, 61000);
	news.read(its, 66000);
	news.read(its, 71000);
	news.read(its, 100999);
	CHECK(!news.silent(kMe)); // and it stays so while nothing can be read
	news.read(its, 101000);
	CHECK(news.silent(kMe));
	++its.count;
	news.read(its, 102000);
	CHECK(!news.silent(kMe));
	news.read(its, 107000);
	news.read(its, 150000);
	CHECK(news.silent(kMe));
	its.run = "00000001"; // opened again, and it counts from the start
	its.count = 1;
	news.read(its, 155000);
	CHECK(!news.silent(kMe));
}

TEST_MAIN()
