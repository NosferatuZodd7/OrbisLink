// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Two apps at work on one console, each telling the other through its own file there: what one does is seen by the
// other, a game that one is sending is not begun by the other, and a console that does not answer holds nobody.
#include "test_support.h"
#include "fake_ftp_server.h"

#include "orbislink/common/util.h"
#include "orbislink/library/activity_keeper.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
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

	pc.keeper->end("0123456789abcdef", "done");
	pc.keeper->end("0123456789abcdef", "done"); // once
	CHECK(until([&]() { return tv.keeper->done("0123456789abcdef"); }));
	CHECK(!tv.keeper->done("fedcba9876543210"));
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
	CHECK(pc.keeper->askAgainMs() != tv.keeper->askAgainMs());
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
