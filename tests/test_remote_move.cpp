// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Deleting and moving folders of the console, against an FTP server in memory
// that answers as ftpsrv does: LIST and MLSD show a link to a folder, and a
// mounted folder, as a plain folder; DELE is remove(), RMD is rmdir(). A link
// goes as a link, and what it leads to, or what is mounted, is never touched.
#include "fake_ftp_server.h"
#include "orbislink/ftp/remote_move.h"
#include "test_support.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>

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

ORBISLINK_TEST(a_link_the_console_does_not_delete_stops_it)
{
	Rig rig(true);
	rig.set(&test::FakeFtpServer::Faults::keepsLinks);
	const FtpResult result = removeOnConsole(*rig.ftp, "/data/app", true);
	CHECK(!result.ok);
	const std::string why = "It is a link the console did not delete; what it leads to was not touched: "
		"/data/app/sub/roms (550 Not a directory)";
	CHECK_EQ(result.message, why);
	CHECK(rig.romsAreThere());

	// After a move through this PC: what was copied through it is not deleted through it.
	Rig move(true);
	move.set(&test::FakeFtpServer::Faults::keepsLinks);
	const FtpResult moved = moveOnConsole(*move.ftp, "/data/app", "/usb/app", kScratch);
	CHECK(!moved.ok);
	CHECK_EQ(moved.message, "Copied, but the original could not be deleted: " + why);
	CHECK_EQ(move.server.file("/usb/app/sub/roms/game.bin"), std::string("game"));
	CHECK(move.romsAreThere());
	CHECK(move.server.hasFile("/data/app/sub/deep/two.bin"));
}

// What a PS4 with ftpsrv answered, word for word, when the app deleted this
// folder (2026-12-23).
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
		CHECK_EQ(result.message, std::string("The console did not say whether it is a folder or a link: nothing in it "
			"was touched: /data/app/sub/roms (550 Could not delete the directory.)"));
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

ORBISLINK_TEST(a_file_whose_name_ends_in_a_space_is_the_one_downloaded)
{
	for(const bool machine : { false, true })
	{
		Rig rig(machine);
		rig.server.makeFolder("/data/pair");
		rig.server.putFile("/data/pair/save.bin", "one");
		rig.server.putFile("/data/pair/save.bin ", "another");
		std::vector<FtpEntry> entries;
		CHECK(rig.ftp->list("/data/pair", &entries).ok);
		CHECK_EQ(entries.size(), size_t(2));
		for(const FtpEntry &entry : entries)
		{
			std::filesystem::create_directories(kScratch);
			const std::string local = kScratch + "/got.bin";
			CHECK(rig.ftp->download(entry.path, local).ok);
			std::ifstream in(local, std::ios::binary);
			CHECK_EQ(std::string(std::istreambuf_iterator<char>(in), {}), rig.server.file(entry.path));
			CHECK_EQ(rig.server.file(entry.path), std::string(entry.name == "save.bin" ? "one" : "another"));
		}
		CHECK(entries[0].path != entries[1].path);
	}
	std::filesystem::remove_all(kScratch);
}

// A link that leads nowhere (its drive unplugged) is in no listing.
ORBISLINK_TEST(a_folder_that_only_looks_empty_says_what_may_be_in_it)
{
	const std::string why = "Something the listing does not show is still in it, perhaps a link to a drive that is "
		"not connected: /data/app/sub (550 Directory not empty)";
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
	CHECK(result.message.find("The console did not say") == 0);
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
			// Moving asks in the same way.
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
		}
}

// The path a link leads to instead, with the words in a name the app never sees or not.
ORBISLINK_TEST(an_answer_about_another_path_is_none_and_says_what_to_do)
{
	const auto elsewhere = [](const FtpResult &result) {
		return !result.ok && result.message.find("The console's answer may be about another path") == 0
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
			}
			CHECK_EQ(rig.server.file(drive + "/app/game/eboot.bin"), std::string("eboot"));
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
			CHECK(!result.ok && result.message.find("The console's answer may be about another path") == 0);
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
				CHECK(!result.ok && result.message.find("The console's answer may be about another path") != std::string::npos);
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
		CHECK(rig.server.hasFile("/data/one/one.bin"));
		CHECK(!rig.server.hasFolder("/usb/one"));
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
			CHECK(removed.message.find("It is in use, or a mounted folder") == 0);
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
	CHECK_EQ(moved.message, std::string("Copied, but the original could not be deleted: It is in use, or a mounted "
		"folder (ShadowMountPlus, a USB drive): nothing in it was touched. Unmount it first: /data/app/empty "
		"(550 Device busy)"));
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

// An icon or a param.sfo is asked for with room to spare: a file shorter than
// that is not an error. libcurl 8.11.1 fails a range whose end the file does not
// reach; 8.5.0 does not, and passes either way.
// With libcurl 8.11.1 this fails if the range asked has an end; 8.5.0 and 8.18.0
// forgive it, so the next test holds the open range there.
ORBISLINK_TEST(a_read_past_the_end_of_a_short_file_gives_what_there_is)
{
	Rig rig(false);
	const auto read = [&rig](int64_t offset, size_t length) {
		std::vector<uint8_t> bytes;
		const FtpResult result = rig.ftp->read("/mnt/roms/sub/other.bin", offset, length, &bytes);
		return result.ok ? std::string(bytes.begin(), bytes.end()) : result.message;
	};
	CHECK_EQ(read(0, 4096), std::string("other"));
	CHECK_EQ(read(2, 4096), std::string("her"));
	CHECK_EQ(read(1, 3), std::string("the"));
}

// libcurl looks at the server's last answer only when the range has no end: with
// one, a file the console could not read to its end passed for a whole short one.
ORBISLINK_TEST(a_read_the_console_cut_short_is_an_error)
{
	Rig rig(false);
	rig.set(&test::FakeFtpServer::Faults::cutRead);
	std::vector<uint8_t> bytes;
	CHECK(!rig.ftp->read("/mnt/roms/sub/other.bin", 0, 4096, &bytes).ok);
	CHECK(rig.ftp->read("/mnt/roms/sub/other.bin", 0, 5, &bytes).ok);
}

// A list on the console is read, changed and written back: written from a read
// that failed, it would keep the new line and lose all the others.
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

TEST_MAIN()
