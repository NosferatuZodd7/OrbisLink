// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Deleting and moving folders of the console, against an FTP server in memory
// that answers as ftpsrv does: LIST and MLSD show a link to a folder, and a
// mounted folder, as a plain folder; DELE is remove(), RMD is rmdir(). A link
// goes as a link, and what it leads to, or what is mounted, is never touched.
#include "fake_ftp_server.h"
#include "orbislink/common/installation.h"
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/remote_move.h"
#include "orbislink/net/socket_compat.h"
#include "test_support.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <tuple>

using namespace orbislink;

namespace {

struct Rig
{
	test::FakeFtpServer server;
	test::FakeFtpServer::Faults faults;
	std::unique_ptr<FtpClient> ftp;

	// `machine`: listed with MLSD, not LIST.
	explicit Rig(bool machine)
	{
		faults.machine = machine;
		faults.disks = true;
		server.start();
		server.setFaults(faults);
		server.makeFolder("/data/app/sub/deep");
		server.makeFolder("/data/app/empty");
		server.putFile("/data/app/one.bin", "one");
		server.putFile("/data/app/sub/deep/two.bin", "two");
		// The user's own games on a USB drive, linked from the folder.
		server.makeFolder("/mnt/roms/sub");
		server.putFile("/mnt/roms/game.bin", "game");
		server.putFile("/mnt/roms/sub/other.bin", "other");
		server.putLink("/data/app/sub/roms", "/mnt/roms");
		server.makeFolder("/usb");
		FtpClient::Config config;
		config.host = "127.0.0.1";
		config.port = server.port();
		config.maxRetries = 1;
		ftp = std::make_unique<FtpClient>(config);
	}
	void set(bool test::FakeFtpServer::Faults::*fault)
	{
		faults.*fault = true;
		server.setFaults(faults);
	}
	// `real`: the path it says for "%r", when not where the links on the way lead.
	void refuseWith(std::string refusal, const std::string &real = std::string())
	{
		if(const size_t at = refusal.find("%r"); !real.empty() && at != std::string::npos)
			refusal.replace(at, 2, real);
		faults.refusal = refusal;
		server.setFaults(faults);
	}
	bool romsAreThere() const
	{
		return server.file("/mnt/roms/game.bin") == "game" && server.file("/mnt/roms/sub/other.bin") == "other";
	}
	// As the browser reads it before a delete (AppController::refreshFtpListing).
	FtpEntry listed(const std::string &folder, const std::string &name)
	{
		std::vector<FtpEntry> entries;
		CHECK(ftp->list(folder, &entries).ok);
		for(FtpEntry &entry : entries)
			if(entry.name == name)
			{
				if(entry.isSymlink && !entry.isDirectory && ftp->isDirectory(entry.path))
					entry.isDirectory = true;
				return entry;
			}
		CHECK(!"listed");
		return FtpEntry();
	}
};

const std::string kScratch = (std::filesystem::temp_directory_path() / "orbislink-test-remote-move").string();

} // namespace

ORBISLINK_TEST(a_link_is_listed_as_the_folder_it_leads_to)
{
	// What the other tests stand on: nothing in the listing tells it.
	for(const bool machine : { false, true })
	{
		Rig rig(machine);
		const FtpEntry link = rig.listed("/data/app/sub", "roms");
		CHECK(link.isDirectory);
		CHECK(!link.isSymlink);
	}
}

ORBISLINK_TEST(a_deleted_folder_takes_its_links_and_never_what_they_lead_to)
{
	for(const bool machine : { false, true })
	{
		Rig rig(machine);
		CHECK(removeOnConsole(*rig.ftp, "/data/app", true).ok);
		CHECK(rig.romsAreThere());
		CHECK(!rig.server.hasLink("/data/app/sub/roms"));
		CHECK(rig.server.under("/data/app").empty());
		CHECK(!rig.server.hasFolder("/data/app"));
	}
}

// The link itself picked in the browser, which sees a folder: listed as one
// (stat), or marked and then found to lead to one (lstat).
ORBISLINK_TEST(a_link_deleted_by_itself_goes_and_what_it_leads_to_stays)
{
	for(const bool machine : { false, true })
		for(const bool marked : { false, true })
		{
			Rig rig(machine);
			if(marked)
				rig.set(&test::FakeFtpServer::Faults::marksLinks);
			const FtpEntry link = rig.listed("/data/app/sub", "roms");
			CHECK_EQ(link.isSymlink, marked);
			CHECK(link.isDirectory);
			CHECK(removeOnConsole(*rig.ftp, link.path, link.isDirectory).ok);
			CHECK(!rig.server.hasLink("/data/app/sub/roms"));
			CHECK(rig.romsAreThere());
			CHECK(rig.server.hasFile("/data/app/sub/deep/two.bin"));
		}
}

// RMD first would do for a link to a full folder; to an empty one, it could take that folder.
ORBISLINK_TEST(a_link_to_an_empty_folder_goes_and_the_folder_stays)
{
	for(const bool ps4 : { false, true })
		for(const std::string target : { "/data/box/link", "/data/box" })
		{
			Rig rig(!ps4);
			if(ps4)
				rig.set(&test::FakeFtpServer::Faults::ps4);
			rig.server.makeFolder("/mnt/empty");
			rig.server.makeFolder("/data/box");
			rig.server.putLink("/data/box/link", "/mnt/empty");
			CHECK(removeOnConsole(*rig.ftp, target, true).ok);
			CHECK(!rig.server.hasLink("/data/box/link"));
			CHECK(rig.server.hasFolder("/mnt/empty"));
			CHECK_EQ(rig.server.hasFolder("/data/box"), target != "/data/box");
			CHECK(rig.server.refusals().empty() || rig.server.refusals().front().find("DELE /data/box:") == 0);
		}
}

ORBISLINK_TEST(a_link_the_console_does_not_delete_stops_it)
{
	Rig rig(true);
	rig.set(&test::FakeFtpServer::Faults::keepsLinks);
	const FtpResult result = removeOnConsole(*rig.ftp, "/data/app", true);
	CHECK(!result.ok);
	const std::string why = "It is a link the console did not delete; what it leads to was not touched: "
		"/data/app/sub/roms (550 Not a directory)";
	CHECK_EQ(result.message, "Part of it was already deleted: " + why);
	CHECK(rig.romsAreThere());

	// After a move through this PC: what was copied through it is not deleted through it.
	Rig move(true);
	move.set(&test::FakeFtpServer::Faults::keepsLinks);
	const FtpResult moved = moveOnConsole(*move.ftp, "/data/app", "/usb/app", kScratch);
	CHECK(!moved.ok);
	CHECK_EQ(moved.message, "Copied, but the original could not be deleted: Part of it was already deleted: " + why);
	CHECK_EQ(move.server.file("/usb/app/sub/roms/game.bin"), std::string("game"));
	CHECK(move.romsAreThere());
	CHECK(move.server.hasFile("/data/app/sub/deep/two.bin"));
}

// The real answers of a PS4 with nexHEN 1.10 (ftpsrv), word for word, when the
// app deleted this folder (2026-12-23).
ORBISLINK_TEST(ftpsrv_on_a_ps4_is_understood)
{
	Rig rig(true);
	rig.server.makeFolder("/data/teste/dentro");
	rig.server.putFile("/data/teste/dentro/file.bin", "file");
	const FtpResult result = removeOnConsole(*rig.ftp, "/data/teste", true);
	CHECK(result.ok);
	CHECK(!rig.server.hasFolder("/data/teste"));
	const std::vector<std::string> answers = {
		"DELE /data/teste: 550 Operation not permitted",
		"RMD /data/teste: 550 Directory not empty",
		"DELE /data/teste/dentro: 550 Operation not permitted",
		"RMD /data/teste/dentro: 550 Directory not empty",
	};
	CHECK(rig.server.refusals() == answers);
}

// ps4-ftp's words: "550 Directory is not empty." of a real folder; of a link,
// "550 Could not delete the directory.", which leaves a doubt.
ORBISLINK_TEST(ps4_ftp_is_understood_and_its_doubt_stops_it)
{
	Rig rig(false);
	rig.set(&test::FakeFtpServer::Faults::ps4);
	CHECK(removeOnConsole(*rig.ftp, "/data/app", true).ok);
	CHECK(!rig.server.hasFolder("/data/app"));
	CHECK(!rig.server.hasLink("/data/app/sub/roms"));
	CHECK(rig.romsAreThere());

	Rig kept(false);
	kept.set(&test::FakeFtpServer::Faults::ps4);
	kept.set(&test::FakeFtpServer::Faults::keepsLinks);
	for(const char *path : { "/data/app/sub/roms", "/data/app" })
	{
		const FtpResult result = removeOnConsole(*kept.ftp, path, true);
		CHECK(!result.ok);
		CHECK_EQ(result.message, std::string(path == std::string("/data/app") ? "Part of it was already deleted: " : "")
			+ "Stopped for safety: the console did not say whether it is a folder or a link: nothing in it was touched: "
			"/data/app/sub/roms (550 Could not delete the directory.)");
		CHECK(kept.server.hasLink("/data/app/sub/roms"));
		CHECK(kept.romsAreThere());
	}
}

// The words of a real folder, but not a final answer.
ORBISLINK_TEST(a_refusal_that_is_not_final_stops_it)
{
	Rig rig(true);
	rig.set(&test::FakeFtpServer::Faults::later);
	CHECK(!removeOnConsole(*rig.ftp, "/data/app", true).ok);
	CHECK_EQ(rig.server.count("RMD"), 0);
	FtpResult why;
	CHECK(rig.ftp->askFolder("/data/app", &why) == FtpClient::FolderIs::Unsure);
	CHECK_EQ(why.message, std::string("450 Directory not empty (/data/app)"));
	CHECK(!moveOnConsole(*rig.ftp, "/data/app", "/usb/app", kScratch).ok);
	CHECK(!rig.server.hasFolder("/usb/app"));
	CHECK(rig.server.hasFile("/data/app/one.bin"));
	CHECK(rig.server.hasFile("/data/app/sub/deep/two.bin"));
}

ORBISLINK_TEST(what_cannot_be_asked_is_not_and_says_why)
{
	Rig rig(true);
	bool full = true;
	const FtpResult result = rig.ftp->removeFolderOrLink("/system/app", &full);
	CHECK(!result.ok && !full);
	CHECK(result.message.find("Protected system area") == 0);
	CHECK(result.message.find("(/system/app)") != std::string::npos);
	CHECK(rig.ftp->removeFolderOrLink("/data/a\rb", &full).message.find("The path contains a line break") == 0);
	CHECK_EQ(rig.server.count("DELE") + rig.server.count("RMD"), 0);
}

ORBISLINK_TEST(an_empty_folder_is_listed_with_mlsd_and_a_strange_answer_with_list)
{
	Rig rig(true);
	std::vector<FtpEntry> entries;
	CHECK(rig.ftp->list("/data/app/empty", &entries).ok);
	CHECK(entries.empty());
	CHECK(rig.ftp->list("/data/app", &entries).ok);
	CHECK_EQ(entries.size(), size_t(3));
	CHECK_EQ(rig.server.count("MLSD"), 2);
	CHECK_EQ(rig.server.count("LIST"), 0);

	Rig strange(true);
	strange.set(&test::FakeFtpServer::Faults::strangeMachine);
	CHECK(!strange.ftp->list("/data/app/empty", &entries).ok || strange.server.count("LIST") > 0);
	CHECK(strange.ftp->list("/data/app/empty", &entries).ok);
	CHECK_EQ(strange.server.count("MLSD"), 1);
}

ORBISLINK_TEST(a_folder_whose_name_ends_in_a_space_is_not_the_one_without_it)
{
	for(const bool machine : { false, true })
		for(const std::string name : { "one ", " one" })
		{
			Rig rig(machine);
			rig.server.makeFolder("/data/pair/one");
			rig.server.putFile("/data/pair/one/save.bin", "save");
			rig.server.makeFolder("/data/pair/" + name);
			rig.server.putFile("/data/pair/" + name + "/old.bin", "old");
			std::vector<FtpEntry> entries;
			CHECK(rig.ftp->list("/data/pair", &entries).ok);
			CHECK_EQ(entries.size(), size_t(2));
			for(const FtpEntry &entry : entries)
				if(entry.name != "one")
					CHECK(removeOnConsole(*rig.ftp, entry.path, entry.isDirectory).ok);
			CHECK_EQ(rig.server.file("/data/pair/one/save.bin"), std::string("save"));
			CHECK(!rig.server.hasFolder("/data/pair/" + name));
		}
}

// A link that leads nowhere (its drive unplugged) is in no listing.
ORBISLINK_TEST(a_folder_that_only_looks_empty_says_what_may_be_in_it)
{
	const std::string why = "Part of it was already deleted: Something the listing does not show is still in it, "
		"perhaps a link to a drive that is not connected: /data/app/sub (550 Directory not empty)";
	for(const bool move : { false, true })
	{
		Rig rig(true);
		rig.server.putLink("/data/app/sub/lost", "/mnt/unplugged");
		const FtpResult result = move ? moveOnConsole(*rig.ftp, "/data/app", "/usb/app", kScratch)
									  : removeOnConsole(*rig.ftp, "/data/app", true);
		CHECK(!result.ok);
		CHECK_EQ(result.message, (move ? "Copied, but the original could not be deleted: " : "") + why);
		CHECK(rig.server.hasLink("/data/app/sub/lost"));
		CHECK(rig.romsAreThere());
	}
}

ORBISLINK_TEST(a_stop_inside_a_folder_says_whether_anything_went)
{
	for(const bool some : { false, true })
		for(const bool move : { false, true })
		{
			Rig rig(true);
			for(const std::string name : { "a", "b" })
			{
				rig.server.makeFolder("/data/two/" + name);
				rig.server.putFile("/data/two/" + name + "/save.bin", "save");
			}
			rig.server.mountOn(some ? "/data/two/b" : "/data/two/a");
			const FtpResult result = removeOnConsole(*rig.ftp, "/data/two", true);
			CHECK(!result.ok && result.message.find(some ? "Part of it was already deleted: It is in use"
														 : "Nothing was deleted: It is in use") == 0);
			CHECK_EQ(rig.server.hasFile("/data/two/a/save.bin"), !some);
			CHECK(rig.server.hasFile("/data/two/b/save.bin"));
		}
}

// The log of an answer in no known form: enough to add it, and no path nor name.
ORBISLINK_TEST(the_log_of_an_answer_has_no_path_nor_name)
{
	const std::string path = "/data/Jogo de Exemplo";
	for(const auto &[answer, shape] : std::vector<std::pair<std::string, std::string>> {
			{ "550 Directory not empty", "550 Directory not empty" },
			{ "550 /data/Jogo de Exemplo: Folder still has 3 files", "550 <path>: Folder still has <number> files" },
			{ "550 Can't remove '/mnt/usb0/Jogo de Exemplo': Directory not empty", "550 Can't remove '<path> <name> <name>': Directory not empty" },
			{ "550 PPSA99999 on 192.0.2.10 is not empty", "550 <name> on <number>.<number>.<number>.<number> is not empty" },
			{ "550 PlayerOne@example.com caf\xc3\xa9_1\nnot empty", "550 <name>@<name>.<name> <name> not empty" },
			{ "550 mnt\\usb0\\x not empty", "550 <path> not empty" } })
		CHECK_EQ(answerShape(answer, path), shape);
	CHECK(answerShape("550 " + std::string(5000, '.'), path).size() <= 200);

	// Nor does any line of the log, the detailed one included; the message has them.
	for(const bool later : { false, true })
	{
		Rig rig(true);
		test::FakeFtpServer::Faults faults;
		faults.machine = true;
		faults.later = later;
		faults.refusal = "%a (%r): PPSA99999 %w";
		rig.server.setFaults(faults);
		std::vector<std::string> lines;
		Logger::instance().setLevel(LogLevel::Debug);
		Logger::instance().setSink([&lines](LogLevel, const std::string &line) { lines.push_back(line); });
		const FtpResult result = removeOnConsole(*rig.ftp, "/data/app", true);
		Logger::instance().setSink(nullptr);
		Logger::instance().setLevel(LogLevel::Info);
		CHECK(!result.ok && result.message.find("PPSA99999") != std::string::npos);
		CHECK(std::any_of(lines.begin(), lines.end(), [](const std::string &line) { return line.find("<path>") != std::string::npos; }));
		for(const std::string &line : lines)
			CHECK(line.find("/data") == std::string::npos && line.find("PPSA99999") == std::string::npos);
	}
}

// Emptied, and then refused itself: the message does not say that nothing was touched.
ORBISLINK_TEST(a_folder_refused_after_what_was_in_it_went_says_so)
{
	const std::string why = "What was in it was deleted, but the console did not delete the folder itself: /data/one "
		"(550 Operation not permitted)";
	for(const bool move : { false, true })
	{
		Rig rig(true);
		rig.set(&test::FakeFtpServer::Faults::keepsFolders);
		rig.server.makeFolder("/data/one");
		rig.server.putFile("/data/one/one.bin", "one");
		const FtpResult result = move ? moveOnConsole(*rig.ftp, "/data/one", "/usb/one", kScratch)
									  : removeOnConsole(*rig.ftp, "/data/one", true);
		CHECK(!result.ok);
		CHECK_EQ(result.message, (move ? "Copied, but the original could not be deleted: " : "") + why);
		CHECK(!rig.server.hasFile("/data/one/one.bin"));
		CHECK_EQ(rig.server.hasFile("/usb/one/one.bin"), move);
	}
}

ORBISLINK_TEST(an_answer_that_does_not_say_what_it_is_stops_it)
{
	Rig rig(true);
	rig.set(&test::FakeFtpServer::Faults::ownWords);
	const FtpResult result = removeOnConsole(*rig.ftp, "/data/app", true);
	CHECK(!result.ok);
	CHECK(result.message.find("Stopped for safety: the console did not say") == 0);
	CHECK(rig.server.hasFile("/data/app/one.bin"));
	// Nor is it moved: refused before anything is copied.
	CHECK(!moveOnConsole(*rig.ftp, "/data/app", "/usb/app", kScratch).ok);
	CHECK(!rig.server.hasFolder("/usb/app"));
	CHECK(rig.server.hasFile("/data/app/sub/deep/two.bin"));
	// A link needs no words: DELE takes it.
	CHECK(removeOnConsole(*rig.ftp, "/data/app/sub/roms", true).ok);
	CHECK(rig.romsAreThere());
}

// Some servers repeat the path, and a folder can be called anything: with the
// words of an answer in it, nothing the console says is taken for one.
ORBISLINK_TEST(a_folders_own_name_is_no_answer)
{
	for(const std::string name : { "box not empty", "NOT Empty", "Not a Directory", "not empty/game" })
		for(const bool repeats : { true, false })
		{
			const std::string game = "/data/app/" + name;
			// A folder like any other, one with something mounted on it, and a link the console does not delete.
			for(const std::string kind : { "folder", "mounted", "link" })
			{
				Rig rig(true);
				if(repeats)
					rig.refuseWith("%a: %w");
				if(kind == "link")
				{
					rig.set(&test::FakeFtpServer::Faults::keepsLinks);
					rig.server.makeFolder(game.substr(0, game.rfind('/')));
					rig.server.putLink(game, "/mnt/roms");
				}
				else
				{
					rig.server.makeFolder(game);
					rig.server.putFile(game + "/eboot.bin", "eboot");
					if(kind == "mounted")
						rig.server.mountOn(game);
				}
				const auto refused = [&kind](const FtpResult &result) {
					const bool mounted = kind == "mounted";
					return !result.ok && result.message.find(mounted ? "It is in use, or a mounted folder"
						: "Its name, or that of a folder it is in, has the words") == 0
						&& result.message.find(mounted ? "Unmount it first" : "Rename that folder first") != std::string::npos;
				};
				CHECK(refused(removeOnConsole(*rig.ftp, game, true)));
				CHECK(refused(moveOnConsole(*rig.ftp, game, "/usb/moved", kScratch)));
				CHECK(!rig.server.hasFolder("/usb/moved"));
				CHECK(refused(chmodOnConsole(*rig.ftp, game, true, "777", true)));
				CHECK_EQ(rig.server.mode(game + "/eboot.bin"), std::string());
				CHECK_EQ(rig.server.mode("/mnt/roms/game.bin"), std::string());
				CHECK(rig.romsAreThere());
				if(kind != "link")
					CHECK_EQ(rig.server.file(game + "/eboot.bin"), std::string("eboot"));
			}
			// Empty, it goes: RMD alone takes it.
			Rig rig(true);
			rig.server.makeFolder(game);
			CHECK(removeOnConsole(*rig.ftp, game, true).ok);
			CHECK(!rig.server.hasFolder(game));
		}
	// Both answers in one is none either.
	Rig both(true);
	both.set(&test::FakeFtpServer::Faults::bothWords);
	CHECK(!removeOnConsole(*both.ftp, "/data/app", true).ok);
	CHECK(!moveOnConsole(*both.ftp, "/data/app", "/usb/app", kScratch).ok);
	CHECK(!chmodOnConsole(*both.ftp, "/data/app", true, "777", true).ok);
	CHECK(!both.server.hasFolder("/usb/app"));
	CHECK(both.server.hasFile("/data/app/one.bin"));
}

// The words alone, as ftpsrv and ps4-ftp say them, or with the path as it was asked: everything goes as before.
ORBISLINK_TEST(an_answer_with_no_path_or_the_one_asked_is_understood)
{
	for(const std::string refusal : { "%w", "%w.", "%a: %w", "%a/: %w", "%w: %a", "%w: %a/", "%w (%a)", "%a: %w (39)",
			"\"%a\": %w", "'%a/' %w", "RMD %a: %w: %a", "Cannot remove %a: %w", "`%a': %w", "%a - %w", "Can't remove %a, %w",
			"%a: %w (os error 39)", "%w (os error 39)", "ENOTEMPTY: %w, rmdir '%a'",
			"Could not delete dir %a: remove %a: %w", "Directory delete failed: remove %a: %w", "[Errno 39] %w: '%a'",
			"Can't remove directory: %w" })
		for(const bool ps4 : { false, true })
		{
			if(ps4 && refusal != "%w") // it never says the path
				continue;
			const auto start = [&](Rig &rig) {
				rig.refuseWith(refusal);
				if(ps4)
					rig.set(&test::FakeFtpServer::Faults::ps4);
				rig.server.putFile("/data/app/sub 2/three.bin", "three");
				rig.server.makeFolder("/data/app/sub 2");
			};
			Rig rig(true);
			start(rig);
			CHECK(removeOnConsole(*rig.ftp, "/data/app/", true).ok);
			CHECK(rig.server.under("/data/app").empty() && !rig.server.hasFolder("/data/app"));
			CHECK(rig.romsAreThere());
			// Moving and permissions ask in the same way.
			if(refusal != "%w" && refusal != "%a: %w" && refusal != "%a/: %w")
				continue;
			Rig move(true);
			start(move);
			if(ps4) // it says nothing clear of a link: that one stops the copy
				CHECK(removeOnConsole(*move.ftp, "/data/app/sub/roms", true).ok);
			CHECK(moveOnConsole(*move.ftp, "/data/app", "/usb/app", kScratch).ok);
			CHECK_EQ(move.server.file("/usb/app/sub/deep/two.bin"), std::string("two"));
			CHECK(!move.server.hasFolder("/data/app"));
			CHECK(move.romsAreThere());
			Rig modes(true);
			start(modes);
			if(ps4)
				CHECK(removeOnConsole(*modes.ftp, "/data/app/sub/roms", true).ok);
			CHECK(chmodOnConsole(*modes.ftp, "/data/app", true, "777", true).ok);
			CHECK_EQ(modes.server.mode("/data/app/sub/deep/two.bin"), std::string("777"));
		}
}

// The path a link leads to instead, with the words in a name the app never sees or not.
ORBISLINK_TEST(an_answer_about_another_path_is_none_and_says_what_to_do)
{
	const auto elsewhere = [](const FtpResult &result) {
		return !result.ok && result.message.find("Stopped for safety: this app is not sure what the console's answer means") == 0
			&& result.message.find("open the folder by its real path and delete, move or change it there") != std::string::npos;
	};
	for(const std::string drive : { "/mnt/not empty", "/mnt/not a directory", "/mnt/usual", "/data/drive2", "/data/drive 2" })
		for(const std::string refusal : { "%r: %w", "%r/: %w", "%w: %r", "\"%r\": %w", "%r: %w: %a",
				"%r: Operation not permitted" })
		{
			Rig rig(true);
			rig.refuseWith(refusal);
			rig.server.makeFolder(drive + "/app/game");
			rig.server.putFile(drive + "/app/one.bin", "one");
			rig.server.mountOn(drive + "/app/game");
			rig.server.putFile(drive + "/app/game/eboot.bin", "eboot");
			rig.server.putLink("/data/drive", drive);
			for(const std::string folder : { "/data/drive/app/game", "/data/drive/app" })
			{
				CHECK(elsewhere(removeOnConsole(*rig.ftp, folder, true)));
				if(refusal != "%r: %w")
					continue;
				CHECK(elsewhere(moveOnConsole(*rig.ftp, folder, "/usb/moved", kScratch)));
				CHECK(!rig.server.hasFolder("/usb/moved"));
				CHECK(elsewhere(chmodOnConsole(*rig.ftp, folder, true, "777", true)));
			}
			CHECK_EQ(rig.server.file(drive + "/app/game/eboot.bin"), std::string("eboot"));
			CHECK_EQ(rig.server.mode(drive + "/app/game/eboot.bin"), std::string());
			CHECK_EQ(rig.server.file(drive + "/app/one.bin"), std::string("one"));
		}
	// And there it goes, as the message says.
	Rig rig(true);
	rig.refuseWith("%r: %w");
	rig.server.putLink("/data/drive", "/mnt/roms");
	rig.server.makeFolder("/mnt/roms/sub");
	CHECK(elsewhere(removeOnConsole(*rig.ftp, "/data/drive/sub", true)));
	CHECK(rig.romsAreThere());
	CHECK(removeOnConsole(*rig.ftp, "/mnt/roms/sub", true).ok);
	CHECK(!rig.server.hasFolder("/mnt/roms/sub"));
}

// A server that resolves the link itself answers about where it leads, whose name may only go on from the link's.
ORBISLINK_TEST(a_path_that_only_starts_like_the_one_asked_is_another)
{
	for(const std::string real : { "/data/one2", "/data/one 2", "/data/one-old", "/data/one.old", "/data/one/2", "/data/One", "/x/data/one",
			"/data/one: Two", "/data/one, Two", "/data/one - Two", "/data/one' old", "/data/one: 2", "/data/one (2)", "/data/one directory",
			"/data/one.", "/data/one ", "/data/one:", "/data/one: Directory", "/data/one - Directory", "/data/one'",
			"mnt/usb0/games", "data/one", "mnt\\games", "games", "%2Fmnt%2Fgames" })
		for(const std::string refusal : { "%r: %w", "%r/: %w", "'%r': %w", "%w: %r", "%w (%r)", "Cannot remove %r: %w", "ENOTEMPTY: %w, rmdir '%r'", "%r is not empty",
				"-%r\r\n550 %w", "-Cannot remove %r:\r\n 550 or so\r\n550-\r\n550 %w", "-%w\r\n550-%r\r\n550 %w" })
		{
			Rig rig(true);
			rig.server.makeFolder("/data/one");
			rig.server.putFile("/data/one/one.bin", "one");
			rig.refuseWith(refusal, real);
			const FtpResult result = removeOnConsole(*rig.ftp, "/data/one", true);
			CHECK(!result.ok && result.message.find("Stopped for safety: this app is not sure what the console's answer means") == 0);
			CHECK(!moveOnConsole(*rig.ftp, "/data/one", "/usb/one", kScratch).ok);
			CHECK(rig.server.hasFile("/data/one/one.bin"));
			CHECK(!rig.server.hasFolder("/usb/one"));
		}
}

// A real link, to a folder whose name goes on from the link's own, at a server that goes through it by itself.
ORBISLINK_TEST(a_link_named_like_the_start_of_where_it_leads_keeps_what_is_there)
{
	for(const std::string real : { "/data/Ratchet: Deadlocked", "/data/Ratchet 2", "/data/Ratchet - Gladiator", "/data/Ratchet.", "/data/Ratchet: Directory",
			"/mnt/usb0/Ratchet" })
		for(const std::string refusal : { "%r: %w", "%w: %r", "'%r': %w", "ENOTEMPTY: %w, rmdir '%r'", "Could not delete dir %r: remove %r: %w", "%r is not empty",
				"-Cannot remove %r\r\n550 %w" })
		{
			Rig rig(true);
			rig.set(&test::FakeFtpServer::Faults::entersLinks);
			rig.refuseWith(refusal);
			rig.server.makeFolder(real);
			rig.server.putFile(real + "/save.bin", "save");
			rig.server.putLink("/data/Ratchet", real);
			for(const FtpResult &result : { removeOnConsole(*rig.ftp, "/data/Ratchet", true),
					moveOnConsole(*rig.ftp, "/data", "/usb/data", kScratch) })
				CHECK(!result.ok && result.message.find("Stopped for safety: this app is not sure what the console's answer means") != std::string::npos);
			CHECK_EQ(rig.server.file(real + "/save.bin"), std::string("save"));
			CHECK(!rig.server.hasFolder("/usb/data"));
			CHECK(rig.server.hasLink("/data/Ratchet"));
		}
}

// The path asked for with words of the server's own around it, on a real folder: understood, never "another path".
ORBISLINK_TEST(the_path_asked_for_in_a_sentence_is_understood)
{
	for(const std::string refusal : { "%a is not empty", "Directory %a is not empty.", "The directory %a/ is not empty" })
	{
		Rig rig(true);
		rig.refuseWith(refusal);
		rig.server.makeFolder("/data/one");
		rig.server.putFile("/data/one/one.bin", "one");
		CHECK(removeOnConsole(*rig.ftp, "/data/one", true).ok);
		CHECK(!rig.server.hasFolder("/data/one"));
	}
	for(const std::string refusal : { "%a is busy", "%a: Device busy", "Device busy: %a/" })
	{
		Rig rig(true);
		rig.refuseWith(refusal);
		const FtpResult result = removeOnConsole(*rig.ftp, "/data/app", true);
		CHECK(!result.ok && result.message.find("Unmount it first") != std::string::npos);
		CHECK(rig.server.hasFile("/data/app/one.bin"));
	}
}

// "Device busy" about a mounted folder whose real name has the words, said in every way a name can hide in it.
ORBISLINK_TEST(the_words_in_a_real_name_are_never_the_reason)
{
	for(const std::string &refusal : std::vector<std::string> { "\\mnt\\not empty\\app: Device busy", "Device busy: \\mnt\\not empty", "\\mnt\\usual: Directory not empty", "/data/one: Resource in use: not empty",
			"/data/one not empty: Device busy", "/data/one: not empty: Device busy", "Device busy: /data/one: not empty",
			"not empty: Device busy", "Device busy: not empty", "not empty: Operation not permitted",
			"%2Fmnt%2Fnot empty: Device busy", "/data/data/one/one not empty/data/one: Device busy",
			"x/data/one: Directory not empty", "not/data/one empty: Device busy", "not empty \xc3\xa9: 16",
			"\x01: Directory not empty", "Input/output error", "Remove failed: Directory not empty",
			"Directory not empty (" + std::string(300, '1') + ")" })
	{
		Rig rig(true);
		rig.server.makeFolder("/data/one");
		rig.server.putFile("/data/one/one.bin", "one");
		rig.refuseWith(refusal);
		CHECK(!removeOnConsole(*rig.ftp, "/data/one", true).ok);
		CHECK(!moveOnConsole(*rig.ftp, "/data/one", "/usb/one", kScratch).ok);
		CHECK(!chmodOnConsole(*rig.ftp, "/data/one", true, "777", true).ok);
		CHECK(rig.server.hasFile("/data/one/one.bin"));
		CHECK(!rig.server.hasFolder("/usb/one"));
		CHECK_EQ(rig.server.mode("/data/one/one.bin"), std::string());
	}
}

ORBISLINK_TEST(a_mounted_folder_is_neither_emptied_nor_moved)
{
	for(const bool machine : { false, true })
	{
		Rig rig(machine);
		rig.server.mountOn("/data/app/sub/game");
		rig.server.putFile("/data/app/sub/game/eboot.bin", "eboot");
		for(const char *from : { "/data/app/sub/game", "/data/app" })
		{
			const FtpResult moved = moveOnConsole(*rig.ftp, from, "/usb/moved", kScratch);
			CHECK(!moved.ok);
			CHECK(moved.message.find("It is in use, or a mounted folder") == 0);
			CHECK(!rig.server.hasFolder("/usb/moved")); // nothing was copied
			CHECK(rig.server.hasFile("/data/app/one.bin"));
			const FtpResult removed = removeOnConsole(*rig.ftp, from, true);
			CHECK(!removed.ok);
			CHECK(removed.message.find(from == std::string("/data/app") ? "Part of it was already deleted: It is in use"
																		 : "It is in use, or a mounted folder") == 0);
			CHECK(removed.message.find("/data/app/sub/game") != std::string::npos);
			CHECK_EQ(rig.server.file("/data/app/sub/game/eboot.bin"), std::string("eboot"));
			rig.server.putFile("/data/app/one.bin", "one"); // it may have gone before the stop
		}
	}
	// An empty one is not asked about before the copy: it stops the delete.
	Rig rig(true);
	rig.server.mountOn("/data/app/empty");
	const FtpResult moved = moveOnConsole(*rig.ftp, "/data/app", "/usb/app", kScratch);
	CHECK(!moved.ok);
	CHECK_EQ(moved.message, std::string("Copied, but the original could not be deleted: Nothing was deleted: It is in use, or a mounted "
		"folder (ShadowMountPlus, a USB drive): nothing in it was touched. Unmount it first: /data/app/empty "
		"(550 Device busy)"));
}

ORBISLINK_TEST(permissions_of_everything_inside_stop_at_links_and_mounted_folders)
{
	const auto roms = { "/mnt/roms", "/mnt/roms/sub", "/mnt/roms/game.bin", "/mnt/roms/sub/other.bin" };
	const auto app = { "/data/app", "/data/app/empty", "/data/app/one.bin", "/data/app/sub/deep/two.bin" };
	for(const bool machine : { false, true })
	{
		Rig rig(machine);
		CHECK(chmodOnConsole(*rig.ftp, "/data/app", true, "777", true).ok);
		for(const char *path : app)
			CHECK_EQ(rig.server.mode(path), std::string("777"));
		// Nothing goes with the question, not even an empty folder.
		CHECK(rig.server.hasFolder("/data/app/empty"));
		CHECK(rig.server.hasLink("/data/app/sub/roms"));
		const FtpResult link = chmodOnConsole(*rig.ftp, "/data/app/sub/roms", true, "777", true);
		CHECK(!link.ok && !link.final);
		CHECK_EQ(link.message, std::string("It is a link to another folder: change the permissions there "
			"(/data/app/sub/roms)"));
		for(const char *path : roms)
			CHECK_EQ(rig.server.mode(path), std::string());

		// Of what it cannot tell, nothing is changed.
		Rig mounted(machine);
		mounted.server.mountOn("/data/app/sub/game");
		mounted.server.putFile("/data/app/sub/game/eboot.bin", "eboot");
		Rig unsure(machine);
		unsure.set(&test::FakeFtpServer::Faults::ownWords);
		for(Rig *doubt : { &mounted, &unsure })
		{
			CHECK(!chmodOnConsole(*doubt->ftp, "/data/app", true, "777", true).ok);
			for(const char *path : app)
				CHECK_EQ(doubt->server.mode(path), std::string());
			CHECK(doubt->server.hasFolder("/data/app/empty"));
		}
	}
}

ORBISLINK_TEST(a_folder_moved_to_another_disk_leaves_what_its_links_lead_to)
{
	for(const bool machine : { false, true })
	{
		Rig rig(machine);
		bool throughPc = false;
		CHECK(moveOnConsole(*rig.ftp, "/data/app", "/usb/app", kScratch, nullptr, &throughPc).ok);
		CHECK(throughPc);
		CHECK_EQ(rig.server.file("/usb/app/sub/deep/two.bin"), std::string("two"));
		CHECK_EQ(rig.server.file("/usb/app/sub/roms/game.bin"), std::string("game"));
		CHECK(rig.server.hasFolder("/usb/app/empty"));
		CHECK(rig.romsAreThere());
		CHECK(rig.server.under("/data/app").empty());
		CHECK(!rig.server.hasFolder("/data/app"));
	}
	std::error_code ignored;
	std::filesystem::remove_all(kScratch, ignored);
}

// A list on the console is read, changed and written back: written from a read
// that failed, it would keep the new line and lose all the others.
ORBISLINK_TEST(one_at_a_time_a_copy_and_a_move_ask_what_they_always_asked)
{
	Rig rig(true);
	rig.server.makeFolder("/usb/void");
	CHECK(copyOnConsole(*rig.ftp, "/data/app", "/usb/copy", kScratch).ok);
	CHECK(moveOnConsole(*rig.ftp, "/data/app", "/usb/moved", kScratch).ok);
	std::string asked;
	for(const std::string &line : rig.server.log())
		asked += line + "|";
	CHECK_EQ(asked, std::string(
		"USER anonymous|PASS anonymous@orbislink|PWD|FEAT|CWD /|CWD usb|EPSV|TYPE A|MLSD|CWD /|CWD data|EPSV|"
		"MLSD|CWD /|CWD data|CWD app|EPSV|MLSD|CWD /|CWD data|CWD app|CWD empty|EPSV|MLSD|CWD /|CWD data|CWD app|"
		"CWD sub|EPSV|MLSD|CWD /|CWD data|CWD app|CWD sub|CWD deep|EPSV|MLSD|CWD /|CWD data|CWD app|CWD sub|"
		"CWD roms|EPSV|MLSD|CWD /|CWD data|CWD app|CWD sub|CWD roms|CWD sub|EPSV|MLSD|CWD /|MKD /usb/copy|"
		"MKD /usb/copy/empty|MKD /usb/copy/sub|MKD /usb/copy/sub/deep|CWD /|CWD data|CWD app|CWD sub|CWD deep|"
		"EPSV|TYPE I|SIZE two.bin|RETR two.bin|CWD /|CWD usb|CWD copy|CWD sub|CWD deep|EPSV|STOR two.bin|"
		"SIZE two.bin|REST 0|SIZE two.bin|REST 0|CWD /|MKD /usb/copy/sub/roms|MKD /usb/copy/sub/roms/sub|CWD /|"
		"CWD data|CWD app|CWD sub|CWD roms|CWD sub|EPSV|SIZE other.bin|RETR other.bin|CWD /|CWD usb|CWD copy|"
		"CWD sub|CWD roms|CWD sub|EPSV|STOR other.bin|SIZE other.bin|REST 0|SIZE other.bin|REST 0|CWD /|CWD data|"
		"CWD app|CWD sub|CWD roms|EPSV|SIZE game.bin|RETR game.bin|CWD /|CWD usb|CWD copy|CWD sub|CWD roms|EPSV|"
		"STOR game.bin|SIZE game.bin|REST 0|SIZE game.bin|REST 0|CWD /|CWD data|CWD app|EPSV|SIZE one.bin|"
		"RETR one.bin|CWD /|CWD usb|CWD copy|EPSV|STOR one.bin|SIZE one.bin|REST 0|SIZE one.bin|REST 0|CWD /|"
		"CWD usb|EPSV|TYPE A|MLSD|CWD /|RNFR /data/app|RNTO /usb/moved|USER anonymous|PASS anonymous@orbislink|"
		"PWD|CWD data|EPSV|TYPE A|MLSD|EPSV|MLSD|CWD /|CWD data|CWD app|EPSV|MLSD|CWD /|RMD /data/app|CWD /|"
		"CWD data|CWD app|CWD empty|EPSV|MLSD|CWD /|CWD data|CWD app|CWD sub|EPSV|MLSD|CWD /|RMD /data/app/sub|"
		"CWD /|CWD data|CWD app|CWD sub|CWD deep|EPSV|MLSD|CWD /|RMD /data/app/sub/deep|CWD /|CWD data|CWD app|"
		"CWD sub|CWD roms|EPSV|MLSD|CWD /|RMD /data/app/sub/roms|CWD /|CWD data|CWD app|CWD sub|CWD roms|CWD sub|"
		"EPSV|MLSD|CWD /|RMD /data/app/sub/roms/sub|MKD /usb/moved|MKD /usb/moved/empty|MKD /usb/moved/sub|"
		"MKD /usb/moved/sub/deep|CWD /|CWD data|CWD app|CWD sub|CWD deep|EPSV|TYPE I|SIZE two.bin|RETR two.bin|"
		"CWD /|CWD usb|CWD moved|CWD sub|CWD deep|EPSV|STOR two.bin|SIZE two.bin|REST 0|SIZE two.bin|REST 0|"
		"CWD /|MKD /usb/moved/sub/roms|MKD /usb/moved/sub/roms/sub|CWD /|CWD data|CWD app|CWD sub|CWD roms|"
		"CWD sub|EPSV|SIZE other.bin|RETR other.bin|CWD /|CWD usb|CWD moved|CWD sub|CWD roms|CWD sub|EPSV|"
		"STOR other.bin|SIZE other.bin|REST 0|SIZE other.bin|REST 0|CWD /|CWD data|CWD app|CWD sub|CWD roms|EPSV|"
		"SIZE game.bin|RETR game.bin|CWD /|CWD usb|CWD moved|CWD sub|CWD roms|EPSV|STOR game.bin|SIZE game.bin|"
		"REST 0|SIZE game.bin|REST 0|CWD /|CWD data|CWD app|EPSV|SIZE one.bin|RETR one.bin|CWD /|CWD usb|"
		"CWD moved|EPSV|STOR one.bin|SIZE one.bin|REST 0|SIZE one.bin|REST 0|CWD /|DELE /data/app|RMD /data/app|"
		"DELE /data/app/empty|DELE /data/app/sub|RMD /data/app/sub|DELE /data/app/sub/deep|"
		"RMD /data/app/sub/deep|DELE /data/app/sub/roms|DELE /data/app/one.bin|DELE /data/app/sub/deep/two.bin|"
		"RMD /data/app/sub/deep|RMD /data/app/sub|RMD /data/app|"));
}

namespace {

struct Several
{
	std::atomic<int> most { 4 };
	AtOnce atOnce { [this]() { return most.load(); } };
	std::mutex mutex;
	std::map<std::string, int64_t> files;
	ManyFiles many { &atOnce, [this](const std::string &file, int64_t done, int64_t) {
		std::lock_guard<std::mutex> lock(mutex);
		files[file] = done;
	} };
	FtpResult result;

	void run(const std::function<FtpResult(const ManyFiles &)> &job)
	{
		bool begun = false;
		atOnce.run([&]() -> AtOnce::Work {
			if(begun)
				return {};
			begun = true;
			return [&]() { result = job(many); };
		});
	}
};

void manyIn(Rig &rig, int files)
{
	rig.server.makeFolder("/data/big/sub/deep");
	for(int i = 0; i < files; ++i)
		rig.server.putFile(std::string("/data/big/") + (i % 2 ? "sub/deep/" : "") + std::to_string(i), std::string(3000, 'a') + std::to_string(i));
	FtpClient::Config config = rig.ftp->config();
	config.atOnce = std::make_shared<std::atomic<int>>(4);
	rig.ftp->setConfig(config);
}

int wholeIn(const Rig &rig, const std::string &folder, int files)
{
	int out = 0;
	for(int i = 0; i < files; ++i)
		out += rig.server.file(folder + (i % 2 ? "/sub/deep/" : "/") + std::to_string(i)) == std::string(3000, 'a') + std::to_string(i);
	return out;
}

bool leftInScratch()
{
	std::error_code ec;
	return std::filesystem::directory_iterator(std::filesystem::u8path(kScratch), ec) != std::filesystem::directory_iterator();
}

} // namespace

ORBISLINK_TEST(a_folder_is_moved_several_files_at_a_time_and_goes_once_all_are_there)
{
	Rig rig(true);
	rig.faults.readDelayMs = 20;
	rig.server.setFaults(rig.faults);
	manyIn(rig, 20);
	Several several;
	int64_t last = 0, told = 0;
	several.run([&](const ManyFiles &many) {
		return moveOnConsole(*rig.ftp, "/data/big", "/usb/big", kScratch, [&](int64_t done, int64_t total) {
			last = done;
			told = total;
			return true;
		}, nullptr, nullptr, many);
	});
	CHECK(several.result.ok);
	CHECK_EQ(rig.server.mostFiles(), 4);
	CHECK_EQ(wholeIn(rig, "/usb/big", 20), 20);
	CHECK(!rig.server.hasFolder("/data/big"));
	CHECK_EQ(last, told);
	CHECK_EQ(several.files.size(), static_cast<size_t>(20));
	for(const auto &[file, done] : several.files)
		CHECK_EQ(done, static_cast<int64_t>(-1));
	CHECK(!leftInScratch());
}

ORBISLINK_TEST(a_move_of_several_that_fails_or_is_cancelled_keeps_the_original)
{
	for(const bool cancel : { false, true })
	{
		Rig rig(true);
		rig.faults.readDelayMs = 10;
		if(!cancel)
			rig.faults.refusedName = "7";
		rig.server.setFaults(rig.faults);
		manyIn(rig, 20);
		Several several;
		std::atomic<int> asked { 0 };
		several.run([&](const ManyFiles &many) {
			return moveOnConsole(*rig.ftp, "/data/big", "/usb/big", kScratch,
				[&](int64_t, int64_t) { return !cancel || ++asked < 20; }, nullptr, nullptr, many);
		});
		CHECK(!several.result.ok);
		CHECK_EQ(several.result.cancelled, cancel);
		CHECK_EQ(wholeIn(rig, "/data/big", 20), 20);
		// What is there is whole: the half-sent ones were taken off.
		for(const std::string &path : rig.server.under("/usb/big"))
			if(path.back() != '/')
				CHECK_EQ(rig.server.file(path), rig.server.file("/data" + path.substr(4)));
		CHECK(!leftInScratch());
	}
}

ORBISLINK_TEST(a_console_that_takes_fewer_is_moved_as_many_as_it_takes)
{
	for(const char *word : { "421 too many connections", "530 too many users", "" })
	{
		Rig rig(true);
		rig.faults.most = 2;
		rig.faults.tooMany = word;
		rig.faults.readDelayMs = rig.faults.blockDelayMs = 5;
		rig.server.setFaults(rig.faults);
		manyIn(rig, 20);
		std::atomic<int> refused { 0 };
		FtpClient::Config config = rig.ftp->config();
		config.maxRetries = 4;
		config.tookFewer = [&]() { ++refused; };
		rig.ftp->setConfig(config);
		Several several;
		several.run([&](const ManyFiles &many) {
			return moveOnConsole(*rig.ftp, "/data/big", "/usb/big", kScratch, nullptr, nullptr, nullptr, many);
		});
		CHECK_EQ(several.result.message, std::string());
		CHECK_EQ(wholeIn(rig, "/usb/big", 20), 20);
		CHECK(!rig.server.hasFolder("/data/big"));
		CHECK(refused > 0);
		// The server frees a place a moment before this side sees that file end: one more than it takes may be counted.
		const int most = FtpClient::mostLetIn(config);
		CHECK(most == 2 || most == 3);
		CHECK(rig.server.sentAway() <= 30);
	}
}

// The files it took end long before the others stop waiting for a word, or for their size.
ORBISLINK_TEST(small_files_all_arrive_however_few_the_console_takes)
{
	struct Case
	{
		int takes, most;
		bool silent;
	};
	for(const Case &one : { Case { 1, 4, true }, Case { 3, 10, true }, Case { 1, 10, false } })
	{
		Rig rig(true);
		rig.faults.most = one.takes;
		rig.faults.awayInSilence = one.silent;
		rig.server.setFaults(rig.faults);
		manyIn(rig, 12);
		FtpClient::Config config = rig.ftp->config();
		config.atOnce = std::make_shared<std::atomic<int>>(one.most);
		config.connectTimeoutSeconds = 1;
		config.maxRetries = 3;
		rig.ftp->setConfig(config);
		Several several;
		several.most = one.most;
		several.run([&](const ManyFiles &many) {
			return moveOnConsole(*rig.ftp, "/data/big", "/usb/big", kScratch, nullptr, nullptr, nullptr, many);
		});
		CHECK_EQ(several.result.message, std::string());
		CHECK_EQ(wholeIn(rig, "/usb/big", 12), 12);
		CHECK(!rig.server.hasFolder("/data/big"));
	}
}

// Another app has the only place for a while, and every file is sent away.
ORBISLINK_TEST(how_many_a_console_takes_is_not_forgotten_while_none_gets_in)
{
	Rig rig(true);
	rig.faults.most = 1;
	rig.server.setFaults(rig.faults);
	const std::string local = kScratch + "/taken.bin";
	std::filesystem::create_directories(std::filesystem::u8path(kScratch));
	std::ofstream(std::filesystem::u8path(local), std::ios::binary) << std::string(3000, 'a');
	FtpClient::Config config = rig.ftp->config();
	config.atOnce = std::make_shared<std::atomic<int>>(10);
	std::atomic<int> fewer { 0 };
	config.tookFewer = [&]() { ++fewer; };
	const auto upload = [&](const std::string &name, int retries) {
		config.maxRetries = retries;
		FtpClient ftp(config); // its idle connections go with it
		std::atomic<int> arrived { 0 };
		std::vector<std::thread> files;
		for(int i = 0; i < 8; ++i)
			files.emplace_back([&, i]() { arrived += ftp.upload(local, "/usb/" + name + std::to_string(i)).ok ? 1 : 0; });
		for(std::thread &file : files)
			file.join();
		return arrived.load();
	};
	CHECK_EQ(upload("before", 6), 8);
	// The place is free a moment after the last one leaves: this one is in once it is greeted.
	socket_t other = ORBISLINK_INVALID_SOCKET;
	for(int i = 0; i < 50 && other == ORBISLINK_INVALID_SOCKET; ++i)
	{
		other = connectTcp("127.0.0.1", rig.server.port(), 2000);
		char word[3] = {};
		if(::recv(other, word, sizeof word, MSG_WAITALL) == 3 && word[0] == '2')
			break;
		closeSocketHandle(other);
		other = ORBISLINK_INVALID_SOCKET;
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
	CHECK(other != ORBISLINK_INVALID_SOCKET);
	CHECK_EQ(upload("meanwhile", 1), 0);
	closeSocketHandle(other);
	fewer = 0;
	CHECK_EQ(upload("after", 6), 8);
	CHECK(fewer <= 2); // one more than it takes may have been counted in: see above. Forgotten, it goes from 9 to 1 again.
	std::error_code ec;
	std::filesystem::remove(std::filesystem::u8path(local), ec);
}

// A PS5's: one client renames and looks, another copies.
ORBISLINK_TEST(the_client_that_copies_finds_the_places_of_the_other_free)
{
	Rig rig(true);
	rig.faults.most = 4;
	rig.faults.readDelayMs = 20;
	rig.server.setFaults(rig.faults);
	manyIn(rig, 20);
	rig.server.makeFolder("/mnt/usb0");
	FtpClient stored(rig.ftp->config());
	Several several;
	several.run([&](const ManyFiles &many) {
		return moveOnConsole(*rig.ftp, "/data/big", "/mnt/usb0/big", kScratch, nullptr, nullptr, &stored, many);
	});
	CHECK_EQ(several.result.message, std::string());
	CHECK_EQ(rig.server.mostFiles(), 4);
	CHECK_EQ(rig.server.sentAway(), 0);
}

ORBISLINK_TEST(after_several_no_connection_is_left_in_the_way_of_another)
{
	Rig rig(true);
	rig.faults.most = 4;
	rig.faults.readDelayMs = 20;
	rig.server.setFaults(rig.faults);
	manyIn(rig, 12);
	FtpClient::Config config = rig.ftp->config();
	config.maxRetries = 3;
	rig.ftp->setConfig(config);
	Several several;
	several.run([&](const ManyFiles &many) { return copyOnConsole(*rig.ftp, "/data/big", "/usb/big", kScratch, nullptr, many); });
	CHECK_EQ(several.result.message, std::string());
	std::this_thread::sleep_for(std::chrono::milliseconds(200)); // the server sees them go
	const int before = rig.server.sentAway();
	FtpClient another(rig.ftp->config());
	std::vector<FtpEntry> entries;
	CHECK(another.list("/data", &entries).ok);
	CHECK_EQ(rig.server.sentAway(), before);
}

// Connected, and not a word: a console asleep, or whose server has no thread left for one more.
ORBISLINK_TEST(a_console_asleep_is_noticed_as_soon_with_ten_as_with_one)
{
	double took[2] = { 0, 0 };
	for(const int most : { 1, 10 })
	{
		Rig rig(true);
		manyIn(rig, 20);
		FtpClient::Config config = rig.ftp->config();
		config.maxRetries = 2;
		config.connectTimeoutSeconds = 1;
		config.atOnce = std::make_shared<std::atomic<int>>(most);
		rig.ftp->setConfig(config);
		std::atomic<bool> asleep { false };
		rig.faults.readDelayMs = 100;
		rig.faults.mute = &asleep;
		rig.server.setFaults(rig.faults);
		Several several;
		several.most = most;
		std::chrono::steady_clock::time_point at;
		std::thread sleeps([&]() {
			while(rig.server.count("RETR") < 2)
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
			at = std::chrono::steady_clock::now();
			asleep = true;
			rig.server.hangUp();
		});
		several.run([&](const ManyFiles &many) { return copyOnConsole(*rig.ftp, "/data/big", "/usb/big", kScratch, nullptr, many); });
		took[most > 1] = std::chrono::duration<double>(std::chrono::steady_clock::now() - at).count();
		sleeps.join();
		CHECK(!several.result.ok);
	}
	std::cout << "a console asleep: said after " << took[0] << " s with one, " << took[1] << " s with ten\n";
	// With ten there are two more rounds of a second, asking for fewer connections, and a second for who still deletes:
	// what this keeps out is ten waits one after the other.
	CHECK(took[1] < took[0] * 1.5 + 5);
}

ORBISLINK_TEST(another_file_begins_only_with_room_here_for_all_of_them)
{
	static int64_t free = 0;
	// A disk that fills as it is written: what is there counts whole, as some of it may still be on its way to the disk.
	const orbislink_test::Instead instead(freeBytesOn, [](const std::string &folder) {
		int64_t room = free;
		std::error_code ec;
		for(const auto &entry : std::filesystem::directory_iterator(std::filesystem::u8path(folder), ec))
			if(entry.path().filename().u8string().rfind("moving", 0) == 0)
				room -= 3001;
		return room;
	});
	for(const int files : { 1, 2 })
	{
		free = 64 * 1024 * 1024 + (files == 1 ? 3100 : 3 * 3100); // beside one under way, counted twice at most: none, or one
		Rig rig(true);
		rig.faults.readDelayMs = 20;
		rig.server.setFaults(rig.faults);
		manyIn(rig, 12);
		Several several;
		several.run([&](const ManyFiles &many) { return copyOnConsole(*rig.ftp, "/data/big", "/usb/big", kScratch, nullptr, many); });
		CHECK_EQ(several.result.message, std::string());
		CHECK_EQ(wholeIn(rig, "/usb/big", 12), 12);
		CHECK(rig.server.mostFiles() >= files && rig.server.mostFiles() < 4);
		if(files == 1)
			CHECK_EQ(rig.server.mostFiles(), 1);
	}
}

ORBISLINK_TEST(a_listing_kept_out_by_the_copies_says_so)
{
	// Sent away, or left connected without a word.
	for(const bool silent : { false, true })
	{
		Rig rig(true);
		std::atomic<bool> mute { false };
		rig.faults.readDelayMs = 200;
		rig.faults.most = 4;
		rig.faults.mute = &mute;
		rig.server.setFaults(rig.faults);
		manyIn(rig, 4);
		for(int i = 0; i < 4; ++i)
			rig.server.putFile(std::string("/data/big/") + (i % 2 ? "sub/deep/" : "") + std::to_string(i), std::string(1 << 20, 'z'));
		Several several;
		std::thread copy([&]() {
			several.run([&](const ManyFiles &many) { return copyOnConsole(*rig.ftp, "/data/big", "/usb/big", kScratch, nullptr, many); });
		});
		while(rig.server.count("RETR") < 4 || rig.server.sent() < 8 * 64 * 1024)
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		mute = silent;
		FtpClient::Config config = rig.ftp->config();
		config.connectTimeoutSeconds = 1;
		FtpClient other(config);
		std::vector<FtpEntry> entries;
		const FtpResult listed = other.list("/data", &entries);
		mute = false;
		copy.join();
		CHECK(!listed.ok);
		CHECK(listed.message.find("The copies under way") == 0);
		std::cout << "kept out: " << listed.message << "\n";
		CHECK_EQ(several.result.message, std::string());
	}
}

ORBISLINK_TEST(what_is_left_in_part_on_a_console_gone_is_said)
{
	Rig rig(true);
	manyIn(rig, 8);
	rig.faults.blockDelayMs = 50;
	rig.server.setFaults(rig.faults);
	rig.server.putFile("/data/big/0", std::string(4000000, 'z'));
	Several several;
	std::thread gone([&]() {
		while(rig.server.count("STOR 0") < 1 || rig.server.received() < 200000)
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		rig.server.stop();
	});
	several.run([&](const ManyFiles &many) { return copyOnConsole(*rig.ftp, "/data/big", "/usb/big", kScratch, nullptr, many); });
	gone.join();
	CHECK(!several.result.ok);
	CHECK(rig.server.hasFile("/usb/big/0"));
	CHECK(several.result.message.find("/usb/big/0") != std::string::npos);
	CHECK(several.result.message.find("only in part") != std::string::npos);
}

ORBISLINK_TEST(a_listing_does_not_wait_for_the_files_under_way)
{
	Rig rig(true);
	rig.faults.readDelayMs = 400;
	rig.server.setFaults(rig.faults);
	manyIn(rig, 8);
	Several several;
	std::thread copy([&]() {
		several.run([&](const ManyFiles &many) { return copyOnConsole(*rig.ftp, "/data/big", "/usb/big", kScratch, nullptr, many); });
	});
	while(rig.server.count("RETR") < 4)
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	const auto start = std::chrono::steady_clock::now();
	std::vector<FtpEntry> entries;
	const bool listed = rig.ftp->list("/data", &entries).ok;
	const auto took = std::chrono::steady_clock::now() - start;
	copy.join();
	CHECK(listed);
	CHECK(took < std::chrono::milliseconds(300));
	CHECK_EQ(wholeIn(rig, "/usb/big", 8), 8);
}

ORBISLINK_TEST(copies_run_beside_each_other_do_not_share_a_file_here)
{
	Rig rig(true);
	rig.faults.readDelayMs = 10;
	rig.server.setFaults(rig.faults);
	manyIn(rig, 10);
	FtpResult one, two;
	std::thread other([&]() { one = copyOnConsole(*rig.ftp, "/data/big", "/usb/one", kScratch); });
	two = copyOnConsole(*rig.ftp, "/data/big", "/usb/two", kScratch);
	other.join();
	CHECK(one.ok && two.ok);
	CHECK_EQ(wholeIn(rig, "/usb/one", 10), 10);
	CHECK_EQ(wholeIn(rig, "/usb/two", 10), 10);
}

ORBISLINK_TEST(a_list_that_could_not_be_read_is_not_written)
{
	Rig rig(false);
	const std::string list = "/data/ps5_autoloader/autoload.txt";
	const auto add = [&rig, &list]() {
		return rig.ftp->editText(list, [](const std::string &text) { return text + "new.elf\n"; }).ok;
	};
	// Not there, nor its folder's folder: an empty one to start from.
	std::string text = "x";
	CHECK(rig.ftp->readText(list, &text).ok);
	CHECK_EQ(text, std::string());
	rig.server.makeFolder("/data/ps5_autoloader");
	CHECK(add());
	CHECK_EQ(rig.server.file(list), std::string("new.elf\n"));

	const std::string mine = "first.elf\n!2000\nsecond.elf\n";
	for(const std::string answer : { "451 read error", "550 Permission denied", "cut" })
	{
		rig.server.putFile(list, mine);
		test::FakeFtpServer::Faults faults;
		faults.brokenRead = answer != "cut";
		faults.cutRead = answer == "cut";
		faults.readRefusal = answer;
		rig.server.setFaults(faults);
		CHECK(!add());
		CHECK(!rig.ftp->readText(list, &text).ok);
		CHECK_EQ(rig.server.file(list), mine);
	}
	rig.server.setFaults({});
	CHECK(add());
	CHECK_EQ(rig.server.file(list), mine + "new.elf\n");
	const size_t written = rig.server.count("STOR");
	CHECK(rig.ftp->editText(list, [](const std::string &same) { return same; }).ok);
	CHECK_EQ(rig.server.count("STOR"), written);
}

// A listing leaves out a file that is there: it is asked for itself, on a server without SIZE too.
ORBISLINK_TEST(what_a_listing_leaves_out_is_not_missing)
{
	Rig rig(false);
	const std::string list = "/data/ps5_autoloader/autoload.txt", sent = "autoload.txt.orbislink-" + installationId() + "-new";
	rig.server.makeFolder("/data/ps5_autoloader");
	rig.server.putFile(list, "first.elf\n");
	CHECK(rig.ftp->isThere(list));
	CHECK(!rig.ftp->isThere(list + ".none"));
	const auto add = [&rig, &list]() {
		return rig.ftp->editText(list, [](const std::string &text) { return text + "new.elf\n"; }).ok;
	};
	test::FakeFtpServer::Faults faults;
	faults.noSize = true;
	rig.server.setFaults(faults);
	CHECK(rig.ftp->isThere(list) && !rig.ftp->isThere(list + ".none"));
	faults.noSize = false;
	faults.instead = [](const std::string &line) { return std::string(line.rfind("SIZE", 0) == 0 || line.rfind("RETR", 0) == 0 ? "451 busy" : ""); };
	rig.server.setFaults(faults);
	CHECK(rig.ftp->isThere(list + ".none")); // no clear answer
	// A server that says 0 bytes of what is not there: a list can still be begun, and what moved without an answer did.
	faults.instead = [](const std::string &line) {
		return std::string(line.rfind("SIZE", 0) == 0 && line.rfind(".none") == line.size() - 5 ? "213 0" : "");
	};
	faults.unanswered = [](const std::string &line) { return line.find("/moved") != std::string::npos; };
	rig.server.setFaults(faults);
	CHECK(!rig.ftp->isThere(list + ".none"));
	CHECK(rig.ftp->editText(list + ".none", [](const std::string &text) { return text + "new.elf\n"; }).ok);
	rig.server.makeFolder("/data/x.none");
	CHECK(rig.ftp->moveThere("/data/x.none", "/data/moved").ok);
	faults.instead = nullptr;
	faults.unanswered = nullptr;
	// Refused for a moment, and left out: not an empty list to begin again.
	faults.hidden = "autoload.txt";
	faults.brokenRead = true;
	faults.readRefusal = "550 busy";
	rig.server.setFaults(faults);
	CHECK(!add());
	CHECK_EQ(rig.server.file(list), std::string("first.elf\n"));
	// The new one could not take its place, and is left out: not said to be done.
	faults = {};
	faults.hidden = sent;
	faults.noRenameOver = true;
	rig.server.setFaults(faults);
	CHECK(add());
	CHECK_EQ(rig.server.file(list), std::string("first.elf\nnew.elf\n"));
}

ORBISLINK_TEST(a_list_is_never_written_in_place_and_one_left_aside_stops_it)
{
	Rig rig(false);
	const std::string list = "/data/ps5_autoloader/autoload.txt";
	const auto add = [&rig, &list]() {
		return rig.ftp->editText(list, [](const std::string &text) { return text + "new.elf\n"; }).ok;
	};
	rig.server.makeFolder("/data/ps5_autoloader");
	rig.server.putFile(list, "first.elf\n");
	std::string into;
	test::FakeFtpServer::Faults faults;
	faults.instead = [&into](const std::string &line) {
		if(line.rfind("STOR", 0) == 0)
			into = line;
		return std::string();
	};
	rig.server.setFaults(faults);
	CHECK(add());
	CHECK(endsWith(into, "autoload.txt.orbislink-" + installationId() + "-new"));
	CHECK_EQ(rig.server.file(list), std::string("first.elf\nnew.elf\n"));

	// The app stopped with the list moved aside, or the person deleted it: only the person knows, and its lines are not lost.
	const std::string aside = list + ".orbislink-" + installationId() + "-old";
	CHECK(rig.ftp->rename(list, aside).ok);
	CHECK(!add());
	CHECK_EQ(rig.server.file(aside), std::string("first.elf\nnew.elf\n"));
	CHECK_EQ(rig.server.under("/data/ps5_autoloader").size(), static_cast<size_t>(1));
	CHECK(rig.ftp->rename(aside, list).ok);
	CHECK(add());
	CHECK_EQ(rig.server.file(list), std::string("first.elf\nnew.elf\nnew.elf\n"));
}

TEST_MAIN()

namespace {

// A program of a PS5, as its disk has it.
const std::string kProgram = std::string("\x54\x14\xF5\xEE", 4) + "header, and the rest of a program";

// A game on /data and what copies from a PS5: a client of its own that has the files sent as they are.
struct Ps5
{
	Rig rig { true };
	std::unique_ptr<FtpClient> stored;

	explicit Ps5(test::FakeFtpServer::Faults::Decrypts decrypts)
	{
		rig.faults.decrypts = decrypts;
		rig.server.setFaults(rig.faults);
		rig.server.makeFolder("/data/game/sce_module");
		rig.server.makeFolder("/mnt/usb0");
		rig.server.putFile("/data/game/eboot.bin", kProgram);
		rig.server.putFile("/data/game/sce_module/libc.prx", kProgram + ".");
		rig.server.putFile("/data/game/data.bin", "data");
		FtpClient::Config config = rig.ftp->config();
		config.asStored = true;
		config.maxRetries = 2;
		stored = std::make_unique<FtpClient>(config);
	}
	FtpResult move(const std::string &to, bool *throughPc = nullptr)
	{
		return moveOnConsole(*rig.ftp, "/data/game", to, kScratch, nullptr, throughPc, stored.get());
	}
	bool isWhole(const std::string &folder) const
	{
		return rig.server.file(folder + "/eboot.bin") == kProgram && rig.server.file(folder + "/sce_module/libc.prx") == kProgram + "."
			&& rig.server.file(folder + "/data.bin") == "data";
	}
};

using Faults = test::FakeFtpServer::Faults;

} // namespace

ORBISLINK_TEST(a_ps5s_programs_moved_or_copied_through_this_pc_are_what_they_were)
{
	for(const Faults::Decrypts decrypts : { Faults::No, Faults::On, Faults::Off, Faults::Whole })
	{
		Ps5 ps5(decrypts);
		CHECK(copyOnConsole(*ps5.stored, "/data/game", "/data/copy", kScratch).ok);
		CHECK(ps5.isWhole("/data/copy"));
		CHECK(ps5.isWhole("/data/game"));
		CHECK(ps5.move("/mnt/usb0/game").ok);
		CHECK(ps5.isWhole("/mnt/usb0/game"));
		CHECK(!ps5.rig.server.hasFolder("/data/game"));
		// Once for the connection that all of it used: twice where it began off, and no more where it is not known.
		CHECK_EQ(ps5.rig.server.count("SELF"), decrypts == Faults::Off ? 2 : 1);
	}
}

ORBISLINK_TEST(a_ps5_that_only_sends_programs_decrypted_keeps_them_where_they_are)
{
	Ps5 ps5(Faults::Stuck);
	const FtpResult moved = ps5.move("/mnt/usb0/game"), copied = copyOnConsole(*ps5.stored, "/data/game", "/data/copy", kScratch);
	for(const FtpResult &result : { moved, copied })
	{
		CHECK(!result.ok);
		CHECK(result.message.find("decrypted") != std::string::npos);
	}
	CHECK(ps5.isWhole("/data/game"));
	CHECK(ps5.rig.server.under("/mnt/usb0").empty());
	CHECK(!ps5.rig.server.hasFolder("/data/copy"));
	CHECK_EQ(ps5.rig.server.count("STOR"), 0);
}

// Another program turns it on again half way, on a server with one switch for all: the sizes no longer agree.
ORBISLINK_TEST(a_copy_that_began_to_come_decrypted_does_not_take_the_original_away)
{
	Ps5 ps5(Faults::Whole);
	std::atomic<bool> done { false };
	ps5.rig.faults.instead = [&](const std::string &line) {
		if(line.rfind("STOR", 0) == 0 && !done.exchange(true))
			CHECK(ps5.rig.ftp->command("SELF ON").ok);
		return std::string();
	};
	ps5.rig.server.setFaults(ps5.rig.faults);
	CHECK(!ps5.move("/mnt/usb0/game").ok);
	CHECK(done.load());
	CHECK(ps5.isWhole("/data/game"));
}

ORBISLINK_TEST(only_between_two_drives_of_a_ps5_is_no_rename_tried)
{
	for(const auto &[to, renames, through] : { std::tuple("/data/games", 1, false), std::tuple("/mnt/usb0/game", 0, true),
			std::tuple("/usb/game", 1, true) }) // a folder that says no drive
	{
		Ps5 ps5(Faults::On);
		bool throughPc = !through;
		CHECK(ps5.move(to, &throughPc).ok);
		CHECK(ps5.isWhole(to));
		CHECK_EQ(throughPc, through);
		CHECK_EQ(ps5.rig.server.count("RNFR"), renames);
		CHECK_EQ(ps5.rig.server.count("SELF"), through ? 1 : 0); // a rename needs none of it
	}
	// A PS4, or a console not known to be a PS5: the rename first, and never a word of SELF.
	Ps5 ps4(Faults::No);
	CHECK(moveOnConsole(*ps4.rig.ftp, "/data/game", "/mnt/usb0/game", kScratch).ok);
	CHECK(ps4.isWhole("/mnt/usb0/game"));
	CHECK_EQ(ps4.rig.server.count("RNFR"), 1);
	CHECK_EQ(ps4.rig.server.count("SELF"), 0);
}

// The server closed the connection at rest, and libcurl makes another by itself: that one sends programs decrypted.
ORBISLINK_TEST(a_new_connection_is_told_too_before_anything_is_asked_on_it)
{
	Ps5 ps5(Faults::On);
	int64_t size = -1;
	CHECK(ps5.stored->remoteSize("/data/game/eboot.bin", &size).ok);
	CHECK_EQ(size, static_cast<int64_t>(kProgram.size()));
	ps5.rig.server.hangUp();
	std::this_thread::sleep_for(std::chrono::milliseconds(200)); // for libcurl to see it closed
	const std::string local = kScratch + "-eboot.bin";
	CHECK(ps5.stored->download("/data/game/eboot.bin", local).ok);
	CHECK_EQ(fileSize(local), static_cast<int64_t>(kProgram.size()));
	std::filesystem::remove(local);
	CHECK_EQ(ps5.rig.server.count("SELF"), 2);
}

ORBISLINK_TEST(only_a_server_that_takes_self_and_does_not_say_it_is_off_stops_a_copy)
{
	for(const auto &[answer, goesOn] : { std::tuple("500 unknown", true), std::tuple("202 superfluous", true),
			std::tuple("501 Syntax error in parameters", true), std::tuple("504 not for that parameter", true),
			std::tuple("550 Unknown command", true), std::tuple("200 OK", false), std::tuple("200 mode enabled", false),
			std::tuple("550 told once already", false) })
	{
		Ps5 ps5(Faults::No);
		std::atomic<bool> on { answer == std::string("550 told once already") }; // it said that it is on, and refuses then
		ps5.rig.faults.instead = [&, said = std::string(answer)](const std::string &line) {
			return line.rfind("SELF", 0) != 0 ? std::string() : on.exchange(false) ? "200 enabled" : said;
		};
		ps5.rig.server.setFaults(ps5.rig.faults);
		const FtpResult moved = ps5.move("/mnt/usb0/game");
		CHECK_EQ(moved.ok, goesOn);
		CHECK(ps5.isWhole(goesOn ? "/mnt/usb0/game" : "/data/game"));
		CHECK_EQ(moved.message.find(answer) != std::string::npos, !goesOn);
	}
}

ORBISLINK_TEST(cancel_is_heard_while_the_server_does_not_answer_self)
{
	std::atomic<bool> held { true };
	Ps5 ps5(Faults::On);
	ps5.rig.faults.instead = [&](const std::string &line) {
		for(int i = 0; i < 2200 && held && line.rfind("SELF", 0) == 0; ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		return std::string();
	};
	ps5.rig.server.setFaults(ps5.rig.faults);
	const FtpProgressCallback cancel = [](int64_t, int64_t) { return false; };
	const auto began = std::chrono::steady_clock::now();
	CHECK(ps5.stored->download("/data/game/eboot.bin", kScratch + "-eboot.bin", cancel).cancelled);
	CHECK(copyOnConsole(*ps5.stored, "/data/game", "/data/copy", kScratch, cancel).cancelled);
	CHECK(moveOnConsole(*ps5.rig.ftp, "/data/game", "/mnt/usb0/game", kScratch, cancel, nullptr, ps5.stored.get()).cancelled);
	CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(10)); // it waits 20 s for the answer
	CHECK(ps5.isWhole("/data/game"));
	held = false;
	std::filesystem::remove(kScratch + "-eboot.bin");
}

// Another program has it on, on a server with one switch for all: the size said is another, and would add up all the same.
ORBISLINK_TEST(a_part_of_a_ps5s_program_is_never_gone_on_from)
{
	Ps5 ps5(Faults::Whole);
	const std::string local = kScratch + "-eboot.bin", half = kProgram.substr(0, 20);
	std::ofstream(local, std::ios::binary) << test::FakeFtpServer::decrypted(half);
	CHECK(ps5.stored->download("/data/game/eboot.bin", local, nullptr, true).ok);
	std::stringstream here;
	here << std::ifstream(local, std::ios::binary).rdbuf();
	CHECK_EQ(here.str(), kProgram);
	ps5.rig.server.putFile("/data/new.bin", half);
	CHECK(ps5.rig.ftp->command("SELF ON").ok);
	ps5.stored->upload(local, "/data/new.bin", nullptr, true);
	CHECK_EQ(ps5.rig.server.file("/data/new.bin"), kProgram);
	std::filesystem::remove(local);
}
