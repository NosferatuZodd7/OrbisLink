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
#include <fstream>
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
	App(const std::string &id, uint16_t port, std::vector<ActivityJob> had = {}, std::shared_ptr<ActivityKeeper::Besides> besides = nullptr)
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
		setup.besides = std::move(besides);
		setup.tickMs = 20;
		setup.writeMs = 200;
		setup.readMs = setup.readOthersMs = 100;
		setup.beginMs = 300;
		setup.silentMs = 2000;
		setup.giveUpMs = 1500;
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
	CHECK(!tv.keeper->installed("0123456789abcdef", "PPSA00000", {})); // taken off, and not put there
	tv.keeper->end("fedcba9876543210", "done");
	CHECK(until([&]() { return pc.keeper->installed("fedcba9876543210", "PPSA00001", {}).has_value(); }));
	CHECK(!pc.keeper->installed("aaaaaaaaaaaaaaaa", "PPSA00000", {}));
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
	// The queue keeps the answer until the person says: asked about again, they tried again, and it goes.
	CHECK_EQ(asks(game).againMs, 0);
}

// A package that is sent and then installed is two jobs, and the console may go on with an install by itself.
ORBISLINK_TEST(what_another_device_sent_and_did_not_see_installed_is_asked_about)
{
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder("/data");
	App pc("11111111", console.port()), tv("22222222", console.port());
	const auto asks = askOthers(std::shared_ptr<ActivityKeeper>(pc.keeper.get(), [](ActivityKeeper *) {}));
	QueueTask game;
	game.titleId = "CUSA00000";
	game.category = PkgCategory::Game;
	game.totalBytes = 5000;
	ActivityJob whose;
	const auto over = [&](const std::string &id) { return until([&]() { return pc.keeper->ended().count(id) > 0; }); };
	// One of the same game that was over before does not count.
	ActivityJob old = job("0123456789000009", "installing", "CUSA00000");
	old.bytes = 5000;
	CHECK(tv.keeper->begin(old, &whose));
	tv.keeper->end(old.id, "done");
	CHECK(over(old.id));
	for(const std::string &then : { "done", "waiting", "none" })
	{
		const std::string number = then.substr(0, 1) == "d" ? "1" : then.substr(0, 1) == "w" ? "2" : "3";
		game.id = "aaaaaaaaaaaaaaa" + number;
		ActivityJob upload = job("012345678900001" + number, "sending", "CUSA00000"), install = upload;
		upload.bytes = install.bytes = 5000;
		install.id = "012345678900002" + number;
		install.op = "install_on_console";
		install.state = then == "waiting" ? "waiting" : "installing";
		CHECK(tv.keeper->begin(upload, &whose));
		CHECK(asks(game).againMs > 0);
		if(then != "none")
			CHECK(tv.keeper->begin(install, &whose));
		if(then == "done")
			tv.keeper->end(install.id, "done");
		tv.keeper->end(upload.id, "unconfirmed");
		CHECK(over(upload.id));
		HeldByOther since = asks(game);
		if(then == "waiting")
		{
			CHECK(!since.untilSaid && since.againMs < 15000 && since.why.find("Another PC is working") == 0);
			tv.keeper->end(install.id, "done");
			CHECK(over(install.id));
			since = asks(game);
		}
		CHECK_EQ(since.againMs, 60 * 1000);
		CHECK(since.untilSaid);
		CHECK_EQ(since.putThere, then != "none");
		CHECK_EQ(since.why.find("does not know whether") != std::string::npos, then == "none");
	}
	// Given to the console by the TV, which is not told of its end: the same as one that does not know.
	game.id = "aaaaaaaaaaaaaaa5";
	for(const bool another : { false, true }) // and with one more of the same game handed over
	{
		game.id = another ? "aaaaaaaaaaaaaaa6" : "aaaaaaaaaaaaaaa5";
		ActivityJob store = job(another ? "0123456789000016" : "0123456789000015", "sending", "CUSA00000"), more = job("0123456789000017", "handed", "CUSA00000");
		store.op = more.op = "store_pkg"; // as the TV says it
		tv.now({ store });
		CHECK(until([&]() { return asks(game).againMs > 0; }));
		store.state = "handed";
		tv.now(another ? std::vector { store, more } : std::vector { store });
		CHECK(until([&]() { return asks(game).untilSaid; }));
		tv.now({});
	}
	// Sent, its install still to go, and then that device is switched off: nobody waits for it for ever.
	game.id = "aaaaaaaaaaaaaaa4";
	ActivityJob upload = job("0123456789000014", "sending", "CUSA00000");
	CHECK(tv.keeper->begin(upload, &whose));
	CHECK(asks(game).againMs > 0);
	tv.now({ job("0123456789000024", "waiting", "CUSA00000") });
	tv.keeper->end(upload.id, "unconfirmed");
	CHECK(over(upload.id));
	CHECK(!asks(game).untilSaid);
	tv.keeper->stop();
	CHECK(until([&]() { return asks(game).untilSaid; }));
}

// The last reading failed while the job ran, or this app's settings were saved meanwhile: what became of the job is said all the same.
ORBISLINK_TEST(the_end_of_a_job_is_always_said)
{
	for(const bool watched : { true, false })
	{
		test::FakeFtpServer console;
		CHECK(console.start());
		console.makeFolder("/data");
		App pc("11111111", console.port());
		pc.keeper->watch(watched);
		pc.now({ job("fedcba9876543210", "sending", "CUSA00001") });
		CHECK(until([&]() { return console.file(pc.path()).find("sending") != std::string::npos; }));
		test::FakeFtpServer::Faults busy;
		busy.instead = [](const std::string &line) { return line.rfind("USER", 0) == 0 ? std::string() : std::string("close"); };
		console.setFaults(busy);
		std::this_thread::sleep_for(std::chrono::milliseconds(400));
		if(!watched)
			pc.keeper->setReachable(false); // the last check found it busy, and there is no other after the last job
		pc.now({});
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
		console.setFaults({});
		CHECK(until([&]() { return console.file(pc.path()).find("fedcba9876543210") == std::string::npos; }));
	}
	test::FakeFtpServer console;
	CHECK(console.start());
	console.makeFolder("/data");
	auto before = std::make_unique<App>("11111111", console.port());
	const ActivityJob store = job("fedcba9876543210", "installing", "CUSA00001");
	ActivityJob whose;
	CHECK(before->keeper->begin(store, &whose));
	before->keeper->stop();
	App after("11111111", console.port(), { job("0123456789abcdef", "sending", "CUSA00002") }, before->keeper->besides());
	CHECK(until([&]() { return console.file(after.path()).find("CUSA00002") != std::string::npos; }));
	CHECK(console.file(after.path()).find("CUSA00001") != std::string::npos);
	before->keeper->end(store.id, "done"); // told to the one it began with
	CHECK(until([&]() {
		Activity said;
		return readActivity(console.file(after.path()), "11111111", &said) == ActivityRead::Good && said.history.size() == 1 && said.jobs.size() == 1;
	}));
}

// An FTP server that takes one connection at a time: what is said there leaves it to the files, and is said all the same.
ORBISLINK_TEST(a_server_that_takes_one_connection_is_shared)
{
	const auto run = [](const std::string &refusal) {
		test::FakeFtpServer console;
		console.most = 1;
		console.tooMany = refusal;
		CHECK(console.start());
		console.makeFolder("/data");
		const std::string number = refusal.empty() ? "0" : refusal.substr(0, 1);
		FtpClient::Config config;
		config.host = "127.0.0.1";
		config.port = console.port();
		FtpClient ftp(config);
		ActivityKeeper::Setup setup;
		setup.ftp = config;
		setup.me = "1111111" + number;
		setup.draft = (std::filesystem::temp_directory_path() / ("orbislink-test-activity-one-" + number + ".json")).u8string();
		const auto its = std::make_shared<std::weak_ptr<InstallQueue>>();
		setup.mine = [its]() {
			const std::shared_ptr<InstallQueue> queue = its->lock();
			return queue ? activityOfQueue(queue->tasks(), queue->history(100), queue->paused()) : Activity();
		};
		setup.tickMs = 50;
		setup.readMs = setup.readOthersMs = 1000;
		const auto keeper = std::make_shared<ActivityKeeper>(setup);
		InstallQueue::Dependencies deps;
		deps.ftp = &ftp;
		deps.mayBegin = askOthers(keeper);
		const auto queue = std::make_shared<InstallQueue>(deps, Settings());
		*its = queue;
		keeper->start();
		const std::string file = (std::filesystem::temp_directory_path() / ("orbislink-test-one-" + number + ".bin")).u8string();
		std::ofstream(std::filesystem::u8path(file), std::ios::binary) << std::string(300000, 'x');
		for(int i = 0; i < 3; ++i)
			queue->enqueue({ file }, TransferMode::FtpUpload, nullptr, nullptr, [&](QueueTask &task) {
				task.titleId = "PPSA0000" + std::to_string(i); // each asked about
				task.remoteDirectory = "/data/" + std::to_string(i);
			});
		std::this_thread::sleep_for(std::chrono::milliseconds(1500)); // the keeper was there before
		queue->start();
		CHECK(until([&]() {
			if(queue->waitingForService())
				queue->resume(true); // as the app does once it answers
			return queue->tasks().empty();
		}, 40));
		if(refusal.empty())
			queue->stop(); // as the app does with a console that is not in use: its connection does not stay there
		for(const QueueTask &task : queue->history())
			CHECK_EQ(task.message + taskStateLabel(task.state), "Sent to the console: " + task.remotePath + taskStateLabel(TaskState::Completed));
		Activity said;
		CHECK(until([&]() {
			return readActivity(console.file(std::string(kActivityFolder) + "/" + setup.me + ".json"), setup.me, &said) == ActivityRead::Good
				&& said.jobs.empty() && said.history.size() == 3;
		}, 20));
		queue->stop();
		keeper->stop();
		std::filesystem::remove(std::filesystem::u8path(file));
	};
	run("421 Too many connections");
	run("530 Too many users");
	run(""); // it hangs up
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

	// Switched off before it was told how the last job ended: it is tried again for a while, and not for ever.
	pc.now({ job("fedcba9876543211", "sending", "CUSA00001") });
	CHECK(until([&]() { return console.file(pc.path()).find("fedcba9876543211") != std::string::npos; }));
	pc.keeper->watch(false);
	std::atomic<int> knocks { 0 };
	test::FakeFtpServer::Faults gone;
	gone.instead = [&knocks](const std::string &) { ++knocks; return std::string("close"); };
	console.setFaults(gone);
	pc.now({});
	std::this_thread::sleep_for(std::chrono::milliseconds(2500)); // giveUpMs, and more
	const int tried = knocks;
	CHECK(tried > 3);
	std::this_thread::sleep_for(std::chrono::milliseconds(600));
	CHECK_EQ(knocks.load(), tried);
	console.setFaults({});
	pc.keeper->watch(true); // chosen again: told then
	CHECK(until([&]() { return console.file(pc.path()).find("fedcba9876543211") == std::string::npos; }));

	App other("33333333", console.port());
	other.keeper->setReachable(false);
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	pc.keeper->stop();
	// Once it knows of somebody there, it goes on looking; the one there may end while it is counted.
	CHECK(until([&]() { return (asked() > 0) == !other.keeper->others().empty(); }));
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
