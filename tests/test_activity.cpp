// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What another app is doing on a console, as its file there tells it
// (library/activity.h): the limits, what is not believed, and its silence.
#include "orbislink/common/json.h"
#include "orbislink/common/util.h"
#include "orbislink/library/activity.h"
#include "test_support.h"

#include <functional>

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

ORBISLINK_TEST(a_job_that_makes_no_sense_is_left_out_and_counted)
{
	Activity read;
	CHECK(readActivity(with([](Json &) {}), kMe, &read) == ActivityRead::Good);
	CHECK_EQ(read.jobs.size(), size_t(1));
	const std::function<void(Json &)> hostile[] = {
		[](Json &one) { one.set("title", Json::fromString("gpj.\xE2\x80\xAE" "exe")); }, // turned around on screen
		[](Json &one) { one.set("title", Json::fromString("a\nb")); },
		[](Json &one) { one.set("title", Json::fromString(std::string(121, 'a'))); },
		[](Json &one) { one.set("titleId", Json::fromString("../../../")); },
		[](Json &one) { one.set("op", Json::fromString("format_disk")); },
		[](Json &one) { one.set("state", Json::fromString("done")); }, // ended, among those that are not
		[](Json &one) { one.set("percent", Json::fromInt(int64_t(1) << 40)); },
		[](Json &one) { one.set("bytes", Json::fromInt(INT64_MAX)); },
		[](Json &one) { one.set("why", Json::fromString("The console said no")); },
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
	CHECK(!news.silent(kMe, 0));
	news.read(its, 1000);
	news.read(its, 6000);
	CHECK(!news.silent(kMe, 60000)); // one reading alone: this app itself may have been asleep
	news.read(its, 11000);
	CHECK(!news.silent(kMe, 40999));
	CHECK(news.silent(kMe, 41000));
	++its.count;
	news.read(its, 42000);
	CHECK(!news.silent(kMe, 100000));
	news.read(its, 47000);
	news.read(its, 90000);
	CHECK(news.silent(kMe, 90000));
	its.run = "00000001"; // opened again, and it counts from the start
	its.count = 1;
	news.read(its, 95000);
	CHECK(!news.silent(kMe, 95000));
}

TEST_MAIN()
