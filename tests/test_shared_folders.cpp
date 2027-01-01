// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The folders of this PC shared with the phone and the TV: what is listed
// and as what, identifiers that say nothing and stay, and that nothing
// outside a chosen folder is ever reached — by a link, by a cue sheet, by a
// name that starts the same, or because a scan was already running.

#include "orbislink/library/shared_folders.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace orbislink::library;
using namespace orbislink_test;
namespace fs = std::filesystem;

namespace {

struct TempFolder
{
	fs::path path;
	explicit TempFolder(const std::string &name) : path(fs::current_path() / (".orbislink-test-shared-" + name))
	{
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~TempFolder()
	{
		std::error_code ec;
		fs::remove_all(path, ec);
	}
	std::string dir(const std::string &name) const { return (path / fs::u8path(name)).u8string(); }
};

std::vector<uint8_t> package(const std::string &title, const std::string &category = "gd", uint32_t contentType = 0x1A,
	uint32_t contentFlags = 0)
{
	PkgOptions options;
	options.contentId = "UP0000-CUSA00000_00-ORBISLINKTEST000";
	options.contentType = contentType;
	options.contentFlags = contentFlags;
	options.sfoEntries = {
		{ "APP_VER", "01.02" },
		{ "CATEGORY", category },
		{ "CONTENT_ID", options.contentId },
		{ "TITLE", title },
		{ "TITLE_ID", "CUSA00000" },
		{ "VERSION", "01.00" },
	};
	return buildPkg(options);
}

void write(const fs::path &file, const std::vector<uint8_t> &bytes)
{
	fs::create_directories(file.parent_path());
	std::ofstream out(file, std::ios::binary);
	out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void write(const fs::path &file, const std::string &text)
{
	write(file, std::vector<uint8_t>(text.begin(), text.end()));
}

// A made-up disc is a file that starts with "DISC"; a made-up .cue holds
// just the name of its image.
bool readDisc(const std::string &path, SharedItem *item)
{
	fs::path image = fs::u8path(path);
	if(image.extension() == ".cue")
	{
		std::ifstream cue(image);
		std::string name;
		std::getline(cue, name);
		image = image.parent_path() / fs::u8path(name);
	}
	std::ifstream file(image, std::ios::binary);
	std::string head(4, '\0');
	file.read(&head[0], 4);
	if(head != "DISC")
		return false;
	item->path = image.u8string();
	item->title = "Test Disc";
	item->titleId = "SLUS00000";
	item->platform = "ps2";
	return true;
}

std::vector<std::string> names(const SharedFolders &shared)
{
	std::vector<std::string> out;
	for(const SharedItem &item : shared.items())
		out.push_back(item.name);
	std::sort(out.begin(), out.end());
	return out;
}

bool lists(const SharedFolders &shared, const std::vector<std::string> &expected)
{
	return names(shared) == expected;
}

SharedItem named(const SharedFolders &shared, const std::string &name)
{
	for(const SharedItem &item : shared.items())
		if(item.name == name)
			return item;
	throw Failure { "not listed: " + name };
}

// Refused, with a sentence that gives away no path.
bool refused(const SharedFolders &shared, const SharedItem &item)
{
	SharedItem out;
	std::string error;
	if(shared.resolve(item.id, &out, &error))
		return false;
	return out.path.empty() && !error.empty() && error.back() == '.' && error.find('/') == std::string::npos
		&& error.find('\\') == std::string::npos && error.find("orbislink-test") == std::string::npos
		&& (item.name.empty() || error.find(item.name) == std::string::npos);
}

// False where links cannot be made (Windows without the right to): the test
// is then skipped, and says so.
bool link(const fs::path &target, const fs::path &at, bool folder)
{
	std::error_code ec;
	if(folder)
		fs::create_directory_symlink(target, at, ec);
	else
		fs::create_symlink(target, at, ec);
	if(ec)
		std::cout << "[skip] no symbolic links here" << std::endl;
	return !ec;
}

} // namespace

ORBISLINK_TEST(lists_each_kind)
{
	TempFolder temp("kinds");
	write(temp.path / "game.pkg", package("Example Game"));
	write(temp.path / "sub/update.PKG", package("Example Game", "gp", 0x1A, 0x00100000));
	write(temp.path / "sub/addon.pkg", package("Example Add-on", "ac", 0x1B));
	write(temp.path / "sub/theme.pkg", package("Example Theme", "gdt", 0x1B));
	write(temp.path / "odd.pkg", package("", "zz", 0));
	PkgOptions ps5;
	ps5.sfoEntries = { { "TITLE", "Example PS5 Game" } };
	write(temp.path / "five.pkg", buildPs5Pkg(ps5, false));
	write(temp.path / "disc.iso", "DISC");
	write(temp.path / "raw.BIN", "DISC raw"); // a disc without its .cue
	write(temp.path / "raw.img", "DISC image");
	write(temp.path / "bios.bin", "no disc");
	write(temp.path / "other.iso", "nothing known");
	write(temp.path / "broken.pkg", std::vector<uint8_t>(8192, 0x11));
	write(temp.path / "empty.pkg", "");
	write(temp.path / "archive.zip", "PK");
	write(temp.path / "notes.txt", "hello");

	SharedFolders shared(readDisc);
	CHECK(shared.scan());
	CHECK(shared.items().empty()); // nothing chosen, nothing shared
	shared.setFolders({ "", "  ", temp.path.u8string() });
	CHECK(shared.scan());
	CHECK(lists(shared, { "addon.pkg", "disc.iso", "five.pkg", "game.pkg", "odd.pkg", "raw.BIN", "raw.img", "theme.pkg", "update.PKG" }));

	const SharedItem game = named(shared, "game.pkg");
	CHECK_EQ(game.title, "Example Game");
	CHECK_EQ(game.titleId, "CUSA00000");
	CHECK_EQ(game.version, "01.02");
	CHECK_EQ(game.platform, "ps4");
	CHECK_EQ(game.kind, "game");
	CHECK_EQ(game.action, "install");
	CHECK_EQ(game.folder, temp.path.u8string());
	CHECK_EQ(game.path, temp.dir("game.pkg"));
	CHECK_EQ(game.size, static_cast<int64_t>(fs::file_size(temp.path / "game.pkg")));
	CHECK_EQ(named(shared, "update.PKG").kind, "update");
	CHECK_EQ(named(shared, "addon.pkg").kind, "addon");
	CHECK_EQ(named(shared, "theme.pkg").kind, "theme");
	CHECK_EQ(named(shared, "odd.pkg").kind, "package");
	CHECK_EQ(named(shared, "odd.pkg").title, "odd.pkg");
	CHECK_EQ(named(shared, "five.pkg").platform, "ps5");
	const SharedItem disc = named(shared, "disc.iso");
	CHECK_EQ(disc.kind, "disc");
	CHECK_EQ(disc.action, "convert");
	CHECK_EQ(disc.platform, "ps2");
	CHECK_EQ(disc.title, "Test Disc");

	SharedItem out;
	std::string error;
	CHECK(shared.resolve(game.id, &out, &error));
	CHECK_EQ(out.path, game.path);
	CHECK(shared.resolve(disc.id, &out, &error));

	shared.setFolders({});
	CHECK(shared.items().empty());
	CHECK(refused(shared, game));
	CHECK(shared.scan());
	CHECK(shared.items().empty());

	// Without a disc reader, packages only.
	SharedFolders packages;
	packages.setFolders({ temp.path.u8string() });
	CHECK(packages.scan());
	CHECK_EQ(packages.items().size(), size_t(6));
}

ORBISLINK_TEST(a_reader_that_throws_leaves_the_disc_out)
{
	TempFolder temp("throws");
	write(temp.path / "game.pkg", package("Example Game"));
	write(temp.path / "disc.iso", "DISC");
	SharedFolders shared([](const std::string &, SharedItem *) -> bool { throw std::runtime_error("no"); });
	shared.setFolders({ temp.path.u8string(), temp.dir("missing") });
	CHECK(shared.scan());
	CHECK(lists(shared, { "game.pkg" }));
}

ORBISLINK_TEST(parts_of_a_split_package_are_not_offered)
{
	TempFolder temp("parts");
	std::vector<uint8_t> whole = package("Example Game");
	const size_t size = whole.size();
	write(temp.path / "whole_0.pkg", whole); // the name alone is no proof
	write(temp.path / "lone_1.pkg", whole);
	// A first part, with and without the rest, and a later one that by
	// chance starts like a package.
	write(temp.path / "a/split_0.pkg", std::vector<uint8_t>(whole.begin(), whole.end() - 512));
	write(temp.path / "a/split_1.pkg", std::vector<uint8_t>(whole.end() - 512, whole.end()));
	write(temp.path / "b/lost_0.pkg", std::vector<uint8_t>(whole.begin(), whole.end() - 512));
	write(temp.path / "c/chance_0.pkg", std::vector<uint8_t>(8192, 0x22));
	write(temp.path / "c/chance_1.pkg", whole);
	// A PS5 package's metadata container, and a first part readable alone.
	write(temp.path / "d/five_sc.pkg", whole);
	write(temp.path / "e/five_0.pkg", buildPs5Pkg(PkgOptions(), false));
	write(temp.path / "e/five_1.pkg", std::vector<uint8_t>(8192, 0x33));
	CHECK(size > 512 + 4096);

	SharedFolders shared;
	shared.setFolders({ temp.path.u8string() });
	CHECK(shared.scan());
	CHECK(lists(shared, { "lone_1.pkg", "whole_0.pkg" }));
}

ORBISLINK_TEST(identifiers_are_random_and_stay_with_the_file)
{
	TempFolder temp("ids");
	const fs::path file = temp.path / "game.pkg";
	write(file, package("Example Game"));
	write(temp.path / "other.pkg", package("Another Game"));
	SharedFolders shared;
	shared.setFolders({ temp.path.u8string() });
	CHECK(shared.scan());
	const SharedItem first = named(shared, "game.pkg");
	CHECK(first.id.size() >= 32); // hexadecimal: 128 bits
	CHECK(first.id != named(shared, "other.pkg").id);
	SharedFolders second;
	second.setFolders({ temp.path.u8string() });
	CHECK(second.scan());
	CHECK(named(second, "game.pkg").id != first.id);

	CHECK(shared.scan());
	CHECK_EQ(named(shared, "game.pkg").id, first.id);

	// The same size, another time.
	fs::last_write_time(file, fs::last_write_time(file) + std::chrono::hours(1));
	CHECK(refused(shared, first));
	CHECK(shared.scan());
	const SharedItem touched = named(shared, "game.pkg");
	CHECK(touched.id != first.id);
	CHECK(refused(shared, first));

	// The same time, another size.
	const auto time = fs::last_write_time(file);
	std::vector<uint8_t> longer = package("Example Game");
	longer.push_back(0);
	write(file, longer);
	fs::last_write_time(file, time);
	CHECK(refused(shared, touched));
	CHECK(shared.scan());
	const SharedItem grown = named(shared, "game.pkg");
	CHECK(grown.id != touched.id);

	fs::remove(file);
	CHECK(refused(shared, grown));
	fs::create_directory(file); // no longer a regular file
	CHECK(refused(shared, grown));
	CHECK(shared.scan());
	CHECK(lists(shared, { "other.pkg" }));
	CHECK(refused(shared, grown));
}

ORBISLINK_TEST(unknown_identifiers_are_refused)
{
	TempFolder temp("unknown");
	write(temp.path / "game.pkg", package("Example Game"));
	SharedFolders shared;
	shared.setFolders({ temp.path.u8string() });
	CHECK(shared.scan());
	for(const std::string &id : { std::string(), std::string("0"), std::string(32, '0'), temp.dir("game.pkg"),
			std::string("game.pkg"), std::string("../game.pkg") })
	{
		SharedItem item;
		item.id = id;
		CHECK(refused(shared, item));
	}
	CHECK(!shared.resolve("0", nullptr, nullptr));
}

ORBISLINK_TEST(a_file_in_two_folders_is_listed_once)
{
	TempFolder temp("overlap");
	write(temp.path / "games/ps4/game.pkg", package("Example Game"));
	SharedFolders shared;
	shared.setFolders({ temp.dir("games"), temp.dir("games/ps4/"), temp.dir("games") });
	CHECK(shared.scan());
	CHECK(lists(shared, { "game.pkg" }));
	const SharedItem item = shared.items().front();
	// Still in the other folder: still shared, as the same thing.
	shared.setFolders({ temp.dir("games/ps4/") });
	CHECK(lists(shared, { "game.pkg" }));
	SharedItem out;
	std::string error;
	CHECK(shared.resolve(item.id, &out, &error));
	CHECK_EQ(out.folder, temp.dir("games/ps4/"));
	CHECK(shared.scan());
	CHECK_EQ(shared.items().front().id, item.id);
}

ORBISLINK_TEST(a_folder_whose_name_starts_the_same_is_another)
{
	TempFolder temp("prefix");
	write(temp.path / "games/game.pkg", package("Example Game"));
	write(temp.path / "games2/secret.pkg", package("Secret"));
	write(temp.path / "games2/secret.bin", "DISC");
	write(temp.path / "games/out.cue", "../games2/secret.bin");
	SharedFolders shared(readDisc);
	shared.setFolders({ temp.dir("games") });
	CHECK(shared.scan());
	CHECK(lists(shared, { "game.pkg" }));
	const SharedItem game = shared.items().front();
	shared.setFolders({ temp.dir("games2") });
	CHECK(shared.items().empty());
	CHECK(refused(shared, game));
}

ORBISLINK_TEST(a_cue_sheet_keeps_to_its_folder)
{
	TempFolder temp("cue");
	const fs::path image = temp.path / "games/img/disc.bin";
	write(image, "DISC image");
	write(temp.path / "games/cues/disc.cue", "../img/disc.bin");
	write(temp.path / "games/plain.iso", "DISC plain");
	write(temp.path / "games/named.cue", "plain.iso"); // its image is not listed again
	write(temp.path / "outside.bin", "DISC outside");
	write(temp.path / "games/up.cue", "../outside.bin");
	write(temp.path / "games/absolute.cue", temp.dir("outside.bin"));
	write(temp.path / "games/missing.cue", "nowhere.bin");
	SharedFolders shared(readDisc);
	shared.setFolders({ temp.dir("games") });
	CHECK(shared.scan());
	CHECK(lists(shared, { "disc.cue", "named.cue" }));
	const SharedItem disc = named(shared, "disc.cue");
	CHECK_EQ(disc.path, fs::path(image).make_preferred().u8string());
	CHECK_EQ(disc.size, int64_t(10));
	SharedItem out;
	std::string error;
	CHECK(shared.resolve(disc.id, &out, &error));

	// Either file changed is another disc.
	write(image, "DISC another image");
	CHECK(refused(shared, disc));
	CHECK(shared.scan());
	const SharedItem changed = named(shared, "disc.cue");
	CHECK(changed.id != disc.id);
	write(temp.path / "games/cues/disc.cue", "../../outside.bin");
	CHECK(refused(shared, changed));

	// Its image swapped for a link, after and before a scan.
	const SharedItem swapped = named(shared, "named.cue");
	fs::rename(temp.path / "games/plain.iso", temp.path / "plain.iso");
	if(!link(temp.path / "plain.iso", temp.path / "games/plain.iso", false))
		return;
	CHECK(refused(shared, swapped));
	CHECK(shared.scan());
	CHECK(lists(shared, { "disc.bin" })); // no sheet in the folder names it any more
}

ORBISLINK_TEST(links_are_never_followed)
{
	TempFolder temp("links");
	write(temp.path / "outside/secret.pkg", package("Secret"));
	write(temp.path / "games/real/game.pkg", package("Example Game"));
	if(!link(temp.path / "outside/secret.pkg", temp.path / "games/file.pkg", false)
		|| !link(temp.path / "outside", temp.path / "games/folder", true)
		|| !link(temp.path / "games", temp.path / "games/loop", true)
		|| !link(temp.path / "games/real/game.pkg", temp.path / "games/inside.pkg", false)
		|| !link(temp.path / "games", temp.path / "picked", true))
		return;
	SharedFolders shared;
	shared.setFolders({ temp.dir("games") });
	CHECK(shared.scan());
	CHECK(lists(shared, { "game.pkg" }));

	// The chosen folder may be a link itself.
	shared.setFolders({ temp.dir("picked") });
	CHECK(shared.scan());
	CHECK(lists(shared, { "game.pkg" }));
	SharedItem out;
	std::string error;
	CHECK(shared.resolve(shared.items().front().id, &out, &error));
}

ORBISLINK_TEST(links_put_in_place_after_the_scan_are_refused)
{
	TempFolder temp("swap");
	write(temp.path / "games/a/game.pkg", package("Example Game"));
	write(temp.path / "games/b/deep/game2.pkg", package("Example Game"));
	SharedFolders shared;
	shared.setFolders({ temp.dir("games") });
	CHECK(shared.scan());
	const SharedItem file = named(shared, "game.pkg"), inFolder = named(shared, "game2.pkg");
	// Moved, so the file behind the link has the very size and time expected.
	fs::rename(temp.path / "games/a/game.pkg", temp.path / "game.pkg");
	fs::rename(temp.path / "games/b", temp.path / "b");
	if(!link(temp.path / "game.pkg", temp.path / "games/a/game.pkg", false)
		|| !link(temp.path / "b", temp.path / "games/b", true))
		return;
	CHECK(refused(shared, file));
	CHECK(refused(shared, inFolder));
	CHECK(shared.scan());
	CHECK(shared.items().empty());
}

ORBISLINK_TEST(a_folder_removed_during_a_scan_stays_removed)
{
	TempFolder temp("during");
	write(temp.path / "kept/kept.iso", "DISC");
	write(temp.path / "gone/gone.pkg", package("Example Game"));
	write(temp.path / "gone/gone.iso", "DISC");
	SharedFolders *running = nullptr;
	bool remove = false;
	SharedFolders shared([&](const std::string &path, SharedItem *item) {
		if(remove)
			running->setFolders({ temp.dir("kept") });
		return readDisc(path, item);
	});
	running = &shared;
	shared.setFolders({ temp.dir("gone"), temp.dir("kept") });
	CHECK(shared.scan());
	const SharedItem gone = named(shared, "gone.pkg");
	remove = true;
	CHECK(shared.scan());
	CHECK(lists(shared, { "kept.iso" }));
	CHECK(refused(shared, gone));
}

ORBISLINK_TEST(a_scan_stopped_leaves_the_list_as_it_was)
{
	TempFolder temp("cancel");
	write(temp.path / "disc.iso", "DISC");
	std::atomic<bool> cancel { false };
	bool stop = false;
	SharedFolders shared([&](const std::string &path, SharedItem *item) {
		if(stop)
			cancel = true;
		return readDisc(path, item);
	});
	shared.setFolders({ temp.path.u8string() });
	CHECK(shared.scan(&cancel));
	const std::string id = shared.items().front().id;
	write(temp.path / "new.pkg", package("Example Game"));
	stop = true;
	CHECK(!shared.scan(&cancel));
	CHECK(!shared.scan(&cancel)); // from the start, too
	CHECK(lists(shared, { "disc.iso" }));
	CHECK_EQ(shared.items().front().id, id);
}

ORBISLINK_TEST(names_that_are_not_ascii)
{
	TempFolder temp("names");
	const std::string folder = u8"Jogos é 遊戲", name = u8"Ação ゲーム.pkg";
	write(temp.path / fs::u8path(folder) / fs::u8path(name), package(u8"Ação"));
	SharedFolders shared;
	shared.setFolders({ temp.dir(folder) });
	CHECK(shared.scan());
	const SharedItem item = named(shared, name);
	CHECK_EQ(item.title, u8"Ação");
	SharedItem out;
	std::string error;
	CHECK(shared.resolve(item.id, &out, &error));
	CHECK_EQ(out.name, name);
	fs::remove(fs::u8path(item.path));
	CHECK(refused(shared, item));
}

ORBISLINK_TEST(a_scan_has_an_end)
{
	TempFolder temp("bounds");
	write(temp.path / "deep/1/2/3/4/5/hidden.pkg", package("Too deep"));
	write(temp.path / "deep/1/2/3/4/seen.pkg", package("Deep enough"));
	SharedFolders shared;
	shared.setFolders({ temp.dir("deep") });
	CHECK(shared.scan());
	CHECK(lists(shared, { "seen.pkg" }));

	// The nearest are looked at first; past the limit, nothing more is.
	write(temp.path / "wide/top.pkg", package("Example Game"));
	write(temp.path / "wide/full/under/hidden.pkg", package("Past the limit"));
	for(int i = 0; i < 100; ++i)
		std::ofstream(temp.path / "wide/full" / std::to_string(i));
	SharedFolders bounded({}, 100);
	bounded.setFolders({ temp.dir("wide") });
	CHECK(bounded.scan());
	CHECK(lists(bounded, { "top.pkg" }));
	CHECK(bounded.notWhole().at(temp.dir("wide")) == SharedFolders::Seen::TooMany);
	shared.setFolders({ temp.dir("wide") });
	CHECK(shared.scan());
	CHECK(lists(shared, { "hidden.pkg", "top.pkg" }));
	CHECK(shared.notWhole().empty());
}

ORBISLINK_TEST(a_folder_that_cannot_be_read_is_told)
{
	TempFolder temp("unreadable");
	write(temp.path / "games/seen.pkg", package("Example Game"));
	SharedFolders shared;
	const std::vector<std::string> both = { temp.dir("games"), temp.dir("missing") };
	shared.setFolders(both);
	CHECK(shared.notWhole().empty()); // not looked at yet
	CHECK(shared.scan());
	CHECK(lists(shared, { "seen.pkg" }));
	CHECK_EQ(shared.notWhole().size(), size_t(1));
	CHECK(shared.notWhole().at(both[1]) == SharedFolders::Seen::Unreadable);

	const orbislink::Json listing = shared.listing();
	CHECK_EQ(listing["items"].size(), size_t(1));
	const orbislink::Json &one = listing["items"].at(0);
	const SharedItem seen = named(shared, "seen.pkg");
	CHECK_EQ(one["id"].toString(), seen.id);
	CHECK_EQ(one["title"].toString(), std::string("Example Game"));
	CHECK_EQ(one["titleId"].toString(), std::string("CUSA00000"));
	CHECK_EQ(one["version"].toString(), std::string("01.02"));
	CHECK_EQ(one["platform"].toString() + one["kind"].toString() + one["action"].toString(), std::string("ps4gameinstall"));
	CHECK_EQ(one["size"].toInt(), seen.size);
	CHECK_EQ(listing["notWhole"].dump(), std::string(R"([{"folder":"missing","why":"unreadable"}])"));
	CHECK(listing.dump().find("orbislink-test") == std::string::npos); // no path

	// One no longer chosen has nothing to tell, nor one that is back.
	shared.setFolders({ both[0] });
	CHECK(shared.notWhole().empty());
	write(temp.path / "missing/back.pkg", package("Example Game"));
	shared.setFolders(both);
	CHECK(shared.scan());
	CHECK(shared.notWhole().empty());
	CHECK_EQ(shared.items().size(), size_t(2));
}

ORBISLINK_TEST(a_disc_that_is_there_and_cannot_be_used_is_told)
{
	TempFolder temp("unusable");
	write(temp.path / "games/sub/bad.cue", "nothing");
	write(temp.path / "home/someone/bad.cue", "nothing");
	SharedFolders shared([](const std::string &, SharedItem *item) {
		item->problem = "a file is missing";
		return false;
	});
	shared.setFolders({ temp.dir("games") });
	CHECK(shared.scan());
	CHECK(shared.items().empty());
	CHECK_EQ(shared.listing()["unusable"].dump(), std::string(R"([{"folder":"sub","name":"bad.cue","why":"a file is missing"}])"));
	const std::string before = shared.summary()["rev"].toString();
	shared.setFolders({ temp.dir("home/someone") });
	CHECK_EQ(shared.listing()["unusable"].size(), size_t(0)); // no longer chosen
	CHECK(shared.scan());
	CHECK_EQ(shared.listing()["unusable"].at(0)["folder"].toString(), std::string());
	CHECK(shared.summary()["rev"].toString() != before);
}

ORBISLINK_TEST(a_cover_is_the_image_beside_it_or_the_packages_own)
{
	TempFolder temp("covers");
	const std::string png = "\x89PNG\r\n\x1A\nbeside", jpeg = "\xFF\xD8\xFF beside";
	write(temp.path / "games/own.pkg", package("Own Icon"));
	write(temp.path / "games/a/named.pkg", package("Image Beside"));
	write(temp.path / "games/a/Named-Cover.PNG", png);
	write(temp.path / "games/disc.iso", "DISC");
	write(temp.path / "games/SLUS00000.jpg", jpeg);
	write(temp.path / "games/b/bare.iso", "DISC"); // the image is in another folder
	PkgOptions none;
	none.includeIcon = false;
	write(temp.path / "games/c/none.pkg", buildPkg(none));
	SharedFolders shared(readDisc);
	shared.setFolders({ temp.dir("games") });
	CHECK(shared.scan());

	std::string bytes, version;
	CHECK(shared.cover(named(shared, "own.pkg").id, &bytes, &version));
	CHECK(bytes == std::string("\x89PNG\r\n\x1A\n\x01\x02")); // as the fixture makes it
	CHECK_EQ(version, named(shared, "own.pkg").cover);
	CHECK(shared.cover(named(shared, "named.pkg").id, &bytes, &version));
	CHECK(bytes == png);
	CHECK_EQ(version, named(shared, "named.pkg").cover);
	CHECK(shared.cover(named(shared, "disc.iso").id, &bytes, &version));
	CHECK(bytes == jpeg);
	for(const char *name : { "bare.iso", "none.pkg" })
	{
		CHECK_EQ(named(shared, name).cover, std::string());
		CHECK(!shared.cover(named(shared, name).id, &bytes, &version));
	}
	CHECK(!shared.cover("0", &bytes, &version));
	CHECK(!shared.cover(temp.dir("games/a/Named-Cover.PNG"), &bytes, &version));

	// In the listing it is that version, which names nothing.
	const orbislink::Json items = shared.listing()["items"];
	for(size_t i = 0; i < items.size(); ++i)
		CHECK_EQ(items.at(i)["cover"].toString(), named(shared, items.at(i)["name"].toString()).cover);
	CHECK_EQ(version.find_first_not_of("0123456789abcdef"), std::string::npos);

	// Another picture is another version; the thing it is of stays the same.
	const SharedItem before = named(shared, "named.pkg");
	write(temp.path / "games/a/Named-Cover.PNG", png + " again");
	CHECK(shared.cover(before.id, &bytes, &version)); // what is there now, under its own version
	CHECK(bytes == png + " again");
	CHECK(version != before.cover);
	CHECK(shared.scan());
	CHECK_EQ(named(shared, "named.pkg").id, before.id);
	CHECK_EQ(named(shared, "named.pkg").cover, version);
	fs::remove(temp.path / "games/a/Named-Cover.PNG");
	CHECK(!shared.cover(before.id, &bytes, &version));
	CHECK(shared.scan());
	CHECK(shared.cover(before.id, &bytes, &version)); // its own, now

	const std::string own = named(shared, "own.pkg").id;
	write(temp.path / "games/own.pkg", package("Another Game"));
	CHECK(!shared.cover(own, &bytes, &version));
	shared.setFolders({});
	CHECK(!shared.cover(before.id, &bytes, &version));
}

ORBISLINK_TEST(a_picture_the_app_keeps_covers_what_has_none)
{
	TempFolder temp("kept");
	const std::string jpeg = "\xFF\xD8\xFF kept", beside = "\xFF\xD8\xFF beside";
	write(temp.path / "games/disc.iso", "DISC");
	write(temp.path / "games/own.pkg", package("Own Icon"));
	write(temp.path / "cache/kept.jpg", jpeg); // in no chosen folder
	write(temp.path / "cache/big.jpg", jpeg + std::string(SharedFolders::kMostCoverBytes, 'x'));
	SharedFolders shared(readDisc);
	shared.setFolders({ temp.dir("games") });
	CHECK(shared.scan());
	const std::string id = named(shared, "disc.iso").id, own = named(shared, "own.pkg").cover, rev = shared.listing()["rev"].toString();
	shared.setCovers({ { id, temp.dir("cache/big.jpg") }, { id + "x", temp.dir("cache/kept.jpg") }, { id, temp.dir("cache/none.jpg") } });
	CHECK_EQ(named(shared, "disc.iso").cover, std::string());
	CHECK_EQ(shared.listing()["rev"].toString(), rev);
	shared.setCovers({ { id, temp.dir("cache/kept.jpg") }, { named(shared, "own.pkg").id, temp.dir("cache/kept.jpg") } });
	CHECK(shared.listing()["rev"].toString() != rev); // the phones read it again
	CHECK_EQ(named(shared, "own.pkg").cover, own);
	const std::string kept = named(shared, "disc.iso").cover;
	std::string bytes, version;
	CHECK(shared.cover(id, &bytes, &version));
	CHECK(bytes == jpeg);
	CHECK_EQ(version, kept);
	CHECK(shared.scan()); // it stays
	CHECK_EQ(named(shared, "disc.iso").cover, kept);
	write(temp.path / "games/disc.jpg", beside); // one of its own goes first
	CHECK(shared.scan());
	CHECK(shared.cover(id, &bytes, &version));
	CHECK(bytes == beside);
	fs::remove(temp.path / "games/disc.jpg");
	CHECK(shared.scan());
	CHECK_EQ(named(shared, "disc.iso").cover, std::string());
	shared.setCovers({ { id, temp.dir("cache/kept.jpg") } });
	fs::remove(temp.path / "cache/kept.jpg"); // the cache emptied: it has none, and is looked for again
	CHECK(!shared.cover(id, &bytes, &version));
	CHECK(shared.scan());
	CHECK_EQ(named(shared, "disc.iso").cover, std::string());
}

ORBISLINK_TEST(a_picture_too_big_is_no_cover)
{
	TempFolder temp("bigcover");
	const std::string most = "\xFF\xD8\xFF" + std::string(SharedFolders::kMostCoverBytes - 3, 'x');
	write(temp.path / "game.iso", "DISC");
	write(temp.path / "game.jpg", most);
	SharedFolders shared(readDisc);
	shared.setFolders({ temp.path.u8string() });
	CHECK(shared.scan());
	const SharedItem game = named(shared, "game.iso");
	std::string bytes, version;
	CHECK(shared.cover(game.id, &bytes, &version));
	CHECK(bytes == most);
	write(temp.path / "game.jpg", most + "x"); // it grew after the scan
	bytes.clear();
	CHECK(!shared.cover(game.id, &bytes, &version));
	CHECK(bytes.empty()); // refused before it was read
	CHECK(shared.scan());
	CHECK_EQ(named(shared, "game.iso").cover, std::string());

	// A package that says so of its icon.
	std::vector<uint8_t> pkg = package("Example Game");
	pkg.resize(pkg.size() + static_cast<size_t>(SharedFolders::kMostCoverBytes));
	putBE64(pkg, 0x430, pkg.size());
	putBE32(pkg, 0x1000 + 0x20 + 0x14, static_cast<uint32_t>(SharedFolders::kMostCoverBytes) + 1);
	write(temp.path / "heavy.pkg", pkg);
	CHECK(shared.scan());
	CHECK_EQ(named(shared, "heavy.pkg").cover, std::string());
	CHECK(!shared.cover(named(shared, "heavy.pkg").id, &bytes, &version));
}

ORBISLINK_TEST(a_cover_is_never_reached_through_a_link)
{
	TempFolder temp("coverlink");
	const std::string secret = "\xFF\xD8\xFF secret";
	write(temp.path / "outside/secret.jpg", secret);
	write(temp.path / "games/a/late.iso", "DISC");
	write(temp.path / "games/a/late.jpg", secret);
	write(temp.path / "games/early.iso", "DISC");
	if(!link(temp.path / "outside/secret.jpg", temp.path / "games/early.jpg", false))
		return;
	SharedFolders shared(readDisc);
	shared.setFolders({ temp.dir("games") });
	CHECK(shared.scan());
	CHECK_EQ(named(shared, "early.iso").cover, std::string());
	const SharedItem late = named(shared, "late.iso");
	std::string bytes, version;
	CHECK(shared.cover(late.id, &bytes, &version));
	// Put in place after the scan: of the file, then of its folder.
	fs::rename(temp.path / "games/a/late.jpg", temp.path / "late.jpg");
	CHECK(link(temp.path / "late.jpg", temp.path / "games/a/late.jpg", false));
	bytes.clear();
	CHECK(!shared.cover(late.id, &bytes, &version));
	fs::remove(temp.path / "games/a/late.jpg");
	fs::rename(temp.path / "late.jpg", temp.path / "games/a/late.jpg");
	CHECK(shared.cover(late.id, &bytes, &version));
	bytes.clear();
	fs::rename(temp.path / "games/a", temp.path / "a");
	CHECK(link(temp.path / "a", temp.path / "games/a", true));
	CHECK(!shared.cover(late.id, &bytes, &version));
	CHECK(bytes.empty());
}

ORBISLINK_TEST(the_revision_changes_with_the_list_and_only_then)
{
	TempFolder temp("rev");
	write(temp.path / "games/game.pkg", package("Example Game"));
	SharedFolders shared;
	CHECK_EQ(shared.summary()["folders"].toInt(-1), int64_t(0));
	CHECK_EQ(shared.summary()["counts"]["pc"].toInt(-1), int64_t(0));
	std::string rev;
	// Whether it changed since the last time; the state and the list agree on it.
	const auto changed = [&]() {
		const std::string now = shared.summary()["rev"].toString();
		CHECK(!now.empty());
		CHECK_EQ(shared.listing()["rev"].toString(), now);
		const bool other = now != rev;
		rev = now;
		return other;
	};
	CHECK(changed());
	shared.setFolders({ temp.dir("games") });
	CHECK(!changed()); // not looked in yet
	CHECK(shared.summary()["reading"].toBool());
	CHECK(shared.scan());
	CHECK(!shared.summary()["reading"].toBool());
	CHECK(changed());
	CHECK_EQ(shared.summary()["folders"].toInt(), int64_t(1));
	CHECK_EQ(shared.summary()["counts"]["pc"].toInt(), int64_t(1));
	CHECK(shared.scan());
	shared.setFolders({ temp.dir("games") });
	write(temp.path / "games/notes.txt", "nothing to install");
	CHECK(shared.scan());
	CHECK(!changed());

	write(temp.path / "games/game.jpg", "\xFF\xD8\xFF");
	CHECK(!changed()); // nobody looked: asking for it does not
	CHECK(shared.scan());
	CHECK(changed()); // another cover alone
	write(temp.path / "games/more.pkg", package("Another Game"));
	CHECK(shared.scan());
	CHECK(changed());
	CHECK_EQ(shared.summary()["counts"]["pc"].toInt(), int64_t(2));
	fs::remove(temp.path / "games/more.pkg");
	CHECK(shared.scan());
	CHECK(changed());
	shared.setFolders({ temp.dir("games"), temp.dir("missing") });
	CHECK(shared.scan());
	CHECK(changed()); // a folder that cannot be read is told in the list
	shared.setFolders({});
	CHECK(changed());
	CHECK_EQ(shared.summary()["counts"]["pc"].toInt(-1), int64_t(0));
}

#ifndef _WIN32
ORBISLINK_TEST(what_was_deleted_is_not_offered)
{
	TempFolder temp("trash");
	write(temp.path / "games/.Trash-1000/files/deleted.pkg", package("Example Game"));
	write(temp.path / "games/kept.pkg", package("Example Game"));
	SharedFolders shared;
	shared.setFolders({ temp.dir("games") });
	CHECK(shared.scan());
	CHECK(lists(shared, { "kept.pkg" }));
}
#endif

ORBISLINK_TEST(asked_from_other_threads_during_scans)
{
	TempFolder temp("threads");
	for(int i = 0; i < 8; ++i)
		write(temp.path / (i % 2 ? "a" : "b") / ("game" + std::to_string(i) + ".pkg"), package("Example Game"));
	SharedFolders shared;
	const std::vector<std::string> both = { temp.dir("a"), temp.dir("b") };
	shared.setFolders(both);
	std::atomic<bool> done { false };
	std::atomic<int> wrong { 0 };
	std::vector<std::thread> askers;
	for(int i = 0; i < 2; ++i)
		askers.emplace_back([&] {
			while(!done)
				for(const SharedItem &item : shared.items())
				{
					SharedItem out;
					std::string error;
					if(shared.resolve(item.id, &out, &error) ? out.path != item.path : error.empty())
						++wrong;
				}
		});
	askers.emplace_back([&] {
		while(!done)
		{
			shared.setFolders({ both[0] });
			for(const SharedItem &item : shared.items())
				if(item.folder != both[0])
					++wrong;
			shared.setFolders(both);
		}
	});
	std::thread other([&] {
		for(int i = 0; i < 20; ++i)
			shared.scan();
	});
	for(int i = 0; i < 20; ++i)
		shared.scan();
	other.join();
	done = true;
	for(std::thread &asker : askers)
		asker.join();
	CHECK_EQ(wrong.load(), 0);
	shared.setFolders(both);
	CHECK(shared.scan());
	CHECK_EQ(shared.items().size(), size_t(8));
}

ORBISLINK_TEST(the_folder_of_a_person_is_not_named)
{
	SharedFolders shared({}, 2);
	shared.setFolders({ "/nowhere/Users/someone", "/nowhere/home/someone/", "/nowhere/home/someone/Games" });
	shared.scan();
	const std::string listing = shared.listing().dump();
	CHECK(listing.find("someone") == std::string::npos);
	CHECK(listing.find("Games") != std::string::npos);
	CHECK_EQ(shared.listing()["notWhole"].size(), size_t(3));
#ifndef _WIN32
	const char *was = std::getenv("HOME");
	const std::string before = was ? was : "";
	for(const char *home : { "/nowhere/people/someone", "/nowhere/people/someone/" })
	{
		setenv("HOME", home, 1);
		shared.setFolders({}); // the names are looked at when the folders change
		shared.setFolders({ "/nowhere/people/someone/" });
		shared.scan();
		CHECK(shared.listing().dump().find("someone") == std::string::npos);
	}
	was ? setenv("HOME", before.c_str(), 1) : unsetenv("HOME");
#endif
}

TEST_MAIN()
