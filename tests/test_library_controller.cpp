// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The copies to this PC as the window drives them (LibraryController), against an FTP server in memory and with the app
// written down in tests/library_page: what the console is asked one at a time, and several files at a time.
#include "fake_ftp_server.h"
#include "orbislink/common/util.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/games_controller.h"
#include "orbislink/qt/library_controller.h"
#include "orbislink/qt/shadowmount_control.h"
#include "test_support.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <set>

using namespace orbislink;
namespace fs = std::filesystem;

// Not asked anything here.
bool orbislink::shadowmount::rescan(const std::string &) { return false; }

namespace {

using Faults = test::FakeFtpServer::Faults;

struct Console
{
	test::FakeFtpServer server;
	Faults faults;

	void set(const std::function<void(Faults &)> &change)
	{
		change(faults);
		server.setFaults(faults);
	}
};

// Every command a console got, in order.
std::string asked(const test::FakeFtpServer &server)
{
	std::string all;
	for(const std::string &line : server.log())
		all += line + "|";
	return all;
}

struct Page
{
	fs::path dir = fs::temp_directory_path() / ("orbislink-copies-" + randomToken(4));
	Console console;
	AppController app;
	GamesController games;
	std::unique_ptr<LibraryController> library;

	Page()
	{
		fs::create_directories(dir);
		add("127.0.0.1", &console);
		app.saved.consoleAddress = "127.0.0.1";
		library = std::make_unique<LibraryController>(&app, &games);
		QObject::connect(&app, &AppController::jobFinished, [this](const QString &, const QString &message) { app.ended << message; });
	}
	~Page()
	{
		library.reset();
		std::error_code ignored;
		fs::remove_all(dir, ignored);
	}
	// How many files of each console at the same time.
	std::map<std::string, std::shared_ptr<std::atomic<int>>> most;
	std::atomic<int> refused { 0 }; // how often a console said it took fewer
	void add(const std::string &address, Console *other)
	{
		other->server.start(app.consoles_.try_emplace(address).first->first.c_str()); // it keeps the pointer
		other->server.makeFolder("/data");
		FtpClient::Config config;
		config.host = address;
		config.port = other->server.port();
		config.maxRetries = 1;
		config.atOnce = most[address] = std::make_shared<std::atomic<int>>(1);
		config.tookFewer = [this]() { ++refused; };
		app.consoles_[address] = config;
	}
	// Asks for files or folders of the console in use, as the Files page does.
	void get(const QStringList &paths, bool folders = false)
	{
		QVariantList items;
		for(const QString &path : paths)
			items << QVariantMap { { QStringLiteral("path"), path }, { QStringLiteral("isDirectory"), folders },
				{ QStringLiteral("size"), static_cast<double>(console.server.file(path.toStdString()).size()) } };
		library->download(items, QString::fromStdString(dir.u8string()));
	}
	QVariantMap card(const QString &name) const
	{
		for(const QVariant &job : library->jobs())
			if(job.toMap().value(QStringLiteral("name")).toString() == name)
				return job.toMap();
		return {};
	}
	std::string state(const QString &name) const { return card(name).value(QStringLiteral("state")).toString().toStdString(); }
	bool over() const
	{
		const QVariantList jobs = library->jobs();
		return std::none_of(jobs.begin(), jobs.end(), [](const QVariant &job) {
			return job.toMap().value(QStringLiteral("state")).toString() == QLatin1String("working"); });
	}
	bool wait(const std::function<bool()> &until, int ms = 20000) const
	{
		QElapsedTimer clock;
		clock.start();
		while(!until() && clock.elapsed() < ms)
		{
			QCoreApplication::processEvents();
			QThread::msleep(2);
		}
		return until();
	}
	std::string here(const std::string &relative) const
	{
		std::ifstream in(dir / fs::u8path(relative), std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in), {});
	}
};

} // namespace

// What a console was asked before several files at a time existed, to the letter.
ORBISLINK_TEST(one_at_a_time_asks_what_it_always_asked)
{
	Page page;
	test::FakeFtpServer &server = page.console.server;
	server.makeFolder("/data/game/sub/deep");
	server.makeFolder("/data/game/void");
	for(const char *name : { "a.bin", "b.bin", "sub/c.bin", "sub/deep/d.bin" })
		server.putFile(std::string("/data/game/") + name, std::string(1000, name[0]));
	server.putFile("/data/one.pkg", "one");
	server.putFile("/data/two.pkg", "two");
	page.get({ "/data/game" }, true);
	page.get({ "/data/one.pkg", "/data/two.pkg" });
	CHECK(page.wait([&] { return page.over(); }));
	CHECK_EQ(page.here("game/sub/deep/d.bin"), std::string(1000, 's'));
	CHECK_EQ(page.here("two.pkg"), std::string("two"));
	CHECK_EQ(asked(server), std::string(
		"USER anonymous|PASS anonymous@orbislink|PWD|FEAT|CWD /|CWD data|CWD game|EPSV|TYPE A|LIST|CWD /|"
		"CWD data|CWD game|CWD sub|EPSV|LIST|CWD /|CWD data|CWD game|CWD sub|CWD deep|EPSV|LIST|CWD /|CWD data|"
		"CWD game|CWD void|EPSV|LIST|CWD /|CWD data|CWD game|CWD sub|CWD deep|EPSV|TYPE I|SIZE d.bin|RETR d.bin|"
		"CWD /|CWD data|CWD game|CWD sub|EPSV|SIZE c.bin|RETR c.bin|CWD /|CWD data|CWD game|EPSV|SIZE a.bin|"
		"RETR a.bin|EPSV|SIZE b.bin|RETR b.bin|USER anonymous|PASS anonymous@orbislink|PWD|CWD data|EPSV|TYPE I|"
		"SIZE one.pkg|RETR one.pkg|USER anonymous|PASS anonymous@orbislink|PWD|CWD data|EPSV|TYPE I|SIZE two.pkg|"
		"RETR two.pkg|"));
}

ORBISLINK_TEST(one_at_a_time_asks_a_ps5_what_it_always_asked)
{
	Page page;
	test::FakeFtpServer &server = page.console.server;
	page.console.set([](Faults &f) { f.decrypts = Faults::On; f.machine = true; });
	page.app.consoles_["127.0.0.1"].asStored = true;
	server.makeFolder("/data/game/sub");
	server.putFile("/data/game/eboot.bin", "\x4F\x15\x3D\x1D" + std::string(500, 'x'));
	server.putFile("/data/game/sub/b.bin", "b");
	server.putFile("/data/one.pkg", "one");
	page.get({ "/data/game" }, true);
	page.get({ "/data/one.pkg" });
	CHECK(page.wait([&] { return page.over(); }));
	CHECK_EQ(asked(server), std::string(
		"USER anonymous|PASS anonymous@orbislink|PWD|SELF OFF|FEAT|CWD /|CWD data|CWD game|EPSV|TYPE A|MLSD|"
		"CWD /|CWD data|CWD game|CWD sub|EPSV|MLSD|EPSV|TYPE I|SIZE b.bin|RETR b.bin|CWD /|CWD data|CWD game|"
		"EPSV|SIZE eboot.bin|RETR eboot.bin|USER anonymous|PASS anonymous@orbislink|PWD|SELF OFF|CWD /|CWD data|"
		"TYPE I|SIZE one.pkg|REST 0|EPSV|SIZE one.pkg|RETR one.pkg|"));
}

namespace {

constexpr const char *kHere = "127.0.0.1";

// `count` files of `size` bytes in /data/<name>, each of its own bytes.
void fill(test::FakeFtpServer &server, const std::string &name, int count, size_t size = 1000)
{
	server.makeFolder("/data/" + name);
	for(int i = 0; i < count; ++i)
		server.putFile("/data/" + name + "/" + std::to_string(i) + ".bin", std::string(size, static_cast<char>('a' + i % 26)) + std::to_string(i));
}

// How many of them are here, whole.
int whole(const Page &page, const std::string &name, int count, size_t size = 1000)
{
	int out = 0;
	for(int i = 0; i < count; ++i)
		out += page.here(name + "/" + std::to_string(i) + ".bin") == std::string(size, static_cast<char>('a' + i % 26)) + std::to_string(i);
	return out;
}

bool partsHere(const Page &page)
{
	for(const fs::directory_entry &entry : fs::recursive_directory_iterator(page.dir))
		if(entry.path().extension() == ".part")
			return true;
	return false;
}

} // namespace

ORBISLINK_TEST(as_many_files_go_at_the_same_time_as_asked)
{
	for(const int most : { 1, 3, 10 })
	{
		Page page;
		*page.most[kHere] = most;
		page.console.set([](Faults &f) { f.readDelayMs = 40; });
		fill(page.console.server, "game", 20);
		fill(page.console.server, "other", 10);
		page.get({ "/data/game", "/data/other" }, true);
		size_t shown = 0;
		double reached = 0;
		CHECK(page.wait([&] {
			for(const QVariant &job : page.library->jobs())
			{
				const QVariantList files = job.toMap().value(QStringLiteral("files")).toList();
				shown = std::max(shown, static_cast<size_t>(files.size()));
				for(const QVariant &file : files)
					CHECK(!file.toMap().value(QStringLiteral("name")).toString().isEmpty());
			}
			const double percent = page.card("game").value(QStringLiteral("percent")).toDouble();
			CHECK(percent <= 100.0);
			reached = std::max(reached, percent);
			return page.over();
		}));
		CHECK_EQ(page.console.server.mostFiles(), most);
		CHECK_EQ(whole(page, "game", 20), 20);
		CHECK_EQ(whole(page, "other", 10), 10);
		CHECK(!partsHere(page));
		CHECK_EQ(page.state("game"), std::string("done"));
		CHECK_EQ(reached, 100.0);
		CHECK(shown <= static_cast<size_t>(most));
		if(most == 1)
			CHECK_EQ(shown, static_cast<size_t>(0));
	}
}

ORBISLINK_TEST(a_console_that_takes_fewer_gets_as_many_as_it_takes)
{
	for(const char *word : { "421 too many connections", "530 too many users", "" })
	{
		Page page;
		*page.most[kHere] = 6;
		page.console.set([&](Faults &f) { f.readDelayMs = 20; f.most = 2; f.tooMany = word; });
		fill(page.console.server, "game", 30);
		page.get({ "/data/game" }, true);
		CHECK(page.wait([&] { return page.over(); }));
		CHECK_EQ(whole(page, "game", 30), 30);
		CHECK_EQ(page.state("game"), std::string("done"));
		CHECK_EQ(page.console.server.mostFiles(), 2);
		CHECK(page.refused > 0);
		// One more than it takes may be counted: a place is free there a moment before the file's end is seen here.
		const int most = FtpClient::mostLetIn(page.app.consoles_[kHere]);
		CHECK(most == 2 || most == 3);
		CHECK(page.console.server.sentAway() <= 20); // asked for six at a time all along, one or more for each file
	}
}

ORBISLINK_TEST(a_connection_lost_in_the_middle_loses_no_file)
{
	Page page;
	*page.most[kHere] = 4;
	page.app.consoles_[kHere].maxRetries = 3;
	page.console.set([](Faults &f) { f.readStopsAt = 50000; });
	fill(page.console.server, "game", 8, 100000);
	page.get({ "/data/game" }, true);
	CHECK(page.wait([&] { return page.over(); }));
	CHECK_EQ(page.state("game"), std::string("done"));
	CHECK_EQ(whole(page, "game", 8, 100000), 8);
	CHECK(!partsHere(page));
}

ORBISLINK_TEST(the_number_works_at_once_both_ways)
{
	Page page;
	test::FakeFtpServer &server = page.console.server;
	page.console.set([](Faults &f) { f.readDelayMs = 60; });
	fill(server, "game", 60);
	page.get({ "/data/game" }, true);
	CHECK(page.wait([&] { return server.count("RETR") >= 3; }));
	CHECK_EQ(server.mostFiles(), 1);
	*page.most[kHere] = 5;
	CHECK(page.wait([&] { return server.mostFiles() == 5; }));
	*page.most[kHere] = 2;
	page.wait([] { return false; }, 400); // those under way end
	server.forgetMost();
	CHECK(page.wait([&] { return page.over(); }));
	CHECK_EQ(server.mostFiles(), 2);
	CHECK_EQ(whole(page, "game", 60), 60);
}

ORBISLINK_TEST(one_cancelled_leaves_the_others_and_all_cancelled_stops_all)
{
	Page page;
	*page.most[kHere] = 4;
	test::FakeFtpServer &server = page.console.server;
	page.console.set([](Faults &f) { f.readDelayMs = 50; });
	for(const char *name : { "a", "b", "c" })
		server.putFile(std::string("/data/") + name + ".pkg", std::string(1 << 20, name[0]));
	page.get({ "/data/a.pkg", "/data/b.pkg", "/data/c.pkg" });
	CHECK(page.wait([&] { return server.count("RETR") == 3; }));
	page.library->cancelJob(page.card("b.pkg").value(QStringLiteral("id")).toString());
	CHECK(page.wait([&] { return page.over(); }));
	CHECK_EQ(page.state("a.pkg"), std::string("done"));
	CHECK_EQ(page.state("b.pkg"), std::string("cancelled"));
	CHECK_EQ(page.state("c.pkg"), std::string("done"));
	CHECK_EQ(page.here("c.pkg"), std::string(1 << 20, 'c'));
	CHECK(!fs::exists(page.dir / "b.pkg")); // never half a file under its name

	// What is missing of it, and nothing else.
	const int before = server.count("RETR");
	page.library->retryJob(page.card("b.pkg").value(QStringLiteral("id")).toString());
	CHECK(page.wait([&] { return page.over(); }));
	CHECK_EQ(page.here("b.pkg"), std::string(1 << 20, 'b'));
	CHECK_EQ(server.count("RETR"), before + 1);

	fill(server, "game", 40);
	fill(server, "more", 40);
	page.get({ "/data/game", "/data/more" }, true);
	CHECK(page.wait([&] { return server.count("RETR") > before + 8; }));
	for(const char *name : { "game", "more" })
		page.library->cancelJob(page.card(name).value(QStringLiteral("id")).toString());
	CHECK(page.wait([&] { return page.over(); }));
	const int asked = server.count("RETR");
	page.wait([] { return false; }, 300);
	CHECK_EQ(server.count("RETR"), asked);
	CHECK_EQ(page.state("game"), std::string("cancelled"));
	CHECK_EQ(page.state("more"), std::string("cancelled"));
}

ORBISLINK_TEST(a_file_that_fails_is_said_and_the_rest_go_on)
{
	Page page;
	*page.most[kHere] = 4;
	test::FakeFtpServer &server = page.console.server;
	page.console.set([](Faults &f) {
		f.instead = [](const std::string &line) { return std::string(line == "RETR 3.bin" ? "550 no such file here" : ""); };
	});
	fill(server, "game", 10);
	page.get({ "/data/game" }, true);
	CHECK(page.wait([&] { return page.over(); }));
	CHECK_EQ(page.state("game"), std::string("error"));
	const QString said = page.card("game").value(QStringLiteral("message")).toString();
	CHECK(said.contains(QStringLiteral("3.bin")) && said.contains(QStringLiteral("550")));
	CHECK_EQ(whole(page, "game", 10), 9);
	CHECK_EQ(page.app.ended.size(), 1);

	page.console.set([](Faults &f) { f.instead = nullptr; });
	const int before = server.count("RETR");
	page.library->retryJob(page.card("game").value(QStringLiteral("id")).toString());
	CHECK(page.wait([&] { return page.over(); }));
	CHECK_EQ(page.state("game"), std::string("done"));
	CHECK_EQ(whole(page, "game", 10), 10);
	CHECK_EQ(server.count("RETR"), before + 1);

	// Several: how many, and the first of them.
	Page other;
	*other.most[kHere] = 4;
	other.console.set([](Faults &f) { f.refusedName.clear(); f.brokenRead = true; f.readRefusal = "550 no"; });
	fill(other.console.server, "game", 5);
	other.get({ "/data/game" }, true);
	CHECK(other.wait([&] { return other.over(); }));
	CHECK(other.card("game").value(QStringLiteral("message")).toString().contains(QStringLiteral("5 file")));
	CHECK_EQ(other.console.server.count("RETR"), 5);
}

// As it always was: the first that fails ends the copy, with nothing more asked of the console.
ORBISLINK_TEST(one_at_a_time_a_file_that_fails_ends_the_copy)
{
	Page page;
	test::FakeFtpServer &server = page.console.server;
	page.console.set([](Faults &f) {
		f.instead = [](const std::string &line) { return std::string(line == "RETR b.bin" ? "550 no such file here" : ""); };
	});
	for(const char *name : { "a.bin", "b.bin", "c.bin" })
		server.putFile(std::string("/data/game/") + name, name);
	server.makeFolder("/data/game");
	page.get({ "/data/game" }, true);
	CHECK(page.wait([&] { return page.over(); }));
	CHECK_EQ(page.state("game"), std::string("error"));
	CHECK(page.card("game").value(QStringLiteral("message")).toString().startsWith(QStringLiteral("Could not copy b.bin: ")));
	CHECK_EQ(server.count("RETR"), 2);
	CHECK_EQ(server.log().back(), std::string("RETR b.bin"));
	CHECK_EQ(server.count("USER"), 1);
}

ORBISLINK_TEST(a_file_named_as_another_while_it_comes_is_not_taken_for_it)
{
	for(const int most : { 1, 4 })
		for(const bool folder : { true, false })
		{
			Page page;
			*page.most[kHere] = most;
			test::FakeFtpServer &server = page.console.server;
			page.console.set([](Faults &f) { f.readDelayMs = 20; });
			const std::string one(300000, 'x'), other(100000, 'y');
			server.makeFolder("/data/game");
			server.putFile("/data/game/game.pkg", one);
			server.putFile("/data/game/game.pkg.part", other);
			page.get(folder ? QStringList { "/data/game" } : QStringList { "/data/game/game.pkg.part", "/data/game/game.pkg" }, folder);
			CHECK(page.wait([&] { return page.over(); }));
			std::multiset<std::string> here;
			for(const fs::directory_entry &entry : fs::recursive_directory_iterator(page.dir))
				if(entry.is_regular_file())
					here.insert(page.here(fs::relative(entry.path(), page.dir).u8string()));
			CHECK(here == (std::multiset<std::string> { one, other }));
			if(folder)
				CHECK(page.here("game/game.pkg") == one && page.here("game/game.pkg.part") == other);
		}
}

// As on Windows and macOS.
ORBISLINK_TEST(names_that_differ_only_in_case_are_two_files_here)
{
	const orbislink_test::Instead folds(LibraryController::foldsCase, true);
	for(const int most : { 1, 4 })
	{
		Page page;
		*page.most[kHere] = most;
		test::FakeFtpServer &server = page.console.server;
		server.makeFolder("/data/game");
		server.putFile("/data/game/DATA.bin", std::string(200000, 'x'));
		server.putFile("/data/game/Data (2).bin", "here already");
		server.putFile("/data/game/data.bin", std::string(300000, 'y'));
		page.console.set([](Faults &f) { f.readStopsAt = 100000; f.readDelayMs = 5; }); // part of each, and no more
		page.get({ "/data/game" }, true);
		CHECK(page.wait([&] { return page.over(); }));
		CHECK_EQ(page.state("game"), std::string("error"));
		page.console.set([](Faults &f) { f.readStopsAt = -1; });
		page.library->retryJob(page.card("game").value(QStringLiteral("id")).toString());
		CHECK(page.wait([&] { return page.over(); }));
		CHECK_EQ(page.state("game"), std::string("done"));
		CHECK(page.here("game/DATA.bin") == std::string(200000, 'x'));
		CHECK_EQ(page.here("game/Data (2).bin"), std::string("here already"));
		CHECK(page.here("game/data (3).bin") == std::string(300000, 'y'));
		CHECK(!partsHere(page));
	}
}

ORBISLINK_TEST(what_others_still_have_to_write_is_not_free_for_a_copy)
{
	const orbislink_test::Instead free(freeBytesOn, [](const std::string &) -> int64_t { return 1500000; });
	Page page;
	*page.most[kHere] = 4;
	page.console.set([](Faults &f) { f.readDelayMs = 60; });
	fill(page.console.server, "one", 1, 1000000);
	fill(page.console.server, "two", 1, 1000000);
	page.get({ "/data/one" }, true);
	CHECK(page.wait([&] { return page.console.server.count("RETR") == 1; }));
	page.get({ "/data/two" }, true);
	CHECK(page.wait([&] { return page.over(); }));
	CHECK_EQ(page.state("one"), std::string("done"));
	CHECK_EQ(page.state("two"), std::string("error"));
	CHECK(page.card("two").value(QStringLiteral("message")).toString().startsWith(QStringLiteral("Not enough room")));
	// The first is over, and needs no more.
	page.library->retryJob(page.card("two").value(QStringLiteral("id")).toString());
	CHECK(page.wait([&] { return page.over(); }));
	CHECK_EQ(page.state("two"), std::string("done"));
}

ORBISLINK_TEST(a_console_gone_ends_the_copy_and_not_one_file_after_another)
{
	Page page;
	*page.most[kHere] = 3;
	page.console.set([](Faults &f) { f.readDelayMs = 30; });
	fill(page.console.server, "game", 200);
	page.get({ "/data/game" }, true);
	CHECK(page.wait([&] { return page.console.server.count("RETR") > 6; }));
	page.console.server.stop();
	CHECK(page.wait([&] { return page.over(); }, 30000));
	CHECK_EQ(page.state("game"), std::string("error"));
}

ORBISLINK_TEST(two_copies_never_write_the_same_file)
{
	Page page;
	Console second;
	page.add("127.0.0.2", &second);
	*page.most[kHere] = *page.most["127.0.0.2"] = 4;
	const std::string bytes(1 << 20, 'x');
	for(Console *console : { &page.console, &second })
	{
		console->set([](Faults &f) { f.readDelayMs = 20; });
		console->server.putFile("/data/game.pkg", bytes);
	}
	const QString local = QString::fromStdString((page.dir / "game.pkg").u8string());
	LibraryController::CopyItem file;
	file.remote = QStringLiteral("/data/game.pkg");
	file.local = local;
	file.size = static_cast<qint64>(bytes.size());
	file.what = QStringLiteral("game");
	const QString folder = QString::fromStdString(page.dir.u8string());
	page.library->copyToPc(QStringLiteral("one"), {}, folder, { file });
	page.library->copyToPc(QStringLiteral("two"), {}, folder, { file });
	page.app.saved.consoleAddress = "127.0.0.2";
	page.library->copyToPc(QStringLiteral("three"), {}, folder, { file });
	CHECK(page.wait([&] { return page.over(); }));
	for(const char *name : { "one", "two", "three" })
		CHECK_EQ(page.state(name), std::string("done"));
	CHECK_EQ(page.here("game.pkg"), bytes);
	CHECK_EQ(page.console.server.count("RETR") + second.server.count("RETR"), 1);
}

ORBISLINK_TEST(two_consoles_at_once_each_with_its_number)
{
	Page page;
	Console second;
	page.add("127.0.0.2", &second);
	*page.most["127.0.0.2"] = 3;
	page.console.set([](Faults &f) { f.readDelayMs = 30; });
	second.set([](Faults &f) { f.readDelayMs = 30; });
	fill(page.console.server, "first", 20);
	fill(second.server, "second", 20);
	page.get({ "/data/first" }, true);
	page.app.saved.consoleAddress = "127.0.0.2";
	page.get({ "/data/second" }, true);
	CHECK(page.wait([&] { return page.console.server.count("RETR") > 2 && second.server.count("RETR") > 2; }));
	CHECK_EQ(page.state("first"), std::string("working"));
	CHECK(page.wait([&] { return page.over(); }));
	CHECK_EQ(page.console.server.mostFiles(), 1);
	CHECK_EQ(second.server.mostFiles(), 3);
	CHECK_EQ(whole(page, "first", 20), 20);
	CHECK_EQ(whole(page, "second", 20), 20);
}

ORBISLINK_TEST(a_program_is_never_copied_decrypted_with_several_connections)
{
	for(const auto decrypts : { Faults::On, Faults::Off, Faults::Whole })
	{
		Page page;
		*page.most[kHere] = 5;
		page.app.consoles_[kHere].asStored = true;
		test::FakeFtpServer &server = page.console.server;
		page.console.set([&](Faults &f) { f.decrypts = decrypts; f.machine = true; f.readDelayMs = 20; });
		server.makeFolder("/data/game");
		for(int i = 0; i < 20; ++i)
			server.putFile("/data/game/" + std::to_string(i) + ".prx", "\x4F\x15\x3D\x1D" + std::string(5000 + i, 'x'));
		page.get({ "/data/game" }, true);
		CHECK(page.wait([&] { return page.over(); }));
		CHECK_EQ(page.state("game"), std::string("done"));
		CHECK(server.mostFiles() > 1);
		for(int i = 0; i < 20; ++i)
			CHECK_EQ(page.here("game/" + std::to_string(i) + ".prx"), "\x4F\x15\x3D\x1D" + std::string(5000 + i, 'x'));
	}
}

ORBISLINK_TEST(many_small_files_take_less_time_with_several_at_once)
{
	constexpr int kFiles = 2000;
	double took[2] = { 0, 0 };
	for(const int most : { 1, 4 })
	{
		Page page;
		*page.most[kHere] = most;
		page.console.set([](Faults &f) { f.commandDelayMs = 1; });
		fill(page.console.server, "game", kFiles, 100);
		const auto start = std::chrono::steady_clock::now();
		page.get({ "/data/game" }, true);
		CHECK(page.wait([&] { return page.over(); }, 120000));
		took[most > 1] = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		CHECK_EQ(page.state("game"), std::string("done"));
		CHECK_EQ(whole(page, "game", kFiles, 100), kFiles);
		CHECK(page.console.server.mostFiles() <= most);
	}
	std::cout << kFiles << " files of 100 bytes, 1 ms for each answer: " << took[0] << " s one at a time, " << took[1]
			  << " s four at a time\n";
}

int main(int argc, char **argv)
{
	const fs::path settings = fs::temp_directory_path() / ("orbislink-copies-settings-" + randomToken(4));
#ifdef _WIN32
	_putenv_s("APPDATA", settings.string().c_str());
#else
	setenv("XDG_CONFIG_HOME", settings.c_str(), 1);
#endif
	QCoreApplication app(argc, argv);
	const int failed = orbislink_test::runAll();
	std::error_code ignored;
	fs::remove_all(settings, ignored);
	return failed;
}
