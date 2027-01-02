// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Two apps at work on one console, each telling the other through its own file there: what one does is seen by the
// other, a game that one is sending is not begun by the other, and a console that does not answer holds nobody.
#include "test_support.h"
#include "fake_ftp_server.h"

#include "orbislink/common/util.h"
#include "orbislink/library/activity_keeper.h"
#include "orbislink/queue/queue_activity.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

using namespace orbislink;
using namespace orbislink::library;

namespace {

const std::string kFolder = kActivityFolder;

ActivityJob job(const std::string &id, const std::string &state, const std::string &titleId)
{
	ActivityJob one;
	one.id = id;
	one.op = "install_pkg";
	one.from = "pc";
	one.state = state;
	one.title = "Jogo de Exemplo";
	one.titleId = titleId;
	one.percent = 10;
	return one;
}

// One app, with the jobs the test gives it.
struct App
{
	App(const std::string &id, uint16_t port, std::vector<ActivityJob> had = {})
		: me(id), jobs(std::move(had))
	{
		ActivityKeeper::Setup setup;
		setup.ftp.host = "127.0.0.1";
		setup.ftp.port = port;
		setup.ftp.connectTimeoutSeconds = 1;
		setup.me = id;
		setup.draft = (std::filesystem::temp_directory_path() / ("orbislink-test-activity-" + id + ".json")).u8string();
		setup.mine = [this]() {
			std::lock_guard<std::mutex> lock(mutex);
			Activity mine;
			mine.jobs = jobs;
			return mine;
		};
		setup.changed = [this]() { ++news; };
		setup.tickMs = 20;
		setup.writeMs = 200;
		setup.readMs = setup.readOthersMs = 100;
		setup.beginMs = 300;
		setup.silentMs = 2000;
		keeper = std::make_unique<ActivityKeeper>(setup);
		keeper->start();
	}
	void now(std::vector<ActivityJob> has)
	{
		std::lock_guard<std::mutex> lock(mutex);
		jobs = std::move(has);
	}
	std::string path() const { return kFolder + "/" + me + ".json"; }

	std::string me;
	std::mutex mutex;
	std::vector<ActivityJob> jobs;
	std::atomic<int> news { 0 };
	std::unique_ptr<ActivityKeeper> keeper;
};

bool until(const std::function<bool()> &holds, int seconds = 10)
{
	for(const int64_t end = monotonicMillis() + seconds * 1000; monotonicMillis() < end; std::this_thread::sleep_for(std::chrono::milliseconds(10)))
		if(holds())
			return true;
	return holds();
}

} // namespace

ORBISLINK_TEST(what_one_app_does_is_seen_by_the_other_until_it_ends)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder("/data");
	App pc("11111111", console.port()), tv("22222222", console.port());
	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	// Looking writes nothing, not even the folder.
	CHECK(!console.hasFolder(kFolder));

	pc.now({ job("0123456789abcdef", "sending", "CUSA00000") });
	CHECK(until([&]() { return tv.keeper->others().size() == 1; }));
	CHECK(tv.news > 0);
	const std::vector<ActivityKeeper::Other> others = tv.keeper->others();
	CHECK_EQ(others.at(0).activity.by, std::string("11111111"));
	CHECK(!others.at(0).silent);
	CHECK_EQ(others.at(0).activity.jobs.at(0).title, std::string("Jogo de Exemplo"));
	CHECK(!tv.keeper->unsure());
	CHECK(pc.keeper->others().empty()); // its own file is not another's
	CHECK(!console.hasFile(tv.path()));

	// It goes on giving news while the job runs, and says when there is none left.
	const std::string before = console.file(pc.path());
	CHECK(until([&]() { return console.file(pc.path()) != before; }));
	pc.now({});
	CHECK(until([&]() { return tv.keeper->others().size() == 1 && tv.keeper->others()[0].activity.jobs.empty(); }));
	// Nothing of its own on the way is left there.
	CHECK_EQ(console.under(kFolder).size(), size_t(1));
}

ORBISLINK_TEST(a_game_another_device_is_sending_waits_and_any_other_goes)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder("/data");
	App tv("22222222", console.port(), { job("0123456789abcdef", "sending", "CUSA00000") });
	CHECK(until([&]() { return console.hasFile(tv.path()); }));
	App pc("11111111", console.port(), { job("fedcba9876543210", "waiting", "CUSA00000") });

	ActivityJob whose;
	CHECK(!pc.keeper->mayBegin("fedcba9876543210", "CUSA00000", {}, &whose));
	CHECK_EQ(whose.id, std::string("0123456789abcdef"));
	// It did not say that it had begun.
	CHECK(until([&]() { return console.file(pc.path()).find("\"waiting\"") != std::string::npos; }));
	CHECK(pc.keeper->mayBegin("aaaaaaaaaaaaaaaa", "CUSA00001", { "/data/pkg/outro.pkg" }, &whose));

	tv.now({ job("0123456789abcdef", "waiting", "CUSA00000") }); // one that only waits is in nobody's way
	CHECK(until([&]() { return pc.keeper->mayBegin("fedcba9876543210", "CUSA00000", {}, &whose); }));
	CHECK(console.file(pc.path()).find("\"sending\"") != std::string::npos);
}

ORBISLINK_TEST(work_besides_the_queue_is_told_while_it_lasts)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder("/data");
	App pc("11111111", console.port()), tv("22222222", console.port());
	CHECK(!tv.keeper->unsure());
	ActivityJob whose, app = job("0123456789abcdef", "removing", "PPSA00000");
	app.op = "store_app_remove";
	app.paths = { "/data/homebrew/PPSA00000", "/data/a", "/data/b" };
	CHECK(pc.keeper->begin(app, &whose));
	// The same app, or a place inside what it is at; another app goes.
	CHECK(!tv.keeper->begin(job("fedcba9876543210", "sending", "PPSA00000"), &whose));
	CHECK_EQ(whose.op, std::string("store_app_remove"));
	CHECK_EQ(whose.state, std::string("removing"));
	CHECK(!tv.keeper->mayBegin("fedcba9876543210", "", { "/data/homebrew/PPSA00000/eboot.bin" }, &whose));
	CHECK(tv.keeper->begin(job("fedcba9876543210", "sending", "PPSA00001"), &whose));
	CHECK(tv.keeper->unsure()); // three places, and the file takes two

	pc.keeper->end("0123456789abcdef", "done");
	pc.keeper->end("0123456789abcdef", "done"); // once
	CHECK(until([&]() { return tv.keeper->others().at(0).activity.history.size() == 1; }));
	CHECK(!tv.keeper->installed("0123456789abcdef")); // taken off, and not put there
	tv.keeper->end("fedcba9876543210", "done");
	CHECK(until([&]() { return pc.keeper->installed("fedcba9876543210").has_value(); }));
	CHECK(!pc.keeper->installed("aaaaaaaaaaaaaaaa"));
	CHECK(tv.keeper->begin(job("aaaaaaaaaaaaaaaa", "sending", "PPSA00000"), &whose));
}

ORBISLINK_TEST(of_two_that_begin_in_the_same_second_both_never_go)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder("/data");
	const std::string a = "0123456789abcdef", b = "fedcba9876543210";
	App pc("11111111", console.port(), { job(a, "waiting", "CUSA00000") }), tv("22222222", console.port(), { job(b, "waiting", "CUSA00000") });
	CHECK(until([&]() { return console.hasFile(pc.path()) && console.hasFile(tv.path()); }));
	for(int round = 0; round < 15; ++round)
	{
		bool pcGoes = false, tvGoes = false;
		// Whoever goes says that it is under way from then on, as the queue does.
		std::thread other([&]() {
			ActivityJob whose;
			tvGoes = tv.keeper->mayBegin(b, "CUSA00000", {}, &whose);
			if(tvGoes)
				tv.now({ job(b, "sending", "CUSA00000") });
		});
		ActivityJob whose;
		pcGoes = pc.keeper->mayBegin(a, "CUSA00000", {}, &whose);
		if(pcGoes)
			pc.now({ job(a, "sending", "CUSA00000") });
		other.join();
		CHECK(!(pcGoes && tvGoes));
		pc.now({ job(a, "waiting", "CUSA00000") });
		tv.now({ job(b, "waiting", "CUSA00000") });
		CHECK(until([&]() {
			return console.file(pc.path()).find("\"sending\"") == std::string::npos && console.file(tv.path()).find("\"sending\"") == std::string::npos;
		}));
	}
	std::set<int> waits;
	for(int i = 0; i < 20; ++i)
		waits.insert(ActivityKeeper::askAgainMs());
	CHECK(waits.size() > 5 && *waits.begin() >= 3000 && *waits.rbegin() < 15000);
}

// What the queue does once the other is done: taken off, patched or copied is not installed, and what was installed may be only an update.
ORBISLINK_TEST(what_another_device_ended_holds_the_same_game_only_when_it_was_an_install)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder("/data");
	App pc("11111111", console.port()), tv("22222222", console.port());
	QueueTask game;
	game.titleId = "CUSA00000";
	game.category = PkgCategory::Game;
	game.totalBytes = 5000;
	QueueTask update = game;
	update.category = PkgCategory::Patch;
	QueueTask copy = game; // to the console's disk, and nothing more
	copy.mode = TransferMode::FtpUpload;
	const auto asks = askOthers(std::shared_ptr<ActivityKeeper>(pc.keeper.get(), [](ActivityKeeper *) {}));
	struct Case
	{
		const char *op;
		int64_t bytes;
		bool holds, putThere;
	};
	int number = 0;
	for(const Case &one : { Case { "uninstall", 5000, false, false }, Case { "copy_to_console", 5000, false, false },
			Case { "install_pkg", 5000, true, true }, Case { "install_on_console", 700, true, false }, Case { "install_pkg", -1, true, false } })
	{
		ActivityJob its = job("012345678900000" + std::to_string(number), "sending", "CUSA00000");
		game.id = "aaaaaaaaaaaaaaa" + std::to_string(number);
		update.id = "bbbbbbbbbbbbbbb" + std::to_string(number);
		copy.id = "ccccccccccccccc" + std::to_string(number++);
		its.op = one.op;
		its.bytes = one.bytes;
		ActivityJob whose;
		CHECK(tv.keeper->begin(its, &whose));
		const HeldByOther held = asks(game);
		CHECK(held.againMs >= 3000 && held.againMs < 15000 && !held.putThere && held.why.find("Another PC") == 0);
		CHECK(asks(update).againMs > 0 && asks(copy).againMs > 0);
		tv.keeper->end(its.id, "done");
		CHECK(until([&]() { return asks(update).againMs == 0; }));
		const HeldByOther since = asks(game);
		CHECK_EQ(since.againMs, one.holds ? 60 * 1000 : 0);
		CHECK_EQ(since.putThere, one.putThere);
		CHECK_EQ(since.untilSaid, one.holds);
		CHECK_EQ(asks(copy).againMs, 0);
		CHECK_EQ(since.why.find("If the game itself is not there") != std::string::npos, one.holds && !one.putThere);
	}
	// Still so once the other no longer says it.
	const HeldByOther before = asks(game);
	for(int i = 0; i < 6; ++i)
	{
		ActivityJob whose;
		const std::string id = "ccccccccccccccc" + std::to_string(i);
		CHECK(tv.keeper->begin(job(id, "sending", "CUSA00009"), &whose));
		tv.keeper->end(id, "done");
	}
	CHECK(until([&]() { return !pc.keeper->installed("0123456789000004"); }));
	CHECK(asks(game).againMs == 60 * 1000 && asks(game).why == before.why);
}

// A console that is not the one in use, and one whose FTP is known to be off, are left alone until there is something to do there.
ORBISLINK_TEST(a_console_nobody_uses_is_not_asked)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder("/data");
	App tv("22222222", console.port(), { job("0123456789abcdef", "sending", "CUSA00000") }), pc("11111111", console.port());
	CHECK(until([&]() { return pc.keeper->others().size() == 1; }));
	tv.keeper->stop();
	pc.keeper->watch(false);
	CHECK(until([&]() { return pc.keeper->others().empty(); })); // what was there is not known any more
	const auto asked = [&console]() {
		const int before = console.count("LIST") + console.count("MLSD");
		std::this_thread::sleep_for(std::chrono::milliseconds(500));
		return console.count("LIST") + console.count("MLSD") - before;
	};
	CHECK_EQ(asked(), 0);
	// Work there is told, and the others looked at, until it ends; the last thing said is that it did.
	pc.now({ job("fedcba9876543210", "sending", "CUSA00001") });
	CHECK(until([&]() { return console.hasFile(pc.path()) && pc.keeper->others().size() == 1; }));
	pc.now({});
	CHECK(until([&]() { return console.file(pc.path()).find("fedcba9876543210") == std::string::npos; }));
	CHECK_EQ(asked(), 0);
	pc.keeper->watch(true);
	CHECK(until([&]() { return pc.keeper->others().size() == 1; }));

	App other("33333333", console.port());
	other.keeper->setReachable(false);
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	pc.keeper->stop();
	CHECK_EQ(asked() > 0, !other.keeper->others().empty()); // once it knows of somebody there, it goes on looking
}

// Of what ended before there is no file, unless one is there.
ORBISLINK_TEST(only_a_job_makes_a_file)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder("/data");
	App pc("11111111", console.port());
	pc.keeper->setMine([]() {
		Activity ended;
		ended.history = { job("0123456789abcdef", "done", "CUSA00000") };
		return ended;
	});
	std::this_thread::sleep_for(std::chrono::milliseconds(500));
	CHECK(!console.hasFolder(kFolder));
}

ORBISLINK_TEST(a_file_left_by_a_run_that_was_cut_is_put_right)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder(kFolder);
	Activity left;
	left.by = "11111111";
	left.run = "00000000";
	left.jobs = { job("0123456789abcdef", "sending", "CUSA00000") };
	console.putFile(kFolder + "/11111111.json", writeActivity(left));
	App pc("11111111", console.port());
	CHECK(until([&]() { return console.file(pc.path()).find("\"jobs\":[]") != std::string::npos; }));
}

ORBISLINK_TEST(a_file_that_is_no_use_is_said_and_does_not_hide_the_others)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder(kFolder);
	console.putFile(kFolder + "/33333333.json", "{\"format\":1,");
	console.putFile(kFolder + "/../33333333.json", "x");
	console.putFile(kFolder + "/nota.txt", "x");
	App tv("22222222", console.port(), { job("0123456789abcdef", "sending", "CUSA00000") }), pc("11111111", console.port());
	CHECK(until([&]() { return pc.keeper->unsure() && pc.keeper->others().size() == 1; }));
	CHECK_EQ(pc.keeper->others().at(0).activity.by, std::string("22222222"));
}

ORBISLINK_TEST(a_console_that_does_not_answer_holds_nobody)
{
	uint16_t port = 0;
	{
		test::FakeFtpServer console;
		CHECK(console.start());
		port = console.port();
	}
	App pc("11111111", port, { job("0123456789abcdef", "waiting", "CUSA00000") });
	ActivityJob whose;
	const int64_t from = monotonicMillis();
	CHECK(pc.keeper->mayBegin("0123456789abcdef", "CUSA00000", {}, &whose));
	CHECK(monotonicMillis() - from < 8000);
	pc.keeper->stop();
	CHECK(pc.keeper->others().empty() && !pc.keeper->unsure());
}

// Its FTP off, the other can say nothing more: it does not hold a game for ever. One that is there and says nothing may be busy with it.
ORBISLINK_TEST(a_device_goes_silent_also_when_the_console_s_ftp_is_off)
{
	for(const bool off : { true, false })
	{
		test::FakeFtpServer console;
		CHECK(console.start());
		console.makeFolder("/data");
		App tv("22222222", console.port(), { job("0123456789abcdef", "sending", "CUSA00000") }), pc("11111111", console.port());
		CHECK(until([&]() { return pc.keeper->others().size() == 1; }));
		tv.keeper->stop();
		if(off)
			console.stop();
		else
		{
			test::FakeFtpServer::Faults faults;
			faults.instead = [](const std::string &) { return std::string("421 too many connections"); };
			console.setFaults(faults);
		}
		ActivityJob whose;
		CHECK(!pc.keeper->mayBegin("fedcba9876543210", "CUSA00000", {}, &whose));
		const int news = pc.news;
		CHECK_EQ(until([&]() { return pc.keeper->mayBegin("fedcba9876543210", "CUSA00000", {}, &whose); }, off ? 10 : 4), off);
		if(off)
			CHECK(until([&]() { return pc.news > news; }, 2)); // and the window is told
	}
}

ORBISLINK_TEST(a_keeper_told_twice_to_stop_at_the_same_time_ends_once)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	for(int turn = 0; turn < 30; ++turn)
	{
		App pc("11111111", console.port());
		std::vector<std::future<void>> ends;
		for(int i = 0; i < 4; ++i)
			ends.push_back(std::async(std::launch::async, [keeper = pc.keeper.get()]() { keeper->stop(); }));
		for(std::future<void> &end : ends)
			end.get(); // what it threw, if it did
	}
}

TEST_MAIN()
