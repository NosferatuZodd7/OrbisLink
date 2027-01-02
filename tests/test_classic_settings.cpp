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
	std::vector<std::string> leftOut, notes;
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
	a.ok = disc.platform == "ps2" ? applyPs2Settings(disc, emus, options, &a.config, &a.request, &a.error, &a.leftOut, &a.notes)
								  : applyPs1Settings(disc, options, &a.config, &a.request, &a.error, &a.leftOut);
	return a;
}

// Whether the emulator files, or `pnach`, have a 16:9 patch for the disc.
bool hasWidescreenPatch(const DiscInfo &disc, const EmulatorInfo &emus, const std::string &pnach = {})
{
	const std::vector<GamePatch> patches = discPatches(disc, emus, pnach);
	return !patches.empty() && patches[0].kind == GamePatch::Kind::Widescreen;
}

// A script as widescreen.dat has them, with these lines.
std::string wideScript(const std::string &lines)
{
	return "apiRequest(1.0)\nlocal eeObj = getEEObject()\nlocal emuObj = getEmuObject()\n\n-- a note\n"
		"local widescreen = function()\n" + lines + "end\n\nemuObj.AddVsyncHook(widescreen)\n";
}

// What goes before the patches in the one script the app writes.
const std::string kBefore = "apiRequest(0.1)\nlocal eeObj = getEEObject()\nlocal emuObj = getEmuObject()\n"
	"local function w8(a,v) if eeObj.ReadMem8(a)~=v then eeObj.WriteMem8(a,v) end end\n"
	"local function w16(a,v) if eeObj.ReadMem16(a)~=v then eeObj.WriteMem16(a,v) end end\n"
	"local function w32(a,v) if eeObj.ReadMem32(a)~=v then eeObj.WriteMem32(a,v) end end\n";

std::string everyFrame(const std::string &lines)
{
	return "emuObj.AddVsyncHook(function()\n" + lines + "end)\n";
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
	std::string patch = wideScript(std::string(3000, '-') + "\neeObj.WriteMem32(0x00123450,0x3C013F40) \n");
	const std::string written = kBefore + "do\n" + everyFrame("w32(0x123450,0x3C013F40)\n") + "\nend\n";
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
	// It is said, but nobody asked for it: the package is what the settings say.
	CHECK_EQ(apply(ps2("SLES-55280"), rogue).notes.size(), size_t(1));
	CHECK(apply(ps2("SLES-55280"), rogue).leftOut.empty());
	CHECK_EQ(apply(ps2("SLUS-20851"), rogue).request.files.size(), size_t(1));
	CHECK(apply(ps2("SLUS-20851"), rogue).notes.empty());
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
	CHECK_EQ(patchFileName(w.disc), std::string("SLUS-20946_54781307.pnach"));
	CHECK_EQ(patchFileName(ps2("SLUS-20946")), std::string()); // no such file
	ClassicOptions options;
	CHECK(apply(w.disc, options, w.emus).request.files.empty()); // not asked for
	options.widescreen = true;
	const Applied a = apply(w.disc, options, w.emus);
	CHECK_EQ(a.request.files.size(), size_t(1));
	CHECK_EQ(a.request.files[0].targetPath, std::string("patches/SLUS-20946_config.lua"));
	CHECK_EQ(a.script(), w.written);
	CHECK(a.leftOut.empty());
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
	CHECK_EQ(apply(w.disc, options, w.emus).leftOut.size(), size_t(1)); // and it is said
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

// Many scripts of widescreen.dat do not load or write the wrong thing: one
// that is not wholly as they are made is not used.
ORBISLINK_TEST(a_widescreen_script_is_written_again_or_not_used)
{
	GamePatch patch;
	const auto reads = [&patch](const std::string &lines) { return readWidescreenScript(wideScript(lines), 1, &patch); };
	CHECK(reads("eeObj.WriteMem32(0x00123450,0x3C013F40)\r\n\t eeObj.WriteMem32( 0x1FFFFFC , 0x0 )\n"));
	CHECK_EQ(patch.script, everyFrame("w32(0x123450,0x3C013F40)\nw32(0x1FFFFFC,0x0)\n"));
	CHECK_EQ(patch.api, 1);
	CHECK_EQ(patch.bytes.size(), size_t(8));
	CHECK(readWidescreenScript("\xEF\xBB\xBF" + wideScript("eeObj.WriteMem32(0x100000,0x1)\n"), 1, &patch));
	const std::string good = "eeObj.WriteMem32(0x100000,0x1)\n";
	for(const char *bad : {"803f023c 00088244 (1st)", "eeObj.WriteMem32(0x0017F1EC,short,3FE3", "/In-Game Menu",
			"eeObj.WriteMem32(0x001996a0`,0x3c043f40)", "eeObj.WriteMem32(0x100010,0x1) s", "eeObj.WriteMem32(0x100010,)",
			"eeObj.WriteMem32(100010,0x1)", "eeObj.WriteMem32(0x100010)", "eeObj.WriteMem32(",
			"eeObj.WriteMem32(0x100010,0x123456789)", "os.exit()",
			"eeObj.WriteMem32(0x100002,0x1)",  // between two words
			"eeObj.WriteMem32(0x10400,0x1)",   // the kernel's memory
			"eeObj.WriteMem32(0x2000000,0x1)", // past the end
			"eeObj.WriteMem32(0x100000,0x2)"}) // two values for one place
		CHECK(!reads(good + bad + "\n"));
	CHECK(!reads("")); // nothing is changed
	for(const uint32_t crc : {0x2E93D897u, 0x812C5A96u})
		CHECK(!readWidescreenScript(wideScript(good), crc, &patch)); // known to be converted wrongly
	CHECK_EQ(patch.script, everyFrame("w32(0x100000,0x1)\n")); // the last good one
}

ORBISLINK_TEST(a_group_whose_name_cannot_be_kept_is_not_offered)
{
	const auto offered = [](const std::string &name) {
		return readPnach("[" + name + "]\npatch=1,EE,00100000,word,1\n[Remove Blur]\npatch=1,EE,00100000,word,2\n").size() == 2;
	};
	CHECK(offered("60 FPS \xC3\xA9"));
	CHECK(!offered("60 FPS \xE9")); // chosen, it would be looked for by another name
	CHECK(offered("60 FPS " + std::string(93, 'x')));
	CHECK(!offered("60 FPS " + std::string(94, 'x')));
}

ORBISLINK_TEST(a_pnach_is_translated_as_pcsx2_reads_it)
{
	const auto script = [](const std::string &lines) {
		const std::vector<GamePatch> p = readPnach("gametitle=Any\n[Remove Blur]\n" + lines);
		return p.empty() ? std::string() : p[0].script;
	};
	CHECK_EQ(script("patch=1,EE,00123450,word,3C013F40 // a note\r\n patch = 1 , EE , 20123454 , short , 12345678\n"
				 "patch=1,EE,A0123457,byte,FF\n"),
		everyFrame("w32(0x123450,0x3C013F40)\nw16(0x123454,0x5678)\nw8(0x123457,0xFF)\n"));
	// Codes say their size themselves.
	CHECK_EQ(script("patch=1,EE,00123451,extended,000001FF\npatch=1,EE,10123452,extended,0001BEEF\n"
				 "patch=1,EE,20123454,extended,24050219\n"),
		everyFrame("w8(0x123451,0xFF)\nw16(0x123452,0xBEEF)\nw32(0x123454,0x24050219)\n"));
	// A condition skips the codes after it, never a plain line.
	CHECK_EQ(script("patch=1,EE,E0020064,extended,00200000\npatch=1,EE,20123454,extended,1\n"
				 "patch=1,EE,00123460,word,2\npatch=1,EE,20123458,extended,3\n"),
		everyFrame("local s=0\nif s>0 then s=s-1 else if not ((eeObj.ReadMem16(0x200000)==100)) then s=2 end end\n"
			"if s>0 then s=s-1 else w32(0x123454,0x1) end\nw32(0x123460,0x2)\nif s>0 then s=s-1 else w32(0x123458,0x3) end\n"));
	CHECK_EQ(script("patch=1,EE,D0200001,extended,01510080\npatch=1,EE,00200002,extended,1\n"),
		everyFrame("local s=0\nif s>0 then s=s-1 else if not ((eeObj.ReadMem8(0x200001)&128)~=0) then s=1 end end\n"
			"if s>0 then s=s-1 else w8(0x200002,0x1) end\n"));
	// Once at the start, every frame, or both.
	CHECK_EQ(script("patch=1,EE,100000,word,1\npatch=2,EE,100004,word,2\npatch=3,EE,100008,word,3\npatch=0,EE,10000C,word,4\n"),
		"emuObj.AddEntryPointHook(function()\nw32(0x10000C,0x4)\nw32(0x100004,0x2)\nw32(0x100008,0x3)\nend)\n"
			+ everyFrame("w32(0x100000,0x1)\nw32(0x100004,0x2)\n"));
	// What has no counterpart, or is not a patch, costs the whole group.
	const std::string good = "patch=1,EE,00100000,word,1\n";
	CHECK(!script(good).empty());
	for(const char *bad : {"patch=1,IOP,00100010,word,1", "patch=4,EE,00100010,word,1", "patch=1,EE,00100010,double,1",
			"patch=1,EE,00100010,beshort,1", "patch=1,EE,00100010,bytes,0102", "patch=1,EE,00100010,word,123456789",
			"patch=1,EE,00100010,word,", "patch=1,EE,00100010,word", "patch=1,EE,00100010,word,1,2", "patch=1,EE,-100010,word,1",
			"patch=1,EE,00100010,word,0x1", "patch=1,EE,00100010,word,1)os.exit()", "patch=1,EE,60100010,extended,1",
			"patch=1,EE,30100010,extended,1", "patch=1,EE,E0020064,extended,70200000", "patch=1,EE,E2020064,extended,00200000",
			"patch=1,EE,E0020064,extended,00000100", "patch=1,EE,00100011,short,1", "patch=1,EE,00100012,word,1",
			"patch=1,EE,00010400,word,1", "patch=1,EE,02000000,word,1", "patch=1,EE,70001000,word,1", "dpatch=1,1,1,0,0", "hello"})
		CHECK_EQ(script(good + bad + "\n"), std::string());
}

ORBISLINK_TEST(only_the_groups_that_can_help_are_offered)
{
	const std::string frame = "patch=1,EE,00100000,word,1\n", once = "patch=0,EE,00100000,word,1\n";
	const std::vector<GamePatch> found = readPnach("\xEF\xBB\xBF" "gametitle=Any\n" + frame // outside any group
		+ "[Widescreen 16:10]\n" + frame + "[Widescreen 16:9]\ngsaspectratio=16:9\n" + once
		+ "[50 FPS]\nauthor=One, Two\ndescription=May need EE Overclock to be stable.\n" + frame
		+ "[60 FPS]\n" + once // not every frame
		+ "[NTSC Mode]\n" + once + "[No-Interlacing]\ngsinterlacemode=1\n" + frame + "[60 fps & No Interlacing]\n" + frame
		+ "[480p Mode]\n" + frame + "[Remove Bloom]\n" + frame + "[Remove Bloom]\n" + frame + "[Remove Blackbars]\n" + frame
		+ "[Infinite Health]\n" + frame + "[Remove Blur]\n"); // with nothing in it
	std::string names;
	for(const GamePatch &p : found)
		names += p.name + "|";
	CHECK_EQ(names, std::string("Widescreen 16:9|50 FPS|NTSC Mode|480p Mode|Remove Bloom|Remove Blackbars|"));
	CHECK_EQ(found[1].authors, std::string("One, Two"));
	CHECK_EQ(found[1].about, std::string("May need EE Overclock to be stable."));
	CHECK(readPnach("").empty());
	CHECK(readPnach("[60 FPS").empty());
	// PCSX2 passes over a name that is not closed, and what follows is still the group before: it is not known whole.
	for(const char *open : {"[60 FPS", "[60 FPS] x", "["})
		CHECK(readPnach("[Remove Blur]\n" + frame + open + "\n" + frame).empty());
	// The picture PCSX2 is told to make of it: only a 480p one is whole without that.
	const std::string turned = "]\ngsinterlacemode=1\n" + frame;
	CHECK(readPnach("[60 FPS" + turned).empty());
	CHECK_EQ(readPnach("[480p Mode" + turned).size(), size_t(1));
	CHECK(readPnach("[60 FPS]\n" + frame + std::string(kMaxPnach, '/')).empty());
}

ORBISLINK_TEST(only_a_file_of_the_collection_is_taken_for_one)
{
	for(const char *file : {"gametitle=Any\n\n[60 FPS]\npatch=1,EE,00100000,word,1\n", "\xEF\xBB\xBF\r\n [Widescreen 16:9] // a note\r\n",
			"// gametitle=Any\n\n// [Widescreen 16:9]\n// Disabled: it stops the game.\n"}) // some are only notes
		CHECK(isPnach(file));
	for(const char *other : {"", "\n", "<!DOCTYPE html>\n<script>var a = [1]</script>\n", "{\"message\": [\"busy\"]}", "gametitle=Any\n",
			"[1, 2", "Sign in to this network = [here]\n"})
		CHECK(!isPnach(other));
}

ORBISLINK_TEST(several_patches_go_into_one_script)
{
	Widescreen w;
	const std::string pnach = "[Widescreen 16:9]\npatch=1,EE,00100000,word,1\n"
		"[60 FPS]\npatch=1,EE,00100004,word,2\n[480p Mode]\npatch=1,EE,00100002,short,7\n"
		"[Remove Blur]\npatch=1,EE,00100001,byte,0\n";
	ClassicOptions options;
	options.pnach = pnach;
	CHECK(apply(w.disc, options, w.emus).request.files.empty()); // all of them are the user's to choose
	// PCSX2's 16:9 goes before the emulator files'.
	options.widescreen = true;
	options.patches = {"60 FPS"};
	Applied a = apply(w.disc, options, w.emus);
	CHECK_EQ(a.script(), kBefore + "do\n" + everyFrame("w32(0x100000,0x1)\n") + "\nend\ndo\n"
		+ everyFrame("w32(0x100004,0x2)\n") + "\nend\n");
	CHECK(a.leftOut.empty());
	CHECK_EQ(clashOf(discPatches(w.disc, w.emus, pnach), options), std::string());
	// One byte changed to two values is too many; to the same one is not.
	options.patches = {"480p Mode", "Remove Blur", "60 FPS"};
	a = apply(w.disc, options, w.emus);
	CHECK_EQ(a.leftOut.size(), size_t(1));
	CHECK(a.leftOut[0].find(": 480p Mode") != std::string::npos);
	CHECK(a.script().find("0x7") == std::string::npos);
	CHECK(a.script().find("w8(0x100001,0x0)") != std::string::npos);
	CHECK(clashOf(discPatches(w.disc, w.emus, pnach), options).find(": Widescreen 16:9, 480p Mode") != std::string::npos);
	// The file could not be had: said, and the 16:9 of the emulator files stands in.
	options.pnach.clear();
	a = apply(w.disc, options, w.emus);
	CHECK_EQ(a.script(), w.written);
	CHECK_EQ(a.leftOut.size(), size_t(3));
	// A script of the user's in the emulator's folder stays.
	options.pnach = pnach;
	options.patches = {"60 FPS"};
	a = Applied();
	a.request.files.emplace_back();
	a.request.files[0].targetPath = "patches/SLUS-20946_config.lua";
	CHECK(applyPs2Settings(w.disc, w.emus, options, &a.config, &a.request, &a.error, &a.leftOut, &a.notes));
	CHECK_EQ(a.request.files.size(), size_t(1));
	CHECK_EQ(a.leftOut.size(), size_t(2));
}

ORBISLINK_TEST(a_games_own_script_comes_with_the_patches_and_before_them)
{
	Widescreen w;
	// The same disc under the serial of a game with a script of its own.
	w.disc.serial = "SLUS-20851";
	save(w.dir / "game.iso", makeIso({{"SLUS_208.51;1", w.program}}));
	const KnownGame *known = std::find_if(std::begin(kKnownScripts), std::end(kKnownScripts),
		[](const KnownGame &g) { return std::string(g.serials).find("SLUS-20851") != std::string::npos; });
	const GamePatch own = ownScript(known->text);
	CHECK_EQ(own.api, 1);
	CHECK(!own.bytes.empty());
	CHECK(own.script.find("apiRequest(0.1)") == std::string::npos);
	ClassicOptions options;
	CHECK_EQ(apply(w.disc, options, w.emus).script(), std::string(known->text)); // alone, as it is
	options.widescreen = true;
	Applied a = apply(w.disc, options, w.emus);
	CHECK(a.leftOut.empty());
	CHECK_EQ(a.script(), kBefore + "do\n" + own.script + "\nend\ndo\n" + everyFrame("w32(0x123450,0x3C013F40)\n") + "\nend\n");
	// A patch over what it changes is left out.
	char line[64];
	std::snprintf(line, sizeof line, "[60 FPS]\npatch=1,EE,%08X,byte,0\n", static_cast<unsigned>(own.bytes.begin()->first));
	options.pnach = line;
	options.patches = {"60 FPS"};
	options.widescreen = false;
	a = apply(w.disc, options, w.emus);
	CHECK_EQ(a.script(), std::string(known->text));
	CHECK_EQ(a.leftOut.size(), size_t(1));
	// Where it hooks the game's code is its own too.
	GamePatch over;
	over.bytes[0x439DCB] = 0;
	CHECK(patchesClash(ownScript("apiRequest(2.2)\neeObj.AddHook(0x439dc8, 0x008e150180, f)\n"), over));
	// The newest interface any part asks for.
	GamePatch newest = ownScript("apiRequest(2.0) -- x\nemu()\n");
	CHECK_EQ(newest.api, 20);
	CHECK_EQ(joinPatches({&own, &newest}).find("apiRequest(2.0)\n"), size_t(0));
	// Two games turn on a 16:9 of their own.
	w.disc.serial = "SCUS-97399";
	save(w.dir / "game.iso", makeIso({{"SCUS_973.99;1", w.program}}));
	CHECK(!hasWidescreenPatch(w.disc, w.emus));
	CHECK(!hasWidescreenPatch(w.disc, w.emus, "[Widescreen 16:9]\npatch=1,EE,00100000,word,1\n"));
}

ORBISLINK_TEST(a_ps1_game_gets_its_key_its_speed_and_its_script)
{
	DiscInfo disc;
	disc.platform = "ps1";
	disc.titleId = "SLES00001";
	disc.libcrypt = 0x00FF;
	disc.video = "PAL";
	ClassicOptions options;
	CHECK_EQ(apply(disc, options).count("--libcrypt=00FF"), 1);
	CHECK_EQ(apply(disc, options).config.size(), kJakConfig.size() + 1);
	// The discs of a game: one key for all, also when only a later one has it.
	disc.moreDiscs.resize(2);
	disc.moreDiscs[1].libcrypt = 0x00FF;
	CHECK(!keysDiffer(disc));
	CHECK_EQ(apply(disc, options).count("--libcrypt=00FF"), 1);
	CHECK(apply(disc, options).request.files.empty());
	disc.libcrypt = 0;
	CHECK_EQ(apply(disc, options).count("--libcrypt=00FF"), 1);
	// A key each: the first in the config, and a script for the others.
	disc.libcrypt = 0x00FF;
	disc.moreDiscs[1].libcrypt = 0x0FF0;
	CHECK(keysDiffer(disc));
	Applied keys = apply(disc, options);
	CHECK_EQ(keys.count("--libcrypt=00FF"), 1);
	CHECK(keys.leftOut.empty());
	CHECK_EQ(keys.request.files.at(0).targetPath, std::string("scripts/orbislink-libcrypt.lua"));
	CHECK_EQ(keys.script(), std::string("if not (EM_GetDiscId and EM_SetSettingCli and EM_AddVsyncHook) then return end\nlocal keys = {[1]=\"00FF\", [3]=\"0FF0\"}\nlocal last\n"
		"EM_AddVsyncHook(function()\n\tlocal disc = EM_GetDiscId()\n\tif disc == last then return end\n\tlast = disc\n"
		"\tif keys[disc] then EM_SetSettingCli(\"--libcrypt=\" .. keys[disc]) end\nend)\n"));
	// One the user wrote is for every disc.
	CHECK(!hasOwnKey(options.configLines));
	options.configLines = {" --libcrypt=F0F0 # mine"};
	CHECK(hasOwnKey(options.configLines));
	keys = apply(disc, options);
	CHECK_EQ(keys.count("--libcrypt=F0F0"), 1);
	CHECK_EQ(keys.count("--libcrypt=00FF"), 0);
	CHECK(keys.request.files.empty());
	options.configLines.clear();
	disc.moreDiscs.clear();
	disc.libcrypt = 0;

	options.sixtyHertz = options.skipLogos = true;
	CHECK_EQ(apply(disc, options).count("--gpu-scanout-fps-override=60"), 1);
	CHECK_EQ(apply(disc, options).count("--bios-hide-sce-osd=1"), 1);
	options.configLines = {"--gpu-scanout-fps-override=ntsc"};
	CHECK_EQ(apply(disc, options).count("--gpu-scanout-fps-override=60"), 0);
	options.configLines.clear();
	disc.video = "NTSC";
	CHECK_EQ(apply(disc, options).count("--gpu-scanout-fps-override=60"), 0);

	const fs::path script = fs::temp_directory_path() / "orbislink-test-script.lua";
	options = {};
	options.script = script.u8string();
	save(script, "\xEF\xBB\xBFprint(1)\n");
	Applied a = apply(disc, options);
	CHECK_EQ(a.request.files.at(0).targetPath, std::string("scripts/SLES00001.lua"));
	CHECK_EQ(a.script(), std::string("print(1)\n"));
	CHECK(a.leftOut.empty());
	for(const std::string &bad : {std::string(), std::string("a\0b", 3), std::string((1u << 20) + 1, '-')})
	{
		save(script, bad);
		a = apply(disc, options);
		CHECK(a.ok && a.request.files.empty());
		CHECK_EQ(a.leftOut.size(), size_t(1));
	}
	fs::remove(script);
	CHECK_EQ(apply(disc, options).leftOut.size(), size_t(1));
}

ORBISLINK_TEST(lines_the_ps1_emulator_does_not_know_or_stops_at_are_told)
{
	DiscInfo disc;
	disc.platform = "ps1";
	ClassicOptions options;
	for(const char *line : {"--ps1-title-id=SLES-00001", "--ps1-title-id", "--region=EU", "--region=SCEEE"})
	{
		options.configLines = {line};
		CHECK(!apply(disc, options).ok);
	}
	for(const char *line : {"--region=\"EU\"", "--ps1-title-id=\"SLES001\"", "--libcrypt", "--libcrypt=0", "--libcrypt=FFFF",
			"--libcrypt=8EE", "--libcrypt=18EE2", "--libcrypt=8EEZ", "--libcrypt=\"\""})
	{
		options.configLines = {line};
		CHECK(!apply(disc, options).ok);
	}
	options.configLines = {"--ps1-title-id=SLES00001", "--region=SCEE"};
	CHECK(apply(disc, options).ok);
	options.configLines = {"--ps1-title-id=\"SLES00001\"", "--region=\"SCEE\"", "--libcrypt=0x8ee2"};
	CHECK(apply(disc, options).ok);
	options.configLines = {"--libcrypt=\"FF\""};
	CHECK(apply(disc, options).ok);

	const fs::path dir = fs::temp_directory_path() / "orbislink-test-ps1hd";
	const std::vector<std::string> lines = {"# --note", "--scale=6", "--cdrom-max=1 # mine", "", "--uprender-scale=2"};
	save(dir / "eboot.bin", std::string("x\0--image\0--scale\0--cdrom-max-seek\0", 35));
	CHECK(unknownOptions(dir.u8string(), lines) == (std::vector<std::string>{"--cdrom-max", "--uprender-scale"}));
	save(dir / "eboot.bin", "not to be read");
	CHECK(unknownOptions(dir.u8string(), lines).empty());
	fs::remove_all(dir);
	CHECK(unknownOptions(dir.u8string(), lines).empty());
}

TEST_MAIN()
