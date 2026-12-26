// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What a PS1 or PS2 game gets of its emulator's settings: the known ones, the
// 16:9 patch and the user's own lines. Every disc and patch here is made up.
#include "orbislink/fpkg/classic_known_games.h"
#include "orbislink/fpkg/classic_settings.h"
#include "test_support.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

using namespace orbislink::fpkg;
using namespace orbislink_test;

namespace {

namespace fs = std::filesystem;

const std::vector<std::string> kJakConfig = {"--path-vmc=\"/tmp/vmc\"", "#--path-patches=\"/app0/patches\"",
	"# a note", "--host-display-mode=full", "--gs-uprender=2x2", "--rom=\"PS20220WD20050620.crack\"",
	"--max-disc-num=1"};

DiscInfo ps2(const std::string &serial)
{
	DiscInfo d;
	d.platform = "ps2";
	d.serial = serial;
	return d;
}

EmulatorInfo emulators()
{
	EmulatorInfo e;
	e.ps2Dirs = {{"Jak v2", "x/Jak v2"}, {"Rogue v1", "x/Rogue v1"}};
	e.ps2Dir = "x/Jak v2";
	return e;
}

struct Applied
{
	bool ok = false;
	std::vector<std::string> config = kJakConfig;
	PkgRequest request;
	std::string error;
	int count(const std::string &line) const { return int(std::count(config.begin(), config.end(), line)); }
	std::string script() const
	{
		return request.files.empty() ? std::string()
									 : std::string(request.files[0].data.begin(), request.files[0].data.end());
	}
};

Applied apply(const DiscInfo &disc, const ClassicOptions &options = {}, const EmulatorInfo &emus = emulators())
{
	Applied a;
	a.ok = disc.platform == "ps2" ? applyPs2Settings(disc, emus, options, &a.config, &a.request, &a.error)
								  : applyPs1Settings(disc, options, &a.config, &a.error);
	return a;
}

std::vector<std::string> split(const std::string &text, char separator)
{
	std::vector<std::string> out;
	std::istringstream in(text);
	for(std::string s; std::getline(in, s, separator);)
		out.push_back(s);
	return out;
}

using Files = std::vector<std::pair<std::string, std::string>>;

void put32(std::string &image, size_t at, uint32_t value)
{
	for(int i = 0; i < 4; ++i)
		image[at + i] = static_cast<char>(value >> (8 * i));
}

// An ISO 9660 image with these files in its root folder.
std::string makeIso(const Files &files)
{
	std::string folder;
	uint32_t lba = 20;
	for(const auto &f : files)
	{
		std::string record(33, '\0');
		put32(record, 2, lba);
		put32(record, 10, static_cast<uint32_t>(f.second.size()));
		record[32] = static_cast<char>(f.first.size());
		record += f.first;
		record.resize((record.size() + 1) & ~size_t(1));
		record[0] = static_cast<char>(record.size());
		if(folder.size() % 2048 + record.size() > 2048)
			folder.resize((folder.size() / 2048 + 1) * 2048);
		folder += record;
		lba += static_cast<uint32_t>((f.second.size() + 2047) / 2048);
	}
	std::string iso(size_t(lba) * 2048, '\0');
	iso.replace(16 * 2048, 6, std::string("\1CD001", 6));
	put32(iso, 16 * 2048 + 156 + 2, 18);
	put32(iso, 16 * 2048 + 156 + 10, 2 * 2048);
	iso.replace(18 * 2048, folder.size(), folder);
	size_t at = 20 * 2048;
	for(const auto &f : files)
	{
		iso.replace(at, f.second.size(), f.second);
		at += (f.second.size() + 2047) / 2048 * 2048;
	}
	return iso;
}

void save(const fs::path &path, const std::string &data)
{
	fs::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << data;
}

// A disc, and a folder of patches with one for it.
struct Widescreen
{
	fs::path dir = fs::temp_directory_path() / "orbislink-test-widescreen";
	EmulatorInfo emus = emulators();
	DiscInfo disc = ps2("SLUS-20946");
	// 0x464C457F ("\177ELF") ^ 0x12345678; the last bytes fill no word.
	std::string program = "\177ELF\x78\x56\x34\x12zzz";
	std::string patch = "apiRequest(1.0)\n" + std::string(3000, '-') + "\n";
	Widescreen()
	{
		fs::remove_all(dir);
		emus.configsDir = (dir / "ps2-configs").u8string();
		disc.path = (dir / "game.iso").u8string();
		saveDisc(program);
		Files patches;
		for(int i = 0; i < 60; ++i) // past the folder's first sector
			patches.emplace_back("000000" + std::to_string(10 + i) + ".LUA;1", "x");
		patches.emplace_back("54781307.LUA;1", patch);
		savePatches(makeIso(patches));
	}
	~Widescreen() { fs::remove_all(dir); }
	void saveDisc(const std::string &elf)
	{
		save(dir / "game.iso", makeIso({{"SYSTEM.CNF;1", "BOOT2"}, {"SLUS_209.46;1", elf}}));
	}
	void savePatches(const std::string &iso) { save(dir / "ps2-configs/widescreen.dat", iso); }
	std::string patches() const
	{
		std::ifstream in(dir / "ps2-configs/widescreen.dat", std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
};

} // namespace

ORBISLINK_TEST(a_game_without_settings_keeps_the_emulators_config)
{
	const Applied a = apply(ps2("SLUS-20946"));
	CHECK(a.ok);
	CHECK(a.config == kJakConfig);
	CHECK(a.request.files.empty());
	CHECK(!hasKnownSettings("SLUS-20946"));
	// Nothing less than a whole serial is one.
	for(const char *serial : {"", "S", "SLUS-2106", "SLUS21067"})
	{
		CHECK(!hasKnownSettings(serial));
		CHECK(apply(ps2(serial)).config == kJakConfig);
	}
}

ORBISLINK_TEST(the_digimon_games_get_their_settings)
{
	std::vector<std::string> expected = kJakConfig;
	expected.insert(expected.begin(), "--fpu-no-clamping=1");
	for(const char *serial : {"SLUS-21067", "SLES-52631", "SLPS-25383", "SLKA-25254"})
	{
		CHECK(hasKnownSettings(serial));
		CHECK(apply(ps2(serial)).config == expected);
	}
	expected[0] = "--vu1=jit-sync";
	CHECK(apply(ps2("SLUS-20836")).config == expected);
	CHECK(apply(ps2("SLES-53405")).config == expected);
	CHECK(!hasKnownSettings("SLPS-25453")); // no report on this one
}

ORBISLINK_TEST(the_known_settings_can_be_turned_off)
{
	ClassicOptions options;
	options.knownSettings = false;
	CHECK(apply(ps2("SLES-52631"), options).config == kJakConfig);
	// One with a script.
	const Applied a = apply(ps2("SCUS-97399"), options);
	CHECK(a.config == kJakConfig);
	CHECK(a.request.files.empty());
	CHECK(!apply(ps2("SCUS-97399")).request.files.empty());
}

ORBISLINK_TEST(the_known_games_are_sound)
{
	std::set<std::string> serials;
	for(const KnownGame &game : kKnownSettings)
	{
		for(const std::string &serial : split(game.serials, ' '))
		{
			CHECK(serials.insert(serial).second);
			CHECK_EQ(normaliseSerial(serial), serial);
			const Applied a = apply(ps2(serial));
			CHECK(a.ok);
			for(const std::string &line : split(game.text, '\n'))
				CHECK_EQ(a.count(line), 1);
			// They pass what is asked of the user's lines, and change nothing twice.
			ClassicOptions again;
			again.configLines = split(game.text, '\n');
			const Applied b = apply(ps2(serial), again);
			CHECK_EQ(b.error, std::string());
			CHECK(b.config == a.config);
		}
	}
	CHECK(serials.size() > 150);
	for(const char *own : {"SLUS-21067", "SLES-52631", "SLPS-25383", "SLKA-25254", "SLUS-20836", "SLES-53405"})
		CHECK(!serials.count(own));
	serials.clear();
	for(const KnownGame &game : kKnownScripts)
	{
		CHECK(std::string(game.text).find("apiRequest(") != std::string::npos);
		for(const std::string &serial : split(game.serials, ' '))
			CHECK(serials.insert(serial).second);
	}
	CHECK(serials.size() > 30);
}

ORBISLINK_TEST(a_setting_takes_the_place_of_the_emulators_own)
{
	const DiscInfo disc = ps2("SLUS-21386"); // --gs-uprender=none and two address ranges
	Applied a = apply(disc);
	CHECK_EQ(a.count("--gs-uprender=none"), 1);
	CHECK_EQ(a.count("--gs-uprender=2x2"), 0);
	CHECK_EQ(a.count("--fpu-accurate-range=0x27FFFC,0x27FFFF"), 1);
	CHECK_EQ(a.count("--fpu-accurate-range=0x2921F4,0x2921F8"), 1);
	CHECK_EQ(a.count("# a note"), 1);
	CHECK(std::find(a.config.begin(), a.config.end(), "--gs-uprender=none")
		> std::find(a.config.begin(), a.config.end(), "# a note"));
	// The user's lines are the last word.
	ClassicOptions options;
	options.displayMode = "4:3";
	options.configLines = {"  --gs-uprender =\xC2\xA0" "1x1  # softer", "", // copied from a web page
		"# mine", "--fpu-accurate-range=0x1,0x2\r", "--host-osd=1"};
	a = apply(disc, options);
	CHECK(a.ok);
	CHECK_EQ(a.count("--gs-uprender=1x1"), 1);
	CHECK_EQ(a.count("--gs-uprender=none"), 0);
	CHECK_EQ(a.count("--fpu-accurate-range=0x27FFFC,0x27FFFF"), 1);
	CHECK_EQ(a.count("--fpu-accurate-range=0x1,0x2"), 1);
	CHECK_EQ(a.count("--host-display-mode=4:3"), 1);
	CHECK_EQ(a.count("--host-display-mode=full"), 0);
	CHECK_EQ(a.config.back(), std::string("--host-osd=1"));
}

ORBISLINK_TEST(lines_that_would_break_the_package_are_refused)
{
	for(const char *line : {"--rom=\"x\"", "--ROM=x", "--image=x", "--image0=\"data/a.bin\"", "--ps2-title-id=SLUS-1",
			"--path-vmc=\"/tmp\"", " --path-patches = x", "--max-disc-num=2"})
	{
		ClassicOptions options;
		options.configLines = {line};
		for(DiscInfo disc : {ps2("SLUS-20946"), DiscInfo()})
		{
			const Applied a = apply(disc, options);
			CHECK(!a.ok);
			CHECK(a.error.find("Remove its line: --") != std::string::npos);
		}
	}
	for(const char *line : {"gs-uprender=2x2", "-x", "--", "---x=1", "--a=1 --b=2", "--a=1--b=2", "--a=", "--a b=1",
			"--a=1\n--rom=x", "--a=\"1\" --rom=\"x\"", "--a=\"x\n\"", "--a=\"", "hello"})
	{
		ClassicOptions options;
		options.configLines = {line};
		const Applied a = apply(ps2("SLUS-20946"), options);
		CHECK(!a.ok);
		CHECK(a.error.find("This is not one: ") != std::string::npos);
	}
	// A long one is quoted by its start, whole characters only.
	std::string longLine = "x";
	while(longLine.size() < 3000)
		longLine += "é";
	ClassicOptions options;
	options.configLines = {longLine};
	const std::string error = apply(ps2("SLUS-20946"), options).error;
	CHECK_EQ(error.substr(error.find(": ") + 2), longLine.substr(0, 59) + "…");
}

ORBISLINK_TEST(a_game_that_needs_a_script_gets_it)
{
	const Applied a = apply(ps2("SLUS-20851"));
	CHECK_EQ(a.request.files.size(), size_t(1));
	CHECK_EQ(a.request.files[0].targetPath, std::string("patches/SLUS-20851_config.lua"));
	CHECK_EQ(a.script().find("apiRequest(0.1)"), size_t(0));
	// The line the emulator ships as a comment is switched on where it is.
	CHECK_EQ(a.count("--path-patches=\"/app0/patches\""), 1);
	CHECK_EQ(a.count("#--path-patches=\"/app0/patches\""), 0);
	CHECK(hasKnownSettings("SLUS-20773")); // a script and nothing else
	// Not with an emulator that may not know what the script asks for.
	ClassicOptions rogue;
	rogue.emulator = "Rogue v1";
	CHECK_EQ(apply(ps2("SLES-55280")).request.files.size(), size_t(1));
	CHECK(apply(ps2("SLES-55280"), rogue).request.files.empty());
	CHECK_EQ(apply(ps2("SLUS-20851"), rogue).request.files.size(), size_t(1));
	// Settings tried with "Jak v2" only stay with it.
	CHECK_EQ(apply(ps2("SLES-51481")).count("--vu1-no-clamping=0"), 1);
	CHECK(apply(ps2("SLES-51481"), rogue).config == kJakConfig);
}

ORBISLINK_TEST(the_emulator_is_the_users_then_the_games_then_the_default)
{
	EmulatorInfo emus = emulators();
	emus.ps2Dir = "x/Rogue v1"; // so that the game's own shows
	ClassicOptions options;
	CHECK_EQ(ps2EmulatorFor(ps2("SLUS-20946"), emus, options), std::string("x/Rogue v1"));
	CHECK_EQ(ps2EmulatorFor(ps2("SLES-51481"), emus, options), std::string("x/Jak v2"));
	options.emulator = "Rogue v1";
	CHECK_EQ(ps2EmulatorFor(ps2("SLES-51481"), emus, options), std::string("x/Rogue v1"));
	options.emulator = "gone";
	CHECK_EQ(ps2EmulatorFor(ps2("SLUS-20946"), emus, options), std::string("x/Rogue v1"));
	CHECK_EQ(ps2EmulatorFor(ps2("SLES-51481"), EmulatorInfo(), options), std::string());
}

ORBISLINK_TEST(widescreen_patches_are_found_by_the_programs_crc)
{
	Widescreen w;
	CHECK(hasWidescreenPatch(w.disc, w.emus));
	ClassicOptions options;
	CHECK(apply(w.disc, options, w.emus).request.files.empty()); // not asked for
	options.widescreen = true;
	const Applied a = apply(w.disc, options, w.emus);
	CHECK_EQ(a.request.files.size(), size_t(1));
	CHECK_EQ(a.request.files[0].targetPath, std::string("patches/SLUS-20946_config.lua"));
	CHECK(a.script() == w.patch);
	CHECK_EQ(a.count("--path-patches=\"/app0/patches\""), 1);

	// The same disc as a raw CD image.
	std::ifstream in(w.dir / "game.iso", std::ios::binary);
	const std::string iso((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	std::string raw;
	for(size_t at = 0; at < iso.size(); at += 2048)
		raw += std::string(24, 'h') + iso.substr(at, 2048) + std::string(280, 't');
	DiscInfo cd = w.disc;
	save(w.dir / "game.bin", raw);
	cd.path = (w.dir / "game.bin").u8string();
	cd.sectorSize = 2352;
	cd.dataOffset = 24;
	CHECK(hasWidescreenPatch(cd, w.emus));

	// Another program, another serial, no patches: none, and the config as it was.
	w.saveDisc("\177ELF\x79\x56\x34\x12zzz");
	CHECK(!hasWidescreenPatch(w.disc, w.emus));
	CHECK(apply(w.disc, options, w.emus).config == kJakConfig);
	w.saveDisc(w.program);
	DiscInfo other = w.disc;
	other.serial = "SLUS-20947";
	CHECK(!hasWidescreenPatch(other, w.emus));
	CHECK(!hasWidescreenPatch(w.disc, EmulatorInfo()));
}

ORBISLINK_TEST(a_damaged_patch_file_has_no_patch)
{
	Widescreen w;
	const std::string good = w.patches();
	const size_t root = 16 * 2048 + 156, record = 18 * 2048;
	auto broken = [&](size_t at, uint32_t value) {
		std::string iso = good;
		put32(iso, at, value);
		w.savePatches(iso);
		return !hasWidescreenPatch(w.disc, w.emus);
	};
	CHECK(broken(root + 2, 0xFFFFFFFF)); // the folder far past the end
	CHECK(broken(16 * 2048, 0));
	broken(record, 0xFFFFFFFF); // a record as long as one can be: nothing is read outside the sector
	const size_t entry = good.find("54781307.LUA") - 33;
	CHECK(broken(entry + 2, 0xFFFFFFFF));  // the script far past the end
	CHECK(broken(entry + 10, 0xFFFFFFFF)); // and too long
	CHECK(broken(entry + 10, 900000));     // longer than the image
	CHECK(broken(entry + 10, 0));
	// A folder said to be 4 GB still ends.
	broken(root + 10, 0xFFFFFFFF);
	for(size_t size : {size_t(0), size_t(100), size_t(16 * 2048 + 200), size_t(19 * 2048 + 5), good.size() - 2048})
	{
		w.savePatches(good.substr(0, size));
		CHECK(!hasWidescreenPatch(w.disc, w.emus));
	}
	std::string noise(300000, '\0');
	uint32_t x = 7;
	for(char &c : noise)
		c = static_cast<char>((x = x * 1664525u + 1013904223u) >> 24);
	noise.replace(16 * 2048, 6, std::string("\1CD001", 6));
	put32(noise, root + 2, 18);
	w.savePatches(noise);
	CHECK(!hasWidescreenPatch(w.disc, w.emus));
	save(w.dir / "game.iso", noise);
	CHECK(!hasWidescreenPatch(w.disc, w.emus));
}

ORBISLINK_TEST(a_ps1_pad_is_a_stick_or_analog_never_both)
{
	DiscInfo disc;
	disc.platform = "ps1";
	ClassicOptions options;
	CHECK(apply(disc, options).config == kJakConfig);
	options.pad = "stick";
	CHECK_EQ(apply(disc, options).count("--sim-analog-pad=0x2020"), 1);
	CHECK_EQ(apply(disc, options).config.size(), kJakConfig.size() + 1);
	options.configLines = {"--ctlanalog=true"};
	CHECK_EQ(apply(disc, options).count("--sim-analog-pad=0x2020"), 0);
	CHECK_EQ(apply(disc, options).count("--ctlanalog=true"), 1);
	options.configLines.clear();
	options.pad = "analog";
	CHECK_EQ(apply(disc, options).count("--ctlanalog=on"), 1);
	CHECK_EQ(apply(disc, options).config.size(), kJakConfig.size() + 1);
}

TEST_MAIN()
