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
	CHECK(result.message.find("It is a link") == 0);
	CHECK(result.message.find("/data/app/sub/roms") != std::string::npos);
	CHECK(rig.romsAreThere());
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

TEST_MAIN()
