// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Putting a folder's packages in order: the names a pattern gives, the
// install-order numbers, a folder per game, copies of the same package left
// alone, names no system refuses, and the renaming itself on a real folder.

#include "orbislink/library/pkg_organizer.h"
#include "orbislink/pkg/pkg_parts.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <algorithm>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#ifdef __linux__
#include <fcntl.h>
#include <cstdio>
#endif

using namespace orbislink;
using namespace orbislink::library;
using namespace orbislink_test;
namespace fs = std::filesystem;

namespace {

struct TempFolder
{
	fs::path path;
	explicit TempFolder(const std::string &name) : path(fs::current_path() / (".orbislink-test-" + name))
	{
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~TempFolder() { fs::remove_all(path); }
};

// A package of `kind` ("gd", "gp", "ac") with what it says about itself.
std::vector<uint8_t> package(const std::string &contentId, const std::string &title, const std::string &kind,
	const std::string &version)
{
	PkgOptions options;
	options.contentId = contentId;
	options.contentType = kind == "ac" ? 0x1B : 0x1A;
	options.contentFlags = kind == "gp" ? 0x00100000 : 0;
	const std::string titleId = contentId.substr(7, 9);
	options.sfoEntries = {
		{ "APP_VER", version },
		{ "CATEGORY", kind },
		{ "CONTENT_ID", contentId },
		{ "TITLE", title },
		{ "TITLE_ID", titleId },
		{ "VERSION", version },
	};
	return buildPkg(options);
}

void write(const fs::path &file, const std::vector<uint8_t> &bytes)
{
	fs::create_directories(file.parent_path());
	std::ofstream out(file, std::ios::binary);
	out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

const OrganizeStep *stepFor(const std::vector<OrganizeStep> &plan, const fs::path &from)
{
	for(const OrganizeStep &step : plan)
		if(fs::u8path(step.from) == from)
			return &step;
	return nullptr;
}

} // namespace

ORBISLINK_TEST(patterns_name_packages_from_what_they_say)
{
	PkgInfo info;
	info.title = "Bloodborne";
	info.titleId = "CUSA00207";
	info.contentId = "EP9000-CUSA00207_00-BLOODBORNE0000EU";
	info.appVersion = "01.09";
	info.kind = PkgCategory::Patch;
	info.requiredFirmware = 0x0450;
	CHECK_EQ(expandPattern(organizePatterns()[0], info), std::string("Bloodborne [CUSA00207] [Update] [v01.09]"));
	CHECK_EQ(expandPattern("{TITLE} ({REGION}) v{VERSION}", info), std::string("Bloodborne (EUR) v01.09"));
	CHECK_EQ(expandPattern("{CONTENT_ID}", info), std::string("EP9000-CUSA00207_00-BLOODBORNE0000EU"));
	CHECK_EQ(expandPattern("{TITLE} FW{FIRMWARE} {TYPE}", info), std::string("Bloodborne FW4.50 Fake"));
	// What a package does not say leaves no empty brackets behind.
	info.appVersion.clear();
	info.version.clear();
	CHECK_EQ(expandPattern(organizePatterns()[0], info), std::string("Bloodborne [CUSA00207] [Update]"));
	CHECK_EQ(expandPattern("{TITLE} ({REGION}) v{VERSION}", info), std::string("Bloodborne (EUR)"));
	CHECK_EQ(regionOf("UP0001-CUSA00001_00-X"), std::string("USA"));
	CHECK_EQ(regionOf("JP0001-CUSA00001_00-X"), std::string("JPN"));
	CHECK_EQ(regionOf(""), std::string());
}

ORBISLINK_TEST(names_every_system_takes)
{
	CHECK_EQ(safeFileName("Marvel's Spider-Man: Miles Morales"), std::string("Marvel's Spider-Man - Miles Morales"));
	CHECK_EQ(safeFileName("What? <Really> \"yes\" | no / \\ *"), std::string("What Really yes no"));
	CHECK_EQ(safeFileName("Ends with dots..."), std::string("Ends with dots"));
	CHECK_EQ(safeFileName("CON"), std::string("CON_"));
	// Cut on a character, never in the middle of one.
	std::string longName;
	for(int i = 0; i < 150; ++i)
		longName += "é"; // two bytes each
	const std::string cut = safeFileName(longName);
	CHECK(cut.size() <= 200);
	CHECK_EQ(cut.size() % 2, size_t(0));
}

ORBISLINK_TEST(plans_install_order_folders_and_copies)
{
	TempFolder dir("organize-plan");
	const fs::path game = dir.path / "bb.pkg";
	const fs::path patch = dir.path / "sub" / "bb-patch.pkg";
	const fs::path dlc = dir.path / "oldhunters.pkg";
	const fs::path copy = dir.path / "copy of bb.pkg";
	write(game, package("EP9000-CUSA00207_00-BLOODBORNE0000EU", "Bloodborne", "gd", "01.00"));
	write(patch, package("EP9000-CUSA00207_00-BLOODBORNE0000EU", "Bloodborne", "gp", "01.09"));
	write(dlc, package("EP9000-CUSA00207_00-BLOODBORNEDLC001", "Bloodborne The Old Hunters", "ac", "01.00"));
	write(copy, package("EP9000-CUSA00207_00-BLOODBORNE0000EU", "Bloodborne", "gd", "01.00"));
	write(dir.path / "notes.txt", { 'h', 'i' });

	OrganizeOptions options;
	options.installOrder = true;
	options.folderPerGame = true;
	const std::vector<OrganizeStep> plan = planOrganize(dir.path.u8string(), options);
	CHECK_EQ(plan.size(), size_t(4)); // the .txt is not a package

	const fs::path folder = dir.path / "Bloodborne (CUSA00207)";
	const OrganizeStep *g = stepFor(plan, game);
	const OrganizeStep *p = stepFor(plan, patch);
	const OrganizeStep *d = stepFor(plan, dlc);
	const OrganizeStep *c = stepFor(plan, copy);
	CHECK(g && p && d && c);
	// One of the two copies of the game is the copy (whichever comes second by name).
	const OrganizeStep *kept = g->duplicate ? c : g;
	const OrganizeStep *other = g->duplicate ? g : c;
	CHECK(!kept->duplicate);
	CHECK(other->duplicate);
	CHECK(!other->changes());
	CHECK_EQ(other->sameAs, kept->from);
	CHECK(fs::u8path(kept->to) == folder / "00 - Bloodborne [CUSA00207] [Game] [v01.00].pkg");
	CHECK(fs::u8path(p->to) == folder / "01 - Bloodborne [CUSA00207] [Update] [v01.09].pkg");
	// The add-on goes in its game's folder, under its own name.
	CHECK(fs::u8path(d->to) == folder / "02 - Bloodborne The Old Hunters [CUSA00207] [DLC] [v01.00].pkg");
}

ORBISLINK_TEST(a_ps5s_packages_are_named_for_what_they_are)
{
	TempFolder dir("organize-ps5");
	const fs::path game = dir.path / "a.pkg", patch = dir.path / "b.pkg", dlc = dir.path / "c.pkg";
	write(game, buildPs5Pkg(0x20, 0, "GAME000000000001", "Example", "01.000.000"));
	write(patch, buildPs5Pkg(0x20, 0x40000000, "GAME000000000001", "Example", "01.002.000"));
	write(dlc, buildPs5Pkg(0x21, 0, "EXTRAPACK0000001", "Extra", "01.000.000"));
	OrganizeOptions options;
	options.installOrder = true;
	const std::vector<OrganizeStep> plan = planOrganize(dir.path.u8string(), options);
	const auto name = [&](const fs::path &file) { return fs::u8path(stepFor(plan, file)->to).filename().u8string(); };
	CHECK_EQ(name(game), std::string("00 - Example [PPSA01234] [Game] [v01.000.000].pkg"));
	CHECK_EQ(name(patch), std::string("01 - Example [PPSA01234] [Update] [v01.002.000].pkg"));
	CHECK_EQ(name(dlc), std::string("02 - Extra [PPSA01234] [DLC] [v01.000.000].pkg"));
}

ORBISLINK_TEST(two_packages_never_get_one_name)
{
	TempFolder dir("organize-clash");
	// Not the same package (another content ID), but the same name.
	write(dir.path / "a.pkg", package("UP0001-CUSA00001_00-HOMEBREWAPP00001", "Homebrew", "gd", "01.00"));
	write(dir.path / "b.pkg", package("UP0001-CUSA00001_00-HOMEBREWAPP00002", "Homebrew", "gd", "01.00"));
	// And a file already called what one of them would be.
	write(dir.path / "Homebrew [CUSA00001] [Game] [v01.00].pkg", { 'x' });
	OrganizeOptions options;
	const std::vector<OrganizeStep> plan = planOrganize(dir.path.u8string(), options);
	std::vector<std::string> targets;
	for(const OrganizeStep &step : plan)
		if(step.changes())
			targets.push_back(fs::u8path(step.to).filename().u8string());
	CHECK_EQ(targets.size(), size_t(2));
	CHECK(targets[0] != targets[1]);
	for(const std::string &name : targets)
		CHECK(name != "Homebrew [CUSA00001] [Game] [v01.00].pkg");
}

ORBISLINK_TEST(applies_the_plan_and_tidies_up)
{
	TempFolder dir("organize-apply");
	const fs::path patch = dir.path / "old" / "deep" / "patch.pkg";
	write(patch, package("EP9000-CUSA00207_00-BLOODBORNE0000EU", "Bloodborne", "gp", "01.09"));
	write(dir.path / "game.pkg", package("EP9000-CUSA00207_00-BLOODBORNE0000EU", "Bloodborne", "gd", "01.00"));
	OrganizeOptions options;
	options.folderPerGame = true;
	const std::vector<OrganizeStep> plan = planOrganize(dir.path.u8string(), options);
	int calls = 0;
	const OrganizeResult result = applyOrganize(dir.path.u8string(), plan, [&calls](int, int) { ++calls; });
	CHECK_EQ(result.moved, 2);
	CHECK(result.failed.empty());
	CHECK_EQ(calls, 2);
	const fs::path folder = dir.path / "Bloodborne (CUSA00207)";
	CHECK(fs::exists(folder / "Bloodborne [CUSA00207] [Game] [v01.00].pkg"));
	CHECK(fs::exists(folder / "Bloodborne [CUSA00207] [Update] [v01.09].pkg"));
	// The folders the update left behind, empty, are gone; the folder
	// organised stays.
	CHECK(!fs::exists(dir.path / "old"));
	CHECK(fs::exists(dir.path));

	// Organised already: nothing changes the second time.
	const std::vector<OrganizeStep> again = planOrganize(dir.path.u8string(), options);
	for(const OrganizeStep &step : again)
		CHECK(!step.changes());
}

// A package cut in parts "<base>_0.pkg", "<base>_1.pkg"… of `size` bytes, in `folder`.
std::vector<fs::path> cut(const fs::path &folder, const std::string &base, const std::vector<uint8_t> &pkg, size_t size)
{
	std::vector<fs::path> files;
	for(size_t at = 0; at < pkg.size(); at += size)
	{
		files.push_back(folder / (base + "_" + std::to_string(files.size()) + ".pkg"));
		write(files.back(), std::vector<uint8_t>(pkg.begin() + static_cast<std::ptrdiff_t>(at),
			pkg.begin() + static_cast<std::ptrdiff_t>(std::min(pkg.size(), at + size))));
	}
	return files;
}

ORBISLINK_TEST(what_was_deleted_is_left_alone)
{
	TempFolder dir("organize-bin");
	for(const char *bin : { "$RECYCLE.BIN", "$Recycle.Bin", "System Volume Information", "#recycle", ".Trash-1000" })
		write(dir.path / bin / "files" / "gone.pkg", package("UP0001-CUSA00001_00-HOMEBREWAPP00001", "Homebrew", "gd", "01.00"));
#ifndef _WIN32 // there a dot hides nothing
	write(dir.path / ".hidden" / "gone.pkg", package("UP0001-CUSA00001_00-HOMEBREWAPP00001", "Homebrew", "gd", "01.00"));
#endif
	CHECK(planOrganize(dir.path.u8string(), {}).empty());
}

ORBISLINK_TEST(a_game_in_parts_is_one_entry_and_still_joins)
{
	TempFolder dir("organize-parts");
	const std::vector<uint8_t> pkg = package("UP0001-CUSA00001_00-HOMEBREWAPP00001", "Homebrew", "gd", "01.00");
	const std::vector<fs::path> files = cut(dir.path / "in", "hb", pkg, pkg.size() / 3 + 1);
	CHECK_EQ(files.size(), size_t(3));
	// Another game's part already has one of the names: none of these takes it, nor shares its name.
	write(dir.path / "Homebrew (CUSA00001)" / "Homebrew [CUSA00001] [Game] [v01.00]_7.pkg", { 'x' });
	OrganizeOptions options;
	options.folderPerGame = true;
	const std::vector<OrganizeStep> plan = planOrganize(dir.path.u8string(), options);
	CHECK_EQ(plan.size(), size_t(1));
	CHECK(fs::u8path(plan[0].from) == files[0]);
	CHECK_EQ(plan[0].parts.size(), size_t(3));
	CHECK(plan[0].problem.empty());
	const OrganizeResult result = applyOrganize(dir.path.u8string(), plan);
	CHECK_EQ(result.moved, 1);
	CHECK(result.failed.empty());
	CHECK(!fs::exists(dir.path / "in"));
	const PkgPartSet set = planPkgParts(plan[0].to);
	CHECK(set.ok);
	CHECK_EQ(set.parts.size(), size_t(3));
	CHECK_EQ(set.base, std::string("Homebrew [CUSA00001] [Game] [v01.00] (2)"));
	for(const OrganizeStep &step : planOrganize(dir.path.u8string(), options))
		CHECK(!step.changes());
}

ORBISLINK_TEST(ps5_parts_keep_their_container_last)
{
	TempFolder dir("organize-parts-ps5");
	PkgOptions ps5;
	ps5.contentId = "UP0000-PPSA00001_00-HOMEBREWAPP00001";
	ps5.sfoEntries = { { "CONTENT_ID", ps5.contentId }, { "TITLE", "Example PS5 Game" }, { "TITLE_ID", "PPSA00001" } };
	const std::vector<uint8_t> pkg = buildPs5Pkg(ps5, false);
	write(dir.path / "five_0.pkg", { pkg.begin(), pkg.begin() + 0x800 });
	write(dir.path / "five_1.pkg", { pkg.begin() + 0x800, pkg.begin() + 0x1000 });
	write(dir.path / "five_sc.pkg", { pkg.begin() + 0x1000, pkg.end() });
	OrganizeOptions options;
	options.pattern = "{CONTENT_ID}";
	const std::vector<OrganizeStep> plan = planOrganize(dir.path.u8string(), options);
	CHECK_EQ(plan.size(), size_t(1));
	CHECK_EQ(applyOrganize(dir.path.u8string(), plan).moved, 1);
	CHECK(fs::exists(dir.path / (ps5.contentId + "_sc.pkg")));
	CHECK(planPkgParts((dir.path / (ps5.contentId + "_0.pkg")).u8string()).ok);
}

ORBISLINK_TEST(parts_that_do_not_join_stay_and_it_is_said)
{
	TempFolder dir("organize-parts-missing");
	const std::vector<uint8_t> pkg = package("UP0001-CUSA00001_00-HOMEBREWAPP00001", "Homebrew", "gd", "01.00");
	const std::vector<fs::path> files = cut(dir.path, "hb", pkg, pkg.size() / 3 + 1);
	fs::remove(files[1]);
	// The container of a PS5 package reads as a package by itself: without the rest it stays too.
	write(dir.path / "five_sc.pkg", pkg);
	// Two whole packages that only look like parts are two entries.
	write(dir.path / "two" / "a_0.pkg", package("UP0001-CUSA00002_00-HOMEBREWAPP00002", "Second", "gd", "01.00"));
	write(dir.path / "two" / "a_1.pkg", package("UP0001-CUSA00003_00-HOMEBREWAPP00003", "Third", "gd", "01.00"));
	const std::vector<OrganizeStep> plan = planOrganize(dir.path.u8string(), OrganizeOptions());
	CHECK_EQ(plan.size(), size_t(4));
	const OrganizeStep *kept = stepFor(plan, files[0]), *alone = stepFor(plan, dir.path / "five_sc.pkg");
	CHECK(kept && alone);
	CHECK(!kept->changes());
	CHECK(kept->problem.find("hb_1.pkg") != std::string::npos);
	CHECK(!alone->changes());
	CHECK(alone->problem.find("five_0.pkg") != std::string::npos);
	CHECK_EQ(applyOrganize(dir.path.u8string(), plan).moved, 2);
	CHECK(fs::exists(files[0]));
	CHECK(fs::exists(files[2]));
	CHECK(fs::exists(dir.path / "two" / "Third [CUSA00003] [Game] [v01.00].pkg"));
}

ORBISLINK_TEST(parts_move_all_or_none)
{
	TempFolder dir("organize-parts-none");
	const std::vector<uint8_t> pkg = package("UP0001-CUSA00001_00-HOMEBREWAPP00001", "Homebrew", "gd", "01.00");
	const std::vector<fs::path> files = cut(dir.path, "hb", pkg, pkg.size() / 3 + 1);
	const std::vector<OrganizeStep> plan = planOrganize(dir.path.u8string(), OrganizeOptions());
	fs::remove(files[2]); // gone since the plan was shown
	const OrganizeResult result = applyOrganize(dir.path.u8string(), plan);
	CHECK_EQ(result.moved, 0);
	CHECK_EQ(result.failed.size(), size_t(1));
	CHECK(fs::exists(files[0]));
	CHECK(fs::exists(files[1]));
	CHECK(!fs::exists(fs::u8path(plan[0].to)));
}

#ifdef __linux__
// Stands before the system's own: no file gets a name with one of these in it.
static std::vector<std::string> refusedRenames;
extern "C" int rename(const char *from, const char *to) noexcept
{
	for(const std::string &name : refusedRenames)
		if(std::string(to).find(name) != std::string::npos)
		{
			errno = EACCES;
			return -1;
		}
	return renameat(AT_FDCWD, from, AT_FDCWD, to);
}

ORBISLINK_TEST(parts_that_cannot_all_move_go_back_or_it_is_said)
{
	TempFolder dir("organize-parts-stuck");
	const std::vector<uint8_t> pkg = package("UP0001-CUSA00001_00-HOMEBREWAPP00001", "Homebrew", "gd", "01.00");
	const std::vector<fs::path> files = cut(dir.path, "hb", pkg, pkg.size() / 3 + 1);
	const std::vector<OrganizeStep> plan = planOrganize(dir.path.u8string(), OrganizeOptions());
	refusedRenames = { "[v01.00]_2.pkg" };
	OrganizeResult result = applyOrganize(dir.path.u8string(), plan);
	refusedRenames.clear();
	CHECK_EQ(result.moved, 0);
	CHECK_EQ(result.failed.size(), size_t(1));
	for(const fs::path &file : files)
		CHECK(fs::exists(file));
	// Nor can the second go back.
	refusedRenames = { "[v01.00]_2.pkg", "hb_1.pkg" };
	result = applyOrganize(dir.path.u8string(), plan);
	refusedRenames.clear();
	CHECK_EQ(result.moved, 0);
	CHECK_EQ(result.failed.size(), size_t(1));
	CHECK(fs::exists(files[0]));
	CHECK(!fs::exists(files[1]));
	CHECK(result.failed[0].find("Homebrew [CUSA00001] [Game] [v01.00]_1.pkg: The package now has two names. These parts kept "
		"the new one; give them the old one back to join it. What failed: hb_2.pkg: ") == 0);
}
#endif

ORBISLINK_TEST(a_part_that_comes_after_the_plan_stops_the_move)
{
	TempFolder dir("organize-parts-late");
	PkgOptions ps5;
	ps5.contentId = "UP0000-PPSA00001_00-HOMEBREWAPP00001";
	ps5.sfoEntries = { { "CONTENT_ID", ps5.contentId }, { "TITLE", "Example PS5 Game" }, { "TITLE_ID", "PPSA00001" } };
	const std::vector<uint8_t> five = buildPs5Pkg(ps5, false);
	write(dir.path / "five_0.pkg", { five.begin(), five.begin() + 0x800 });
	write(dir.path / "five_1.pkg", { five.begin() + 0x800, five.end() });
	const std::vector<uint8_t> four = package("UP0001-CUSA00001_00-HOMEBREWAPP00001", "Homebrew", "gd", "01.00");
	cut(dir.path, "hb", four, four.size() / 3 + 1);
	const std::vector<OrganizeStep> plan = planOrganize(dir.path.u8string(), OrganizeOptions());
	CHECK_EQ(plan.size(), size_t(2));
	write(dir.path / "five_2.pkg", { 'x' });
	write(dir.path / "hb_3.pkg", { 'x' });
	const OrganizeResult result = applyOrganize(dir.path.u8string(), plan);
	CHECK_EQ(result.moved, 0);
	CHECK_EQ(result.failed.size(), size_t(2));
	CHECK_EQ(result.failed[0], std::string("five_0.pkg: The parts of the package changed since the list was made."));
	CHECK(result.failed[1].find("hb_0.pkg: The parts are bigger than the package") == 0);
	for(const char *name : { "five_0.pkg", "five_1.pkg", "five_2.pkg", "hb_0.pkg", "hb_1.pkg", "hb_2.pkg", "hb_3.pkg" })
		CHECK(fs::exists(dir.path / name));
}

// A game's folder in another case is the same folder on many disks; a link makes it so on the others.
ORBISLINK_TEST(a_folder_by_another_name_changes_nothing)
{
	TempFolder dir("organize-same");
	OrganizeOptions options;
	options.folderPerGame = true;
	const std::string name = " [Game] [v01.00]";
	const std::vector<uint8_t> first = package("UP0001-CUSA00001_00-HOMEBREWAPP00001", "Homebrew", "gd", "01.00");
	cut(dir.path / "homebrew (CUSA00001)", "Homebrew [CUSA00001]" + name, first, first.size() / 3 + 1);
	write(dir.path / "second (CUSA00002)" / ("Second [CUSA00002]" + name + ".pkg"),
		package("UP0001-CUSA00002_00-HOMEBREWAPP00002", "Second", "gd", "01.00"));
	for(const char *game : { "omebrew (CUSA00001)", "econd (CUSA00002)" })
	{
		const std::string initial = game[0] == 'o' ? "h" : "s", capital = game[0] == 'o' ? "H" : "S";
		if(!fs::exists(dir.path / (capital + game)))
			fs::create_directory_symlink(initial + game, dir.path / (capital + game));
	}
	const std::vector<OrganizeStep> plan = planOrganize(dir.path.u8string(), options);
	CHECK_EQ(plan.size(), size_t(2));
	for(const OrganizeStep &step : plan)
		CHECK_EQ(step.to, step.from);
}

// On a disk that tells upper from lower case these are two files: the one is never renamed over the other.
ORBISLINK_TEST(a_name_that_differs_only_in_case_is_taken)
{
	TempFolder dir("organize-case");
	write(dir.path / "HOMEBREW [CUSA00001] [Game] [v01.00].pkg", package("UP0001-CUSA00001_00-HOMEBREWAPP00001", "Homebrew", "gd", "01.00"));
	write(dir.path / "Homebrew [CUSA00001] [Game] [v01.00].pkg", package("UP0001-CUSA00001_00-HOMEBREWAPP00002", "Homebrew", "gd", "01.00"));
	const auto count = [&dir]() { return std::distance(fs::directory_iterator(dir.path), fs::directory_iterator()); };
	const auto before = count();
	applyOrganize(dir.path.u8string(), planOrganize(dir.path.u8string(), OrganizeOptions()));
	CHECK_EQ(count(), before);
}

TEST_MAIN()
