// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The console library: what each thing in OrbisLinkFPKG is, where
// ShadowMountPlus mounts from on the same drive, and a package's header read
// in a few pieces, as it is over FTP.

#include "orbislink/common/installation.h"
#include "orbislink/library/console_library.h"
#include "orbislink/pkg/pkg_inspector.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <algorithm>

#include <cstring>
#include <string>
#include <vector>

using namespace orbislink;
using namespace orbislink::library;
using namespace orbislink_test;

ORBISLINK_TEST(tells_each_kind_apart)
{
	CHECK(kindOf("Game.pkg", false, 1000) == Kind::Package);
	CHECK(kindOf("Game (Europe).ISO", false, 1000) == Kind::Disc);
	CHECK(kindOf("Game.cue", false, 200) == Kind::Disc);
	CHECK(kindOf("Game (Track 1).bin", false, 600ll * 1024 * 1024) == Kind::Disc);
	CHECK(kindOf("payload.bin", false, 300 * 1024) == Kind::Payload);
	CHECK(kindOf("kstuff.elf", false, 100) == Kind::Payload);
	CHECK(kindOf("PPSA01234.ffpkg", false, 100) == Kind::Image);
	CHECK(kindOf("Game.exfat", false, 100) == Kind::Image);
	CHECK(kindOf("Game.zip", false, 100) == Kind::Archive);
	CHECK(kindOf("notes.txt", false, 100) == Kind::Other);
	CHECK(kindOf("PPSA01234-app", true, 0) == Kind::Folder);
	CHECK_EQ(std::string(kindName(Kind::Image)), std::string("image"));
}

ORBISLINK_TEST(finds_title_ids_in_names)
{
	CHECK_EQ(titleIdInName("PPSA01234-app.ffpkg"), std::string("PPSA01234"));
	CHECK_EQ(titleIdInName("Game_CUSA12345_v1.pkg"), std::string("CUSA12345"));
	CHECK_EQ(titleIdInName("SLUS_209.46.Game.iso"), std::string("SLUS20946"));
	CHECK_EQ(titleIdInName("Disney-Pixar-Game_SLES54733.pkg"), std::string("SLES54733"));
	CHECK_EQ(titleIdInName("sles-54733 game.iso"), std::string("SLES54733"));
	// Four letters and five digits that are no title ID stay out.
	CHECK(titleIdInName("PART12345.iso").empty());
	CHECK(titleIdInName("CUSA123456789").empty());
	CHECK(titleIdInName("Plain Game (Europe).iso").empty());
}

ORBISLINK_TEST(knows_the_drives_and_where_shadowmount_looks)
{
	CHECK_EQ(driveOf("/data/OrbisLinkFPKG/a.pkg"), std::string("internal"));
	CHECK_EQ(driveOf("/mnt/usb1/OrbisLinkFPKG/a.pkg"), std::string("usb"));
	CHECK_EQ(driveOf("/mnt/ext0/OrbisLinkFPKG/a.pkg"), std::string("ext"));
	CHECK_EQ(mountFolderFor("/data/OrbisLinkFPKG/a.ffpkg"), std::string("/data/homebrew"));
	CHECK_EQ(mountFolderFor("/mnt/usb3/OrbisLinkFPKG/a.ffpkg"), std::string("/mnt/usb3/homebrew"));
	CHECK_EQ(mountFolderFor("/mnt/ext1/OrbisLinkFPKG/b"), std::string("/mnt/ext1/homebrew"));
	CHECK_EQ(mountFolderFor("/user/data/homebrew/a.ffpkg"), std::string("/user/data/homebrew"));
	CHECK_EQ(stagingFolderFor("/mnt/usb0/homebrew/Jogo"), std::string("/mnt/usb0/orbislink/staging"));
	CHECK(stagingFolderFor("/user/app/a").empty());
	CHECK(mountFolderFor("/mnt/usbx/a").empty());
	CHECK(mountFolderFor("/user/app/a").empty());

	const std::vector<std::string> folders = libraryFolders();
	CHECK_EQ(folders.front(), std::string("/data/OrbisLinkFPKG"));
	CHECK_EQ(folders.size(), static_cast<size_t>(11));
}

ORBISLINK_TEST(what_is_sent_goes_up_outside_where_shadowmount_looks)
{
	const std::string own = "/orbislink/staging/" + orbislink::installationId() + "/";
	CHECK_EQ(stagingPath("/data/homebrew/Jogo.ffpkg", "a1b2c3d4"), "/data" + own + "a1b2c3d4/Jogo.ffpkg.orbislink-part");
	CHECK_EQ(stagingPath("/user/data/homebrew/Jogo.ffpkg", "a1b2c3d4"),
		"/user/data" + own + "a1b2c3d4/Jogo.ffpkg.orbislink-part");
	CHECK_EQ(stagingPath("/mnt/usb1/homebrew/a.exfat", "a1"), "/mnt/usb1" + own + "a1/a.exfat.orbislink-part");
	CHECK_EQ(stagingPath("/mnt/ext0/etaHEN/games/b.FFPFSC", "a1"), "/mnt/ext0" + own + "a1/b.FFPFSC.orbislink-part");
	CHECK_EQ(stagingPath("/data/pkg/game.pkg", "a1"), "/data" + own + "a1/game.pkg.orbislink-part");
	// A job is only letters and digits: never a way out of its folder.
	CHECK_EQ(stagingPath("/data/homebrew/Jogo.ffpkg", "../x"), "/data" + own + "x/Jogo.ffpkg.orbislink-part");
	// A name with room for itself, and not for more.
	CHECK_EQ(stagingPath("/data/pkg/" + std::string(250, 'a'), "a1"), "/data" + own + "a1/file.orbislink-part");
	// Not on a console drive.
	CHECK(stagingPath("/user/app/a.ffpkg", "a1").empty());
	CHECK(imageOnADrive("/data/homebrew/Jogo.ffpkg"));
	CHECK(!imageOnADrive("/data/homebrew/game.pkg"));
	CHECK(!imageOnADrive("/user/app/a.ffpkg"));
	// The staging name is never one it mounts.
	CHECK(kindOf("Jogo.ffpkg.orbislink-part", false, 0) != Kind::Image);
}

ORBISLINK_TEST(only_a_known_ps4_takes_a_game_folder_without_staging)
{
	CHECK(gameFolderStaging("/data/homebrew/Jogo", "ps4", "j1").empty());
	CHECK_EQ(gameFolderStaging("/data/homebrew/Jogo", "ps5", "j1"), jobStagingFolder("/data/homebrew/Jogo", "j1"));
	// Not known yet: the careful way.
	CHECK_EQ(gameFolderStaging("/mnt/usb0/homebrew/Jogo", "", "j1"), jobStagingFolder("/mnt/usb0/homebrew/Jogo", "j1"));
	CHECK(!gameFolderStaging("/mnt/usb0/homebrew/Jogo", "", "j1").empty());
	CHECK(gameFolderStaging("/user/app/Jogo", "ps5", "j1").empty());
}

ORBISLINK_TEST(a_game_folder_is_sent_with_its_executable_and_param_last)
{
	std::vector<std::string> files { "sce_sys/param.json", "eboot.bin", "sce_sys/icon0.png", "data/a.bin",
		"eboot2.BIN", "sce_module/libc.prx", "sce_sys/param.sfo", "sub/eboot.bin" };
	std::stable_sort(files.begin(), files.end(),
		[](const std::string &a, const std::string &b) { return folderUploadRank(a) < folderUploadRank(b); });
	const std::vector<std::string> expected { "sce_sys/icon0.png", "data/a.bin", "sce_module/libc.prx", "sub/eboot.bin",
		"eboot.bin", "eboot2.BIN", "sce_sys/param.json", "sce_sys/param.sfo" };
	CHECK(files == expected);
	CHECK_EQ(folderUploadRank("sce_sys\\param.json"), 2);
}

ORBISLINK_TEST(firmware_library_overrides_are_recognised)
{
	CHECK(firmwareLibraryPath("fakelib/libSceAgc.sprx"));
	CHECK(firmwareLibraryPath("/data/homebrew/backports/PPSA00000/x"));
	CHECK(firmwareLibraryPath("/mnt/usb0/homebrew/Jogo/FakeLib/a.prx"));
	CHECK(firmwareLibraryPath("/data/homebrew/backports"));
	CHECK(!firmwareLibraryPath("/data/homebrew/Jogo/sce_module/libc.prx"));
	CHECK(!firmwareLibraryPath("/data/homebrew/fakelibrary/a"));
	CHECK(!firmwareLibraryPath("/data/homebrew/mybackports/a"));
	// A package is not a library, whatever its folder is called; a folder
	// named like one does not let a library through.
	CHECK(!firmwareLibraryPath("/data/pkg/backports/Update.PKG"));
	CHECK(firmwareLibraryPath("backports/a.pkg/libSceAgc.sprx"));
	CHECK(firmwareLibraryPath("backports/a.pkg.sprx"));
}

ORBISLINK_TEST(reads_what_an_app_says_about_itself)
{
	const AppParams ps5 = readParamJson(R"({ "titleId": "PPSA09999", "contentId": "UP0000-PPSA09999_00-FAKEAPP000000000",
		"contentVersion": "01.002.000",
		"localizedParameters": { "defaultLanguage": "pt-PT", "en-US": { "titleName": "Fake App" },
			"pt-PT": { "titleName": "App Falsa" } } })");
	CHECK(ps5.ok);
	CHECK_EQ(ps5.titleId, std::string("PPSA09999"));
	CHECK_EQ(ps5.title, std::string("App Falsa"));
	CHECK_EQ(ps5.version, std::string("01.002.000"));
	CHECK(!readParamJson("not json").ok);

	const AppParams ps4 = readParamSfo(buildSfo({ { "TITLE", "Fake Game" }, { "TITLE_ID", "CUSA09999" },
		{ "APP_VER", "01.05" } }));
	CHECK(ps4.ok);
	CHECK_EQ(ps4.title, std::string("Fake Game"));
	CHECK_EQ(ps4.titleId, std::string("CUSA09999"));
	CHECK_EQ(ps4.version, std::string("01.05"));
}

ORBISLINK_TEST(reads_a_package_header_in_a_few_pieces)
{
	PkgOptions options;
	options.contentId = "UP0001-CUSA07777_00-ORBISLINKREMOTE1";
	options.sfoEntries = { { "CATEGORY", "gd" }, { "TITLE", "Remote Game" }, { "TITLE_ID", "CUSA07777" },
		{ "APP_VER", "01.00" } };
	const std::vector<uint8_t> pkg = buildPkg(options);

	// As FTP would: whole blocks, each asked for once.
	BlockReader reader([&pkg](int64_t offset, size_t length, std::vector<uint8_t> *bytes) {
		bytes->assign(pkg.begin() + offset, pkg.begin() + offset + static_cast<int64_t>(length));
		return true;
	}, static_cast<int64_t>(pkg.size()), 4096);
	const PkgInfo info = PkgInspector().inspect("Remote Game.pkg", static_cast<int64_t>(pkg.size()),
		[&reader](int64_t offset, void *buffer, size_t size) { return reader.read(offset, buffer, size); });
	CHECK(info.valid);
	CHECK_EQ(info.title, std::string("Remote Game"));
	CHECK_EQ(info.titleId, std::string("CUSA07777"));
	CHECK(reader.fetches() <= pkg.size() / 4096 + 1);

	// Reads cross block edges whole.
	std::vector<uint8_t> middle(6000);
	CHECK(reader.read(1000, middle.data(), middle.size()));
	CHECK(std::memcmp(middle.data(), pkg.data() + 1000, middle.size()) == 0);
	CHECK(!reader.read(static_cast<int64_t>(pkg.size()) - 10, middle.data(), 20));
}

ORBISLINK_TEST(checks_a_ps5_image_is_the_file_system_its_name_says)
{
	using namespace library;
	std::vector<uint8_t> ufs(kImageHeadBytes, 0);
	// UFS2's magic, little-endian, in the superblock at 64 KiB.
	const uint8_t magic[] = { 0x19, 0x01, 0x54, 0x19 };
	std::memcpy(ufs.data() + 65536 + 1372, magic, 4);
	CHECK(checkImageHead(".ffpkg", ufs) == ImageCheck::Matches);
	CHECK(checkImageHead("FFPKG", ufs) == ImageCheck::Matches);
	// The magic big-endian (UFS1's place or another byte order), a short
	// read, or zeros: not it.
	std::vector<uint8_t> swapped(kImageHeadBytes, 0);
	const uint8_t big[] = { 0x19, 0x54, 0x01, 0x19 };
	std::memcpy(swapped.data() + 65536 + 1372, big, 4);
	CHECK(checkImageHead(".ffpkg", swapped) == ImageCheck::Differs);
	CHECK(checkImageHead(".ffpkg", std::vector<uint8_t>(65536, 0)) == ImageCheck::Differs);
	CHECK(checkImageHead(".ffpkg", std::vector<uint8_t>(kImageHeadBytes, 0)) == ImageCheck::Differs);

	std::vector<uint8_t> exfat(512, 0);
	std::memcpy(exfat.data() + 3, "EXFAT   ", 8);
	exfat[510] = 0x55;
	exfat[511] = 0xAA;
	CHECK(checkImageHead(".exfat", exfat) == ImageCheck::Matches);
	CHECK(checkImageHead(".exfat", ufs) == ImageCheck::Differs);
	exfat[511] = 0;
	CHECK(checkImageHead(".exfat", exfat) == ImageCheck::Differs);
	// A UFS2 image named .exfat is not taken for one.
	CHECK(checkImageHead(".ffpkg", exfat) == ImageCheck::Differs);
	// Not checked here.
	CHECK(checkImageHead(".ffpfsc", ufs) == ImageCheck::NotChecked);
	CHECK(checkImageHead(".ffpfs", ufs) == ImageCheck::NotChecked);
	CHECK(checkImageHead(".pkg", ufs) == ImageCheck::NotChecked);
}

TEST_MAIN()
