// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The games page's shelf: a real folder of this PC read and told apart —
// what is shown, what each thing is, where its picture comes from — a
// folder's preview, the cache that keeps what was found, and the dates of
// the console's FTP listings.

#include "orbislink/common/util.h"
#include "orbislink/library/folder_package.h"
#include "orbislink/library/installed_titles.h"
#include "orbislink/library/shelf.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <string>
#include <thread>
#include <vector>

using namespace orbislink;
using namespace orbislink::library;
using namespace orbislink_test;
namespace fs = std::filesystem;

namespace {

// A folder that goes away with the test.
struct TempFolder
{
	fs::path path;
	explicit TempFolder(const std::string &name) : path(fs::current_path() / (".orbislink-test-" + name))
	{
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~TempFolder() { fs::remove_all(path); }
	std::string file(const std::string &name, const std::vector<uint8_t> &bytes) const
	{
		const fs::path target = path / name;
		fs::create_directories(target.parent_path());
		std::ofstream out(target, std::ios::binary);
		out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		return target.u8string();
	}
	std::string text(const std::string &name, const std::string &content) const
	{
		return file(name, std::vector<uint8_t>(content.begin(), content.end()));
	}
};

const std::vector<uint8_t> kPng = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x01 };

std::vector<uint8_t> package(const std::string &titleId, const std::string &title, const std::string &category)
{
	PkgOptions options;
	options.contentId = "UP0001-" + titleId + "_00-ORBISLINKSHELF01";
	options.sfoEntries = { { "APP_VER", "01.02" }, { "CATEGORY", category }, { "CONTENT_ID", options.contentId },
		{ "TITLE", title }, { "TITLE_ID", titleId }, { "VERSION", "01.00" } };
	if(category == "gp")
		options.contentFlags = 0x00100000;
	return buildPkg(options);
}

// The converter, as far as the shelf asks it: a cue names its track, and a
// disc whose name says "PS2" is one.
DiscProbe fakeProbe()
{
	DiscProbe probe;
	probe.cueTracks = [](const std::string &text) {
		std::vector<std::string> names;
		for(size_t open = text.find('"'); open != std::string::npos; open = text.find('"', open))
		{
			const size_t close = text.find('"', open + 1);
			names.push_back(text.substr(open + 1, close - open - 1));
			open = close + 1;
		}
		return names;
	};
	probe.inspect = [](const std::string &name, int64_t, const std::function<bool(uint64_t, uint8_t *, size_t)> &read) {
		DiscId id;
		uint8_t first = 0;
		if(!read(0, &first, 1) || first != 'D')
			return id;
		id.platform = name.find("PS1") != std::string::npos ? "ps1" : "ps2";
		id.serial = "SLUS-20946";
		id.titleId = "SLUS20946";
		id.title = "From The Name";
		return id;
	};
	probe.knownTitle = [](const std::string &, const std::string &titleId) {
		return titleId == "SLUS20946" ? std::string("Neon Drift") : std::string();
	};
	return probe;
}

std::map<std::string, ShelfItem> byName(const std::vector<ShelfItem> &items)
{
	std::map<std::string, ShelfItem> out;
	for(const ShelfItem &item : items)
		out[item.name] = item;
	return out;
}

} // namespace

ORBISLINK_TEST(reads_a_folder_of_this_pc_and_tells_everything_apart)
{
	TempFolder folder("shelf-read");
	folder.file("Demo Game.pkg", package("CUSA00001", "Demo Game", "gd"));
	folder.file("Demo Update.pkg", package("CUSA00001", "Demo Game", "gp"));
	folder.file("Pictured.pkg", package("CUSA00002", "Pictured Game", "gd"));
	folder.file("Pictured.jpg", kPng);
	folder.file("broken.pkg", std::vector<uint8_t>(4096, 0x11));
	folder.text("Neon Drift (USA).cue", "FILE \"Neon Drift (USA).bin\" BINARY\nFILE \"Neon Drift (USA) 2.bin\" BINARY\n");
	folder.file("Neon Drift (USA) 2.bin", std::vector<uint8_t>(1000, 'A'));
	folder.file("Neon Drift (USA).bin", std::vector<uint8_t>(64ll * 1024 * 1024 / 1024, 'D'));
	folder.file("Orbis Racing.iso", std::vector<uint8_t>(2048, 'D'));
	folder.file("Not A Disc.iso", std::vector<uint8_t>(2048, 'X'));
	folder.text("App/sce_sys/param.json",
		R"({"titleId":"PPSA09999","contentVersion":"01.000","localizedParameters":{"defaultLanguage":"en-US","en-US":{"titleName":"Fake App"}}})");
	folder.file("App/sce_sys/icon0.png", kPng);
	folder.text("Plain folder/readme.txt", "hello");
	folder.file("hello.elf", std::vector<uint8_t>(512, 0x7F));
	folder.file("backup.zip", std::vector<uint8_t>(64, 0x50));
	folder.text("notes.txt", "not for the shelf");
	folder.file("cover.png", kPng);
	folder.text(".hidden.pkg", "x");

	LocalSource source;
	std::vector<ShelfEntry> entries;
	std::string error;
	CHECK(source.list(folder.path.u8string(), &entries, &error));
	const auto items = byName(readShelf(source, entries, fakeProbe()));

	// Text, pictures, hidden files and the cue's track are not shown apart.
	CHECK(!items.count("notes.txt"));
	CHECK(!items.count("cover.png"));
	CHECK(!items.count("Pictured.jpg"));
	CHECK(!items.count(".hidden.pkg"));
	CHECK(!items.count("Neon Drift (USA).bin"));
	CHECK(!items.count("Neon Drift (USA) 2.bin"));
	CHECK_EQ(items.size(), static_cast<size_t>(11));

	const ShelfItem &game = items.at("Demo Game.pkg");
	CHECK_EQ(game.title, std::string("Demo Game"));
	CHECK_EQ(game.titleId, std::string("CUSA00001"));
	CHECK_EQ(game.group, std::string("games"));
	CHECK_EQ(game.pictureFrom, std::string("metadata"));
	CHECK(!game.picture.empty());
	CHECK_EQ(game.ext, std::string(".pkg"));

	CHECK_EQ(items.at("Demo Update.pkg").group, std::string("extras"));
	// An image named after it beats its own icon.
	CHECK_EQ(items.at("Pictured.pkg").pictureFrom, std::string("folder"));
	CHECK(items.at("Pictured.pkg").pictureFile.find("Pictured.jpg") != std::string::npos);

	CHECK(!items.at("broken.pkg").readable);
	CHECK_EQ(items.at("broken.pkg").group, std::string("other"));

	const ShelfItem &cue = items.at("Neon Drift (USA).cue");
	CHECK_EQ(cue.platform, std::string("ps2"));
	CHECK_EQ(cue.title, std::string("Neon Drift"));
	CHECK_EQ(cue.serial, std::string("SLUS-20946"));
	CHECK(cue.trackPath.find("Neon Drift (USA).bin") != std::string::npos);
	CHECK_EQ(cue.size, int64_t(64 * 1024 + 1000)); // all its tracks
	CHECK_EQ(cue.group, std::string("games"));
	CHECK_EQ(items.at("Orbis Racing.iso").group, std::string("games"));
	CHECK_EQ(items.at("Not A Disc.iso").group, std::string("other"));

	const ShelfItem &app = items.at("App");
	CHECK(app.appFolder);
	CHECK_EQ(app.group, std::string("games"));
	CHECK_EQ(app.title, std::string("Fake App"));
	CHECK_EQ(app.platform, std::string("ps5"));
	CHECK_EQ(app.pictureFrom, std::string("metadata"));
	CHECK(app.pictureFile.find("icon0.png") != std::string::npos);

	CHECK(!items.at("Plain folder").appFolder);
	CHECK_EQ(items.at("Plain folder").group, std::string("folders"));
	CHECK_EQ(items.at("hello.elf").group, std::string("payloads"));
	CHECK_EQ(items.at("backup.zip").group, std::string("other"));

	// A folder that is not there says so.
	CHECK(!source.list((folder.path / "missing").u8string(), &entries, &error));
	CHECK(!error.empty());
}

ORBISLINK_TEST(shows_an_archive_in_volumes_as_one_game)
{
	TempFolder folder("shelf-archive");
	// A game in three RAR volumes, one in 7-Zip volumes still downloading,
	// one with a password and a zip of other things.
	folder.file("Demo.part1.rar", std::vector<uint8_t>(1000, 1));
	folder.file("Demo.part2.rar", std::vector<uint8_t>(1000, 2));
	folder.file("Demo.part3.rar", std::vector<uint8_t>(500, 3));
	folder.file("Late.7z.001", std::vector<uint8_t>(100, 4));
	folder.file("Late.7z.003", std::vector<uint8_t>(100, 5));
	folder.file("Locked.zip", std::vector<uint8_t>(100, 6));
	folder.file("[SITE]-Game_CUSA56789_x (1).rar", std::vector<uint8_t>(100, 9));
	folder.file("photos.zip", std::vector<uint8_t>(100, 7));
	const std::vector<uint8_t> pkg = package("CUSA00004", "Archived Game", "gd");

	DiscProbe probe = fakeProbe();
	int looks = 0;
	probe.archive = [&](const std::string &path) {
		++looks;
		DiscProbe::ArchiveLook look;
		const std::string name = fs::u8path(path).filename().u8string();
		look.listed = name != "Locked.zip";
		if(name == "Demo.part1.rar" || name == "Late.7z.001")
		{
			look.package = "Archived Game.pkg";
			look.packageSize = static_cast<int64_t>(pkg.size());
			look.head = pkg;
		}
		else if(name == "Locked.zip" || name.find("CUSA") != std::string::npos)
			look.locked = true;
		return look;
	};
	LocalSource source;
	std::vector<ShelfEntry> entries;
	std::string error;
	CHECK(source.list(folder.path.u8string(), &entries, &error));
	const auto items = byName(readShelf(source, entries, probe));

	CHECK(items.count("Demo.part1.rar"));
	CHECK(!items.count("Demo.part2.rar"));
	CHECK(!items.count("Demo.part3.rar"));
	CHECK(!items.count("Late.7z.003"));
	CHECK_EQ(looks, 5);
	const ShelfItem &demo = items.at("Demo.part1.rar");
	CHECK(demo.kind == Kind::Archive);
	CHECK_EQ(demo.group, std::string("games"));
	CHECK_EQ(demo.volumes, 3);
	CHECK_EQ(demo.size, static_cast<int64_t>(2500));
	CHECK(demo.volumeMissing.empty());
	CHECK_EQ(demo.title, std::string("Archived Game"));
	CHECK_EQ(demo.titleId, std::string("CUSA00004"));
	CHECK_EQ(demo.platform, std::string("ps4"));
	CHECK_EQ(demo.archivePackage, std::string("Archived Game.pkg"));
	const ShelfItem &late = items.at("Late.7z.001");
	CHECK_EQ(late.volumes, 2);
	CHECK_EQ(late.volumeMissing, std::string("Late.7z.002"));
	const ShelfItem &locked = items.at("Locked.zip");
	CHECK(locked.archiveLocked);
	CHECK_EQ(locked.group, std::string("games"));
	CHECK_EQ(locked.title, std::string("Locked"));
	CHECK(locked.titleId.empty());
	// A title ID in a protected archive's name is taken as the game's.
	const ShelfItem &named = items.at("[SITE]-Game_CUSA56789_x (1).rar");
	CHECK_EQ(named.titleId, std::string("CUSA56789"));
	CHECK_EQ(named.platform, std::string("ps4"));
	CHECK_EQ(named.group, std::string("games"));
	CHECK_EQ(items.at("photos.zip").group, std::string("other"));

	// Kept, read back, then the missing volume arrives.
	ShelfItem kept = late;
	ShelfCache cache((folder.path / "cache").u8string());
	cache.store("late", &kept);
	ShelfItem back;
	back.path = late.path;
	back.size = late.size;
	back.modified = late.modified;
	CHECK(cache.find("late", &back));
	CHECK_EQ(back.volumes, 2);
	CHECK_EQ(back.archivePackage, std::string("Archived Game.pkg"));
	folder.file("Late.7z.002", std::vector<uint8_t>(100, 8));
	checkArchiveVolumes(&back);
	CHECK_EQ(back.volumes, 3);
	CHECK(back.volumeMissing.empty());
	CHECK_EQ(back.size, static_cast<int64_t>(300));
}

ORBISLINK_TEST(shows_a_package_split_into_parts_as_one)
{
	TempFolder folder("shelf-split");
	// A package cut into three parts, and another whose part 1 is missing.
	std::vector<uint8_t> whole = package("CUSA00003", "Split Game", "gd");
	const size_t start = whole.size();
	whole.resize(start + 300000);
	for(size_t i = start; i < whole.size(); ++i)
		whole[i] = static_cast<uint8_t>(i * 7);
	putBE64(whole, 0x430, static_cast<uint64_t>(whole.size()));
	const size_t cut = 0x3000;
	folder.file("Split Game_0.pkg", std::vector<uint8_t>(whole.begin(), whole.begin() + cut));
	folder.file("Split Game_1.pkg", std::vector<uint8_t>(whole.begin() + cut, whole.begin() + cut + 100000));
	folder.file("Split Game_2.PKG", std::vector<uint8_t>(whole.begin() + cut + 100000, whole.end()));
	folder.file("Broken_0.pkg", std::vector<uint8_t>(whole.begin(), whole.begin() + cut));
	folder.file("Broken_2.pkg", std::vector<uint8_t>(whole.begin() + cut + 100000, whole.end()));
	// A part with no first part beside it is shown as what it is.
	folder.file("Orphan_1.pkg", std::vector<uint8_t>(4096, 0x22));

	LocalSource source;
	std::vector<ShelfEntry> entries;
	std::string error;
	CHECK(source.list(folder.path.u8string(), &entries, &error));
	const auto items = byName(readShelf(source, entries, fakeProbe()));

	CHECK(items.count("Split Game_0.pkg"));
	CHECK(!items.count("Split Game_1.pkg"));
	CHECK(!items.count("Split Game_2.PKG"));
	CHECK(!items.count("Broken_2.pkg"));
	CHECK(items.count("Orphan_1.pkg"));
	const ShelfItem &split = items.at("Split Game_0.pkg");
	CHECK_EQ(split.parts, 3);
	CHECK_EQ(split.partsSize, static_cast<int64_t>(whole.size()));
	CHECK(split.partsProblem.empty());
	CHECK_EQ(split.title, std::string("Split Game"));
	const ShelfItem &broken = items.at("Broken_0.pkg");
	CHECK_EQ(broken.parts, 2);
	CHECK(!broken.partsProblem.empty());

	// Kept and read back from the cache, then the missing part arrives.
	ShelfItem kept = broken;
	folder.file("Broken_1.pkg", std::vector<uint8_t>(whole.begin() + cut, whole.begin() + cut + 100000));
	checkPkgParts(&kept);
	CHECK_EQ(kept.parts, 3);
	CHECK(kept.partsProblem.empty());

	// A whole package named like a first part is not a split one.
	TempFolder lone("shelf-lone-part");
	lone.file("Whole_0.pkg", package("CUSA00004", "Whole Game", "gd"));
	std::vector<ShelfEntry> loneEntries;
	CHECK(source.list(lone.path.u8string(), &loneEntries, &error));
	const auto loneItems = byName(readShelf(source, loneEntries, fakeProbe()));
	CHECK_EQ(loneItems.at("Whole_0.pkg").parts, 0);
}

ORBISLINK_TEST(previews_a_folder_with_the_first_pictures_in_it)
{
	TempFolder folder("shelf-preview");
	folder.file("a.pkg", package("CUSA00011", "A", "gd"));
	folder.file("b.pkg", package("CUSA00012", "B", "gd"));
	folder.file("c.zip", std::vector<uint8_t>(32, 1));
	folder.text("sub/readme.txt", "x");

	LocalSource source;
	const FolderPreview preview = previewFolder(source, folder.path.u8string(), fakeProbe(), 3, 16);
	CHECK_EQ(preview.count, 4);
	// The two games, then the folder inside, as a tile of its own.
	CHECK_EQ(preview.pictures.size(), static_cast<size_t>(3));
	CHECK(!preview.pictures[0].picture.empty());
	CHECK(!preview.pictures[1].picture.empty());
	CHECK(preview.pictures[2].directory);
	CHECK_EQ(preview.pictures[2].title, std::string("sub"));

	// Short of room, the folder keeps its place over a game.
	const FolderPreview capped = previewFolder(source, folder.path.u8string(), fakeProbe(), 2, 16);
	CHECK_EQ(capped.pictures.size(), static_cast<size_t>(2));
	CHECK(!capped.pictures[0].directory);
	CHECK(capped.pictures[1].directory);

	// Without folders inside, only games.
	fs::remove_all(folder.path / "sub");
	const FolderPreview games = previewFolder(source, folder.path.u8string(), fakeProbe(), 3, 16);
	CHECK_EQ(games.pictures.size(), static_cast<size_t>(2));
	CHECK(!games.pictures[1].directory);
}

ORBISLINK_TEST(tells_the_folders_that_lead_to_games)
{
	TempFolder folder("shelf-leads");
	folder.text("Docs/Work/plan.txt", "x");
	folder.file("Docs/photo.jpg", kPng);
	folder.file("Backups/Old/Older/Kept.pkg", package("CUSA00021", "Kept", "gd"));
	folder.text("Deep/1/2/3/4/Far.iso", "x");
	folder.file("Tools/App/sce_sys/icon0.png", kPng);

	LocalSource source;
	const auto leads = [&](const char *name, int depth = 3) {
		return folderHasGames(source, (folder.path / name).u8string(), depth, 200);
	};
	CHECK(!leads("Docs"));
	// A game three folders down, and an app's own folder.
	CHECK(leads("Backups"));
	CHECK(leads("Tools"));
	// Further down than it looks, it is taken for none.
	CHECK(!leads("Deep"));
	CHECK(leads("Deep", 5));

	// What was found is kept with the rest.
	const std::string cacheDir = (folder.path / "cache").u8string();
	{
		ShelfCache cache(cacheDir);
		cache.storeLeadsToGames("leads|pc|/Docs|1", false);
		cache.storeLeadsToGames("leads|pc|/Backups|1", true);
		cache.save();
	}
	ShelfCache again(cacheDir);
	CHECK(again.keeps(again.keep({ 0xFF, 0xD8, 0xFF }, ".jpg")));
	CHECK(!again.keeps((folder.path / "Any.jpg").u8string()) && !again.keeps(std::string())); // known where it is
	bool found = true;
	CHECK(again.findLeadsToGames("leads|pc|/Docs|1", &found));
	CHECK(!found);
	CHECK(again.findLeadsToGames("leads|pc|/Backups|1", &found));
	CHECK(found);
	CHECK(!again.findLeadsToGames("leads|pc|/Other|1", &found));
}

ORBISLINK_TEST(keeps_what_was_found_across_runs)
{
	TempFolder folder("shelf-cache");
	const std::string cacheDir = (folder.path / "cache").u8string();
	ShelfItem item;
	item.path = "/data/pkg/Demo Game.pkg";
	item.name = "Demo Game.pkg";
	item.size = 1234;
	item.modified = 1700000000;
	item.kind = Kind::Package;
	item.group = "games";
	item.title = "Demo Game";
	item.titleId = "CUSA00001";
	item.picture = kPng;
	item.pictureExt = ".png";
	item.pictureFrom = "metadata";
	item.official = false;
	item.requiredFirmware = 0x0900;
	item.packageRead = kPackageRead;
	const std::string key = ShelfCache::keyOf("console", item);
	// A package kept by a version that did not read its firmware.
	ShelfItem older = item;
	older.path = "/data/pkg/Older.pkg";
	older.packageRead = 0;
	const std::string olderKey = ShelfCache::keyOf("console", older);
	{
		ShelfCache cache(cacheDir);
		cache.store(olderKey, &older);
		cache.store(key, &item);
		CHECK(item.picture.empty());
		CHECK(fs::exists(fs::u8path(item.pictureFile)));
		// The game's picture serves its other copies.
		CHECK_EQ(cache.pictureFor("cusa00001"), item.pictureFile);
		cache.save();
	}
	ShelfCache again(cacheDir);
	ShelfItem found;
	CHECK(again.find(key, &found));
	CHECK_EQ(found.title, std::string("Demo Game"));
	CHECK(found.kind == Kind::Package);
	CHECK_EQ(found.requiredFirmware, 0x0900);
	CHECK(!found.official);
	// The older one is read again, for its firmware.
	ShelfItem stale;
	CHECK(!again.find(olderKey, &stale));
	CHECK_EQ(found.pictureFile, item.pictureFile);
	CHECK_EQ(again.pictureFor("CUSA00001"), item.pictureFile);
	// A changed file is a new key.
	item.size = 99;
	CHECK(!again.find(ShelfCache::keyOf("console", item), &found));

	FolderPreview preview;
	preview.count = 3;
	ShelfItem picture;
	picture.title = "Pic";
	picture.picture = kPng;
	picture.pictureExt = ".png";
	preview.pictures.push_back(picture);
	again.storePreview("folder|/x|1", &preview);
	again.save();
	ShelfCache third(cacheDir);
	FolderPreview kept;
	CHECK(third.findPreview("folder|/x|1", &kept));
	CHECK_EQ(kept.count, 3);
	CHECK_EQ(kept.pictures.size(), static_cast<size_t>(1));
	CHECK(fs::exists(fs::u8path(kept.pictures[0].pictureFile)));
}

ORBISLINK_TEST(the_cache_is_used_while_its_index_is_written)
{
	TempFolder folder("shelf-cache-busy");
	const std::string cacheDir = (folder.path / "cache").u8string();
	const std::string index = (folder.path / "cache" / "index.json").u8string();
	ShelfCache cache(cacheDir);
	cache.storeLeadsToGames("first", true);
	cache.save();
	cache.storeLeadsToGames("second", true);
	std::future<void> saving, used; // outlive the reading, which a failed check ends
	// No file of the app is written while one is being read: the save waits there.
	readKeptFile(index, [&](const std::string &) {
		saving = std::async(std::launch::async, [&cache]() { cache.save(); });
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		used = std::async(std::launch::async, [&cache]() { cache.storeLeadsToGames("third", true); });
		const bool free = used.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
		CHECK(free);
		return true;
	});
	saving.get();
	cache.save(); // what came during the last one
	ShelfCache again(cacheDir);
	bool leads = false;
	for(const char *key : { "first", "second", "third" })
		CHECK(again.findLeadsToGames(key, &leads));
}

ORBISLINK_TEST(two_saves_at_once_lose_nothing)
{
	TempFolder folder("shelf-cache-saves");
	const std::string cacheDir = (folder.path / "cache").u8string();
	ShelfCache cache(cacheDir);
	std::atomic<int> lost { 0 };
	std::vector<std::thread> savers;
	for(int k = 0; k < 8; ++k)
		savers.emplace_back([&, k] {
			for(int i = 0; i < 150; ++i)
			{
				const std::string key = std::to_string(k) + "-" + std::to_string(i);
				cache.storeLeadsToGames(key, true);
				cache.save();
				bool leads = false; // on the disk once its save is over
				if(!ShelfCache(cacheDir).findLeadsToGames(key, &leads))
					++lost;
			}
		});
	for(std::thread &saver : savers)
		saver.join();
	CHECK_EQ(lost.load(), 0);
}

ORBISLINK_TEST(an_index_that_could_not_be_written_is_written_later)
{
	TempFolder folder("shelf-cache-failed");
	const std::string cacheDir = (folder.path / "cache").u8string();
	ShelfCache cache(cacheDir);
	cache.storeLeadsToGames("kept", true);
	fs::create_directories(folder.path / "cache" / "index.json" / "in the way");
	cache.save();
	fs::remove_all(folder.path / "cache" / "index.json");
	cache.save();
	bool leads = false;
	CHECK(ShelfCache(cacheDir).findLeadsToGames("kept", &leads));
}

namespace {

std::vector<uint8_t> appSfo(const std::string &contentId)
{
	return buildSfo({ { "APP_VER", "01.01" }, { "CATEGORY", "gd" }, { "CONTENT_ID", contentId },
		{ "TITLE", "Fake Classic" }, { "TITLE_ID", "SLUS21607" } });
}

std::map<std::string, PackFile> byTarget(const PackPlan &plan)
{
	std::map<std::string, PackFile> out;
	for(const PackFile &file : plan.files)
		out[file.target] = file;
	return out;
}

} // namespace

ORBISLINK_TEST(packs_a_whole_app_folder_without_a_recipe)
{
	TempFolder folder("pack-plain");
	const std::string root = (folder.path / "SLUS21607").u8string();
	folder.file("SLUS21607/sce_sys/param.sfo", appSfo("UP9000-SLUS21607_00-SLUS216070000001"));
	folder.file("SLUS21607/eboot.bin", std::vector<uint8_t>(100, 1));
	folder.file("SLUS21607/image/disc01.iso", std::vector<uint8_t>(300, 2));
	folder.text("SLUS21607/desktop.ini", "x");
	folder.text("SLUS21607/build.complete", "");

	const PackPlan plan = planFolderPackage(root);
	CHECK(plan.ok);
	CHECK(plan.gp4.empty());
	CHECK_EQ(plan.contentId, std::string("UP9000-SLUS21607_00-SLUS216070000001"));
	CHECK_EQ(plan.titleId, std::string("SLUS21607"));
	CHECK_EQ(plan.title, std::string("Fake Classic"));
	const auto files = byTarget(plan);
	CHECK_EQ(files.size(), static_cast<size_t>(3));
	CHECK(files.count("sce_sys/param.sfo"));
	CHECK(files.count("image/disc01.iso"));
	CHECK(!files.count("desktop.ini"));
	CHECK(!files.count("build.complete"));
	CHECK_EQ(plan.bytes, files.at("eboot.bin").size + files.at("image/disc01.iso").size
		+ files.at("sce_sys/param.sfo").size);
}

ORBISLINK_TEST(follows_the_recipe_made_on_another_pc)
{
	// A converter's folder moved from where it was made: the .gp4's paths
	// are of that PC, the files are found by their place in the package,
	// and what the recipe leaves out stays out.
	TempFolder folder("pack-gp4");
	const std::string root = (folder.path / "SLUS21607").u8string();
	folder.file("SLUS21607/sce_sys/param.sfo", appSfo("UP9000-SLUS21607_00-FROMPARAMSFO0001"));
	folder.file("SLUS21607/eboot.bin", std::vector<uint8_t>(100, 1));
	folder.file("SLUS21607/image/disc01.iso", std::vector<uint8_t>(300, 2));
	folder.text("SLUS21607/emu used=other game", "");
	folder.text("SLUS21607/SLUS21607.gp4",
		"<?xml version=\"1.0\"?>\n<psproject fmt=\"gp4\" version=\"1000\">\n"
		"  <volume><volume_type>pkg_ps4_app</volume_type>\n"
		"    <package content_id=\"UP9000-SLUS21607_00-FROMTHERECIPE001\" passcode=\"00000000000000000000000000000000\"/>\n"
		"  </volume>\n  <files img_no=\"0\">\n"
		"    <file targ_path=\"sce_sys/param.sfo\" orig_path=\"C:\\Old PC\\SLUS21607\\sce_sys\\param.sfo\"/>\n"
		"    <file targ_path=\"eboot.bin\" orig_path=\"C:\\Old PC\\SLUS21607\\eboot.bin\"/>\n"
		"    <file targ_path=\"image/disc01.iso\" orig_path=\"image\\disc01.iso\"/>\n"
		"  </files>\n</psproject>\n");

	CHECK_EQ(fs::u8path(findGp4(root)).filename().u8string(), std::string("SLUS21607.gp4"));
	const PackPlan plan = planFolderPackage(root);
	CHECK(plan.ok);
	CHECK(!plan.gp4.empty());
	CHECK_EQ(plan.contentId, std::string("UP9000-SLUS21607_00-FROMTHERECIPE001"));
	CHECK_EQ(plan.passcode.size(), static_cast<size_t>(32));
	const auto files = byTarget(plan);
	CHECK_EQ(files.size(), static_cast<size_t>(3));
	CHECK(!files.count("emu used=other game"));
	CHECK(!files.count("SLUS21607.gp4"));
	CHECK(files.at("eboot.bin").source.find("SLUS21607") != std::string::npos);

	// A recipe naming what is not there says so.
	fs::remove(folder.path / "SLUS21607" / "eboot.bin");
	const PackPlan broken = planFolderPackage(root);
	CHECK(!broken.ok);
	CHECK(broken.error.find("eboot.bin") != std::string::npos);
}

ORBISLINK_TEST(refuses_a_folder_that_is_no_app)
{
	TempFolder folder("pack-none");
	folder.text("Photos/readme.txt", "x");
	const PackPlan plan = planFolderPackage((folder.path / "Photos").u8string());
	CHECK(!plan.ok);
	CHECK(plan.error.find("param.sfo") != std::string::npos);
	CHECK(!planFolderPackage((folder.path / "missing").u8string()).ok);
}

ORBISLINK_TEST(reads_the_dates_of_an_ftp_listing)
{
	// 2026-10-11 12:00 UTC.
	const int64_t now = 1791720000;
	CHECK_EQ(ftpListingTime("Oct 10 20:17", now), static_cast<int64_t>(1791663420));
	// A date ahead of now is last year's.
	CHECK_EQ(ftpListingTime("Dec 24 08:00", now), static_cast<int64_t>(1766563200));
	CHECK_EQ(ftpListingTime("Jan  2  2024", now), static_cast<int64_t>(1704153600));
	CHECK_EQ(ftpListingTime("", now), static_cast<int64_t>(0));
	CHECK_EQ(ftpListingTime("Foo 10 2024", now), static_cast<int64_t>(0));
}

ORBISLINK_TEST(lists_what_the_console_has_installed)
{
	TempFolder folder("installed");
	// A PS4 game with its update and an add-on.
	folder.file("user/app/CUSA00001/app.pkg", std::vector<uint8_t>(400, 1));
	folder.file("user/appmeta/CUSA00001/param.sfo", buildSfo({ { "APP_VER", "01.02" }, { "CATEGORY", "gd" },
		{ "TITLE", "Demo Game: Deluxe" }, { "TITLE_ID", "CUSA00001" } }));
	folder.file("user/appmeta/CUSA00001/icon0.png", kPng);
	folder.file("user/patch/CUSA00001/patch.pkg", std::vector<uint8_t>(100, 2));
	folder.file("user/addcont/CUSA00001/EXTRAPACK0000001/ac.pkg", std::vector<uint8_t>(50, 3));
	// A PS5 game, its name in param.json.
	folder.file("user/app/PPSA09999/app.pkg", std::vector<uint8_t>(300, 4));
	folder.text("user/appmeta/PPSA09999/param.json",
		"{\"contentVersion\":\"01.000.000\",\"localizedParameters\":{\"defaultLanguage\":\"en-US\","
		"\"en-US\":{\"titleName\":\"Fake Five\"}},\"titleId\":\"PPSA09999\"}");
	// As a real PS4 keeps it: the name and the version (the update's) in the
	// system's appmeta, only the pictures in /user/appmeta; and one on the
	// extended storage.
	folder.file("user/app/CUSA07527/app.pkg", std::vector<uint8_t>(200, 5));
	folder.file("system_data/priv/appmeta/CUSA07527/param.sfo", buildSfo({ { "APP_VER", "01.03" },
		{ "CATEGORY", "gd" }, { "TITLE", "Hellblade" }, { "TITLE_ID", "CUSA07527" } }));
	folder.file("user/appmeta/CUSA07527/icon0.png", kPng);
	folder.text("user/app/CUSA00900/readme.txt", "x");
	folder.file("system_data/priv/appmeta/external/CUSA00900/param.sfo", buildSfo({ { "APP_VER", "01.09" },
		{ "CATEGORY", "gd" }, { "TITLE", "Bloodborne" }, { "TITLE_ID", "CUSA00900" } }));
	// Installed with nothing to copy (mounted from elsewhere), and a stray folder.
	folder.text("user/app/CUSA00002/readme.txt", "x");
	folder.text("user/app/temp/readme.txt", "x");

	LocalSource source;
	std::vector<std::string> heard;
	const auto titles = readInstalled(source, folder.path.u8string(), nullptr,
		[&](const InstalledTitle &title) { heard.push_back(title.titleId); });
	CHECK_EQ(titles.size(), static_cast<size_t>(5));
	CHECK_EQ(heard.size(), static_cast<size_t>(5));
	std::map<std::string, InstalledTitle> byId;
	for(const InstalledTitle &title : titles)
		byId[title.titleId] = title;

	const InstalledTitle &game = byId.at("CUSA00001");
	CHECK_EQ(game.title, std::string("Demo Game: Deluxe"));
	CHECK_EQ(game.version, std::string("01.02"));
	CHECK_EQ(game.platform, std::string("ps4"));
	CHECK(game.iconPath.find("icon0.png") != std::string::npos);
	CHECK_EQ(game.parts.size(), static_cast<size_t>(3));
	CHECK_EQ(game.size(), static_cast<int64_t>(550));
	CHECK(game.copyable());
	CHECK_EQ(game.parts[0].kind, std::string("app"));
	CHECK_EQ(game.parts[1].kind, std::string("patch"));
	CHECK_EQ(game.parts[2].kind, std::string("addon"));
	CHECK_EQ(game.parts[2].label, std::string("EXTRAPACK0000001"));
	CHECK_EQ(copyFolderName(game), std::string("Demo-Game-Deluxe [CUSA00001]"));
	CHECK_EQ(copyFileName(game, game.parts[0]), std::string("Demo-Game-Deluxe_CUSA00001.pkg"));
	CHECK_EQ(copyFileName(game, game.parts[1]), std::string("Demo-Game-Deluxe_CUSA00001_patch_01.02.pkg"));
	CHECK_EQ(copyFileName(game, game.parts[2]), std::string("Demo-Game-Deluxe_CUSA00001_EXTRAPACK0000001.pkg"));

	const InstalledTitle &five = byId.at("PPSA09999");
	CHECK_EQ(five.title, std::string("Fake Five"));
	CHECK_EQ(five.version, std::string("01.000.000"));
	CHECK_EQ(five.platform, std::string("ps5"));
	CHECK(five.copyable());

	const InstalledTitle &system = byId.at("CUSA07527");
	CHECK_EQ(system.title, std::string("Hellblade"));
	CHECK_EQ(system.version, std::string("01.03"));
	CHECK(system.iconPath.find("user/appmeta") != std::string::npos);
	const InstalledTitle &external = byId.at("CUSA00900");
	CHECK_EQ(external.title, std::string("Bloodborne"));
	CHECK_EQ(external.version, std::string("01.09"));

	const InstalledTitle &bare = byId.at("CUSA00002");
	CHECK_EQ(bare.title, std::string("CUSA00002"));
	CHECK(!bare.copyable());
	CHECK_EQ(copyFolderName(bare), std::string("CUSA00002"));

	// Nothing installed, nothing listed.
	TempFolder empty("installed-none");
	CHECK(readInstalled(source, empty.path.u8string()).empty());
}

// What stayed of a game that is gone is no game, or its update would go without it; one that cannot be read still is.
ORBISLINK_TEST(an_empty_folder_is_a_game_only_when_the_system_does_not_say)
{
	TempFolder folder("installed-bare");
	const auto make = [&](const std::string &path) { std::filesystem::create_directories(folder.path / path); };
	for(const char *id : { "CUSA00001", "CUSA00002", "CUSA00003", "CUSA00004", "CUSA00005/sce_sys" })
		make(std::string("user/app/") + id);
	folder.file("user/patch/CUSA00002/patch.pkg", std::vector<uint8_t>(100, 2)); // its update stayed too
	LocalSource source;
	const auto ids = [&]() {
		std::string said;
		for(const InstalledTitle &title : readInstalled(source, folder.path.u8string()))
			said += title.titleId.back();
		return said;
	};
	const std::string meta = "system_data/priv/appmeta/";
	CHECK_EQ(ids(), std::string("12345")); // not let be read
	make(meta);
	CHECK_EQ(ids(), std::string("12345")); // nor does it say anything
	make(meta + "CUSA00003");
	make(meta + "external/CUSA00004");
	CHECK_EQ(ids(), std::string("345")); // the last one is mounted from elsewhere
}

ORBISLINK_TEST(finds_the_updates_and_add_ons_this_pc_has_that_the_console_does_not)
{
	CHECK(compareVersions("01.05", "01.10") < 0);
	CHECK(compareVersions("01.10", "01.09") > 0);
	CHECK(compareVersions("1.0", "01.00") == 0);
	CHECK(compareVersions("02.00", "1.99") > 0);
	CHECK_EQ(contentLabel("UP0001-CUSA00001_00-EXTRAPACK0000001"), std::string("EXTRAPACK0000001"));
	CHECK(contentLabel("CUSA00001").empty());

	InstalledTitle game;
	game.titleId = "CUSA00001";
	game.version = "01.02";
	game.parts.push_back({ "app", "/user/app/CUSA00001/app.pkg", "app.pkg", std::string(), 5000 });
	game.parts.push_back({ "patch", "/user/patch/CUSA00001/patch.pkg", "patch.pkg", std::string(), 700 });
	game.parts.push_back({ "addon", "/user/addcont/CUSA00001/EXTRAPACK0000001/ac.pkg", "ac.pkg",
		"EXTRAPACK0000001", 300 });

	std::vector<PcPackage> pc {
		// The update installed (the same package), an older one and two newer.
		{ "/pc/patch-102.pkg", "CUSA00001", "UP0001-CUSA00001_00-GAME000000000000", "01.02", "gp", 700 },
		{ "/pc/patch-101.pkg", "CUSA00001", "UP0001-CUSA00001_00-GAME000000000000", "01.01", "gp", 650 },
		{ "/pc/patch-105.pkg", "cusa00001", "UP0001-CUSA00001_00-GAME000000000000", "01.05", "gp", 800 },
		{ "/pc/patch-110.pkg", "CUSA00001", "UP0001-CUSA00001_00-GAME000000000000", "01.10", "gp", 900 },
		// The add-on installed, another one twice, and one of another game.
		{ "/pc/dlc1.pkg", "CUSA00001", "UP0001-CUSA00001_00-EXTRAPACK0000001", "01.00", "ac", 300 },
		{ "/pc/dlc2.pkg", "CUSA00001", "UP0001-CUSA00001_00-EXTRAPACK0000002", "01.00", "ac", 400 },
		{ "/pc/dlc2-copy.pkg", "CUSA00001", "UP0001-CUSA00001_00-EXTRAPACK0000002", "01.00", "ac", 400 },
		{ "/pc/other.pkg", "CUSA09999", "UP0001-CUSA09999_00-EXTRAPACK0000003", "01.00", "ac", 100 },
		// The game itself is not something it lacks.
		{ "/pc/game.pkg", "CUSA00001", "UP0001-CUSA00001_00-GAME000000000000", "01.00", "gd", 5000 },
	};
	const PendingExtras pending = pendingExtras(game, pc);
	CHECK_EQ(pending.update.path, std::string("/pc/patch-110.pkg"));
	CHECK_EQ(pending.addons.size(), static_cast<size_t>(1));
	CHECK_EQ(pending.addons[0].path, std::string("/pc/dlc2.pkg"));
	CHECK(!pending.empty());
	// Another add-on of the very size of the installed one is still another.
	pc.push_back({ "/pc/dlc3.pkg", "CUSA00001", "UP0001-CUSA00001_00-EXTRAPACK0000003", "01.00", "ac", 300 });
	CHECK_EQ(pendingExtras(game, pc).addons.size(), static_cast<size_t>(2));
	pc.pop_back();

	// Up to date, with every add-on: nothing.
	game.version = "01.10";
	game.parts.push_back({ "addon", "/user/addcont/CUSA00001/EXTRAPACK0000002/ac.pkg", "ac.pkg",
		"extrapack0000002", 400 });
	CHECK(pendingExtras(game, pc).empty());
}

TEST_MAIN()
