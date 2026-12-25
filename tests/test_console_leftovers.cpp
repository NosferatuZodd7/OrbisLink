// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What OrbisLink left on a console (library/console_leftovers.h): whose it is,
// how much it is, and that only that one goes, never while it is in use.
#include "fake_ftp_server.h"
#include "orbislink/common/installation.h"
#include "orbislink/library/console_leftovers.h"
#include "test_support.h"

#include <map>
#include <memory>

using namespace orbislink;
using namespace orbislink::library;

namespace {

using Kind = ConsoleLeftover::Kind;

const std::string kStaging = "/data/orbislink/staging/";

struct Rig
{
	test::FakeFtpServer server;
	std::unique_ptr<FtpClient> ftp;
	std::vector<QueueTask> tasks;
	bool store = false;
	LeftoverWork work;

	Rig()
	{
		server.start();
		server.makeFolder("/data");
		FtpClient::Config config;
		config.host = "127.0.0.1";
		config.port = server.port();
		config.maxRetries = 1;
		ftp = std::make_unique<FtpClient>(config);
		work.job = [this](const std::string &folder) { return leftoverJob(tasks, folder); };
		work.store = [this]() { return store; };
	}
	void put(const std::string &path, const std::string &bytes)
	{
		server.makeFolder(path.substr(0, path.rfind('/')));
		server.putFile(path, bytes);
	}
	void task(const std::string &id, TaskState state, bool byTheConsole = false)
	{
		QueueTask one;
		one.id = id;
		one.state = state;
		one.installedFromConsole = byTheConsole;
		tasks.push_back(one);
	}
	std::map<std::string, ConsoleLeftover> find(bool *ok = nullptr)
	{
		std::map<std::string, ConsoleLeftover> found;
		const FtpResult looked = findLeftovers(*ftp, work, [&](const ConsoleLeftover &one) { return found[one.path] = one, true; });
		if(ok)
			*ok = looked.ok;
		else
			CHECK_EQ(looked.message, std::string());
		return found;
	}
};

} // namespace

ORBISLINK_TEST(each_leftover_says_whose_it_is_and_how_much)
{
	Rig rig;
	CHECK(rig.find().empty()); // nothing of ours on the console, and that is no error
	const std::string mine = kStaging + installationId() + "/";
	rig.put(mine + "aaaaaaaaaaaaaaa1/Jogo.pkg.orbislink-part", "12345");
	rig.put(mine + "aaaaaaaaaaaaaaa2/Jogo 2.pkg", "123");
	rig.put(mine + "aaaaaaaaaaaaaaa3/active.pkg", "1");
	rig.put(mine + "aaaaaaaaaaaaaaa4/PPSA00004/eboot.bin", "1234567");
	rig.put(kStaging + "0a1b2c3d/bbbbbbbbbbbbbbb1/PPSA00001/eboot.bin", "12");
	rig.put(kStaging + "0a1b2c3d/bbbbbbbbbbbbbbb1/PPSA00001/sce_sys/param.json", "123");
	rig.put(kStaging + "cccccccccccccccc/Filme.exfat.orbislink-part", "1");
	rig.put(kStaging + "PPSA00002/eboot.bin", "1");
	rig.put(kStaging + "PPSA00003.pkg", "1234");
	rig.put("/mnt/usb1/orbislink/staging/0a1b2c3d/ddddddddddddddd1/no.pkg", "1");
	rig.put("/data/orbislink/previous/PPSA00001-2/save.dat", "123456");
	rig.put("/data/orbislink/previous/PPSA00001-moving-3/save.dat", "1");
	rig.put("/data/homebrew/PPSA00001/eboot.bin", "1");
	rig.put("/data/orbislink/previous/PPSA00006-moving-1/save.dat", "1");
	rig.put("/data/orbislink/removed/PPSA00005/save.dat", "1");
	rig.task("aaaaaaaaaaaaaaa1", TaskState::Error);
	rig.task("aaaaaaaaaaaaaaa2", TaskState::Completed, true);
	rig.task("aaaaaaaaaaaaaaa3", TaskState::Sending);

	const auto found = rig.find();
	const auto is = [&](const std::string &path, Kind kind, const std::string &name, int64_t size) {
		const auto it = found.find(path);
		CHECK(it != found.end());
		if(it == found.end())
			return;
		CHECK(it->second.kind == kind);
		CHECK_EQ(it->second.name, name);
		CHECK_EQ(it->second.size, size);
	};
	is(mine + "aaaaaaaaaaaaaaa1", Kind::Mine, "Jogo.pkg", 5);
	is(mine + "aaaaaaaaaaaaaaa2", Kind::Handed, "Jogo 2.pkg", 3);
	is(mine + "aaaaaaaaaaaaaaa4", Kind::Forgotten, "PPSA00004", 7); // a job no longer in the list
	is(kStaging + "0a1b2c3d/bbbbbbbbbbbbbbb1", Kind::Other, "PPSA00001", 5);
	is(kStaging + "cccccccccccccccc", Kind::OldNames, "Filme.exfat", 1);
	is(kStaging + "PPSA00002", Kind::OldNames, "PPSA00002", 1);
	is(kStaging + "PPSA00003.pkg", Kind::OldNames, "PPSA00003.pkg", 4);
	is("/mnt/usb1/orbislink/staging/0a1b2c3d/ddddddddddddddd1", Kind::Other, "no.pkg", 1);
	is("/data/orbislink/previous/PPSA00001-2", Kind::Previous, "PPSA00001", 6);
	is("/data/orbislink/previous/PPSA00001-moving-3", Kind::Previous, "PPSA00001", 1);
	is("/data/orbislink/previous/PPSA00006-moving-1", Kind::Only, "PPSA00006", 1); // an update cut halfway: the app is only there
	is("/data/orbislink/removed/PPSA00005", Kind::Removed, "PPSA00005", 1);
	CHECK_EQ(found.size(), size_t(12)); // the one being sent is not left

	// The store at work: its job is not in the queue, and previous/ may be moving.
	rig.store = true;
	const auto meanwhile = rig.find();
	CHECK(!meanwhile.count(mine + "aaaaaaaaaaaaaaa4") && !meanwhile.count("/data/orbislink/previous/PPSA00001-2"));
	CHECK(meanwhile.count(kStaging + "0a1b2c3d/bbbbbbbbbbbbbbb1"));
}

// A folder with another drive mounted on it takes no rename: what was cut there is beside its place, and may be a whole game.
ORBISLINK_TEST(what_was_left_beside_its_place_is_listed_too)
{
	Rig rig;
	rig.server.makeFolder("/data/pkg");
	rig.server.mountOn("/data/pkg");
	const std::string mine = ".orbislink-" + installationId() + "-";
	rig.put("/data/pkg/Jogo.pkg", "theirs");
	rig.put("/data/pkg/Jogo.pkg" + mine + "aaaaaaaaaaaaaaa1-new", "12345");
	rig.put("/data/pkg/Outro.pkg" + mine + "aaaaaaaaaaaaaaa3-new", "1");
	rig.put("/data/pkg/Jogo 2.pkg.orbislink-0a1b2c3d-bbbbbbbbbbbbbbb1-new", "123");
	rig.put("/data/pkg/x.elf" + mine + "new", "1"); // a small file, on its way there right now
	rig.put("/data/pkg/x.elf" + mine + "old", "1"); // the only one of that name
	rig.put("/data/pkg/Jogo.pkg" + mine + "2-old", "1234567"); // the game before the one that is there
	rig.put("/data/pkg/notes.orbislink-0a1b2c3d-my-new", "1"); // the user's, whatever the name
	rig.put("/data/pkg/notes" + mine + "2-new", "1");
	rig.task("aaaaaaaaaaaaaaa1", TaskState::Error);
	rig.task("aaaaaaaaaaaaaaa3", TaskState::Sending);
	CHECK(rig.find().empty());
	rig.work.besides = { "/data/pkg", "/data/pkg", "/data/gone" };
	const auto found = rig.find();
	CHECK_EQ(found.size(), size_t(3));
	const ConsoleLeftover &old = found.at("/data/pkg/Jogo.pkg" + mine + "2-old");
	CHECK(old.kind == Kind::Forgotten && old.name == "Jogo.pkg" && old.size == 7);
	const ConsoleLeftover &own = found.at("/data/pkg/Jogo.pkg" + mine + "aaaaaaaaaaaaaaa1-new");
	CHECK(own.kind == Kind::Mine && own.name == "Jogo.pkg" && own.size == 5 && !own.folder);
	CHECK(found.at("/data/pkg/Jogo 2.pkg.orbislink-0a1b2c3d-bbbbbbbbbbbbbbb1-new").kind == Kind::Other);
	LeftoverBusy busy;
	CHECK(removeLeftover(*rig.ftp, rig.work, own, &busy).ok && !rig.server.hasFile(own.path));
	ConsoleLeftover active = own;
	active.path = "/data/pkg/Outro.pkg" + mine + "aaaaaaaaaaaaaaa3-new";
	active.size = 1;
	CHECK(!removeLeftover(*rig.ftp, rig.work, active, &busy).ok && busy == LeftoverBusy::ThisApp);
	// The one that took its name is gone: it is the only one now.
	CHECK(rig.ftp->rename("/data/pkg/Jogo.pkg", "/data/Jogo.pkg").ok);
	CHECK(!removeLeftover(*rig.ftp, rig.work, old, &busy).ok && busy == LeftoverBusy::Changed);
	CHECK(rig.ftp->rename("/data/Jogo.pkg", "/data/pkg/Jogo.pkg").ok);
	CHECK(removeLeftover(*rig.ftp, rig.work, old, &busy).ok);
	CHECK_EQ(rig.server.under("/data/pkg").size(), size_t(7));
}

ORBISLINK_TEST(only_that_one_is_deleted_and_never_one_in_use)
{
	Rig rig;
	const std::string mine = kStaging + installationId() + "/", one = mine + "aaaaaaaaaaaaaaa1", theirs = kStaging + "0a1b2c3d/bbbbbbbbbbbbbbb1";
	rig.put(one + "/Jogo.pkg.orbislink-part", "12345");
	rig.put(theirs + "/Jogo.pkg.orbislink-part", "12345");
	rig.put("/data/orbislink/previous/PPSA00001-1/save.dat", "1");
	rig.put("/data/orbislink/previous/PPSA00002-1/save.dat", "1");
	rig.put("/data/homebrew/PPSA00001/eboot.bin", "1");
	rig.task("aaaaaaaaaaaaaaa1", TaskState::Cancelled);
	const auto found = rig.find();
	LeftoverBusy busy = LeftoverBusy::No;

	// Tried again meanwhile.
	rig.tasks[0].state = TaskState::Pending;
	CHECK(!removeLeftover(*rig.ftp, rig.work, found.at(one), &busy).ok && busy == LeftoverBusy::ThisApp);
	// The other device goes on sending it.
	rig.put(theirs + "/Jogo.pkg.orbislink-part", "1234567");
	CHECK(!removeLeftover(*rig.ftp, rig.work, found.at(theirs), &busy).ok && busy == LeftoverBusy::Changed);
	rig.store = true;
	for(const char *kept : { "/data/orbislink/previous/PPSA00001-1", "/data/orbislink/previous/PPSA00002-1" })
		CHECK(!removeLeftover(*rig.ftp, rig.work, found.at(kept), &busy).ok && busy == LeftoverBusy::ThisApp);
	CHECK_EQ(rig.server.count("DELE") + rig.server.count("RMD"), 0);

	rig.store = false;
	rig.tasks[0].state = TaskState::Cancelled;
	CHECK(removeLeftover(*rig.ftp, rig.work, found.at(one), &busy).ok && busy == LeftoverBusy::No);
	CHECK(removeLeftover(*rig.ftp, rig.work, rig.find().at(theirs), &busy).ok);
	CHECK(removeLeftover(*rig.ftp, rig.work, found.at("/data/orbislink/previous/PPSA00001-1"), &busy).ok);
	CHECK(removeLeftover(*rig.ftp, rig.work, found.at("/data/orbislink/previous/PPSA00002-1"), &busy).ok);
	CHECK(rig.find().empty());
	CHECK_EQ(rig.server.file("/data/homebrew/PPSA00001/eboot.bin"), std::string("1"));
	// Gone already: said, not taken for done.
	CHECK(!removeLeftover(*rig.ftp, rig.work, found.at("/data/orbislink/previous/PPSA00001-1"), &busy).ok && busy == LeftoverBusy::Changed);
}

// Between the list and the yes the app went, or the other device's job ended: what was asked is not true any more.
ORBISLINK_TEST(what_became_something_else_since_it_was_listed_stays)
{
	Rig rig;
	const std::string kept = "/data/orbislink/previous/PPSA00001-1", theirs = kStaging + "0a1b2c3d/bbbbbbbbbbbbbbb1";
	rig.put(kept + "/save.dat", "1");
	rig.put("/data/homebrew/PPSA00001/eboot.bin", "1");
	rig.put(theirs + "/Jogo.pkg.orbislink-part", "12345");
	const auto found = rig.find();
	CHECK(found.at(kept).kind == ConsoleLeftover::Kind::Previous);
	CHECK(rig.ftp->rename("/data/homebrew/PPSA00001", "/data/PPSA00001").ok);
	LeftoverBusy busy = LeftoverBusy::No;
	CHECK(!removeLeftover(*rig.ftp, rig.work, found.at(kept), &busy).ok && busy == LeftoverBusy::Changed);
	CHECK_EQ(rig.server.file(kept + "/save.dat"), std::string("1"));
	CHECK(rig.ftp->rename(kStaging + "0a1b2c3d", "/data/elsewhere").ok);
	CHECK(!removeLeftover(*rig.ftp, rig.work, found.at(theirs), &busy).ok && busy == LeftoverBusy::Changed);
	CHECK_EQ(rig.server.count("DELE") + rig.server.count("RMD"), 0);
	// Asked again as what it is now.
	CHECK(rig.find().at(kept).kind == ConsoleLeftover::Kind::Only);
	CHECK(removeLeftover(*rig.ftp, rig.work, rig.find().at(kept), &busy).ok);
}

// The consoles' servers list a link as the folder it leads to.
ORBISLINK_TEST(nothing_is_deleted_through_a_link)
{
	for(const std::string link : { "/data/orbislink/staging/0a1b2c3d", "/data/orbislink/staging", "/data/orbislink/removed" })
	{
		Rig rig;
		rig.put("/data/homebrew/PPSA99999/eboot.bin", "a game");
		rig.server.makeFolder(link.substr(0, link.rfind('/')));
		rig.server.putLink(link, "/data/homebrew");
		const auto found = rig.find();
		CHECK_EQ(found.size(), size_t(1));
		LeftoverBusy busy = LeftoverBusy::No;
		for(const auto &[path, one] : found)
			CHECK(!removeLeftover(*rig.ftp, rig.work, one, &busy).ok);
		CHECK_EQ(rig.server.file("/data/homebrew/PPSA99999/eboot.bin"), std::string("a game"));
	}
	// One a server marks as such is no leftover.
	Rig rig;
	rig.put("/data/homebrew/PPSA99999/eboot.bin", "a game");
	rig.server.makeFolder("/data/orbislink/removed");
	rig.server.putLink("/data/orbislink/removed/PPSA99999", "/data/homebrew/PPSA99999");
	test::FakeFtpServer::Faults faults;
	faults.marksLinks = true;
	rig.server.setFaults(faults);
	CHECK(rig.find().empty());
}

ORBISLINK_TEST(a_name_with_a_folder_in_it_is_of_no_listing)
{
	Rig rig;
	rig.put("/data/homebrew/PPSA99999/eboot.bin", "a game");
	rig.put("/data/orbislink/removed/one/eboot.bin", "a game");
	rig.put("/data/orbislink/removed/two/eboot.bin", "a game");
	test::FakeFtpServer::Faults faults;
	faults.listedAs = { { "one", "../../homebrew/PPSA99999" }, { "two", ".." } };
	rig.server.setFaults(faults);
	CHECK(rig.find().empty());
}

ORBISLINK_TEST(a_folder_that_cannot_be_read_is_said_and_the_rest_is_listed)
{
	Rig rig;
	rig.put(kStaging + "0a1b2c3d/bbbbbbbbbbbbbbb1/no.pkg", "1");
	rig.put("/data/orbislink/removed/PPSA00005/save.dat", "1");
	rig.put("/data/orbislink/removed/PPSA00006/data/save.dat", "1"); // nobody knows how much it is
	test::FakeFtpServer::Faults inside;
	inside.brokenList = "/data/orbislink/removed/PPSA00006/data";
	rig.server.setFaults(inside);
	bool whole = true;
	CHECK_EQ(rig.find(&whole).size(), size_t(2));
	CHECK(!whole);
	rig.work.stopped = []() { return true; };
	CHECK(rig.find(&whole).empty() && !whole);
	rig.work.stopped = nullptr;
	test::FakeFtpServer::Faults faults;
	faults.brokenList = "/data/orbislink/staging";
	rig.server.setFaults(faults);
	bool ok = true;
	const auto found = rig.find(&ok);
	CHECK(!ok);
	CHECK_EQ(found.size(), size_t(2));
	rig.server.stop();
	CHECK(rig.find(&ok).empty() && !ok);
}

TEST_MAIN()
