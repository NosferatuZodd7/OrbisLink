// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/installation.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/pkg/sfo_parser.h"
#include "orbislink/saves/save_vault.h"

#include "test_fixtures.h"
#include "test_support.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <functional>
#include <map>
#include <utility>

using namespace orbislink;
using orbislink_test::buildSfo;
namespace fs = std::filesystem;

namespace {

// A temporary name of this installation's beside a save.
std::string mine(const std::string &rest)
{
	return ".orbislink-" + installationId() + rest;
}

// The "console": a folder whose paths are the console's.
class TestConsole : public SaveRemote
{
public:
	explicit TestConsole(fs::path root) : root_(std::move(root)) {}

	fs::path at(const std::string &path) const { return root_ / path.substr(1); }

	std::string unreadable; // the listing of a folder whose path ends so, and the files in it, fail
	bool list(const std::string &dir, std::vector<FtpEntry> *entries, std::string *failed) override
	{
		entries->clear();
		if(!unreadable.empty() && endsWith(dir, unreadable))
		{
			if(failed)
				*failed = "connection lost";
			return false;
		}
		std::error_code error;
		for(const auto &entry : fs::directory_iterator(at(dir), error))
		{
			FtpEntry item;
			item.name = entry.path().filename().string();
			if(!hidden.empty() && item.name == hidden)
				continue;
			item.path = dir + "/" + item.name;
			item.isDirectory = entry.is_directory();
			item.size = item.isDirectory ? 0 : static_cast<int64_t>(entry.file_size());
			const auto stamp = written_.find(item.path);
			item.modified = stamp != written_.end() ? stamp->second : "Oct 03 18:42";
			entries->push_back(item);
		}
		return true;
	}
	bool upload(const std::string &local, const std::string &remote, std::string *error) override
	{
		// Like a console: what is written gets the time it was written.
		written_[remote] = "Oct 04 0" + std::to_string(++writes_ % 10) + ":00";
		std::error_code failure;
		fs::remove(at(remote), failure); // mingw's copy_file() never goes over a file that is there
		fs::copy_file(local, at(remote), failure);
		if(failure && error)
			*error = failure.message();
		// A transfer cut short that still says "done".
		if(truncateUploads && !failure)
			fs::resize_file(at(remote), fs::file_size(at(remote)) / 2);
		// A transfer cut short that says so: half of it is there.
		if(cutUploads && !failure && !endsWith(remote, "-busy")) // some bytes get through
		{
			fs::resize_file(at(remote), fs::file_size(at(remote)) / 2);
			if(error)
				*error = "connection lost";
			return false;
		}
		if(!failure)
			uploaded.push_back(remote);
		return !failure;
	}
	bool truncateUploads = false;
	bool cutUploads = false;
	std::vector<std::string> uploaded;
	bool rename(const std::string &from, const std::string &to, std::string *error) override
	{
		// Some servers do not rename over a file that is there.
		if(refuseRenameOverExisting && fs::exists(at(to)))
		{
			if(error)
				*error = "550 file exists";
			return false;
		}
		if(refuseRename && refuseRename(from, to))
		{
			if(error)
				*error = "550 refused";
			return false;
		}
		std::error_code failure;
		fs::rename(at(from), at(to), failure);
		if(failure)
		{
			if(error)
				*error = failure.message();
			return false;
		}
		const auto stamp = written_.find(from);
		if(stamp != written_.end())
		{
			written_[to] = stamp->second;
			written_.erase(from);
		}
		return true;
	}
	bool isThere(const std::string &path) override { return fs::is_regular_file(at(path)); }
	std::string hidden; // a name the listings leave out
	bool refuseRemove = false;
	std::string refuseRemoveOf; // of a file whose path ends so
	bool refuseRenameOverExisting = false;
	std::function<bool(const std::string &from, const std::string &to)> refuseRename;
	bool removeFile(const std::string &path, std::string *error) override
	{
		if(refuseRemove || (!refuseRemoveOf.empty() && endsWith(path, refuseRemoveOf)))
			return false;
		std::error_code failure;
		if(!fs::remove(at(path), failure))
		{
			if(error)
				*error = failure ? failure.message() : std::string("550 no such file");
			return false;
		}
		written_.erase(path);
		return true;
	}
	// A file the console's game wrote, at that time.
	void touch(const std::string &remote, const std::string &when) { written_[remote] = when; }
	bool makeDirectory(const std::string &dir) override
	{
		// A real FTP server refuses this, and the client retries it: slow.
		if(fs::exists(at(dir)))
			++redundantMakeDirectory;
		std::error_code ignored;
		return fs::create_directory(at(dir), ignored);
	}
	int redundantMakeDirectory = 0;
	bool truncateDownloads = false;
	bool download(const std::string &remote, const std::string &local, std::string *error) override
	{
		if(!unreadable.empty() && endsWith(remote.substr(0, remote.rfind('/')), unreadable))
			return false;
		std::error_code failure;
		fs::remove(local, failure); // as in upload()
		fs::copy_file(at(remote), local, failure);
		if(failure && error)
			*error = failure.message();
		// A transfer cut short that still says "done".
		if(truncateDownloads && !failure)
			fs::resize_file(local, fs::file_size(local) / 2);
		return !failure;
	}

private:
	fs::path root_;
	std::map<std::string, std::string> written_;
	int writes_ = 0;
};

void writeBytes(const fs::path &path, size_t size, char fill)
{
	fs::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << std::string(size, fill);
}

void writeData(const fs::path &path, const std::vector<uint8_t> &data)
{
	fs::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(data.data()),
		static_cast<std::streamsize>(data.size()));
}

void writePng(const fs::path &path)
{
	fs::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << std::string("\x89PNG\r\n\x1a\n", 8) << std::string(56, 'p');
}

// A console with two saves of one game on one account.
fs::path makeConsole(const fs::path &root)
{
	const fs::path home = root / "user/home/3a7c5e91";
	for(const std::string dir : { "SAVE0", "SAVE1" })
	{
		writeBytes(home / "savedata/CUSA00001" / ("sdimg_" + dir), 4096, 'x');
		writeBytes(home / "savedata/CUSA00001" / (dir + ".bin"), 96, 'k');
		writeData(home / "savedata_meta/user/CUSA00001" / dir / "param.sfo",
			buildSfo({ { "MAINTITLE", "Orbis Racing" }, { "SUBTITLE", "Slot " + dir },
				{ "DETAIL", "Chapter 5 - 34%" }, { "ACCOUNT_ID", "ABCDEFGH" } }));
		writePng(home / "savedata_meta/user/CUSA00001" / dir / "icon0.png");
	}
	writeBytes(root / "user/appmeta/CUSA00001/icon0.png", 128, 'g');
	return home;
}

// Everything sync() looks at, for a failure on a machine that is not at hand.
void describe(const std::vector<SaveInfo> &saves, const std::string &dir)
{
	for(const SaveInfo &save : saves)
	{
		if(save.dir != dir)
			continue;
		std::fprintf(stderr, "        %s: psid %s account %s console %d vault %d usb %d sync %d users %zu copies %zu\n",
			save.dir.c_str(), save.psid.c_str(), save.account.c_str(), save.onConsole, save.inVault, save.onUsb,
			static_cast<int>(save.sync()), save.users.size(), save.copies.size());
		for(const SaveFile &file : save.consoleFiles)
			std::fprintf(stderr, "          console %s %lld [%s]\n", file.relative.c_str(),
				static_cast<long long>(file.size), file.modified.c_str());
		for(const SaveFile &file : save.vaultFiles)
			std::fprintf(stderr, "          vault   %s %lld [%s]\n", file.relative.c_str(),
				static_cast<long long>(file.size), file.modified.c_str());
	}
}

const SaveInfo *find(const std::vector<SaveInfo> &saves, const std::string &dir)
{
	for(const SaveInfo &save : saves)
		if(save.dir == dir)
			return &save;
	return nullptr;
}

struct Fixture
{
	fs::path base;
	fs::path consoleRoot;
	fs::path home;
	Fixture()
	{
		base = fs::temp_directory_path() / ("orbislink-vault-" + std::to_string(std::rand()));
		fs::remove_all(base);
		consoleRoot = base / "console";
		home = makeConsole(consoleRoot);
	}
	~Fixture() { std::error_code ignored; fs::remove_all(base, ignored); }
};

} // namespace

// The console's ACCOUNT_ID "ABCDEFGH" as a PSID folder: its bytes the
// other way round.
const char *kPsid = "4847464544434241";

ORBISLINK_TEST(scan_backup_change_delete)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());

	std::string error;
	std::vector<SaveInfo> saves = vault.scan(console, &error);
	CHECK_EQ(saves.size(), static_cast<size_t>(2));
	const SaveInfo *save0 = find(saves, "SAVE0");
	CHECK(save0 != nullptr);
	CHECK_EQ(save0->gameTitle, std::string("Orbis Racing"));
	CHECK_EQ(save0->saveTitle, std::string("Slot SAVE0"));
	CHECK_EQ(save0->detail, std::string("Chapter 5 - 34%"));
	CHECK(save0->sync() == SaveSync::ConsoleOnly);
	// The account it belongs to, as the bytes are stored, and as the PS4
	// names its folder.
	CHECK_EQ(save0->accountId, std::string("4142434445464748"));
	CHECK_EQ(save0->psid, std::string(kPsid));
	CHECK(!save0->iconPath.empty());
	CHECK(!vault.gameIcon(&console, "CUSA00001").empty());

	// Backed up as the PS4 copies saves to USB: PS4/SAVEDATA/<PSID>/<game>.
	SaveInfo copy = *save0;
	CHECK(vault.backup(console, copy, &error));
	const fs::path kept = root / "PS4/SAVEDATA" / kPsid / "CUSA00001";
	CHECK_EQ(fs::file_size(kept / "SAVE0"), static_cast<uintmax_t>(4096));
	CHECK_EQ(fs::file_size(kept / "SAVE0.bin"), static_cast<uintmax_t>(96));
	CHECK(fs::exists(root / ".vault" / kPsid / "CUSA00001/SAVE0/info.json"));
	CHECK(fs::exists(root / ".vault" / kPsid / "CUSA00001/SAVE0/icon0.png"));
	saves = vault.scan(console, &error);
	CHECK(find(saves, "SAVE0")->sync() == SaveSync::Same);
	CHECK_EQ(find(saves, "SAVE0")->versions, 1);
	CHECK(find(saves, "SAVE1")->sync() == SaveSync::ConsoleOnly);

	// The game wrote to it: changed since the backup.
	writeBytes(f.home / "savedata/CUSA00001/sdimg_SAVE0", 8192, 'y');
	saves = vault.scan(console, &error);
	CHECK(find(saves, "SAVE0")->sync() == SaveSync::Changed);

	// The console lost it: the vault still has it, names and all.
	fs::remove(f.home / "savedata/CUSA00001/sdimg_SAVE0");
	fs::remove(f.home / "savedata/CUSA00001/SAVE0.bin");
	fs::remove_all(f.home / "savedata_meta/user/CUSA00001/SAVE0");
	saves = vault.scan(console, &error);
	const SaveInfo *lost = find(saves, "SAVE0");
	CHECK(lost != nullptr);
	CHECK(lost->sync() == SaveSync::VaultOnly);
	CHECK_EQ(lost->account, std::string("3a7c5e91"));
	CHECK_EQ(lost->gameTitle, std::string("Orbis Racing"));
	CHECK_EQ(lost->saveTitle, std::string("Slot SAVE0"));

	// Out of the vault: nothing of it left.
	CHECK(vault.removeFromVault(*lost, &error));
	CHECK(vault.vaultSaves().empty());
	CHECK(!fs::exists(root / "PS4/SAVEDATA" / kPsid));
	CHECK(!fs::exists(root / ".vault" / kPsid));
}

// A save the console lost goes back as it was backed up, to its own user,
// whole, and then reads as the same save again.
// The game writes another chapter of the same length: the file's size says nothing, its time does.
ORBISLINK_TEST(what_a_save_says_follows_the_game)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	std::vector<SaveInfo> saves = vault.scan(console, &error);
	CHECK_EQ(find(saves, "SAVE0")->detail, std::string("Chapter 5 - 34%"));
	writeData(f.home / "savedata_meta/user/CUSA00001/SAVE0/param.sfo",
		buildSfo({ { "MAINTITLE", "Orbis Racing" }, { "SUBTITLE", "Slot SAVE0" },
			{ "DETAIL", "Chapter 6 - 41%" }, { "ACCOUNT_ID", "ABCDEFGH" } }));
	console.touch("/user/home/3a7c5e91/savedata_meta/user/CUSA00001/SAVE0/param.sfo", "Oct 04 09:00");
	saves = vault.scan(console, &error);
	CHECK_EQ(find(saves, "SAVE0")->detail, std::string("Chapter 6 - 41%"));
}

ORBISLINK_TEST(a_lost_save_goes_back_whole)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> listed = vault.scan(console, &error);
	SaveInfo save = *find(listed, "SAVE0");
	CHECK(vault.backup(console, save, &error));

	// Lost: files, game folder and all.
	fs::remove_all(f.home / "savedata/CUSA00001");
	fs::remove_all(f.home / "savedata_meta/user/CUSA00001/SAVE0");
	std::vector<SaveInfo> saves = vault.scan(console, &error);
	const SaveInfo *lost = find(saves, "SAVE0");
	CHECK(lost->sync() == SaveSync::VaultOnly);

	CHECK(vault.restore(console, *lost, std::string(), &error));
	CHECK_EQ(console.redundantMakeDirectory, 0);
	CHECK_EQ(fs::file_size(f.home / "savedata/CUSA00001/sdimg_SAVE0"), static_cast<uintmax_t>(4096));
	CHECK_EQ(fs::file_size(f.home / "savedata/CUSA00001/SAVE0.bin"), static_cast<uintmax_t>(96));
	saves = vault.scan(console, &error);
	CHECK(find(saves, "SAVE0")->sync() == SaveSync::Same);

	// The row the console's list of saves needs for it.
	const SaveDbEntry row = vault.dbEntry(*find(saves, "SAVE0"), std::string());
	CHECK_EQ(row.titleId, std::string("CUSA00001"));
	CHECK_EQ(row.dir, std::string("SAVE0"));
	CHECK_EQ(row.mainTitle, std::string("Orbis Racing"));
	CHECK_EQ(row.subTitle, std::string("Slot SAVE0"));
	CHECK_EQ(row.userId, static_cast<uint32_t>(0x3a7c5e91));
	CHECK_EQ(row.accountId, static_cast<int64_t>(0x4847464544434241LL));
	CHECK_EQ(SaveVault::saveDbPath("3a7c5e91"), std::string("/system_data/savedata/3a7c5e91/db/user/savedata.db"));
}

// What does not arrive whole is an error; a user the console does not have
// is refused before anything is written.
ORBISLINK_TEST(putting_back_checks_the_user_and_the_sizes)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> listed = vault.scan(console, &error);
	SaveInfo save = *find(listed, "SAVE1");
	CHECK(vault.backup(console, save, &error));
	const std::vector<SaveInfo> listed2 = vault.scan(console, &error);
	save = *find(listed2, "SAVE1");

	CHECK(!vault.restore(console, save, "deadbeef", &error));
	CHECK(error.find("deadbeef") != std::string::npos);

	console.truncateUploads = true;
	error.clear();
	CHECK(!vault.restore(console, save, std::string(), &error));
	CHECK(error.find("whole") != std::string::npos);
}

// The image's size in 32 KiB blocks is what the list of saves records.
ORBISLINK_TEST(the_save_list_row_counts_blocks_of_32_kib)
{
	Fixture f;
	writeBytes(f.home / "savedata/CUSA00007/sdimg_BIG", 98304, 'b');
	writeBytes(f.home / "savedata/CUSA00007/BIG.bin", 96, 'k');
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	vault.setLinks({ { "3a7c5e91", "3f6a2c8e41d7b095" } });
	std::string error;
	const std::vector<SaveInfo> listed = vault.scan(console, &error);
	SaveInfo save = *find(listed, "BIG");
	CHECK(vault.backup(console, save, &error));
	const std::vector<SaveInfo> listed2 = vault.vaultSaves();
	const SaveDbEntry row = vault.dbEntry(*find(listed2, "BIG"), "3a7c5e91");
	CHECK_EQ(row.blocks, static_cast<int64_t>(3));
	CHECK_EQ(row.accountId, static_cast<int64_t>(0x3f6a2c8e41d7b095LL));
}

// The layout seen on a real console: the PS4's own backup copy of each
// save ("sce_bu_"), and savedata_meta entries that are files, not folders.
// No ACCOUNT_ID to be read: the console user's link gives the PSID.
ORBISLINK_TEST(real_layout_with_system_backups_and_a_linked_user)
{
	Fixture f;
	// A user with only this save: nothing says whose it is.
	const fs::path home = f.consoleRoot / "user/home/2c4d6e8f";
	const fs::path data = home / "savedata/CUSA00009";
	writeBytes(data / "sdimg_RDR2SAVE0.SAV", 2048, 'a');
	writeBytes(data / "RDR2SAVE0.SAV.bin", 96, 'b');
	writeBytes(data / "sdimg_sce_bu_RDR2SAVE0.SAV", 2048, 'c');
	writeBytes(data / "sce_bu_RDR2SAVE0.SAV.bin", 96, 'd');
	writeData(home / "savedata_meta/user/CUSA00009/RDR2SAVE0.SAV",
		buildSfo({ { "MAINTITLE", "Red Dead" }, { "SUBTITLE", "Chapter 2" } }));
	writeBytes(home / "savedata_meta/user/CUSA00009/OTHERSAVE", 300, 'o');
	writeData(f.consoleRoot / "user/appmeta/CUSA00009/param.sfo", buildSfo({ { "TITLE", "Red Dead Redemption 2" } }));

	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	auto rdr = [&](const std::vector<SaveInfo> &saves) {
		const SaveInfo *found = nullptr;
		int count = 0;
		for(const SaveInfo &s : saves)
			if(s.titleId == "CUSA00009")
			{
				++count;
				found = &s;
			}
		CHECK_EQ(count, 1); // one save, not two: the system's copy goes with it
		return found;
	};
	std::vector<SaveInfo> saves = vault.scan(console, &error);
	SaveInfo save = *rdr(saves);
	CHECK_EQ(save.dir, std::string("RDR2SAVE0.SAV"));
	CHECK_EQ(save.saveTitle, std::string("Chapter 2"));
	CHECK(save.psid.empty());
	// Whose it is is not known: not backed up, and said why.
	CHECK(!vault.backup(console, save, &error));
	CHECK(error.find("link") != std::string::npos);

	vault.setLinks({ { "2c4d6e8f", "3F6A2C8E41D7B095" } });
	save = *rdr(vault.scan(console, &error));
	CHECK_EQ(save.psid, std::string("3f6a2c8e41d7b095"));
	CHECK(vault.backup(console, save, &error));
	// The image and its key, named as on a PS4's USB drive; not the
	// system's copies.
	const fs::path kept = root / "PS4/SAVEDATA/3f6a2c8e41d7b095/CUSA00009";
	int files = 0;
	for(const auto &entry : fs::directory_iterator(kept))
	{
		++files;
		CHECK(entry.path().filename() == "RDR2SAVE0.SAV" || entry.path().filename() == "RDR2SAVE0.SAV.bin");
	}
	CHECK_EQ(files, 2);
	CHECK(rdr(vault.scan(console, &error))->sync() == SaveSync::Same);
	// The console's files are as they were.
	CHECK_EQ(fs::file_size(data / "sdimg_RDR2SAVE0.SAV"), static_cast<uintmax_t>(2048));

	// Its own image gone, only the system's copies left: the save is
	// missing from the console, and the vault's copy is what is left.
	fs::remove(data / "sdimg_RDR2SAVE0.SAV");
	saves = vault.scan(console, &error);
	const SaveInfo *broken = rdr(saves);
	CHECK(broken->sync() == SaveSync::VaultOnly);
	CHECK_EQ(broken->account, std::string("2c4d6e8f"));
}

// The same PSN account on a PS4 and a PS5: a save backed up from one goes to
// the other's user with that PSID, and each console's copy is known to be
// the latest backup or an earlier one.
ORBISLINK_TEST(a_save_goes_to_another_console_of_the_same_psid)
{
	Fixture f;
	TestConsole ps4(f.consoleRoot);
	const fs::path ps5Root = f.base / "ps5";
	const fs::path ps5Home = ps5Root / "user/home/5a6b7c8d";
	fs::create_directories(ps5Home);
	fs::create_directories(ps5Root / "user/home/6c7d8e9f");
	TestConsole ps5(ps5Root);
	SaveVault vault((f.base / "vault").string());
	vault.setLinks({ { "5a6b7c8d", kPsid }, { "6c7d8e9f", "3f6a2c8e41d7b095" } });
	std::string error;
	const std::vector<SaveInfo> listed = vault.scan(ps4, &error);
	SaveInfo save = *find(listed, "SAVE0");
	CHECK(vault.backup(ps4, save, &error));

	// On the PS5, it is not there yet: it would go to the user with its PSID.
	std::vector<SaveInfo> saves = vault.scan(ps5, &error);
	const SaveInfo *there = find(saves, "SAVE0");
	CHECK(there->sync() == SaveSync::VaultOnly);
	CHECK_EQ(there->account, std::string("5a6b7c8d"));
	CHECK(vault.restore(ps5, *there, there->account, &error));
	CHECK_EQ(fs::file_size(ps5Home / "savedata/CUSA00001/sdimg_SAVE0"), static_cast<uintmax_t>(4096));
	CHECK(!fs::exists(ps5Root / "user/home/6c7d8e9f/savedata"));
	// With its listing data and icon, as the PS4 had them: without them the
	// PS5 lists it as "Unknown", with no icon.
	const fs::path sentMeta = ps5Home / "savedata_meta/user/CUSA00001/SAVE0";
	CHECK(fs::exists(sentMeta / "param.sfo"));
	CHECK(fs::exists(sentMeta / "icon0.png"));
	CHECK_EQ(fs::file_size(sentMeta / "param.sfo"),
		fs::file_size(f.home / "savedata_meta/user/CUSA00001/SAVE0/param.sfo"));
	const std::vector<SaveInfo> listed2 = vault.scan(ps5, &error);
	CHECK_EQ(find(listed2, "SAVE0")->saveTitle, std::string("Slot SAVE0"));
	// One save on both, the latest backup on both.
	saves = vault.scan(ps5, &error);
	CHECK(find(saves, "SAVE0")->sync() == SaveSync::Same);
	CHECK_EQ(find(saves, "SAVE0")->key(), std::string(kPsid) + "/CUSA00001/SAVE0");
	const std::vector<SaveInfo> listed3 = vault.scan(ps4, &error);
	CHECK(find(listed3, "SAVE0")->sync() == SaveSync::Same);

	// Played on the PS5, backed up from there: the PS4's copy is the earlier one.
	writeBytes(ps5Home / "savedata/CUSA00001/sdimg_SAVE0", 4096, 'z');
	ps5.touch("/user/home/5a6b7c8d/savedata/CUSA00001/sdimg_SAVE0", "Oct 05 21:30");
	saves = vault.scan(ps5, &error);
	save = *find(saves, "SAVE0");
	CHECK(save.sync() == SaveSync::Changed);
	CHECK(vault.backup(ps5, save, &error));
	saves = vault.scan(ps4, &error);
	save = *find(saves, "SAVE0");
	CHECK(save.sync() == SaveSync::Older);
	CHECK_EQ(save.versions, 2);
	// That earlier backup is no longer kept: the PS4 has the only one there is.
	for(const auto &entry : fs::directory_iterator(f.base / "vault/.vault" / kPsid / "CUSA00001/SAVE0"))
		if(entry.is_directory() && entry.path().filename().string().front() != '.')
			fs::remove_all(entry.path());
	saves = vault.scan(ps4, &error);
	save = *find(saves, "SAVE0");
	CHECK(save.sync() == SaveSync::Changed);
	// Backed up, it is an earlier one again: never the latest, over the PS5's newer one.
	CHECK(vault.backup(ps4, save, &error));
	CHECK(save.sync() == SaveSync::Older);
	saves = vault.scan(ps4, &error);
	save = *find(saves, "SAVE0");
	CHECK(save.sync() == SaveSync::Older);
	CHECK_EQ(save.versions, 2);
	const std::vector<SaveInfo> listedAgain = vault.scan(ps5, &error);
	CHECK(find(listedAgain, "SAVE0")->sync() == SaveSync::Same);
	// Sent there too: the latest everywhere.
	CHECK(vault.restore(ps4, save, save.account, &error));
	const std::vector<SaveInfo> listed4 = vault.scan(ps4, &error);
	CHECK(find(listed4, "SAVE0")->sync() == SaveSync::Same);
	const std::vector<SaveInfo> listed5 = vault.scan(ps5, &error);
	CHECK(find(listed5, "SAVE0")->sync() == SaveSync::Same);
	std::ifstream in(f.home / "savedata/CUSA00001/sdimg_SAVE0", std::ios::binary);
	CHECK_EQ(static_cast<char>(in.get()), 'z');

	// The PS5's own save of another game, of that name, size and minute: not
	// the PC's copy, which was never there.
	writeBytes(f.home / "savedata/CUSA00002/sdimg_SAVE9", 4096, 'a');
	writeBytes(f.home / "savedata/CUSA00002/SAVE9.bin", 96, 'b');
	const std::vector<SaveInfo> listed6 = vault.scan(ps4, &error);
	save = *find(listed6, "SAVE9");
	CHECK(vault.backup(ps4, save, &error));
	writeBytes(ps5Home / "savedata/CUSA00002/sdimg_SAVE9", 4096, 'c');
	writeBytes(ps5Home / "savedata/CUSA00002/SAVE9.bin", 96, 'd');
	const std::vector<SaveInfo> listed7 = vault.scan(ps5, &error);
	CHECK(find(listed7, "SAVE9")->sync() == SaveSync::Changed);
	const std::vector<SaveInfo> listed8 = vault.scan(ps4, &error);
	CHECK(find(listed8, "SAVE9")->sync() == SaveSync::Same);

	// A user of another PSID is never given it.
	vault.setLinks({ { "6c7d8e9f", "3f6a2c8e41d7b095" } });
	fs::remove_all(ps5Home);
	saves = vault.scan(ps5, &error);
	CHECK(find(saves, "SAVE0")->account.empty());
}

// A save that does not say whose it is, in the folder of a user whose other
// saves do: that user's. The console's users, with their names.
ORBISLINK_TEST(a_users_psid_comes_from_its_other_saves)
{
	Fixture f;
	writeBytes(f.home / "savedata/CUSA00009/sdimg_QUIET", 2048, 'a');
	writeBytes(f.home / "savedata/CUSA00009/QUIET.bin", 96, 'b');
	fs::create_directories(f.consoleRoot / "user/home/2c4d6e8f");
	std::ofstream(f.home / "username.dat", std::ios::binary) << std::string("Player One") << std::string(6, '\0');
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> saves = vault.scan(console, &error);
	CHECK_EQ(find(saves, "QUIET")->psid, std::string(kPsid));
	CHECK_EQ(vault.users().size(), static_cast<size_t>(2));
	for(const ConsoleUser &user : vault.users())
	{
		if(user.folder == "3a7c5e91")
		{
			CHECK_EQ(user.name, std::string("Player One"));
			CHECK_EQ(user.psid, std::string(kPsid));
			CHECK(!user.linked);
		}
		else
		{
			CHECK(user.name.empty());
			CHECK(user.psid.empty());
		}
	}
}

// A file that does not arrive whole is an error, and the backup there was
// stays as it was.
ORBISLINK_TEST(a_short_download_is_reported)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	const std::vector<SaveInfo> listed = vault.scan(console, &error);
	SaveInfo save = *find(listed, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	writeBytes(f.home / "savedata/CUSA00001/sdimg_SAVE0", 8192, 'y');
	console.truncateDownloads = true;
	error.clear();
	const std::vector<SaveInfo> listed2 = vault.scan(console, &error);
	save = *find(listed2, "SAVE0");
	CHECK(!vault.backup(console, save, &error));
	CHECK(error.find("Incomplete") != std::string::npos);
	CHECK_EQ(fs::file_size(root / "PS4/SAVEDATA" / kPsid / "CUSA00001/SAVE0"), static_cast<uintmax_t>(4096));
	const std::vector<SaveInfo> listed3 = vault.vaultSaves();
	CHECK_EQ(find(listed3, "SAVE0")->versions, 1);
}

// A backup that gets only part of the save's listing data (here its
// param.sfo no longer readable) keeps the whole set it had, and what goes
// back to a console is that whole set.
ORBISLINK_TEST(a_partial_listing_never_replaces_a_whole_one)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	const std::vector<SaveInfo> listed = vault.scan(console, &error);
	SaveInfo save = *find(listed, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	const fs::path kept = root / ".vault" / kPsid / "CUSA00001/SAVE0/.meta/SAVE0";
	CHECK(fs::exists(kept / "param.sfo"));

	fs::remove(f.home / "savedata_meta/user/CUSA00001/SAVE0/param.sfo");
	writeBytes(f.home / "savedata/CUSA00001/sdimg_SAVE0", 4096, 'n');
	console.touch("/user/home/3a7c5e91/savedata/CUSA00001/sdimg_SAVE0", "Oct 06 10:00");
	const std::vector<SaveInfo> listed2 = vault.scan(console, &error);
	save = *find(listed2, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	CHECK(fs::exists(kept / "param.sfo"));
	CHECK(fs::exists(kept / "icon0.png"));

	// Put back over a console that lost it: the whole set goes.
	fs::remove_all(f.home / "savedata_meta/user/CUSA00001/SAVE0");
	const std::vector<SaveInfo> listed3 = vault.scan(console, &error);
	CHECK(vault.restore(console, *find(listed3, "SAVE0"), "3a7c5e91", &error));
	CHECK(fs::exists(f.home / "savedata_meta/user/CUSA00001/SAVE0/param.sfo"));
}

// A save re-signed for another PSN account is a new save of the vault,
// under that account's PSID, with its listing data saying the new owner;
// the original stays as it was. Done twice, the first copy becomes an
// earlier backup; it then goes to a console user of that account.
ORBISLINK_TEST(a_resigned_copy_is_a_new_save_of_the_other_account)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	const fs::path original = root / "PS4/SAVEDATA" / kPsid / "CUSA00001/SAVE0";
	const std::string originalSfo = [&]() {
		std::ifstream in(root / ".vault" / kPsid / "CUSA00001/SAVE0/.meta/SAVE0/param.sfo", std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}();

	// The "helper": another image, the same key.
	int calls = 0;
	char fill = 'R';
	const SaveVault::Resigner resigner = [&](const std::string &image, const std::string &key,
											 const std::string &outImage, const std::string &outKey, std::string *) {
		++calls;
		CHECK_EQ(fs::path(image), original);
		writeBytes(outImage, static_cast<size_t>(fs::file_size(image)), fill);
		fs::copy_file(key, outKey);
		return true;
	};
	// Stored order 01 23 45 … ef; the PSID is those bytes the other way round.
	const std::string account = "0123456789abcdef";
	const std::string otherPsid = "efcdab8967452301";
	SaveInfo copy;
	const std::vector<SaveInfo> listed2 = vault.vaultSaves();
	CHECK(vault.resignCopy(*find(listed2, "SAVE0"), account, resigner, &copy, &error));
	CHECK_EQ(calls, 1);
	CHECK_EQ(copy.psid, otherPsid);
	CHECK_EQ(copy.accountId, account);
	const fs::path made = root / "PS4/SAVEDATA" / otherPsid / "CUSA00001";
	CHECK_EQ(fs::file_size(made / "SAVE0"), static_cast<uintmax_t>(4096));
	CHECK_EQ(fs::file_size(made / "SAVE0.bin"), static_cast<uintmax_t>(96));
	// Read in a block of their own: Windows refuses to move a file that is
	// still open, and the resign below moves this one aside.
	{
		std::ifstream madeImage(made / "SAVE0", std::ios::binary);
		CHECK_EQ(static_cast<char>(madeImage.get()), 'R');
		// The original, untouched.
		std::ifstream kept(original, std::ios::binary);
		CHECK_EQ(static_cast<char>(kept.get()), 'x');
	}
	{
		std::ifstream in(root / ".vault" / kPsid / "CUSA00001/SAVE0/.meta/SAVE0/param.sfo", std::ios::binary);
		CHECK(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()) == originalSfo);
	}
	// Its listing data names the new owner, and keeps the names.
	{
		std::ifstream in(root / ".vault" / otherPsid / "CUSA00001/SAVE0/.meta/SAVE0/param.sfo", std::ios::binary);
		const std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		Sfo sfo;
		CHECK(sfo.parse(data));
		const std::vector<uint8_t> expected = { 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef };
		CHECK(std::vector<uint8_t>(sfo.find("ACCOUNT_ID")->value.begin(), sfo.find("ACCOUNT_ID")->value.begin() + 8)
			== expected);
		CHECK_EQ(sfo.stringValue("SUBTITLE"), std::string("Slot SAVE0"));
	}
	CHECK(fs::exists(root / ".vault" / otherPsid / "CUSA00001/SAVE0/.meta/SAVE0/icon0.png"));
	CHECK(fs::exists(root / ".vault" / otherPsid / "CUSA00001/SAVE0/icon0.png"));
	CHECK(!fs::exists(root / ".vault" / otherPsid / "CUSA00001/SAVE0/.incoming-resign"));

	// Both in the vault: the original and the copy, each its account's.
	std::vector<SaveInfo> saves = vault.vaultSaves();
	CHECK_EQ(saves.size(), static_cast<size_t>(2));
	const SaveInfo *listed = nullptr;
	for(const SaveInfo &one : saves)
		if(one.psid == otherPsid)
			listed = &one;
	CHECK(listed != nullptr);
	CHECK_EQ(listed->accountId, account);
	CHECK_EQ(listed->saveTitle, std::string("Slot SAVE0"));
	CHECK_EQ(listed->gameTitle, std::string("Orbis Racing"));
	CHECK_EQ(listed->versions, 1);

	// Again: the one made before is kept as an earlier backup, not lost.
	fill = 'S';
	CHECK(vault.resignCopy(save, account, resigner, &copy, &error));
	CHECK_EQ(copy.versions, 2);
	int earlier = 0;
	for(const auto &entry : fs::directory_iterator(root / ".vault" / otherPsid / "CUSA00001/SAVE0"))
		if(entry.is_directory() && entry.path().filename().string().front() != '.')
		{
			std::ifstream before(entry.path() / "SAVE0", std::ios::binary);
			CHECK_EQ(static_cast<char>(before.get()), 'R');
			++earlier;
		}
	CHECK_EQ(earlier, 1);

	// It goes to a console user of that account as any save does.
	fs::create_directories(f.consoleRoot / "user/home/5e6f7a8b");
	vault.setLinks({ { "5e6f7a8b", otherPsid } });
	CHECK(vault.restore(console, copy, "5e6f7a8b", &error));
	CHECK(fs::exists(f.consoleRoot / "user/home/5e6f7a8b/savedata/CUSA00001/sdimg_SAVE0"));
	CHECK(fs::exists(f.consoleRoot / "user/home/5e6f7a8b/savedata_meta/user/CUSA00001/SAVE0/param.sfo"));
}

// A save encrypted by a console from a decrypted one: kept as the latest
// backup of that PSID's save with the console that encrypted it noted, its
// listing data from the decrypted folder; a second one keeps the first as an
// earlier backup. It then goes to a console user of that PSID as any does.
ORBISLINK_TEST(an_encrypted_save_from_a_decrypted_one_is_kept_and_goes_back)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	// The decrypted folder (re-signed for the account) and what the PS5 made.
	const fs::path decrypted = f.base / "decrypted";
	writeData(decrypted / "sce_sys/param.sfo",
		buildSfo({ { "MAINTITLE", "Orbis Racing" }, { "SUBTITLE", "Prepared slot" }, { "DETAIL", "Chapter 9" },
			{ "ACCOUNT_ID", "ABCDEFGH" }, { "SAVEDATA_DIRECTORY", "SAVEDATA00" }, { "TITLE_ID", "CUSA00001" } }));
	writePng(decrypted / "sce_sys/icon0.png");
	writeBytes(decrypted / "data.bin", 100, 'd');
	const fs::path made = f.base / "made";
	auto encrypted = [&](char fill) {
		writeData(made / "SAVEDATA00", std::vector<uint8_t> { 0x01, 0, 0, 0 });
		std::ofstream(made / "SAVEDATA00", std::ios::binary | std::ios::app) << std::string(4092, fill);
		writeBytes(made / "SAVEDATA00.bin", 96, 'k');
	};
	encrypted('E');
	SaveVault::EncryptedImport import;
	import.psid = kPsid;
	import.titleId = "CUSA00001";
	import.dir = "SAVEDATA00";
	import.image = (made / "SAVEDATA00").string();
	import.key = (made / "SAVEDATA00.bin").string();
	import.decryptedFolder = decrypted.string();
	import.encryptedBy = "Living room PS5 (192.0.2.50)";
	SaveInfo kept;
	CHECK(vault.importEncrypted(import, &kept, &error));
	const fs::path images = root / "PS4/SAVEDATA" / kPsid / "CUSA00001";
	const fs::path info = root / ".vault" / kPsid / "CUSA00001/SAVEDATA00";
	CHECK_EQ(fs::file_size(images / "SAVEDATA00"), static_cast<uintmax_t>(4096));
	CHECK_EQ(fs::file_size(images / "SAVEDATA00.bin"), static_cast<uintmax_t>(96));
	CHECK(fs::exists(info / ".meta/SAVEDATA00/param.sfo"));
	CHECK(fs::exists(info / ".meta/SAVEDATA00/icon0.png"));
	CHECK(fs::exists(info / "icon0.png"));
	CHECK(!fs::exists(info / ".incoming-encrypted"));
	{
		std::ifstream in(info / "info.json", std::ios::binary);
		const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		CHECK(text.find("\"encrypted_by\":\"Living room PS5 (192.0.2.50)\"") != std::string::npos);
	}
	CHECK_EQ(kept.saveTitle, std::string("Prepared slot"));
	CHECK_EQ(kept.versions, 1);
	// The vault lists it, with who encrypted it.
	const std::vector<SaveInfo> all = vault.vaultSaves();
	const SaveInfo *listed = find(all, "SAVEDATA00");
	CHECK(listed != nullptr);
	CHECK_EQ(listed->encryptedBy, std::string("Living room PS5 (192.0.2.50)"));
	CHECK_EQ(listed->gameTitle, std::string("Orbis Racing"));
	CHECK_EQ(listed->accountId, std::string("4142434445464748"));

	// Again: the first is kept as an earlier backup, not overwritten.
	encrypted('F');
	CHECK(vault.importEncrypted(import, &kept, &error));
	CHECK_EQ(kept.versions, 2);
	int earlier = 0;
	for(const auto &entry : fs::directory_iterator(info))
		if(entry.is_directory() && entry.path().filename().string().front() != '.')
		{
			std::ifstream before(entry.path() / "SAVEDATA00", std::ios::binary);
			before.seekg(4);
			CHECK_EQ(static_cast<char>(before.get()), 'E');
			++earlier;
		}
	CHECK_EQ(earlier, 1);

	// To a console user with that PSID, with its listing data.
	fs::create_directories(f.consoleRoot / "user/home/5e6f7a8b");
	vault.setLinks({ { "5e6f7a8b", kPsid } });
	CHECK(vault.restore(console, kept, "5e6f7a8b", &error));
	const fs::path there = f.consoleRoot / "user/home/5e6f7a8b";
	CHECK_EQ(fs::file_size(there / "savedata/CUSA00001/sdimg_SAVEDATA00"), static_cast<uintmax_t>(4096));
	CHECK_EQ(fs::file_size(there / "savedata/CUSA00001/SAVEDATA00.bin"), static_cast<uintmax_t>(96));
	CHECK(fs::exists(there / "savedata_meta/user/CUSA00001/SAVEDATA00/param.sfo"));
	CHECK(fs::exists(there / "savedata_meta/user/CUSA00001/SAVEDATA00/icon0.png"));
	const SaveDbEntry row = vault.dbEntry(kept, "5e6f7a8b");
	CHECK_EQ(row.dir, std::string("SAVEDATA00"));
	CHECK_EQ(row.subTitle, std::string("Prepared slot"));
}

// What is not an encrypted save of the kind said, or not whole, leaves
// nothing in the vault; a PS5 game's save goes to the PS5 layout alone.
ORBISLINK_TEST(an_encrypted_import_checks_what_it_keeps)
{
	Fixture f;
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	const fs::path made = f.base / "made";
	writeData(made / "SAVE1", std::vector<uint8_t>(4096, 0x02));
	writeBytes(made / "SAVE1.bin", 96, 'k');
	SaveVault::EncryptedImport import;
	import.psid = kPsid;
	import.titleId = "CUSA00001";
	import.dir = "SAVE1";
	import.image = (made / "SAVE1").string();
	import.key = (made / "SAVE1.bin").string();
	import.encryptedBy = "PS5 (10.0.0.2)";
	// A PS5 image said to be a PS4 game's save.
	CHECK(!vault.importEncrypted(import, nullptr, &error));
	// A PS4 game's save without its key.
	writeData(made / "SAVE1", std::vector<uint8_t>(4096, 0x01));
	import.key = (made / "nothing.bin").string();
	CHECK(!vault.importEncrypted(import, nullptr, &error));
	// A name that leads elsewhere.
	import.key = (made / "SAVE1.bin").string();
	import.dir = "../SAVE1";
	CHECK(!vault.importEncrypted(import, nullptr, &error));
	CHECK(!fs::exists(root / "PS4"));
	CHECK(!fs::exists(root / ".vault" / kPsid));

	// A PS5 game's save: its image alone, in the PS5 layout.
	writeData(made / "SAVE1", std::vector<uint8_t>(4096, 0x02));
	import.platform = SavePlatform::Ps5;
	import.titleId = "PPSA01234";
	import.dir = "SAVE1";
	import.key.clear();
	SaveInfo kept;
	CHECK(vault.importEncrypted(import, &kept, &error));
	CHECK(kept.isPs5());
	CHECK(fs::exists(root / "PS5/SAVEDATA" / kPsid / "PPSA01234/SAVE1"));
	CHECK(!fs::exists(root / "PS5/SAVEDATA" / kPsid / "PPSA01234/SAVE1.bin"));
	const std::vector<SaveInfo> all = vault.vaultSaves();
	const SaveInfo *listed = find(all, "SAVE1");
	CHECK(listed != nullptr && listed->isPs5());
	CHECK_EQ(listed->encryptedBy, std::string("PS5 (10.0.0.2)"));
}

ORBISLINK_TEST(a_resign_that_cannot_be_done_leaves_nothing)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	const std::vector<SaveInfo> listed = vault.scan(console, &error);
	SaveInfo save = *find(listed, "SAVE1");
	CHECK(vault.backup(console, save, &error));
	const std::vector<SaveInfo> listed2 = vault.vaultSaves();
	save = *find(listed2, "SAVE1");
	const SaveVault::Resigner failing = [](const std::string &, const std::string &, const std::string &outImage,
											const std::string &, std::string *why) {
		writeBytes(outImage, 10, 'z');
		*why = "The PS5's save helper could not do it: Failed to mount";
		return false;
	};
	SaveInfo copy;
	CHECK(!vault.resignCopy(save, "0123456789abcdef", failing, &copy, &error));
	CHECK(error.find("Failed to mount") != std::string::npos);
	CHECK(!fs::exists(root / "PS4/SAVEDATA/efcdab8967452301"));
	CHECK(!fs::exists(root / ".vault/efcdab8967452301"));
	// Its own account, a bad Account ID, a save not in the vault: refused
	// before anything is asked of the helper.
	int calls = 0;
	const SaveVault::Resigner counting = [&calls](const std::string &, const std::string &, const std::string &,
											  const std::string &, std::string *) {
		++calls;
		return false;
	};
	CHECK(!vault.resignCopy(save, save.accountId, counting, &copy, &error));
	CHECK(!vault.resignCopy(save, "0123", counting, &copy, &error));
	CHECK(!vault.resignCopy(save, "0000000000000000", counting, &copy, &error));
	const std::vector<SaveInfo> listed3 = vault.scan(console, &error);
	SaveInfo onlyOnConsole = *find(listed3, "SAVE0");
	CHECK(!vault.resignCopy(onlyOnConsole, "0123456789abcdef", counting, &copy, &error));
	CHECK_EQ(calls, 0);
	CHECK_EQ(vault.vaultSaves().size(), static_cast<size_t>(1));
}

ORBISLINK_TEST(only_the_last_backups_are_kept)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	const std::vector<SaveInfo> listed = vault.scan(console, &error);
	SaveInfo save = *find(listed, "SAVE1");
	for(int i = 0; i < SaveVault::kVersionsKept + 2; ++i)
		CHECK(vault.backup(console, save, &error));
	const std::vector<SaveInfo> kept = vault.vaultSaves();
	CHECK_EQ(kept.size(), static_cast<size_t>(1));
	CHECK_EQ(kept[0].versions, SaveVault::kVersionsKept);
	// The earlier ones, each with the image and its key.
	int earlier = 0;
	// The latest's listing data (param.sfo and icon) is kept beside them, in
	// a folder that is not a backup.
	CHECK(fs::exists(root / ".vault" / kPsid / "CUSA00001/SAVE1/.meta/SAVE1/param.sfo"));
	for(const auto &entry : fs::directory_iterator(root / ".vault" / kPsid / "CUSA00001/SAVE1"))
		if(entry.is_directory() && entry.path().filename().string().front() != '.')
		{
			// Each with the listing data it was backed up with.
			CHECK(fs::exists(entry.path() / ".meta/SAVE1/icon0.png"));
			++earlier;
			CHECK(fs::exists(entry.path() / "SAVE1"));
			CHECK(fs::exists(entry.path() / "SAVE1.bin"));
		}
	CHECK_EQ(earlier, SaveVault::kVersionsKept - 1);
}

// Saves copied in by hand from a PS4's USB drive are in the vault too.
ORBISLINK_TEST(saves_copied_from_a_usb_drive_are_read)
{
	Fixture f;
	const fs::path root = f.base / "vault";
	writeBytes(root / "PS4/SAVEDATA/3f6a2c8e41d7b095/CUSA36843/PREBOOT.SAV", 3000, 'p');
	writeBytes(root / "PS4/SAVEDATA/3f6a2c8e41d7b095/CUSA36843/PREBOOT.SAV.bin", 96, 'k');
	// Not a save: no key next to it.
	writeBytes(root / "PS4/SAVEDATA/3f6a2c8e41d7b095/CUSA36843/notes.txt", 10, 'n');
	SaveVault vault(root.string());
	vault.setLinks({ { "3a7c5e91", "3f6a2c8e41d7b095" } });
	const std::vector<SaveInfo> saves = vault.vaultSaves();
	CHECK_EQ(saves.size(), static_cast<size_t>(1));
	CHECK_EQ(saves[0].dir, std::string("PREBOOT.SAV"));
	CHECK_EQ(saves[0].account, std::string("3a7c5e91"));
	CHECK_EQ(saves[0].vaultBytes(), static_cast<int64_t>(3000 + 96));

	// Linked to the console user, it is the same save as the console's.
	TestConsole console(f.consoleRoot);
	writeBytes(f.home / "savedata/CUSA36843/sdimg_PREBOOT.SAV", 3000, 'p');
	writeBytes(f.home / "savedata/CUSA36843/PREBOOT.SAV.bin", 96, 'k');
	std::string error;
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	const SaveInfo *both = find(scanned, "PREBOOT.SAV");
	CHECK(both != nullptr);
	if(both->sync() != SaveSync::Same)
		describe(scanned, "PREBOOT.SAV");
	CHECK(both->sync() == SaveSync::Same);
}

// Backups made before the PS4 layout move over, every version, once their
// PSID is known.
ORBISLINK_TEST(earlier_backups_move_to_the_ps4_layout)
{
	Fixture f;
	const fs::path root = f.base / "vault";
	const fs::path folder = root / "3a7c5e91/CUSA00001/SAVE0";
	for(const std::string stamp : { "20261001-100000", "20261002-100000" })
	{
		writeBytes(folder / stamp / "savedata/sdimg_SAVE0", stamp == "20261001-100000" ? 1000 : 2000, 'x');
		writeBytes(folder / stamp / "savedata/SAVE0.bin", 96, 'k');
		writeBytes(folder / stamp / "savedata/sdimg_sce_bu_SAVE0", 10, 's');
		writePng(folder / stamp / "meta/icon0.png");
		std::ofstream(folder / stamp / "vault.json", std::ios::binary)
			<< R"({"account":"3a7c5e91","title_id":"CUSA00001","dir":"SAVE0","game_title":"Orbis Racing",)"
			   R"("save_title":"Career","account_id":"","backed_up_at":"2026-10-02 10:00","files":[)"
			   R"({"relative":"savedata/sdimg_SAVE0","size":2000,"modified":"Oct 02 10:00"},)"
			   R"({"relative":"savedata/SAVE0.bin","size":96,"modified":"Oct 02 10:00"}]})";
	}
	SaveVault vault(root.string());
	// Whose they are is not known yet: shown as they are, left in place.
	std::vector<SaveInfo> saves = vault.vaultSaves();
	CHECK_EQ(saves.size(), static_cast<size_t>(1));
	CHECK_EQ(saves[0].versions, 2);
	CHECK(fs::exists(folder));

	vault.setLinks({ { "3a7c5e91", "3f6a2c8e41d7b095" } });
	saves = vault.vaultSaves();
	CHECK_EQ(saves.size(), static_cast<size_t>(1));
	CHECK_EQ(saves[0].psid, std::string("3f6a2c8e41d7b095"));
	CHECK_EQ(saves[0].account, std::string("3a7c5e91"));
	CHECK_EQ(saves[0].saveTitle, std::string("Career"));
	CHECK_EQ(saves[0].versions, 2);
	CHECK(!saves[0].iconPath.empty());
	CHECK_EQ(fs::file_size(root / "PS4/SAVEDATA/3f6a2c8e41d7b095/CUSA00001/SAVE0"), static_cast<uintmax_t>(2000));
	CHECK_EQ(fs::file_size(root / ".vault/3f6a2c8e41d7b095/CUSA00001/SAVE0/20261001-100000/SAVE0"),
		static_cast<uintmax_t>(1000));
	CHECK(!fs::exists(root / "3a7c5e91"));
}

TEST_MAIN()

// Saves a PS4 copied to a USB drive, plugged into this PC: shown, backed up
// into the vault folder (the drive is only read), and not twice when the
// vault folder is on that drive.
ORBISLINK_TEST(saves_on_a_usb_drive_of_this_pc_are_shown_and_backed_up)
{
	Fixture f;
	const fs::path usb = f.base / "usb";
	const fs::path onUsb = usb / "PS4/SAVEDATA/3f6a2c8e41d7b095/CUSA36843";
	writeBytes(onUsb / "PREBOOT.SAV", 3000, 'p');
	writeBytes(onUsb / "PREBOOT.SAV.bin", 96, 'k');
	// Not a save: no key next to it.
	writeBytes(onUsb / "notes.txt", 10, 'n');
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	vault.setUsbDrives({ usb.string() });

	std::vector<SaveInfo> saves = vault.vaultSaves();
	CHECK_EQ(saves.size(), static_cast<size_t>(1));
	SaveInfo save = saves[0];
	CHECK(save.onUsb);
	CHECK(!save.usbOnConsole);
	CHECK(!save.inVault);
	CHECK(save.sync() == SaveSync::UsbOnly);
	CHECK_EQ(save.usbBytes(), static_cast<int64_t>(3000 + 96));

	TestConsole console(f.consoleRoot);
	std::string error;
	CHECK(vault.backup(console, save, &error));
	const fs::path kept = root / "PS4/SAVEDATA/3f6a2c8e41d7b095/CUSA36843";
	CHECK_EQ(fs::file_size(kept / "PREBOOT.SAV"), static_cast<uintmax_t>(3000));
	CHECK_EQ(fs::file_size(kept / "PREBOOT.SAV.bin"), static_cast<uintmax_t>(96));
	// The drive keeps its copy.
	CHECK(fs::exists(onUsb / "PREBOOT.SAV"));
	saves = vault.vaultSaves();
	CHECK_EQ(saves.size(), static_cast<size_t>(1));
	CHECK(saves[0].inVault && saves[0].onUsb);
	CHECK(saves[0].sync() == SaveSync::VaultOnly);
	// No console user had it: it is not one a console lost.
	CHECK(saves[0].users.empty());

	// The vault folder on the drive itself: its saves once, as the vault's.
	SaveVault onDrive(usb.string());
	onDrive.setUsbDrives({ usb.string() });
	saves = onDrive.vaultSaves();
	CHECK_EQ(saves.size(), static_cast<size_t>(1));
	CHECK(saves[0].inVault);
	CHECK(!saves[0].onUsb);
}

// The console's own USB drive: its saves are found over FTP and backed up
// from there when the console's storage does not have them.
ORBISLINK_TEST(saves_on_the_consoles_usb_drive_are_backed_up_from_it)
{
	Fixture f;
	const fs::path onUsb = f.consoleRoot / "mnt/usb1/PS4/SAVEDATA" / kPsid / "CUSA00777";
	writeBytes(onUsb / "GAME0", 5000, 'u');
	writeBytes(onUsb / "GAME0.bin", 96, 'v');
	// A copy of a save the console has too: noted, not a second save.
	writeBytes(f.consoleRoot / "mnt/usb1/PS4/SAVEDATA" / kPsid / "CUSA00001/SAVE0", 4096, 'x');
	writeBytes(f.consoleRoot / "mnt/usb1/PS4/SAVEDATA" / kPsid / "CUSA00001/SAVE0.bin", 96, 'k');
	writeBytes(f.consoleRoot / "mnt/sandbox/readme", 4, 's');
	// The game's name, from the system's copy of its param.sfo.
	writeData(f.consoleRoot / "system_data/priv/appmeta/CUSA00777/param.sfo",
		buildSfo({ { "TITLE", "Night Harbour" } }));

	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	std::vector<SaveInfo> saves = vault.scan(console, &error);
	CHECK_EQ(saves.size(), static_cast<size_t>(3));
	SaveInfo game0 = *find(saves, "GAME0");
	CHECK(game0.onUsb && game0.usbOnConsole);
	CHECK_EQ(game0.usbFolder, "/mnt/usb1/PS4/SAVEDATA/" + std::string(kPsid) + "/CUSA00777");
	CHECK(game0.sync() == SaveSync::UsbOnly);
	CHECK_EQ(game0.gameTitle, std::string("Night Harbour"));
	const SaveInfo *save0 = find(saves, "SAVE0");
	CHECK(save0->onConsole && save0->onUsb);
	CHECK(save0->sync() == SaveSync::ConsoleOnly);

	CHECK(vault.backup(console, game0, &error));
	CHECK_EQ(fs::file_size(root / "PS4/SAVEDATA" / kPsid / "CUSA00777/GAME0"), static_cast<uintmax_t>(5000));
	saves = vault.scan(console, &error);
	CHECK(find(saves, "GAME0")->sync() == SaveSync::VaultOnly);
}

namespace {

// A PS5 game's save image: it starts with 0x02 (a PS4 game's with 0x01).
void writePs5Image(const fs::path &path, size_t size, char fill)
{
	fs::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << '\x02' << std::string(size - 1, fill);
}

char secondByte(const fs::path &path)
{
	std::ifstream in(path, std::ios::binary);
	in.get();
	return static_cast<char>(in.get());
}

bool endsWithText(const std::string &text, const std::string &end)
{
	return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
}

const SaveInfo *findOn(const std::vector<SaveInfo> &saves, SavePlatform platform, const std::string &dir)
{
	for(const SaveInfo &save : saves)
		if(save.platform == platform && save.dir == dir)
			return &save;
	return nullptr;
}

// A PS5 with one user: a PS5 game's saves in savedata_prospero, and a PS4
// game's save of the very same game folder and name in savedata.
struct Ps5Fixture
{
	fs::path base;
	fs::path consoleRoot;
	fs::path home;
	fs::path prospero;
	Ps5Fixture()
	{
		base = fs::temp_directory_path() / ("orbislink-vault-ps5-" + std::to_string(std::rand()));
		fs::remove_all(base);
		consoleRoot = base / "ps5";
		home = consoleRoot / "user/home/5a6b7c8d";
		prospero = home / "savedata_prospero/PPSA01234";
		writePs5Image(prospero / "sdimg_SAVEDATA00", 8192, 'a');
		writePs5Image(prospero / "sdimg_sce_sdmemory", 2048, 'm');
		writeBytes(home / "savedata/PPSA01234/sdimg_SAVEDATA00", 4096, 'x');
		writeBytes(home / "savedata/PPSA01234/SAVEDATA00.bin", 96, 'k');
		writeData(consoleRoot / "user/appmeta/PPSA01234/param.sfo", buildSfo({ { "TITLE", "Astro Trail" } }));
	}
	~Ps5Fixture() { std::error_code ignored; fs::remove_all(base, ignored); }
};

} // namespace

// A PS5 game's saves are found in savedata_prospero, one per image, named
// by the game; a PS4 game's save of the same names is another save, in its
// own folders of the vault.
ORBISLINK_TEST(ps5_game_saves_are_scanned_and_kept_apart_from_ps4_ones)
{
	Ps5Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	vault.setLinks({ { "5a6b7c8d", kPsid } });
	std::string error;
	std::vector<SaveInfo> saves = vault.scan(console, &error);
	CHECK_EQ(saves.size(), static_cast<size_t>(3));
	const SaveInfo *ps5 = findOn(saves, SavePlatform::Ps5, "SAVEDATA00");
	const SaveInfo *ps4 = findOn(saves, SavePlatform::Ps4, "SAVEDATA00");
	CHECK(ps5 != nullptr && ps4 != nullptr);
	CHECK(ps5->isPs5() && !ps4->isPs5());
	CHECK(findOn(saves, SavePlatform::Ps5, "sce_sdmemory") != nullptr);
	CHECK_EQ(ps5->titleId, std::string("PPSA01234"));
	CHECK_EQ(ps5->account, std::string("5a6b7c8d"));
	CHECK_EQ(ps5->psid, std::string(kPsid));
	CHECK_EQ(ps5->gameTitle, std::string("Astro Trail"));
	CHECK_EQ(ps5->consoleFiles.size(), static_cast<size_t>(1));
	CHECK_EQ(ps5->consoleFiles[0].relative, std::string("savedata/sdimg_SAVEDATA00"));
	CHECK_EQ(ps5->consoleBytes(), static_cast<int64_t>(8192));
	CHECK(ps5->sync() == SaveSync::ConsoleOnly);
	// The keys: a PS4 game's as it always was, a PS5 game's apart.
	CHECK_EQ(ps4->key(), std::string(kPsid) + "/PPSA01234/SAVEDATA00");
	CHECK_EQ(ps5->key(), "ps5:" + std::string(kPsid) + "/PPSA01234/SAVEDATA00");

	SaveInfo one = *ps5;
	SaveInfo other = *ps4;
	CHECK(vault.backup(console, one, &error));
	CHECK(vault.backup(console, other, &error));
	CHECK_EQ(fs::file_size(root / "PS5/SAVEDATA" / kPsid / "PPSA01234/SAVEDATA00"), static_cast<uintmax_t>(8192));
	CHECK(!fs::exists(root / "PS5/SAVEDATA" / kPsid / "PPSA01234/SAVEDATA00.bin"));
	CHECK(fs::exists(root / ".vault/PS5" / kPsid / "PPSA01234/SAVEDATA00/info.json"));
	CHECK_EQ(fs::file_size(root / "PS4/SAVEDATA" / kPsid / "PPSA01234/SAVEDATA00"), static_cast<uintmax_t>(4096));
	CHECK(fs::exists(root / ".vault" / kPsid / "PPSA01234/SAVEDATA00/info.json"));

	// Both in the vault, each its own, and the same as the console's.
	saves = vault.vaultSaves();
	CHECK_EQ(saves.size(), static_cast<size_t>(2));
	CHECK_EQ(findOn(saves, SavePlatform::Ps5, "SAVEDATA00")->vaultBytes(), static_cast<int64_t>(8192));
	CHECK_EQ(findOn(saves, SavePlatform::Ps4, "SAVEDATA00")->vaultBytes(), static_cast<int64_t>(4096 + 96));
	saves = vault.scan(console, &error);
	CHECK_EQ(saves.size(), static_cast<size_t>(3));
	CHECK(findOn(saves, SavePlatform::Ps5, "SAVEDATA00")->sync() == SaveSync::Same);
	CHECK(findOn(saves, SavePlatform::Ps4, "SAVEDATA00")->sync() == SaveSync::Same);
	CHECK_EQ(findOn(saves, SavePlatform::Ps5, "SAVEDATA00")->gameTitle, std::string("Astro Trail"));

	// The PS5 game's changed: the PS4 game's save is not.
	writePs5Image(f.prospero / "sdimg_SAVEDATA00", 8192, 'b');
	console.touch("/user/home/5a6b7c8d/savedata_prospero/PPSA01234/sdimg_SAVEDATA00", "Oct 07 12:00");
	saves = vault.scan(console, &error);
	CHECK(findOn(saves, SavePlatform::Ps5, "SAVEDATA00")->sync() == SaveSync::Changed);
	CHECK(findOn(saves, SavePlatform::Ps4, "SAVEDATA00")->sync() == SaveSync::Same);

	// Out of the vault: the PS5 game's alone goes.
	CHECK(vault.removeFromVault(*findOn(saves, SavePlatform::Ps5, "SAVEDATA00"), &error));
	saves = vault.vaultSaves();
	CHECK_EQ(saves.size(), static_cast<size_t>(1));
	CHECK(!saves[0].isPs5());
	CHECK(!fs::exists(root / "PS5/SAVEDATA" / kPsid / "PPSA01234"));
	CHECK(fs::exists(root / "PS4/SAVEDATA" / kPsid / "PPSA01234/SAVEDATA00.bin"));
}

// A PS5 game's save backed up, played on, and put back over itself: the
// backup's image is on the console again, whole, and reads as the latest
// backup. Earlier backups are kept as for a PS4 game's save.
ORBISLINK_TEST(a_ps5_game_save_goes_back_over_itself)
{
	Ps5Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	vault.setLinks({ { "5a6b7c8d", kPsid } });
	std::string error;
	const std::vector<SaveInfo> listed = vault.scan(console, &error);
	SaveInfo save = *findOn(listed, SavePlatform::Ps5, "SAVEDATA00");
	CHECK(vault.backup(console, save, &error));

	// Played on: a bigger image, written later.
	writePs5Image(f.prospero / "sdimg_SAVEDATA00", 16384, 'c');
	console.touch("/user/home/5a6b7c8d/savedata_prospero/PPSA01234/sdimg_SAVEDATA00", "Oct 07 12:00");
	std::vector<SaveInfo> saves = vault.scan(console, &error);
	CHECK(findOn(saves, SavePlatform::Ps5, "SAVEDATA00")->sync() == SaveSync::Changed);

	// The backup goes back over it.
	CHECK(vault.restore(console, *findOn(saves, SavePlatform::Ps5, "SAVEDATA00"), std::string(), &error));
	CHECK_EQ(fs::file_size(f.prospero / "sdimg_SAVEDATA00"), static_cast<uintmax_t>(8192));
	CHECK_EQ(secondByte(f.prospero / "sdimg_SAVEDATA00"), 'a');
	// Nothing else written: no key, no listing data, no PS4 folders.
	CHECK(!fs::exists(f.prospero / "SAVEDATA00.bin"));
	CHECK(!fs::exists(f.home / "savedata_meta"));
	saves = vault.scan(console, &error);
	SaveInfo back = *findOn(saves, SavePlatform::Ps5, "SAVEDATA00");
	if(back.sync() != SaveSync::Same)
		describe(saves, "SAVEDATA00");
	CHECK(back.sync() == SaveSync::Same);
	CHECK_EQ(back.copies.size(), static_cast<size_t>(1));

	// Backed up again after the game wrote: the one before is an earlier
	// backup, its image alone.
	writePs5Image(f.prospero / "sdimg_SAVEDATA00", 8192, 'd');
	console.touch("/user/home/5a6b7c8d/savedata_prospero/PPSA01234/sdimg_SAVEDATA00", "Oct 08 12:00");
	const std::vector<SaveInfo> listed2 = vault.scan(console, &error);
	save = *findOn(listed2, SavePlatform::Ps5, "SAVEDATA00");
	CHECK(vault.backup(console, save, &error));
	CHECK_EQ(save.versions, 3);
	std::string earlier;
	for(const auto &entry : fs::directory_iterator(root / ".vault/PS5" / kPsid / "PPSA01234/SAVEDATA00"))
		if(entry.is_directory() && entry.path().filename().string().front() != '.')
		{
			earlier += secondByte(entry.path() / "SAVEDATA00");
			CHECK(!fs::exists(entry.path() / "SAVEDATA00.bin"));
		}
	std::sort(earlier.begin(), earlier.end());
	CHECK_EQ(earlier, std::string("ac")); // and the one that the backup went over
	const std::vector<SaveInfo> listed3 = vault.vaultSaves();
	CHECK_EQ(findOn(listed3, SavePlatform::Ps5, "SAVEDATA00")->versions, 3);

	// What does not arrive whole is an error.
	console.truncateUploads = true;
	error.clear();
	CHECK(!vault.restore(console, save, std::string(), &error));
	CHECK(error.find("whole") != std::string::npos);
}

// A PS5 game's save the console does not have is not put there: adding one
// to the console's list of saves is not known to be safe. Nothing is written.
ORBISLINK_TEST(a_ps5_game_save_is_not_put_where_the_console_lacks_it)
{
	Ps5Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	vault.setLinks({ { "5a6b7c8d", kPsid }, { "6c7d8e9f", "3f6a2c8e41d7b095" } });
	fs::create_directories(f.consoleRoot / "user/home/6c7d8e9f");
	std::string error;
	const std::vector<SaveInfo> listed = vault.scan(console, &error);
	SaveInfo save = *findOn(listed, SavePlatform::Ps5, "SAVEDATA00");
	CHECK(vault.backup(console, save, &error));

	// The console lost it: shown as the vault's, for its user.
	fs::remove(f.prospero / "sdimg_SAVEDATA00");
	std::vector<SaveInfo> saves = vault.scan(console, &error);
	const SaveInfo *lost = findOn(saves, SavePlatform::Ps5, "SAVEDATA00");
	CHECK(lost->sync() == SaveSync::VaultOnly);
	CHECK_EQ(lost->account, std::string("5a6b7c8d"));
	error.clear();
	CHECK(!vault.restore(console, *lost, std::string(), &error));
	CHECK(error.find("same save") != std::string::npos);
	CHECK(!fs::exists(f.prospero / "sdimg_SAVEDATA00"));

	// Nor to another user, whose game folder is not even there.
	error.clear();
	CHECK(!vault.restore(console, *lost, "6c7d8e9f", &error));
	CHECK(error.find("same save") != std::string::npos);
	CHECK(!fs::exists(f.consoleRoot / "user/home/6c7d8e9f/savedata_prospero"));
	CHECK_EQ(console.redundantMakeDirectory, 0);

	// Back on the console (the game made it again): it goes over it.
	writePs5Image(f.prospero / "sdimg_SAVEDATA00", 1024, 'n');
	CHECK(vault.restore(console, *lost, std::string(), &error));
	CHECK_EQ(fs::file_size(f.prospero / "sdimg_SAVEDATA00"), static_cast<uintmax_t>(8192));

	// An image in the vault that is not a PS5 game's save never goes over one.
	writeBytes(root / "PS5/SAVEDATA" / kPsid / "PPSA01234/SAVEDATA00", 8192, 'x');
	error.clear();
	CHECK(!vault.restore(console, *lost, std::string(), &error));
	CHECK(error.find("PS5") != std::string::npos);
	CHECK_EQ(secondByte(f.prospero / "sdimg_SAVEDATA00"), 'a');
}

// Closed half way, the console's own save is aside: the next try finds it, and
// does not say that the console lacks the save.
ORBISLINK_TEST(a_ps5_restore_cut_half_way_goes_on_once_the_person_says_so)
{
	Ps5Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	vault.setLinks({ { "5a6b7c8d", kPsid } });
	std::string error;
	SaveInfo save = *findOn(vault.scan(console, &error), SavePlatform::Ps5, "SAVEDATA00");
	CHECK(vault.backup(console, save, &error));
	const fs::path image = f.prospero / "sdimg_SAVEDATA00", aside = f.prospero / mine("-old-sdimg_SAVEDATA00");
	writePs5Image(image, 8192, 'c'); // the game wrote a newer one
	console.refuseRenameOverExisting = true;
	struct Closed {};
	console.refuseRename = [&](const std::string &from, const std::string &) -> bool {
		if(endsWithText(from, "/" + mine("-part-sdimg_SAVEDATA00")) && !fs::exists(image))
			throw Closed();
		return false;
	};
	bool closed = false;
	try
	{
		vault.restore(console, save, std::string(), &error);
	}
	catch(const Closed &)
	{
		closed = true;
	}
	CHECK(closed && !fs::exists(image) && secondByte(aside) == 'c');

	// Only a person knows whether it was deleted: another try says so, and touches nothing.
	console.refuseRename = nullptr;
	CHECK(!vault.restore(console, save, std::string(), &error));
	CHECK(secondByte(aside) == 'c' && !fs::exists(image) && error.find("left aside") != std::string::npos);
	vault.scan(console, &error);
	CHECK_EQ(vault.asides().size(), size_t(1));
	// It cannot go back: the message says where it is.
	console.refuseRename = [](const std::string &, const std::string &) { return true; };
	CHECK(!vault.putBack(console, vault.asides()[0].path, &error));
	CHECK(secondByte(aside) == 'c' && error.find("/" + mine("-old-sdimg_SAVEDATA00")) != std::string::npos);
	console.refuseRename = nullptr;
	CHECK(vault.putBack(console, vault.asides()[0].path, &error));
	CHECK(secondByte(image) == 'c' && !fs::exists(aside));
	// Where a rename goes over a file, the save is never out of its place.
	console.refuseRenameOverExisting = false;
	console.refuseRename = [](const std::string &, const std::string &to) { return endsWithText(to, "/" + mine("-old-sdimg_SAVEDATA00")); };
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK_EQ(secondByte(image), 'a');
	console.refuseRename = nullptr;
	console.refuseRenameOverExisting = true;
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK_EQ(secondByte(image), 'a');
	CHECK(!fs::exists(aside));
}

// Re-signing is for PS4 games' saves: a PS5 game's is refused before the
// helper is asked anything, and nothing is made.
ORBISLINK_TEST(a_ps5_game_save_is_not_resigned)
{
	Ps5Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	vault.setLinks({ { "5a6b7c8d", kPsid } });
	std::string error;
	const std::vector<SaveInfo> listed = vault.scan(console, &error);
	SaveInfo save = *findOn(listed, SavePlatform::Ps5, "SAVEDATA00");
	CHECK(vault.backup(console, save, &error));
	int calls = 0;
	const SaveVault::Resigner counting = [&calls](const std::string &, const std::string &, const std::string &,
											  const std::string &, std::string *) {
		++calls;
		return true;
	};
	SaveInfo copy;
	error.clear();
	const std::vector<SaveInfo> listed2 = vault.vaultSaves();
	CHECK(!vault.resignCopy(*findOn(listed2, SavePlatform::Ps5, "SAVEDATA00"), "0123456789abcdef",
		counting, &copy, &error));
	CHECK_EQ(calls, 0);
	CHECK(error.find("PS4 games") != std::string::npos);
	CHECK(!fs::exists(root / "PS5/SAVEDATA/efcdab8967452301"));
	CHECK(!fs::exists(root / "PS4/SAVEDATA/efcdab8967452301"));
	CHECK_EQ(vault.vaultSaves().size(), static_cast<size_t>(1));
}

namespace {

// The earlier backups in a save's info folder (its dot-named folders are not).
std::vector<std::string> earlierVersions(const fs::path &info)
{
	std::vector<std::string> names;
	std::error_code ignored;
	for(const auto &entry : fs::directory_iterator(info, ignored))
		if(entry.is_directory() && entry.path().filename().string().front() != '.')
			names.push_back(entry.path().filename().string());
	std::sort(names.begin(), names.end());
	return names;
}

char byteAt(const fs::path &path, std::streamoff at)
{
	std::ifstream in(path, std::ios::binary);
	in.seekg(at);
	return static_cast<char>(in.get());
}

std::string readText(const fs::path &path)
{
	std::ifstream in(path, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// What the PS5's save helper makes from a decrypted save: a PS4 game's image
// (first byte 0x01, then `fill`) and its key, ready to import as SAVE0.
struct EncryptedFixture
{
	fs::path decrypted;
	fs::path made;
	SaveVault::EncryptedImport import;
	explicit EncryptedFixture(const fs::path &base, const std::string &dir = "SAVE0")
	{
		decrypted = base / "decrypted";
		writeData(decrypted / "sce_sys/param.sfo",
			buildSfo({ { "MAINTITLE", "Orbis Racing" }, { "SUBTITLE", "Prepared slot" }, { "ACCOUNT_ID", "ABCDEFGH" },
				{ "SAVEDATA_DIRECTORY", dir }, { "TITLE_ID", "CUSA00001" } }));
		writeBytes(decrypted / "data.bin", 100, 'd');
		made = base / "made";
		import.psid = kPsid;
		import.titleId = "CUSA00001";
		import.dir = dir;
		import.image = (made / dir).string();
		import.key = (made / (dir + ".bin")).string();
		import.decryptedFolder = decrypted.string();
		import.encryptedBy = "PS5 (192.0.2.50)";
	}
	void encrypt(char fill)
	{
		writeData(made / import.dir, std::vector<uint8_t> { 0x01, 0, 0, 0 });
		std::ofstream(made / import.dir, std::ios::binary | std::ios::app) << std::string(4092, fill);
		writeBytes(made / (import.dir + ".bin"), 96, 'k');
	}
};

// A path as one string whatever separators made it: on Windows the vault
// joins with '/', fs::path with '\\', and both name the same file.
std::string normalPath(const fs::path &path)
{
	return path.lexically_normal().u8string();
}

// Undoes the rename fault whatever the test's outcome. The fault sees both
// paths through normalPath(), so it compares them as paths, not spellings.
struct RenameFault
{
	explicit RenameFault(std::function<bool(const std::string &, const std::string &)> fault)
	{
		save_vault_testing::setRenameFault([fault](const std::string &from, const std::string &to) {
			return fault(normalPath(fs::u8path(from)), normalPath(fs::u8path(to)));
		});
	}
	~RenameFault() { save_vault_testing::setRenameFault({}); }
};

} // namespace

// Versions made on this PC (here, saves encrypted from a decrypted one) are
// kept apart from the backups made from a console: making many of them never
// pushes a console's backup out, only the oldest made on the PC.
ORBISLINK_TEST(pc_made_versions_never_push_console_backups_out)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	// Two backups from the console.
	for(int i = 0; i < 2; ++i)
	{
		const std::vector<SaveInfo> scanned = vault.scan(console, &error);
		SaveInfo save = *find(scanned, "SAVE0");
		CHECK(vault.backup(console, save, &error));
	}
	const fs::path info = root / ".vault" / kPsid / "CUSA00001/SAVE0";
	CHECK_EQ(earlierVersions(info).size(), static_cast<size_t>(1));

	EncryptedFixture e(f.base);
	SaveInfo made;
	for(int i = 0; i < 6; ++i)
	{
		e.encrypt(static_cast<char>('A' + i));
		CHECK(vault.importEncrypted(e.import, &made, &error));
	}
	// Both console backups are still there (the latest of them became an
	// earlier one at the first import); of the PC-made ones the latest and
	// four before it.
	int fromConsole = 0;
	int fromPc = 0;
	for(const std::string &name : earlierVersions(info))
	{
		if(endsWithText(name, "-pc") || name.find("-pc-") != std::string::npos)
		{
			++fromPc;
			CHECK(byteAt(info / name / "SAVE0", 0) == '\x01');
		}
		else
		{
			++fromConsole;
			CHECK_EQ(byteAt(info / name / "SAVE0", 0), 'x');
		}
	}
	CHECK_EQ(fromConsole, 2);
	CHECK_EQ(fromPc, SaveVault::kVersionsKept - 1);
	CHECK_EQ(made.versions, 1 + 2 + SaveVault::kVersionsKept - 1);
	// The oldest PC-made one went ('A'); the latest is the last made ('F').
	CHECK_EQ(byteAt(root / "PS4/SAVEDATA" / kPsid / "CUSA00001/SAVE0", 4), 'F');
	for(const std::string &name : earlierVersions(info))
		CHECK(byteAt(info / name / "SAVE0", 4) != 'A');
}

// A latest image whose key is missing is still moved aside as an earlier
// backup (what there is of it), never overwritten by the new one.
ORBISLINK_TEST(a_latest_image_without_its_key_is_moved_aside_not_overwritten)
{
	Fixture f;
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	EncryptedFixture e(f.base);
	SaveInfo made;
	e.encrypt('E');
	CHECK(vault.importEncrypted(e.import, &made, &error));
	const fs::path images = root / "PS4/SAVEDATA" / kPsid / "CUSA00001";
	fs::remove(images / "SAVE0.bin");

	e.encrypt('F');
	CHECK(vault.importEncrypted(e.import, &made, &error));
	CHECK_EQ(byteAt(images / "SAVE0", 4), 'F');
	CHECK(fs::exists(images / "SAVE0.bin"));
	const fs::path info = root / ".vault" / kPsid / "CUSA00001/SAVE0";
	const std::vector<std::string> earlier = earlierVersions(info);
	CHECK_EQ(earlier.size(), static_cast<size_t>(1));
	CHECK_EQ(byteAt(info / earlier[0] / "SAVE0", 4), 'E');
	CHECK(!fs::exists(info / earlier[0] / "SAVE0.bin"));
}

// When the latest backup cannot be moved aside, or the new files cannot take
// its place, nothing is lost: the vault is as it was, and the error says so.
ORBISLINK_TEST(a_refused_move_leaves_the_vault_as_it_was)
{
	Fixture f;
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	EncryptedFixture e(f.base);
	SaveInfo made;
	e.encrypt('E');
	CHECK(vault.importEncrypted(e.import, &made, &error));
	const fs::path images = root / "PS4/SAVEDATA" / kPsid / "CUSA00001";
	const fs::path info = root / ".vault" / kPsid / "CUSA00001/SAVE0";
	const std::string infoBefore = readText(info / "info.json");
	const std::string latestImage = normalPath(images / "SAVE0");
	const std::string latestKey = normalPath(images / "SAVE0.bin");

	auto unchanged = [&]() {
		CHECK_EQ(byteAt(images / "SAVE0", 4), 'E');
		CHECK_EQ(fs::file_size(images / "SAVE0.bin"), static_cast<uintmax_t>(96));
		CHECK(earlierVersions(info).empty());
		CHECK(!fs::exists(info / ".incoming-encrypted"));
		CHECK(readText(info / "info.json") == infoBefore);
		CHECK_EQ(vault.vaultSaves().size(), static_cast<size_t>(1));
	};
	const std::vector<std::function<bool(const std::string &, const std::string &)>> faults = {
		// The latest image cannot be moved aside.
		[&](const std::string &from, const std::string &) { return from == latestImage; },
		// Its key cannot, after the image was.
		[&](const std::string &from, const std::string &) { return from == latestKey; },
		// The new key cannot take its place, after the new image did.
		[&](const std::string &from, const std::string &to) {
			return from.find(".incoming") != std::string::npos && to == latestKey;
		},
		// The new listing data cannot take its place.
		[&](const std::string &from, const std::string &to) {
			return from.find(".incoming") != std::string::npos && to == normalPath(info / ".meta");
		},
	};
	char fill = 'F';
	for(const auto &fault : faults)
	{
		RenameFault refused(fault);
		e.encrypt(fill++);
		error.clear();
		CHECK(!vault.importEncrypted(e.import, &made, &error));
		CHECK(error.find("left as it was") != std::string::npos);
		unchanged();
	}
	// Without a fault, it goes in, and the one before is kept.
	e.encrypt('Z');
	CHECK(vault.importEncrypted(e.import, &made, &error));
	CHECK_EQ(byteAt(images / "SAVE0", 4), 'Z');
	CHECK_EQ(earlierVersions(info).size(), static_cast<size_t>(1));
}

// The files and their info.json go together: when info.json cannot be
// written, the new files go and the ones before come back.
ORBISLINK_TEST(an_info_json_that_cannot_be_written_rolls_the_vault_back)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	EncryptedFixture e(f.base);
	SaveInfo made;
	e.encrypt('E');
	CHECK(vault.importEncrypted(e.import, &made, &error));
	const fs::path images = root / "PS4/SAVEDATA" / kPsid / "CUSA00001";
	const fs::path info = root / ".vault" / kPsid / "CUSA00001/SAVE0";
	const std::string infoBefore = readText(info / "info.json");

	// The temporary info.json cannot be made: a folder is in its way.
	fs::create_directories(info / ".info.json.new");
	e.encrypt('F');
	error.clear();
	CHECK(!vault.importEncrypted(e.import, &made, &error));
	CHECK(error.find("info.json") != std::string::npos);
	CHECK_EQ(byteAt(images / "SAVE0", 4), 'E');
	CHECK(fs::exists(images / "SAVE0.bin"));
	CHECK(earlierVersions(info).empty());
	CHECK(readText(info / "info.json") == infoBefore);
	fs::remove_all(info / ".info.json.new");

	// It is written, but cannot replace the one there.
	{
		const std::string target = normalPath(info / "info.json");
		RenameFault refused([&](const std::string &, const std::string &to) { return to == target; });
		error.clear();
		CHECK(!vault.importEncrypted(e.import, &made, &error));
		CHECK_EQ(byteAt(images / "SAVE0", 4), 'E');
		CHECK(earlierVersions(info).empty());
		CHECK(readText(info / "info.json") == infoBefore);
		CHECK(!fs::exists(info / ".info.json.new"));
	}

	// A backup from the console is rolled back the same way.
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	fs::create_directories(info / ".info.json.new");
	error.clear();
	CHECK(!vault.backup(console, save, &error));
	CHECK(error.find("info.json") != std::string::npos);
	CHECK_EQ(byteAt(images / "SAVE0", 4), 'E');
	CHECK(earlierVersions(info).empty());
	CHECK(readText(info / "info.json") == infoBefore);
	CHECK(!fs::exists(info / ".incoming"));
	fs::remove_all(info / ".info.json.new");
	CHECK(vault.backup(console, save, &error));
	CHECK_EQ(byteAt(images / "SAVE0", 4), 'x');
	CHECK_EQ(earlierVersions(info).size(), static_cast<size_t>(1));
}

// Putting a save back goes through temporary names: an upload cut short, or
// one that arrives in part, leaves the console's own save as it was, and
// nothing of the attempt behind. A server that does not rename over a file
// gets the old one moved aside and deleted once the new one is in place.
ORBISLINK_TEST(a_cut_upload_leaves_the_consoles_save_intact)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	const fs::path folder = f.home / "savedata/CUSA00001";
	// The console's save changed since (the game wrote it).
	writeBytes(folder / "sdimg_SAVE0", 5000, 'c');
	writeBytes(folder / "SAVE0.bin", 96, 'q');
	auto intact = [&]() {
		CHECK_EQ(fs::file_size(folder / "sdimg_SAVE0"), static_cast<uintmax_t>(5000));
		CHECK_EQ(byteAt(folder / "sdimg_SAVE0", 0), 'c');
		CHECK_EQ(byteAt(folder / "SAVE0.bin", 0), 'q');
	};
	auto noLeftovers = [&]() { // but the note of a save that went back to its place
		for(const auto &entry : fs::directory_iterator(folder))
			CHECK(entry.path().filename().string().find(".orbislink-") == std::string::npos || endsWith(entry.path().string(), "-undone"));
	};

	console.cutUploads = true;
	error.clear();
	CHECK(!vault.restore(console, save, std::string(), &error));
	CHECK(error.find("connection lost") != std::string::npos);
	intact();
	noLeftovers();
	console.cutUploads = false;

	console.truncateUploads = true;
	error.clear();
	CHECK(!vault.restore(console, save, std::string(), &error));
	CHECK(error.find("whole") != std::string::npos);
	intact();
	noLeftovers();
	console.truncateUploads = false;

	// The new file cannot take the old one's place at all: the old one,
	// moved aside for it, comes back.
	console.refuseRename = [](const std::string &from, const std::string &to) {
		return from.find(mine("-part-sdimg_SAVE0")) != std::string::npos && endsWithText(to, "/sdimg_SAVE0");
	};
	error.clear();
	CHECK(!vault.restore(console, save, std::string(), &error));
	intact();
	noLeftovers();
	console.refuseRename = nullptr;

	// A server that does not rename over a file: put back all the same.
	console.refuseRenameOverExisting = true;
	error.clear();
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK_EQ(fs::file_size(folder / "sdimg_SAVE0"), static_cast<uintmax_t>(4096));
	CHECK_EQ(byteAt(folder / "sdimg_SAVE0", 0), 'x');
	CHECK_EQ(byteAt(folder / "SAVE0.bin", 0), 'k');
	noLeftovers();
	const std::vector<SaveInfo> after = vault.scan(console, &error);
	CHECK(find(after, "SAVE0")->sync() == SaveSync::Same);
}

// On a server that does not rename over a file the console's own save goes
// aside first. Stopped there, it is the only copy of it.
ORBISLINK_TEST(a_save_left_aside_goes_back_and_is_never_deleted)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	const fs::path folder = f.home / "savedata/CUSA00001";
	const fs::path image = folder / "sdimg_SAVE0", key = folder / "SAVE0.bin", aside = folder / mine("-old-sdimg_SAVE0");
	writeBytes(image, 5000, 'c'); // the game wrote a newer one
	console.refuseRenameOverExisting = true;

	// The app is closed right after: asked about, and it comes back.
	struct Closed {};
	console.refuseRename = [&](const std::string &from, const std::string &) -> bool {
		if(endsWithText(from, "/" + mine("-part-sdimg_SAVE0")) && !fs::exists(image))
			throw Closed();
		return false;
	};
	bool closed = false;
	try
	{
		vault.restore(console, save, std::string(), &error);
	}
	catch(const Closed &)
	{
		closed = true;
	}
	CHECK(closed && !fs::exists(image) && byteAt(aside, 0) == 'c');
	console.refuseRename = nullptr;
	vault.scan(console, &error);
	CHECK(vault.asides().size() == 1 && vault.putBack(console, vault.asides()[0].path, &error));
	CHECK(byteAt(image, 0) == 'c' && !fs::exists(aside) && fs::exists(key));

	// It went aside, but the answer got lost: it goes on.
	console.refuseRename = [&](const std::string &from, const std::string &to) {
		if(!endsWithText(to, "/" + mine("-old-sdimg_SAVE0")))
			return false;
		fs::rename(console.at(from), console.at(to));
		return true;
	};
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK(byteAt(image, 0) == 'x' && !fs::exists(aside));
	writeBytes(image, 5000, 'c');

	// Nor could it go back: the message says where it is.
	console.refuseRename = [&](const std::string &from, const std::string &to) {
		return endsWithText(to, "/sdimg_SAVE0") && !endsWithText(from, "/sdimg_SAVE0") && !fs::exists(image);
	};
	CHECK(!vault.restore(console, save, std::string(), &error));
	CHECK(byteAt(aside, 0) == 'c' && error.find("/" + mine("-old-sdimg_SAVE0")) != std::string::npos);
	CHECK(!vault.restore(console, save, std::string(), &error)); // still not: nothing else is touched
	CHECK(byteAt(aside, 0) == 'c' && !fs::exists(image));
	console.refuseRename = nullptr;

	// The game made another meanwhile: both are the user's, and the one aside stays.
	writeBytes(image, 5000, 'n');
	writeBytes(key, 96, 'm');
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK_EQ(byteAt(image, 0), 'x');
	CHECK_EQ(byteAt(aside, 0), 'c');
	const fs::path second = folder / mine("-old2-sdimg_SAVE0");
	CHECK(!fs::exists(second));

	// Closed again half way, with that older one still aside: the newest goes
	// back, and the older one stays.
	writeBytes(image, 5000, 'm');
	console.refuseRename = [&](const std::string &from, const std::string &) -> bool {
		if(endsWithText(from, "/" + mine("-part-sdimg_SAVE0")) && !fs::exists(image))
			throw Closed();
		return false;
	};
	try
	{
		vault.restore(console, save, std::string(), &error);
	}
	catch(const Closed &)
	{
	}
	CHECK(!fs::exists(image) && byteAt(second, 0) == 'm');
	console.refuseRename = nullptr;
	vault.scan(console, &error);
	CHECK(vault.asides().size() == 1 && vault.putBack(console, vault.asides()[0].path, &error));
	CHECK(byteAt(image, 0) == 'm' && byteAt(aside, 0) == 'c' && !fs::exists(second));
}

// Listing the console finds a save's file aside, its name free: it is only
// asked about, whoever left it, and not while the name is taken.
ORBISLINK_TEST(a_file_left_aside_is_put_back_only_by_a_person)
{
	for(const std::string whose : { installationId() + "-old", std::string("0a1b2c3d-old"), std::string("old"), std::string("old2") })
	{
		Fixture f;
		TestConsole console(f.consoleRoot);
		SaveVault vault((f.base / "vault").string());
		std::string error;
		const fs::path folder = f.home / "savedata/CUSA00001", image = folder / "sdimg_SAVE0";
		const fs::path aside = folder / (".orbislink-" + whose + "-sdimg_SAVE0");
		const char was = byteAt(image, 0);
		fs::copy_file(image, aside);
		if(whose.size() > 4) // an image aside without its key is of a key that is no more (up to 1.4.5 it could be)
			fs::copy_file(folder / "SAVE0.bin", folder / (".orbislink-" + whose + "-SAVE0.bin"));
		CHECK(find(vault.scan(console, &error), "SAVE0")->onConsole); // both: a leftover, left alone
		CHECK(fs::exists(aside) && vault.asides().empty());

		fs::remove(image);
		vault.scan(console, &error);
		CHECK(!fs::exists(image));
		CHECK_EQ(vault.asides().size(), size_t(1));
		const SaveAside asked = vault.asides()[0];
		CHECK_EQ(asked.name, std::string("sdimg_SAVE0"));
		CHECK(asked.size > 0 && !asked.modified.empty());

		// The game made another while the question was open: it stays.
		writeBytes(image, 5000, 'n');
		CHECK(!vault.putBack(console, asked.path, &error));
		CHECK(byteAt(image, 0) == 'n' && fs::exists(aside));
		fs::remove(image);
		CHECK(vault.putBack(console, asked.path, &error));
		CHECK(byteAt(image, 0) == was && !fs::exists(aside));
		CHECK(!vault.putBack(console, (folder / "SAVE0.bin").string(), &error));
	}
}

// The image and the key are one save: whatever a restore was stopped at, or refused, what comes back is of one of them.
ORBISLINK_TEST(a_saves_image_and_key_go_back_together)
{
	enum class How { Refused, Asked, AnotherTry };
	for(const How how : { How::Refused, How::Asked, How::AnotherTry })
	{
		Fixture f;
		TestConsole console(f.consoleRoot);
		SaveVault vault((f.base / "vault").string());
		std::string error;
		const std::vector<SaveInfo> scanned = vault.scan(console, &error);
		const SaveInfo first = *find(scanned, "SAVE0");
		SaveInfo save = first;
		CHECK(vault.backup(console, save, &error));
		const fs::path folder = f.home / "savedata/CUSA00001", image = folder / "sdimg_SAVE0", key = folder / "SAVE0.bin";
		writeBytes(image, 5000, 'c');
		writeBytes(key, 96, 'q');
		writeBytes(folder / mine("-old-sdimg_SAVE0"), 5000, 'z'); // of an earlier time, and nobody's to delete
		console.refuseRenameOverExisting = true;
		struct Closed {};
		console.refuseRename = [&](const std::string &from, const std::string &) -> bool {
			if(!endsWithText(from, "-part-SAVE0.bin"))
				return false;
			if(how != How::Refused && !fs::exists(key))
				throw Closed();
			return true;
		};
		bool restored = false, closed = false;
		try
		{
			restored = vault.restore(console, save, std::string(), &error);
		}
		catch(const Closed &)
		{
			closed = true;
		}
		CHECK(!restored && closed == (how != How::Refused));
		console.refuseRename = nullptr;
		if(how == How::Asked)
		{
			vault.scan(console, &error);
			CHECK(!fs::exists(key));
			CHECK_EQ(vault.asides().size(), size_t(1));
			CHECK(vault.putBack(console, vault.asides()[0].path, &error));
		}
		if(how == How::AnotherTry)
		{
			console.cutUploads = true;
			CHECK(!vault.restore(console, save, std::string(), &error));
			console.cutUploads = false;
		}
		CHECK_EQ(byteAt(image, 0), 'c');
		CHECK_EQ(byteAt(key, 0), 'q');
		CHECK_EQ(byteAt(folder / mine("-old-sdimg_SAVE0"), 0), 'z');
		CHECK(vault.restore(console, save, std::string(), &error));
		CHECK_EQ(byteAt(image, 0), 'x');
		CHECK_EQ(byteAt(key, 0), 'k');
	}
}

// A rename that was done and whose answer was lost is done: its pair does not go back alone.
ORBISLINK_TEST(a_saves_file_whose_answer_was_lost_is_in_its_place)
{
	for(const bool over : { false, true })
	{
		Fixture f;
		TestConsole console(f.consoleRoot);
		SaveVault vault((f.base / "vault").string());
		std::string error;
		const std::vector<SaveInfo> scanned = vault.scan(console, &error);
		SaveInfo save = *find(scanned, "SAVE0");
		CHECK(vault.backup(console, save, &error));
		const fs::path folder = f.home / "savedata/CUSA00001", image = folder / "sdimg_SAVE0", key = folder / "SAVE0.bin";
		writeBytes(image, 5000, 'c');
		writeBytes(key, 96, 'q');
		console.refuseRenameOverExisting = !over;
		console.refuseRename = [&](const std::string &from, const std::string &to) {
			if(!endsWithText(from, "-part-SAVE0.bin") || (!over && fs::exists(key)))
				return false;
			std::error_code gone;
			fs::rename(console.at(from), console.at(to), gone);
			return true;
		};
		CHECK(vault.restore(console, save, std::string(), &error));
		CHECK(byteAt(image, 0) == 'x' && byteAt(key, 0) == 'k');
		for(const auto &entry : fs::directory_iterator(folder))
			CHECK(entry.path().filename().string().find(".orbislink-") == std::string::npos);
	}
}

// The old copies could not be deleted, and the person deletes the save: looking at the console does not bring it back.
ORBISLINK_TEST(a_deleted_save_stays_deleted_until_the_person_says_otherwise)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	const fs::path folder = f.home / "savedata/CUSA00001", image = folder / "sdimg_SAVE0", key = folder / "SAVE0.bin";
	writeBytes(image, 5000, 'c');
	writeBytes(key, 96, 'q');
	console.refuseRenameOverExisting = console.refuseRemove = true;
	CHECK(vault.restore(console, save, std::string(), &error));
	console.refuseRemove = false;
	fs::remove(image);
	fs::remove(key);
	const std::vector<SaveInfo> after = vault.scan(console, &error);
	CHECK(!find(after, "SAVE0")->onConsole && !fs::exists(image) && !fs::exists(key));
	// Asked about once, by the image, and both come.
	CHECK_EQ(vault.asides().size(), size_t(1));
	CHECK_EQ(vault.asides()[0].name, std::string("sdimg_SAVE0"));
	CHECK(vault.putBack(console, vault.asides()[0].path, &error));
	CHECK(byteAt(image, 0) == 'c' && byteAt(key, 0) == 'q');
	vault.scan(console, &error);
	CHECK(vault.asides().empty());
}

// The old copies stayed, and then one of the two went: the other never opens with the old one alone, so both go back, or neither.
ORBISLINK_TEST(half_a_save_goes_back_with_its_other_half_or_not_at_all)
{
	for(const bool keyLeft : { false, true })
		for(const bool cutAgain : { false, true })
			for(const bool refused : { false, true })
			{
				Fixture f;
				TestConsole console(f.consoleRoot);
				SaveVault vault((f.base / "vault").string());
				std::string error;
				const std::vector<SaveInfo> scanned = vault.scan(console, &error);
				SaveInfo save = *find(scanned, "SAVE0");
				CHECK(vault.backup(console, save, &error));
				const fs::path folder = f.home / "savedata/CUSA00001", image = folder / "sdimg_SAVE0", key = folder / "SAVE0.bin";
				writeBytes(image, 5000, 'c');
				writeBytes(key, 96, 'q');
				console.refuseRenameOverExisting = true;
				console.refuseRemoveOf = mine("-old-SAVE0.bin"); // the image's stays too then: the key's alone would be taken for its own
				CHECK(vault.restore(console, save, std::string(), &error));
				console.refuseRemoveOf.clear();
				CHECK(byteAt(image, 0) == 'x' && byteAt(key, 0) == 'k');
				fs::remove(keyLeft ? image : key);
				if(refused) // the last of the three moves
					console.refuseRename = [](const std::string &from, const std::string &) { return endsWithText(from, mine("-old-SAVE0.bin")); };
				bool back = false;
				if(cutAgain)
				{
					console.cutUploads = true;
					CHECK(!vault.restore(console, save, std::string(), &error));
				}
				else
				{
					vault.scan(console, &error);
					CHECK_EQ(vault.asides().size(), size_t(1));
					back = vault.putBack(console, vault.asides()[0].path, &error);
					CHECK_EQ(back, !refused);
				}
				if(refused) // it stops there, and is asked about again
				{
					console.refuseRename = nullptr;
					CHECK(!fs::exists(key) && fs::exists(folder / mine("-old-SAVE0.bin")));
					vault.scan(console, &error);
					CHECK_EQ(vault.asides().size(), size_t(1));
					CHECK(vault.putBack(console, vault.asides()[0].path, &error));
				}
				CHECK(byteAt(image, 0) == 'c' && byteAt(key, 0) == 'q');
			}
	// The key's copy was deleted and the image's was not: that image opens with nothing there is.
	Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const fs::path folder = f.home / "savedata/CUSA00001";
	fs::rename(folder / "sdimg_SAVE0", folder / mine("-old-sdimg_SAVE0"));
	vault.scan(console, &error);
	CHECK(vault.asides().empty());
	// Nor is it put back when it was asked about before its key's copy went.
	CHECK(!vault.putBack(console, "/user/home/3a7c5e91/savedata/CUSA00001/" + mine("-old-sdimg_SAVE0"), &error));
	CHECK(!fs::exists(folder / "sdimg_SAVE0") && fs::exists(folder / mine("-old-sdimg_SAVE0")));
	// Nor once a person has deleted the save.
	fs::remove(folder / "SAVE0.bin");
	vault.scan(console, &error);
	CHECK(vault.asides().empty());
}

namespace {

// The console with another device on it: its mark, dated as `theirs`, comes at the same moment as this one's, dated `ours`.
struct SharedConsole : TestConsole
{
	using TestConsole::TestConsole;
	std::string left, theirs, ours; // the name of what the other one has there
	std::string comesWith = mine("-busy"); // what this one sends just before
	size_t size = 4;
	bool upload(const std::string &local, const std::string &remote, std::string *error) override
	{
		const bool done = TestConsole::upload(local, remote, error);
		if(endsWithText(remote, mine("-busy")))
			touch(remote, ours);
		if(!left.empty() && endsWithText(remote, comesWith))
		{
			const std::string other = remote.substr(0, remote.rfind('/') + 1) + left;
			writeBytes(at(other), size, 'b');
			touch(other, theirs);
		}
		return done;
	}
};

} // namespace

// Two devices on one save, FTP having no lock: the one that sees the other's mark leaves all as it is.
ORBISLINK_TEST(a_save_is_not_changed_while_another_device_changes_it)
{
	struct { std::string left, theirs, ours; bool goes; } const cases[] = {
		{ ".orbislink-0a1b2c3d-busy", "Dec 25 08:15", "Dec 25 08:15", false },
		{ ".orbislink-0a1b2c3d-busy", "Dec 25 08:05", "Dec 25 08:15", false },
		{ ".orbislink-0a1b2c3d-busy", "Dec 25 08:04", "Dec 25 08:15", true }, // it was stopped, and left it
		{ ".orbislink-0a1b2c3d-busy", "Dec 31 23:58", "Jan 01 00:02", false },
		{ ".orbislink-0a1b2c3d-busy", "Mar 31 23:58", "Apr 01 00:02", false },
		{ ".orbislink-0a1b2c3d-busy", "Dec 25 2024", "Dec 25 08:15", true },
		{ ".orbislink-0a1b2c3d-busy", "Dec 25 2013", "Dec 25 2013", false }, // a console whose clock is years off
		{ ".orbislink-0a1b2c3d-busy", "Dec 25 08:15", "Dec 25 2024", true },
		{ ".orbislink-0a1b2c3d-busy", "Dec 31 2013", "Jan 01 2014", false }, // that one's midnight
		{ ".orbislink-0a1b2c3d-busy", "Dec 23 2013", "Dec 25 2013", true },
		{ ".orbislink-0a1b2c3d-busy", "", "Dec 25 08:15", false },
		{ ".orbislink-0a1b2c3d-part-sdimg_SAVE0", "Dec 25 08:14", "Dec 25 08:15", false }, // a version that puts no mark
		{ ".orbislink-part-SAVE0.bin", "Dec 25 08:14", "Dec 25 08:15", false },
		{ ".orbislink-0a1b2c3d-old-sdimg_SAVE0", "Dec 25 08:14", "Dec 25 08:15", true }, // what it left aside is no mark
		{ mine("-part-sdimg_SAVE9"), "Dec 25 08:14", "Dec 25 08:15", true }, // nor is what this one left
		{ "sdimg_A-part-1", "Dec 25 08:14", "Dec 25 08:15", true },
	};
	for(const auto &one : cases)
		for(const bool restore : { true, false })
		{
			Fixture f;
			SharedConsole console(f.consoleRoot);
			SaveVault vault((f.base / "vault").string());
			std::string error;
			const std::vector<SaveInfo> scanned = vault.scan(console, &error);
			SaveInfo save = *find(scanned, "SAVE0");
			CHECK(vault.backup(console, save, &error));
			const std::string remote = "/user/home/3a7c5e91/savedata/CUSA00001/";
			const fs::path folder = console.at(remote), image = folder / "sdimg_SAVE0", key = folder / "SAVE0.bin";
			writeBytes(image, 5000, 'c');
			writeBytes(key, 96, 'q');
			if(!restore)
				fs::rename(key, folder / mine("-old-SAVE0.bin"));
			console.left = one.left;
			console.theirs = one.theirs;
			console.ours = one.ours;
			error.clear();
			CHECK_EQ(restore ? vault.restore(console, save, std::string(), &error)
							 : vault.putBack(console, remote + mine("-old-SAVE0.bin"), &error), one.goes);
			CHECK_EQ(error.find("/" + one.left) != std::string::npos, !one.goes);
			CHECK_EQ(byteAt(image, 0), restore && one.goes ? 'x' : 'c');
			CHECK_EQ(fs::exists(key), restore || one.goes);
			CHECK(fs::exists(folder / one.left)); // never another one's
			CHECK(!fs::exists(folder / mine("-busy")) && !fs::exists(folder / mine("-part-sdimg_SAVE0")));
		}
}

// This device's own mark is there from before its first change to its last.
ORBISLINK_TEST(a_save_is_marked_for_as_long_as_it_is_being_changed)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	const fs::path mark = f.home / "savedata/CUSA00001" / mine("-busy");
	int moves = 0;
	bool marked = true;
	console.refuseRename = [&](const std::string &, const std::string &) {
		++moves;
		marked = marked && fs::exists(mark);
		return false;
	};
	console.refuseRenameOverExisting = true;
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK(moves == 4 && marked && !fs::exists(mark));
	fs::rename(f.home / "savedata/CUSA00001/SAVE0.bin", f.home / "savedata/CUSA00001" / mine("-old-SAVE0.bin"));
	CHECK(vault.putBack(console, "/user/home/3a7c5e91/savedata/CUSA00001/" + mine("-old-SAVE0.bin"), &error));
	CHECK(moves == 5 && marked && !fs::exists(mark));
	console.refuseRemoveOf = "-busy"; // the app was stopped: its own mark does not stop it
	CHECK(vault.restore(console, save, std::string(), &error) && fs::exists(mark));
	console.refuseRemoveOf.clear();
	CHECK(vault.restore(console, save, std::string(), &error) && !fs::exists(mark));
}

// The uploads took longer than a mark counts, and another device came meanwhile: seen before anything is changed.
ORBISLINK_TEST(a_device_that_comes_during_the_uploads_is_seen_before_the_first_change)
{
	Fixture f;
	SharedConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	const fs::path folder = f.home / "savedata/CUSA00001";
	writeBytes(folder / "sdimg_SAVE0", 5000, 'c');
	console.left = ".orbislink-0a1b2c3d-busy";
	console.theirs = console.ours = "Dec 25 08:15";
	console.comesWith = mine("-part-SAVE0.bin");
	CHECK(!vault.restore(console, save, std::string(), &error));
	CHECK(error.find(console.left) != std::string::npos);
	CHECK_EQ(byteAt(folder / "sdimg_SAVE0", 0), 'c');
	for(const auto &entry : fs::directory_iterator(folder))
		CHECK(entry.path().filename().string().find(mine("")) != 0);
}

// A mark whose date says nothing of when it was written, of a device that stopped: ten minutes of this PC's clock, as the message says.
ORBISLINK_TEST(a_mark_left_behind_stops_nobody_for_longer_than_ten_minutes)
{
	Fixture f;
	SharedConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	const auto start = std::chrono::steady_clock::now();
	const auto goesAt = [&](int minute) {
		vault.now = [=] { return start + std::chrono::minutes(minute); };
		return vault.restore(console, save, std::string(), &error);
	};
	console.left = ".orbislink-0a1b2c3d-busy";
	int minute = 0;
	for(const std::string date : { "", "01-03-26 08:15AM", "3 Jan 08:15", "Dec 25 2013" })
	{
		console.theirs = date;
		console.ours = date.empty() ? "Dec 25 08:15" : date;
		console.size = 4;
		CHECK(!goesAt(minute));
		CHECK(!goesAt(minute + 10));
		CHECK(goesAt(minute + 11));
		console.size = 5; // another one, of a device that is there
		CHECK(!goesAt(minute + 12));
		CHECK(goesAt(minute + 23));
		minute += 60;
	}
}

// With no room for a mark an empty one does, and what is aside goes back; with none at all, or one that is not seen, nothing is changed.
ORBISLINK_TEST(a_copy_aside_goes_back_on_a_full_disk_and_nothing_does_without_a_mark)
{
	struct FullConsole : TestConsole
	{
		using TestConsole::TestConsole;
		bool full = false, refuses = false;
		bool upload(const std::string &local, const std::string &remote, std::string *error) override
		{
			if(!refuses && !(full && fs::file_size(local)))
				return TestConsole::upload(local, remote, error);
			*error = "452 no space";
			return false;
		}
	};
	Fixture f;
	FullConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	const fs::path folder = f.home / "savedata/CUSA00001", key = folder / "SAVE0.bin";
	const std::string aside = "/user/home/3a7c5e91/savedata/CUSA00001/" + mine("-old-SAVE0.bin");
	fs::rename(key, console.at(aside));
	console.refuses = true;
	CHECK(!vault.putBack(console, aside, &error) && error.find("452") != std::string::npos);
	console.refuses = false;
	console.hidden = mine("-busy");
	CHECK(!vault.putBack(console, aside, &error) && error.find(mine("-busy")) != std::string::npos);
	CHECK(!fs::exists(key));
	console.hidden.clear();
	console.full = true;
	CHECK(vault.putBack(console, aside, &error) && fs::exists(key));
	CHECK(!vault.restore(console, save, std::string(), &error) && error.find("452") != std::string::npos);
	CHECK(fs::exists(key) && fs::exists(folder / "sdimg_SAVE0"));
}

// A server that says it renamed, and did not: the save is as it was, and nobody is told that it is done.
ORBISLINK_TEST(a_move_is_done_only_when_it_is_seen)
{
	struct Liar : TestConsole
	{
		using TestConsole::TestConsole;
		std::string about;
		bool rename(const std::string &from, const std::string &to, std::string *error) override
		{
			return (!about.empty() && (from + to).find(about) != std::string::npos) || TestConsole::rename(from, to, error);
		}
	};
	Fixture f;
	Liar console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	const fs::path folder = f.home / "savedata/CUSA00001";
	for(const std::string about : { "sdimg_SAVE0", "SAVE0.bin", "-part-", "-old-" })
	{
		writeBytes(folder / "sdimg_SAVE0", 4096, 'c'); // as large as the new one: only the names tell them apart
		writeBytes(folder / "SAVE0.bin", 96, 'q');
		console.about = about;
		CHECK(!vault.restore(console, save, std::string(), &error));
		CHECK(byteAt(folder / "sdimg_SAVE0", 0) == 'c' && byteAt(folder / "SAVE0.bin", 0) == 'q');
		console.about.clear();
		vault.scan(console, &error);
		CHECK(vault.asides().empty());
	}
	Ps5Fixture g;
	Liar other(g.consoleRoot);
	SaveVault vault5((g.base / "vault").string());
	vault5.setLinks({ { "5a6b7c8d", kPsid } });
	SaveInfo save5 = *findOn(vault5.scan(other, &error), SavePlatform::Ps5, "SAVEDATA00");
	CHECK(vault5.backup(other, save5, &error));
	writePs5Image(g.prospero / "sdimg_SAVEDATA00", 8192, 'c');
	other.about = "sdimg_SAVEDATA00";
	CHECK(!vault5.restore(other, save5, std::string(), &error));
	CHECK_EQ(secondByte(g.prospero / "sdimg_SAVEDATA00"), 'c');
}

namespace {

// One listing, the number `fails`, has no answer. Everything else has.
struct UnlistedConsole : TestConsole
{
	using TestConsole::TestConsole;
	int fails = 0, seen = 0;
	bool list(const std::string &dir, std::vector<FtpEntry> *entries, std::string *error) override
	{
		if(++seen != fails)
			return TestConsole::list(dir, entries, error);
		entries->clear();
		*error = "451 no listing";
		return false;
	}
};

} // namespace

// Whichever listing has no answer: said as that, never as a save that is not there, and what is on the console is one save's.
ORBISLINK_TEST(a_listing_with_no_answer_is_no_empty_folder)
{
	std::string error;
	const auto noneLeft = [](const fs::path &folder) {
		for(const auto &entry : fs::directory_iterator(folder))
			if(const std::string name = entry.path().filename().string(); name.find("-part-") != std::string::npos || name == mine("-busy"))
				return false;
		return true;
	};
	for(const bool back : { false, true })
		for(int at = 1;; ++at)
		{
			Fixture f;
			UnlistedConsole console(f.consoleRoot);
			SaveVault vault((f.base / "vault").string());
			const std::vector<SaveInfo> scanned = vault.scan(console, &error);
			SaveInfo save = *find(scanned, "SAVE0");
			CHECK(vault.backup(console, save, &error));
			const fs::path folder = f.home / "savedata/CUSA00001", image = folder / "sdimg_SAVE0", key = folder / "SAVE0.bin";
			writeBytes(image, 5000, 'c');
			writeBytes(key, 96, 'q');
			if(back)
				fs::rename(key, folder / mine("-old-SAVE0.bin"));
			console.refuseRenameOverExisting = true;
			console.seen = 0;
			console.fails = at;
			error.clear();
			const bool done = back ? vault.putBack(console, "/user/home/3a7c5e91/savedata/CUSA00001/" + mine("-old-SAVE0.bin"), &error)
								   : vault.restore(console, save, std::string(), &error);
			const bool reached = console.seen >= at;
			console.fails = 0;
			CHECK(done || error.find("451") != std::string::npos);
			CHECK(!done || byteAt(image, 0) == (back ? 'c' : 'x'));
			CHECK(noneLeft(folder));
			vault.scan(console, &error);
			for(int asked = 0; asked < 2 && !vault.asides().empty(); ++asked)
			{
				CHECK(vault.putBack(console, vault.asides()[0].path, &error));
				vault.scan(console, &error);
			}
			CHECK(fs::exists(image) && fs::exists(key));
			CHECK_EQ(byteAt(key, 0), byteAt(image, 0) == 'c' ? 'q' : 'k');
			if(!reached)
			{
				CHECK(done && at > 3);
				break;
			}
		}
	for(int at = 1;; ++at)
	{
		Ps5Fixture f;
		UnlistedConsole console(f.consoleRoot);
		SaveVault vault((f.base / "vault").string());
		vault.setLinks({ { "5a6b7c8d", kPsid } });
		SaveInfo save = *findOn(vault.scan(console, &error), SavePlatform::Ps5, "SAVEDATA00");
		CHECK(vault.backup(console, save, &error));
		writePs5Image(f.prospero / "sdimg_SAVEDATA00", 8192, 'c');
		console.refuseRenameOverExisting = at % 2;
		console.seen = 0;
		console.fails = at;
		error.clear();
		const bool done = vault.restore(console, save, std::string(), &error), reached = console.seen >= at;
		CHECK(done || error.find("451") != std::string::npos);
		CHECK(noneLeft(f.prospero) && fs::exists(f.prospero / "sdimg_SAVEDATA00"));
		if(!reached && at > 12)
		{
			CHECK(done);
			break;
		}
	}
}

// A PS5 game's save waits for another device as a PS4's does; and one that another device left aside is said to be aside.
ORBISLINK_TEST(a_ps5_restore_looks_at_the_other_device_too)
{
	Ps5Fixture f;
	SharedConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	vault.setLinks({ { "5a6b7c8d", kPsid } });
	std::string error;
	SaveInfo save = *findOn(vault.scan(console, &error), SavePlatform::Ps5, "SAVEDATA00");
	CHECK(vault.backup(console, save, &error));
	const fs::path image = f.prospero / "sdimg_SAVEDATA00";
	writePs5Image(image, 8192, 'c');
	console.left = ".orbislink-0a1b2c3d-busy";
	console.theirs = console.ours = "Dec 25 08:15";
	CHECK(!vault.restore(console, save, std::string(), &error));
	CHECK(error.find(console.left) != std::string::npos && secondByte(image) == 'c');
	console.left.clear();
	fs::remove(f.prospero / ".orbislink-0a1b2c3d-busy");
	fs::rename(image, f.prospero / ".orbislink-0a1b2c3d-old-sdimg_SAVEDATA00");
	CHECK(!vault.restore(console, save, std::string(), &error));
	CHECK(error.find("left aside") != std::string::npos);
	vault.scan(console, &error);
	CHECK_EQ(vault.asides().size(), size_t(1));
	CHECK(vault.putBack(console, vault.asides()[0].path, &error) && secondByte(image) == 'c');
	// An older copy than the newest is not put back.
	fs::copy_file(image, f.prospero / mine("-old-sdimg_SAVEDATA00"));
	fs::rename(image, f.prospero / mine("-old2-sdimg_SAVEDATA00"));
	CHECK(!vault.putBack(console, "/user/home/5a6b7c8d/savedata_prospero/PPSA01234/" + mine("-old-sdimg_SAVEDATA00"), &error));
	CHECK(!fs::exists(image));
}

// A person deleted the save, and its old copies had stayed: a restore that fails does not bring it back, nor does one that is done use it.
ORBISLINK_TEST(a_restore_does_not_bring_back_what_a_person_deleted)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	const fs::path folder = f.home / "savedata/CUSA00001", image = folder / "sdimg_SAVE0", key = folder / "SAVE0.bin";
	writeBytes(image, 5000, 'c');
	console.refuseRemove = true;
	CHECK(vault.restore(console, save, std::string(), &error));
	console.refuseRemove = false;
	fs::remove(image);
	fs::remove(key);
	console.cutUploads = true;
	CHECK(!vault.restore(console, save, std::string(), &error));
	CHECK(!fs::exists(image) && !fs::exists(key));
	console.cutUploads = false;
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK(byteAt(image, 0) == 'x' && byteAt(key, 0) == 'k');
	CHECK_EQ(byteAt(folder / mine("-old-sdimg_SAVE0"), 0), 'c');
}

namespace {

// Stops at the request number `at`, before or after it is done: the app closed (it throws), or the connection is away for `away`
// requests (0: for good).
struct CutConsole : TestConsole
{
	struct Closed {};
	using TestConsole::TestConsole;
	int at = 0, seen = 0, away = 0;
	bool after = false, closes = true;
	std::string silentAbout; // no answer to whether a file whose path ends so is there

	bool step(const std::function<bool()> &request, std::string *error, bool unanswered = false)
	{
		++seen;
		if(!at || seen < at || (away && seen >= at + away))
			return request();
		if(seen == at && after)
			request();
		if(closes)
			throw Closed();
		if(error)
			*error = "connection lost";
		return unanswered;
	}
	bool list(const std::string &dir, std::vector<FtpEntry> *entries, std::string *error) override
	{
		const bool done = step([&] { return TestConsole::list(dir, entries, error); }, error);
		if(!done)
			entries->clear();
		return done;
	}
	bool isThere(const std::string &path) override
	{
		return (!silentAbout.empty() && endsWithText(path, silentAbout))
			|| step([&] { return TestConsole::isThere(path); }, nullptr, true);
	}
	bool upload(const std::string &local, const std::string &remote, std::string *error) override
	{
		return step([&] { return TestConsole::upload(local, remote, error); }, error);
	}
	bool rename(const std::string &from, const std::string &to, std::string *error) override
	{
		return step([&] { return TestConsole::rename(from, to, error); }, error);
	}
	bool removeFile(const std::string &path, std::string *error) override
	{
		return step([&] { return TestConsole::removeFile(path, error); }, error);
	}
};

} // namespace

// Wherever a restore stops, or whatever answer is lost, what is on the console is one save's, or is asked about; and yes, or
// another try, leaves a save that opens. The console has its whole save, only the key of one, or what a stopped restore left.
ORBISLINK_TEST(a_restore_cut_at_any_request_never_mixes_two_saves)
{
	Fixture f;
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const fs::path folder = f.home / "savedata/CUSA00001";
	TestConsole whole(f.consoleRoot);
	const std::vector<SaveInfo> scanned = vault.scan(whole, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	CHECK(vault.backup(whole, save, &error));
#ifdef _WIN32
	// Its disk is slow: one request in eleven here, and another one of the eleven for each way below, so all of them get their turn.
	static constexpr int step = 11;
#else
	static constexpr int step = 1;
#endif
	int cuts = 0, ways = 0;
	const std::string another = ".orbislink-0a1b2c3d";
	// The image and the key in place, and those aside; and who left them.
	for(const auto &[start, whose] : { std::pair("cq--", mine("")), std::pair("-q--", mine("")), std::pair("x-zp", mine("")), std::pair("c--q", another) })
	{
		const std::vector<fs::path> files { folder / "sdimg_SAVE0", folder / "SAVE0.bin", folder / (whose + "-old-sdimg_SAVE0"),
			folder / (whose + "-old-SAVE0.bin") };
		for(const bool over : { false, true })
			for(const int away : { -1, 0, 1, 2 }) // -1: the app closed
				for(const bool after : { false, true })
					for(const int way : { 0, 1, 2 }) // another try; yes to the question; that, with the key refused its place at first
						for(int at = 1 + ways++ % step;; at += step)
						{
							CutConsole console(f.consoleRoot);
							fs::remove_all(folder);
							fs::create_directories(folder);
							for(size_t i = 0; i < files.size(); ++i)
								if(start[i] != '-')
									writeBytes(files[i], i % 2 ? 96 : 5000, start[i]);
							const auto pair = [&]() {
								return std::string(1, fs::exists(files[0]) ? byteAt(files[0], 0) : '-') + (fs::exists(files[1]) ? byteAt(files[1], 0) : '-');
							};
							const auto mixed = [&]() {
								const std::string now = pair();
								return now.find('-') == std::string::npos && now != "cq" && now != "xk" && now != "zp";
							};
							console.refuseRenameOverExisting = !over;
							if(way == 2)
								console.refuseRename = [](const std::string &from, const std::string &) { return endsWithText(from, "-part-SAVE0.bin"); };
							console.at = at;
							console.after = after;
							console.closes = away < 0;
							console.away = std::max(away, 0);
							console.seen = 0;
							bool restored = false;
							try
							{
								restored = vault.restore(console, save, std::string(), &error);
							}
							catch(const CutConsole::Closed &)
							{
							}
							const bool reached = console.seen >= at;
							console.at = 0;
							console.refuseRename = nullptr;
							CHECK(!restored || pair() == "xk");
							CHECK(!mixed());
							if(!reached)
							{
								CHECK_EQ(restored, way != 2);
								break;
							}
							++cuts;
							vault.scan(console, &error);
							CHECK(start != std::string("cq--") || (pair() == "cq" || pair() == "xk") == vault.asides().empty());
							for(int asked = 0; way && asked < 2 && !vault.asides().empty(); ++asked)
							{
								CHECK(vault.putBack(console, vault.asides()[0].path, &error));
								CHECK(!mixed());
								vault.scan(console, &error);
							}
							CHECK(!way || vault.asides().empty());
							CHECK(vault.restore(console, save, std::string(), &error));
							CHECK_EQ(pair(), std::string("xk"));
						}
	}
	CHECK(cuts > 1500 / step);
}

// A move aside that the console refuses once (the game holds the file), and no answer to whether its copy is there: what is in its place stays there, or is
// asked about, and the next restore, cut too, does not delete it.
ORBISLINK_TEST(no_answer_about_a_copy_aside_does_not_take_the_consoles_file_out_of_its_place)
{
	for(const std::string refused : { "SAVE0.bin", "sdimg_SAVE0" })
	{
		Fixture f;
		CutConsole console(f.consoleRoot);
		SaveVault vault((f.base / "vault").string());
		std::string error;
		const std::vector<SaveInfo> scanned = vault.scan(console, &error);
		SaveInfo save = *find(scanned, "SAVE0");
		CHECK(vault.backup(console, save, &error));
		const fs::path folder = f.home / "savedata/CUSA00001", image = folder / "sdimg_SAVE0", key = folder / "SAVE0.bin";
		writeBytes(image, 5000, 'c');
		writeBytes(key, 96, 'q');
		bool held = true;
		console.refuseRename = [&](const std::string &from, const std::string &) {
			return endsWithText(from, "/" + refused) && std::exchange(held, false);
		};
		console.silentAbout = "-old-" + refused;
		CHECK(!vault.restore(console, save, std::string(), &error));
		CHECK(error.find(mine("-old-")) != std::string::npos); // where it may be
		CHECK_EQ(byteAt(image, 0), 'c');
		CHECK_EQ(byteAt(refused == "SAVE0.bin" ? key : folder / mine("-old-SAVE0.bin"), 0), 'q');
		console.refuseRename = nullptr;
		console.silentAbout.clear();
		console.cutUploads = true;
		CHECK(!vault.restore(console, save, std::string(), &error));
		CHECK(byteAt(image, 0) == 'c' && byteAt(key, 0) == 'q');
	}
}

// The image's copy that a listing leaves out: its key's is not put back alone, beside the new image.
ORBISLINK_TEST(a_key_does_not_go_back_without_its_image_that_the_listing_left_out)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const fs::path folder = f.home / "savedata/CUSA00001", image = folder / "sdimg_SAVE0", key = folder / "SAVE0.bin";
	fs::remove(key);
	writeBytes(image, 5000, 'x');
	writeBytes(folder / mine("-old-sdimg_SAVE0"), 5000, 'c');
	writeBytes(folder / mine("-old-SAVE0.bin"), 96, 'q');
	console.hidden = mine("-old-sdimg_SAVE0");
	vault.scan(console, &error);
	CHECK_EQ(vault.asides().size(), size_t(1));
	CHECK(!vault.putBack(console, vault.asides()[0].path, &error));
	CHECK(byteAt(image, 0) == 'x' && !fs::exists(key));
	console.hidden.clear();
	// What an earlier try had sent is not in the way.
	writeBytes(folder / mine("-part-sdimg_SAVE0"), 5000, 'x');
	console.refuseRenameOverExisting = true;
	vault.scan(console, &error);
	CHECK(vault.putBack(console, vault.asides()[0].path, &error));
	CHECK(byteAt(image, 0) == 'c' && byteAt(key, 0) == 'q');
}

// A listing that leaves a file out does not make it missing.
ORBISLINK_TEST(a_copy_left_aside_never_goes_over_a_save_the_listing_left_out)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> scanned = vault.scan(console, &error);
	SaveInfo save = *find(scanned, "SAVE0");
	CHECK(vault.backup(console, save, &error));
	const fs::path folder = f.home / "savedata/CUSA00001", image = folder / "sdimg_SAVE0", old = folder / mine("-old-sdimg_SAVE0");
	writeBytes(image, 5000, 'n');
	writeBytes(old, 5000, 'o');
	console.hidden = "sdimg_SAVE0";
	vault.scan(console, &error);
	CHECK(vault.asides().empty());
	CHECK(!vault.putBack(console, "/" + fs::relative(old, f.consoleRoot).generic_string(), &error));
	console.cutUploads = true;
	CHECK(!vault.restore(console, save, std::string(), &error));
	CHECK(byteAt(image, 0) == 'n' && byteAt(old, 0) == 'o');
}

namespace {

// The console, with something that happens on it just before a request: "get", "send" or "sent", and the path.
struct BusyConsole : TestConsole
{
	using TestConsole::TestConsole;
	std::function<void(const std::string &what, const std::string &path)> meanwhile;
	bool download(const std::string &remote, const std::string &local, std::string *error) override
	{
		if(meanwhile)
			meanwhile("get", remote);
		const bool done = TestConsole::download(remote, local, error);
		if(reads && endsWith(remote, "/sdimg_SAVE0"))
			writeBytes(local, 4096, reads);
		return done;
	}
	char reads = 0; // what an image's download that had begun before it changed gives
	bool list(const std::string &dir, std::vector<FtpEntry> *entries, std::string *error) override
	{
		const bool done = TestConsole::list(dir, entries, error);
		if(leavesOut > 0 && --leavesOut == 0)
			entries->erase(std::remove_if(entries->begin(), entries->end(), [](const FtpEntry &entry) { return entry.name == "SAVE0.bin"; }),
				entries->end());
		return done;
	}
	int leavesOut = 0; // the listing, counted from here, that has no key
	bool upload(const std::string &local, const std::string &remote, std::string *error) override
	{
		if(meanwhile)
			meanwhile("send", remote);
		if(takesNothing || (overNoFile && fs::exists(at(remote))) || (onlyEmpty && fs::file_size(fs::u8path(local)) > 0))
			return false;
		const bool done = TestConsole::upload(local, remote, error);
		if(meanwhile)
			meanwhile("sent", remote);
		return done;
	}
	bool overNoFile = false; // some servers do not write over a file that is there
	bool onlyEmpty = false;  // a full disk
	bool takesNothing = false;
	void put(const std::string &path, size_t size, char fill, const std::string &date)
	{
		writeBytes(at(path), size, fill);
		touch(path, date);
	}
};

} // namespace

// The image and the key are copied one after the other: a save that changed between them is not kept, and what is in the vault stays.
ORBISLINK_TEST(a_backup_never_keeps_the_image_of_one_save_and_the_key_of_another)
{
	const std::string folder = "/user/home/3a7c5e91/savedata/CUSA00001/", image = folder + "sdimg_SAVE0", key = folder + "SAVE0.bin";
	const std::string other = folder + ".orbislink-0a1b2c3d-busy";
	enum { Nothing, OtherSave, OtherSize, SameSize, OtherMark, Gone };
	for(const int what : { Nothing, OtherSave, OtherSize, SameSize, OtherMark, Gone })
		for(const std::string mark : { "", "Dec 25 08:15", "Dec 24 08:15" }) // one that was there: of now, and left behind
		{
			Fixture f;
			BusyConsole console(f.consoleRoot);
			SaveVault vault((f.base / "vault").string());
			std::string error;
			std::vector<SaveInfo> saves = vault.scan(console, &error);
			SaveInfo save = *find(saves, "SAVE0");
			CHECK(vault.backup(console, save, &error));
			CHECK(console.uploaded.empty()); // nothing is written on the console for a copy
			console.put(image, 4096, 'c', "Dec 20 10:00");
			console.put(key, 96, 'q', "Dec 20 10:00");
			if(!mark.empty())
				console.put(other, 4, 'b', mark);
			console.meanwhile = [&](const std::string &when, const std::string &path) {
				if(when != "get" || path != key || what == Nothing)
					return;
				if(what == OtherMark)
					console.put(folder + ".orbislink-4d5e6f70-busy", 4, 'b', "Dec 25 08:15");
				else if(what == Gone)
					fs::remove(console.at(image));
				else
				{
					const std::string date = what == OtherSize ? "Dec 20 10:00" : "Dec 25 08:14";
					console.put(image, what == SameSize ? 4096 : 5000, 'x', date);
					console.put(key, 96, 'k', date);
				}
			};
			saves = vault.scan(console, &error);
			save = *find(saves, "SAVE0");
			error.clear();
			const bool goes = what == Nothing; // whatever mark there was: what did not change is whole
			CHECK_EQ(vault.backup(console, save, &error), goes);
			CHECK_EQ(error.empty(), goes);
			const fs::path kept = f.base / "vault/PS4/SAVEDATA" / kPsid / "CUSA00001";
			CHECK(byteAt(kept / "SAVE0", 0) == (goes ? 'c' : 'x') && byteAt(kept / "SAVE0.bin", 0) == (goes ? 'q' : 'k'));
			CHECK(console.uploaded.empty() && fs::exists(console.at(other)) == !mark.empty());
		}
}

// Another device's restore that is refused half way is undone, and the console's files are back with the dates they had. A copy
// that read the new image before that, and the old key after it, is not taken for a pair.
ORBISLINK_TEST(a_backup_beside_a_restore_that_is_undone_is_not_kept)
{
	const std::string folder = "/user/home/3a7c5e91/savedata/CUSA00001/", image = folder + "sdimg_SAVE0", key = folder + "SAVE0.bin";
	struct Stopped {};
	for(const bool closed : { false, true }) // undone at once, or with the app closed there, by the person's yes later
		for(const bool full : { false, true })
		{
			const bool another = closed == full; // save of the same game
			Fixture f;
			BusyConsole console(f.consoleRoot);
			SaveVault other((f.base / "other").string()), vault((f.base / "vault").string());
			std::string error;
			std::vector<SaveInfo> saves = other.scan(console, &error);
			SaveInfo theirs = *find(saves, "SAVE0");
			theirs.consoleMeta.clear();
			CHECK(other.backup(console, theirs, &error)); // x and k
			SaveInfo second = *find(saves, "SAVE1");
			second.consoleMeta.clear();
			CHECK(other.backup(console, second, &error));
			console.put(image, 4096, 'c', "Dec 20 10:00");
			console.put(key, 96, 'q', "Dec 20 10:00");
			saves = vault.scan(console, &error);
			SaveInfo save = *find(saves, "SAVE0");
			bool began = false, noted = false;
			console.meanwhile = [&](const std::string &when, const std::string &path) {
				if(when == "send" && endsWith(path, "-undone"))
				{
					noted = true;
					CHECK(!fs::exists(console.at(key)) && byteAt(console.at(image), 0) == 'x'); // before anything goes back
				}
				if(when != "get" || path != image || began)
					return;
				began = true;
				console.refuseRename = [&](const std::string &from, const std::string &) {
					if(!endsWith(from, mine("-part-SAVE0.bin")))
						return false;
					console.reads = byteAt(console.at(image), 0); // it is in its place by now, and the download begins
					console.onlyEmpty = full; // from here on
					if(closed)
						throw Stopped();
					return true;
				};
				try
				{
					CHECK(!other.restore(console, theirs, std::string(), &error));
				}
				catch(const Stopped &)
				{
					console.refuseRename = nullptr;
					other.scan(console, &error);
					CHECK_EQ(other.asides().size(), size_t(1));
					CHECK(other.putBack(console, other.asides()[0].path, &error));
				}
				console.refuseRename = nullptr;
				console.onlyEmpty = false;
				if(another) // sent next: it does not hide what was done to this one
					CHECK(other.restore(console, second, std::string(), &error));
			};
			error.clear();
			CHECK(!vault.backup(console, save, &error));
			CHECK(noted && console.reads == 'x');
			CHECK(error.find("meanwhile") != std::string::npos);
			CHECK(vault.vaultSaves().empty());
			CHECK(byteAt(console.at(image), 0) == 'c' && byteAt(console.at(key), 0) == 'q');
			// By itself it goes: the note stops nobody.
			console.meanwhile = nullptr;
			console.reads = 0;
			CHECK(vault.backup(console, save, &error));
			CHECK(other.restore(console, theirs, std::string(), &error));
			for(const auto &entry : fs::directory_iterator(console.at(folder)))
				CHECK(entry.path().filename().string()[0] != '.' || endsWith(entry.path().string(), "-undone"));
		}
}

// A listing may leave a file out once: that is not a save that changed. And a console that takes no file still gives a copy.
ORBISLINK_TEST(a_backup_only_reads_and_looks_twice_for_a_file_that_is_missing)
{
	for(const int which : { 0, 1, 2, 3 }) // the listing of the backup that leaves the key out
	{
		Fixture f;
		BusyConsole console(f.consoleRoot);
		SaveVault vault((f.base / "vault").string());
		std::string error;
		const std::vector<SaveInfo> saves = vault.scan(console, &error);
		SaveInfo save = *find(saves, "SAVE0");
		console.put("/user/home/3a7c5e91/savedata/CUSA00001/.orbislink-0a1b2c3d-busy", 4, 'b', "");
		console.takesNothing = true;
		console.leavesOut = which;
		CHECK(vault.backup(console, save, &error));
		CHECK_EQ(error, std::string());
	}
}

// The page of saves may be of a while ago: a backup is of what the console has now, and says so.
ORBISLINK_TEST(a_backup_is_of_the_save_as_it_is_now)
{
	Fixture f;
	BusyConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> saves = vault.scan(console, &error);
	SaveInfo save = *find(saves, "SAVE0");
	console.put("/user/home/3a7c5e91/savedata/CUSA00001/sdimg_SAVE0", 5000, 'n', "Dec 25 08:15"); // played since
	CHECK(vault.backup(console, save, &error));
	CHECK(save.sync() == SaveSync::Same);
	CHECK(find(vault.scan(console, &error), "SAVE0")->sync() == SaveSync::Same);
}

// A listing gives a file's year in the place of its hour once it is half a year old: the same save still, and not one written since.
ORBISLINK_TEST(an_old_save_played_again_reads_as_changed)
{
	const std::string folder = "/user/home/3a7c5e91/savedata/CUSA00001/";
	struct { std::string kept, now; bool same; } const cases[] = {
		{ "Mar 03 18:42", "Mar 03 2026", true },
		{ "Mar 03 2026", "Mar 03 2026", true },
		{ "Mar 03 2026", "Dec 25 08:15", false },
		{ "Mar 3 2026", "Mar 30 08:15", false },
		{ "Mar 03 18:42", "Dec 25 08:15", false },
	};
	for(const auto &one : cases)
	{
		Fixture f;
		BusyConsole console(f.consoleRoot);
		SaveVault vault((f.base / "vault").string());
		std::string error;
		for(const std::string name : { "sdimg_SAVE0", "SAVE0.bin" })
			console.touch(folder + name, one.kept);
		const std::vector<SaveInfo> saves = vault.scan(console, &error);
		SaveInfo save = *find(saves, "SAVE0");
		CHECK(vault.backup(console, save, &error));
		for(const std::string name : { "sdimg_SAVE0", "SAVE0.bin" })
			console.touch(folder + name, one.now);
		const std::vector<SaveInfo> later = vault.scan(console, &error);
		CHECK(find(later, "SAVE0")->sync() == (one.same ? SaveSync::Same : SaveSync::Changed));
	}
}

// Uploads that stopped for long: what is on the console by then may be another device's save, or one a game has just written.
ORBISLINK_TEST(a_restore_stops_when_the_save_changed_during_its_uploads)
{
	const std::string folder = "/user/home/3a7c5e91/savedata/CUSA00001/", image = folder + "sdimg_SAVE0", key = folder + "SAVE0.bin";
	for(const std::string had : { "both", "image", "key", "none" })
		for(const std::string gets : { "both", "image", "none" })
			for(const bool over : { true, false })
			{
				Fixture f;
				BusyConsole console(f.consoleRoot);
				SaveVault vault((f.base / "vault").string());
				std::string error;
				const std::vector<SaveInfo> saves = vault.scan(console, &error);
				SaveInfo save = *find(saves, "SAVE0");
				CHECK(vault.backup(console, save, &error));
				const auto has = [&](const std::string &which, char i, char k, const std::string &date) {
					fs::remove(console.at(image));
					fs::remove(console.at(key));
					if(which == "both" || which == "image")
						console.put(image, 4096, i, date);
					if(which == "both" || which == "key")
						console.put(key, 96, k, date);
				};
				has(had, 'c', 'q', "Dec 20 10:00");
				console.refuseRenameOverExisting = !over;
				console.meanwhile = [&](const std::string &when, const std::string &path) {
					if(when == "send" && endsWith(path, mine("-part-SAVE0.bin")))
						has(gets, 'y', 'j', "Dec 25 08:14");
				};
				const bool same = had == "none" && gets == "none";
				CHECK_EQ(vault.restore(console, save, std::string(), &error), same);
				const auto is = [&](const std::string &path) { return fs::exists(console.at(path)) ? byteAt(console.at(path), 0) : '-'; };
				CHECK_EQ(is(image), same ? 'x' : gets == "none" ? '-' : 'y');
				CHECK_EQ(is(key), same ? 'k' : gets == "both" ? 'j' : '-');
				for(const auto &entry : fs::directory_iterator(console.at(folder)))
					CHECK(entry.path().filename().string()[0] != '.');
			}
}

// Two devices were stopped at the same place, at different times, and only one of the two keys aside is of the image that is
// there: a restore does not say which by itself, and the app asks about the last one that was in its place.
ORBISLINK_TEST(of_two_devices_copies_a_person_says_which_and_the_last_is_offered)
{
	struct { std::string ours, theirs; bool oursIsLast; std::string today = "Dec 25 08:15"; } const cases[] = {
		{ "Dec 01 10:00", "Dec 20 10:00", false },
		{ "Dec 20 10:00", "Dec 01 10:00", true },
		{ "Dec 30 10:00", "Jan 02 10:00", false, "Jan 02 10:00" },
		{ "Jan 02 10:00", "Dec 30 10:00", true, "Jan 02 10:01" },
		{ "Jan 06 10:00", "Dec 01 10:00", false }, // a server that gives the hour of all of this year's files
		{ "Dec 01 10:00", "Jan 06 10:00", true },
		{ "Mar 01 10:00", "Dec 01 10:00", true, "May 25 08:15" },
		{ "Dec 01 10:00", "Mar 01 10:00", false, "May 25 08:15" },
		{ "Jan 01 10:00", "Dec 31 10:00", false, "Dec 31 23:59" },
		{ "Dec 30 2024", "Dec 20 10:00", false },
		{ "Dec 20 10:00", "Dec 30 2024", true },
		{ "Mar 01 2023", "Feb 01 2024", false },
		{ "Mar 01 2024", "Feb 01 2023", true },
		{ "Dec 01 10:00", "Dec 27 2026", false, "Dec 27 2026" }, // the console's clock is ahead, and this PC wrote its dates so
		{ "Dec 27 2026", "Dec 01 10:00", true, "Dec 27 2026" },
		{ "Dec 01 2025", "Dec 20 10:00", false, "Dec 27 2026" },
		{ "Mar 01 2024", "Feb 01 2023", true, "Dec 27 2026" },
		{ "Dec 27 09:00", "Dec 01 10:00", true, "Dec 27 2026" }, // and of today itself, with no hour said
		{ "Dec 20 10:00", "Dec 30 10:00", false, "Jan 05 10:00" },
		{ "Dec 20 10:00", "Dec 20 10:00", true }, // not known: this one's
		{ "01-03-26 08:15AM", "Dec 20 10:00", true },
		{ "Dec 20 10:00", "", true },
		{ "Dec 01 10:00", "Dec 20 10:00", true, "" },
	};
	for(const auto &one : cases)
		for(const std::string whose : { ".orbislink-0a1b2c3d-old-", ".orbislink-old-" }) // or a version before the names said whose
		{
			Fixture f;
			BusyConsole console(f.consoleRoot);
			SaveVault vault((f.base / "vault").string());
			console.meanwhile = [&](const std::string &when, const std::string &path) {
				if(when == "sent" && endsWith(path, "-busy"))
					console.touch(path, one.today);
			};
			std::string error;
			const std::vector<SaveInfo> saves = vault.scan(console, &error);
			SaveInfo save = *find(saves, "SAVE0");
			CHECK(vault.backup(console, save, &error));
			const std::string folder = "/user/home/3a7c5e91/savedata/CUSA00001/", key = folder + "SAVE0.bin";
			const std::string ours = folder + mine("-old-SAVE0.bin"), theirs = folder + whose + "SAVE0.bin";
			fs::remove(console.at(key));
			console.put(ours, 96, 'o', one.ours);
			console.put(theirs, 96, 't', one.theirs);
			const std::string last = one.oursIsLast ? ours : theirs;
			CHECK(!vault.restore(console, save, std::string(), &error));
			CHECK(error.find(last) != std::string::npos);
			CHECK(!fs::exists(console.at(key)) && fs::exists(console.at(ours)) && fs::exists(console.at(theirs)));
			for(const bool takes : { false, true }) // where the console's date cannot be had, neither is offered
			{
				console.takesNothing = !takes;
				CHECK(!vault.scan(console, &error).empty());
				CHECK_EQ(vault.asides().size(), size_t(takes ? 1 : 0));
			}
			CHECK_EQ(vault.asides()[0].path, last);
			CHECK(!fs::exists(console.at(folder + mine("-busy"))));
			CHECK(vault.putBack(console, last, &error));
			CHECK_EQ(byteAt(console.at(key), 0), one.oursIsLast ? 'o' : 't');
			CHECK(vault.restore(console, save, std::string(), &error));
			CHECK(byteAt(console.at(key), 0) == 'k');
		}
}

// A server that does not write over a file: the mark is put twice, and once more over one that a stopped app left.
ORBISLINK_TEST(a_server_that_writes_over_no_file_takes_a_save)
{
	Fixture f;
	BusyConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const std::vector<SaveInfo> saves = vault.scan(console, &error);
	SaveInfo save = *find(saves, "SAVE0");
	save.consoleMeta.clear();
	CHECK(vault.backup(console, save, &error));
	const std::string folder = "/user/home/3a7c5e91/savedata/CUSA00001/";
	console.put(folder + "sdimg_SAVE0", 5000, 'c', "Dec 20 10:00");
	console.put(folder + mine("-busy"), 4, 'b', "Dec 20 10:00");
	console.overNoFile = true;
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK(byteAt(console.at(folder + "sdimg_SAVE0"), 0) == 'x' && !fs::exists(console.at(folder + mine("-busy"))));
}

// Only a title id ever becomes a folder of the vault.
ORBISLINK_TEST(only_a_real_title_id_becomes_a_vault_folder)
{
	CHECK(SaveVault::validTitleId("CUSA00001"));
	CHECK(SaveVault::validTitleId("PPSA01234"));
	CHECK(!SaveVault::validTitleId("cusa00001"));
	CHECK(!SaveVault::validTitleId("CUSA0001"));
	CHECK(!SaveVault::validTitleId("CUSA000011"));
	CHECK(!SaveVault::validTitleId("../A00001"));
	CHECK(!SaveVault::validTitleId("CUSA0000X"));
	CHECK(!SaveVault::validTitleId(""));

	Fixture f;
	const fs::path root = f.base / "vault";
	SaveVault vault(root.string());
	std::string error;
	EncryptedFixture e(f.base);
	e.encrypt('E');
	e.import.titleId = "CUSA..001";
	SaveInfo made;
	CHECK(!vault.importEncrypted(e.import, &made, &error));
	CHECK(!fs::exists(root / "PS4"));
	// A folder on the console that is not a title id is not read as a game.
	writeBytes(f.home / "savedata/NOTATITLE/sdimg_SAVE0", 4096, 'x');
	writeBytes(f.home / "savedata/NOTATITLE/SAVE0.bin", 96, 'k');
	TestConsole console(f.consoleRoot);
	for(const SaveInfo &save : vault.scan(console, &error))
		CHECK(save.titleId != "NOTATITLE");
}

namespace {

// The first bytes of the earlier backups kept of SAVE0, in order.
std::string earlierOnes(const fs::path &root)
{
	std::string found;
	for(const auto &entry : fs::directory_iterator(root / ".vault" / kPsid / "CUSA00001/SAVE0"))
		if(entry.is_directory() && entry.path().filename().string() != ".meta")
			found += entry.path().filename().string() == ".incoming" ? '!' : byteAt(entry.path() / "SAVE0", 0);
	std::sort(found.begin(), found.end());
	return found;
}

} // namespace

// Putting a backup back never destroys the only copy of what was played since.
ORBISLINK_TEST(a_restore_keeps_the_save_the_console_had)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path root = f.base / "vault", image = f.home / "savedata/CUSA00001/sdimg_SAVE0";
	SaveVault vault(root.string());
	std::string error;
	const std::vector<SaveInfo> listed = vault.scan(console, &error);
	SaveInfo save = *find(listed, "SAVE0");
	CHECK(vault.backup(console, save, &error));

	// Of the same size and dates as the backup: only its bytes say it is another.
	const auto play = [&](char fill) {
		writeBytes(image, 4096, fill);
		writeBytes(f.home / "savedata/CUSA00001/SAVE0.bin", 96, fill);
	};
	play('n');
	bool kept = false;
	CHECK(vault.restore(console, save, std::string(), &error, {}, &kept));
	CHECK(kept);
	CHECK_EQ(byteAt(image, 0), 'x');
	CHECK_EQ(earlierOnes(root), std::string("n"));
	const fs::path info = root / ".vault" / kPsid / "CUSA00001/SAVE0";
	for(const auto &entry : fs::directory_iterator(info))
		if(entry.is_directory() && entry.path().filename().string() != ".meta")
		{
			CHECK_EQ(byteAt(entry.path() / "SAVE0.bin", 0), 'n');
			CHECK(fs::exists(entry.path() / ".meta/SAVE0/param.sfo"));
		}
	// What was sent is still the latest, and the console has it.
	std::vector<SaveInfo> saves = vault.scan(console, &error);
	CHECK(find(saves, "SAVE0")->sync() == SaveSync::Same);
	CHECK_EQ(find(saves, "SAVE0")->versions, 2);

	// One that the vault has is not copied again: the latest, or an earlier one.
	kept = false;
	CHECK(vault.restore(console, save, std::string(), &error, {}, &kept));
	play('n');
	CHECK(vault.restore(console, save, std::string(), &error, {}, &kept));
	CHECK(!kept);
	CHECK_EQ(earlierOnes(root), std::string("n"));

	// It cannot be copied whole: nothing is replaced, and what is said says it.
	play('q');
	console.truncateDownloads = true;
	CHECK(!vault.restore(console, save, std::string(), &error, {}, &kept));
	console.truncateDownloads = false;
	CHECK(!kept && error.find("was not replaced") != std::string::npos);
	CHECK(error.find("delete it there") != std::string::npos); // the way out of one that is broken
	CHECK_EQ(byteAt(image, 0), 'q');
	CHECK_EQ(earlierOnes(root), std::string("n"));

	// Copied, and then not sent: the next try sends the one chosen, not that copy.
	console.cutUploads = true;
	CHECK(!vault.restore(console, save, std::string(), &error, {}, &kept));
	console.cutUploads = false;
	CHECK(kept);
	CHECK_EQ(byteAt(image, 0), 'q');
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK_EQ(byteAt(image, 0), 'x');
	CHECK_EQ(earlierOnes(root), std::string("nq"));

	// With more than are kept, and a clock that was ahead: the oldest goes, never the one just made nor the one sent.
	for(const std::string year : { "2098", "2099" })
		writeBytes(info / (year + "0101-000000") / "SAVE0", 4096, 'z');
	play('w');
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK_EQ(earlierOnes(root), std::string("qwzz"));
	for(const std::string year : { "2096", "2097" })
		writeBytes(info / (year + "0101-000000") / "SAVE0", 4096, 'z');
	play('v');
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK_EQ(earlierOnes(root), std::string("vzzz"));
	CHECK_EQ(byteAt(image, 0), 'x');
	saves = vault.scan(console, &error);
	CHECK(find(saves, "SAVE0")->sync() == SaveSync::Same);
}

// An earlier backup put back: what the console had is kept first, no other backup goes or changes its place, and the page is
// told which one the console has.
ORBISLINK_TEST(an_earlier_backup_goes_back_and_the_others_stay)
{
	Fixture f;
	CutConsole console(f.consoleRoot);
	const std::string folder = "/user/home/3a7c5e91/savedata/CUSA00001/";
	const fs::path root = f.base / "vault", image = f.home / "savedata/CUSA00001/sdimg_SAVE0", key = f.home / "savedata/CUSA00001/SAVE0.bin";
	const fs::path sfo = f.home / "savedata_meta/user/CUSA00001/SAVE0/param.sfo", latest = root / "PS4/SAVEDATA" / kPsid / "CUSA00001/SAVE0";
	SaveVault vault(root.string());
	std::string error;
	int hour = 10;
	const auto play = [&](char fill) {
		writeBytes(image, 4096, fill);
		writeBytes(key, 96, fill);
		writeData(sfo, buildSfo({ { "MAINTITLE", "Orbis Racing" }, { "SUBTITLE", "Slot SAVE0" },
			{ "DETAIL", std::string("Chapter ") + fill }, { "ACCOUNT_ID", "ABCDEFGH" } }));
		for(const std::string name : { "sdimg_SAVE0", "SAVE0.bin" })
			console.touch(folder + name, "Oct 07 " + std::to_string(++hour) + ":00");
	};
	const auto look = [&]() {
		const std::vector<SaveInfo> saves = vault.scan(console, &error);
		return *find(saves, "SAVE0");
	};
	// As many as are kept, of the letters a to e, each of a day of its own.
	const fs::path info = root / ".vault" / kPsid / "CUSA00001/SAVE0";
	play('e');
	SaveInfo save = look();
	CHECK(vault.backup(console, save, &error));
	for(const char fill : std::string("abcd"))
	{
		const fs::path earlier = info / (std::string("2026010") + static_cast<char>('1' + fill - 'a') + "-100000");
		writeBytes(earlier / "SAVE0", 4096, fill);
		writeBytes(earlier / "SAVE0.bin", 96, fill);
		writeData(earlier / ".meta/SAVE0/param.sfo", buildSfo({ { "DETAIL", std::string("Chapter ") + fill } }));
	}
	save = look();
	std::vector<SaveVersion> kept = vault.versions(save);
	CHECK_EQ(kept.size(), static_cast<size_t>(5));
	CHECK(kept[0].name.empty() && kept[0].onConsole && kept[0].stamp == save.stamp);
	CHECK_EQ(kept[0].size, static_cast<int64_t>(4096 + 96));
	for(size_t i = 1; i < kept.size(); ++i)
	{
		CHECK_EQ(byteAt(info / kept[i].name / "SAVE0", 0), "edcba"[i]);
		CHECK(!kept[i].onConsole && !kept[i].fromConsole);
	}
	// Only one that is there.
	for(const std::string name : { "", "20000101-000000", "..", "../SAVE1", ".meta" })
		CHECK(!vault.choose(save, name) && save.version.empty());

	// The oldest, over a save the PC does not have yet. Wherever it stops, every backup is still there, and another try does it.
	const std::string oldest = kept.back().name;
	int cuts = 0, olderThere = 0;
	for(int at = 1;; ++at, ++cuts)
	{
		play('n');
		save = look();
		CHECK(vault.choose(save, oldest));
		CHECK_EQ(save.detail, std::string("Chapter a"));
		console.seen = 0;
		console.at = at;
		bool closed = false;
		try
		{
			CHECK(vault.restore(console, save, std::string(), &error));
		}
		catch(const CutConsole::Closed &)
		{
			closed = true;
		}
		console.at = 0;
		CHECK_EQ(byteAt(latest, 0), 'e');
		std::string there = earlierOnes(root);
		there.erase(0, closed && there.front() == '!'); // the copy being read
		CHECK(there == "abcdn" || (closed && there == "abcd"));
		if(!closed)
			break;
		vault.scan(console, &error);
		while(!vault.asides().empty())
		{
			CHECK(vault.putBack(console, vault.asides()[0].path, &error));
			vault.scan(console, &error);
		}
		save = look();
		// Whichever one is there now, it is known: the old one is not taken for a new save.
		kept = vault.versions(save);
		CHECK(save.sync() == (byteAt(image, 0) == 'a' ? SaveSync::Older : SaveSync::Changed));
		CHECK_EQ(kept.back().onConsole, byteAt(image, 0) == 'a');
		olderThere += kept.back().onConsole;
		CHECK(vault.choose(save, oldest));
		CHECK(vault.restore(console, save, std::string(), &error));
	}
	CHECK(cuts > 10 && olderThere > 5);
	CHECK(byteAt(image, 0) == 'a' && byteAt(key, 0) == 'a');
	CHECK_EQ(byteAt(info / oldest / "SAVE0", 0), 'a');

	// Older than the latest, and listed as it was then.
	save = look();
	CHECK(save.sync() == SaveSync::Older);
	CHECK_EQ(save.detail, std::string("Chapter a"));
	kept = vault.versions(save);
	CHECK_EQ(kept.size(), static_cast<size_t>(6));
	CHECK(kept[0].name.empty() && kept[1].fromConsole && kept.back().name == oldest);
	for(const SaveVersion &one : kept)
		CHECK_EQ(one.onConsole, one.name == oldest);

	// What the console had, again: not older than the latest, and on the PC.
	CHECK(vault.choose(save, kept[1].name));
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK_EQ(byteAt(image, 0), 'n');
	save = look();
	CHECK(save.sync() == SaveSync::Same);
	CHECK(vault.versions(save)[1].onConsole && !vault.versions(save)[0].onConsole);
	CHECK_EQ(earlierOnes(root), std::string("abcdn"));

	// The latest, unless another is said.
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK_EQ(byteAt(image, 0), 'e');
	save = look();
	CHECK(save.sync() == SaveSync::Same && vault.versions(save)[0].onConsole);

	// Played on from an earlier one: changed, and its backup is the latest.
	CHECK(vault.choose(save, kept[2].name));
	CHECK(vault.restore(console, save, std::string(), &error));
	play('z');
	save = look();
	CHECK(save.sync() == SaveSync::Changed);
	for(const SaveVersion &one : vault.versions(save))
		CHECK(!one.onConsole);
	CHECK(vault.backup(console, save, &error));
	CHECK_EQ(byteAt(latest, 0), 'z');
	CHECK_EQ(vault.versions(save).size(), static_cast<size_t>(SaveVault::kVersionsKept));
	CHECK(look().sync() == SaveSync::Same);
}

// A PS4's USB copy put into the vault by hand says nothing of itself, and one game's saves have one size.
ORBISLINK_TEST(which_backup_the_console_has_is_not_guessed_by_size)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	const fs::path image = f.home / "savedata/CUSA00001/sdimg_SAVE0";
	const fs::path latest = f.base / "vault/PS4/SAVEDATA" / kPsid / "CUSA00001/SAVE0";
	SaveVault vault((f.base / "vault").string());
	std::string error;
	const auto look = [&]() {
		const std::vector<SaveInfo> saves = vault.scan(console, &error);
		return *find(saves, "SAVE0");
	};
	writeBytes(latest, 4096, 'e');
	writeBytes(latest.string() + ".bin", 96, 'e');
	SaveInfo save = look();
	CHECK_EQ(vault.versions(save).size(), static_cast<size_t>(1));
	CHECK(!vault.versions(save)[0].onConsole);

	CHECK(vault.restore(console, save, std::string(), &error));
	save = look();
	std::vector<SaveVersion> kept = vault.versions(save);
	CHECK_EQ(kept.size(), static_cast<size_t>(2));
	CHECK(save.sync() == SaveSync::Same && kept[0].onConsole && !kept[1].onConsole);
	CHECK(vault.choose(save, kept[1].name));
	CHECK(vault.restore(console, save, std::string(), &error));
	CHECK_EQ(byteAt(image, 0), 'x');
	save = look();
	kept = vault.versions(save);
	CHECK(save.sync() == SaveSync::Same && !kept[0].onConsole && kept[1].onConsole);

	// Played on: as big as before, and changed.
	writeBytes(image, 4096, 'z');
	console.touch("/user/home/3a7c5e91/savedata/CUSA00001/sdimg_SAVE0", "Oct 09 12:00");
	save = look();
	CHECK(save.sync() == SaveSync::Changed);
	for(const SaveVersion &one : vault.versions(save))
		CHECK(!one.onConsole);
}

ORBISLINK_TEST(an_earlier_backup_of_a_ps5_game_goes_back)
{
	Ps5Fixture f;
	CutConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	vault.setLinks({ { "5a6b7c8d", kPsid } });
	std::string error;
	const auto look = [&]() {
		const std::vector<SaveInfo> saves = vault.scan(console, &error);
		return *findOn(saves, SavePlatform::Ps5, "SAVEDATA00");
	};
	SaveInfo save = look();
	CHECK(vault.backup(console, save, &error));
	writePs5Image(f.base / "vault/.vault/PS5" / kPsid / "PPSA01234/SAVEDATA00/20260101-100000/SAVEDATA00", 8192, 'b');
	writePs5Image(f.prospero / "sdimg_SAVEDATA00", 8192, 'd');
	console.touch("/user/home/5a6b7c8d/savedata_prospero/PPSA01234/sdimg_SAVEDATA00", "Oct 08 12:00");
	save = look();
	std::vector<SaveVersion> kept = vault.versions(save);
	CHECK_EQ(kept.size(), static_cast<size_t>(2));
	CHECK_EQ(kept[1].size, static_cast<int64_t>(8192));
	CHECK(vault.choose(save, kept[1].name));
	bool copied = false;
	CHECK(vault.restore(console, save, std::string(), &error, {}, &copied));
	CHECK(copied);
	CHECK_EQ(secondByte(f.prospero / "sdimg_SAVEDATA00"), 'b');
	save = look();
	CHECK(save.sync() == SaveSync::Older);
	kept = vault.versions(save);
	CHECK_EQ(kept.size(), static_cast<size_t>(3));
	CHECK(!kept[0].onConsole && kept[1].fromConsole && kept[2].onConsole);

	// Wherever it stops, the old one there is known as the old one.
	const std::string oldest = kept[2].name;
	int cutAt = 0, olderThere = 0;
	for(bool closed = true; closed;)
	{
		writePs5Image(f.prospero / "sdimg_SAVEDATA00", 8192, 'd');
		console.touch("/user/home/5a6b7c8d/savedata_prospero/PPSA01234/sdimg_SAVEDATA00", "Oct 09 12:00");
		save = look();
		CHECK(vault.choose(save, oldest));
		closed = false;
		console.seen = 0;
		console.at = ++cutAt;
		try
		{
			CHECK(vault.restore(console, save, std::string(), &error));
		}
		catch(const CutConsole::Closed &)
		{
			closed = true;
		}
		console.at = 0;
		const bool older = secondByte(f.prospero / "sdimg_SAVEDATA00") == 'b';
		CHECK(look().sync() == (older ? SaveSync::Older : SaveSync::Changed));
		olderThere += closed && older;
	}
	CHECK(olderThere > 0);
}

// What could not be read is said, and never taken for what is not there.
ORBISLINK_TEST(a_folder_of_saves_that_cannot_be_read_is_counted)
{
	Ps5Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	fs::create_directories(f.consoleRoot / "user/home/6c7d8e9f"); // no folder of saves at all: nothing to read there
	CHECK_EQ(vault.scan(console, &error).size(), static_cast<size_t>(3));
	CHECK_EQ(vault.unread(), 0);
	for(const std::string folder : { "/savedata/PPSA01234", "5a6b7c8d/savedata", "/savedata_prospero/PPSA01234", "5a6b7c8d/savedata_prospero" })
	{
		console.unreadable = folder;
		CHECK(vault.scan(console, &error).size() < 3);
		CHECK_EQ(vault.unread(), 1);
		CHECK(error.empty());
	}
	console.unreadable.clear();
	CHECK_EQ(vault.scan(console, &error).size(), static_cast<size_t>(3));
	CHECK_EQ(vault.unread(), 0);
	// Not even its users: that is no console without saves.
	TestConsole nowhere(f.base / "nowhere");
	vault.scan(nowhere, &error);
	CHECK(!error.empty());
}

// Names that did not come once are asked for again; only what the console says it does not have is not.
ORBISLINK_TEST(only_what_is_not_there_is_remembered_as_missing)
{
	Fixture f;
	TestConsole console(f.consoleRoot);
	SaveVault vault((f.base / "vault").string());
	std::string error;
	console.unreadable = "/savedata_meta/user/CUSA00001";
	std::vector<SaveInfo> saves = vault.scan(console, &error);
	CHECK_EQ(find(saves, "SAVE0")->saveTitle, std::string());
	CHECK(vault.missingMeta().count("CUSA00001.sfo") > 0); // no param.sfo anywhere
	console.unreadable = "/user/appmeta/CUSA00001";
	SaveVault another((f.base / "another").string());
	another.gameTitle(&console, "CUSA00001");
	CHECK(another.missingMeta().count("CUSA00001.sfo") == 0);
	saves = vault.scan(console, &error);
	CHECK_EQ(find(saves, "SAVE0")->saveTitle, std::string("Slot SAVE0"));
	CHECK(vault.gameIcon(&console, "CUSA00001").empty());
	console.unreadable.clear();
	CHECK(!vault.gameIcon(&console, "CUSA00001").empty());
}
