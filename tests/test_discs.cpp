// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Disc images as people have them: one file per track, cue sheets of every
// sort, sets of several discs. All made here, none from a real disc.
#include "orbislink/fpkg/classic_converter.h"
#include "orbislink/fpkg/classics_assets.h"
#include "orbislink/fpkg/cue_sheet.h"
#include "orbislink/fpkg/disc_scanner.h"
#include "orbislink/fpkg/libcrypt.h"
#include "orbislink/fpkg/param_sfo.h"
#include "disc_image.h"
#include "test_support.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#ifndef _WIN32
#include <sys/stat.h>
#endif

using namespace orbislink::fpkg;
using namespace orbislink_test;

namespace {

namespace fs = std::filesystem;

const char *kPs2Cnf = "BOOT2 = cdrom0:\\SLUS_209.46;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n";

struct Folder
{
	explicit Folder(const char *name) : path(fs::temp_directory_path() / fs::u8path(std::string("orbislink-test-") + name))
	{
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~Folder()
	{
		std::error_code ec;
		fs::remove_all(path, ec);
	}
	std::string file(const std::string &name, const Bytes &data) const
	{
		const fs::path p = path / fs::u8path(name);
		fs::create_directories(p.parent_path());
		std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char *>(data.data()),
			static_cast<std::streamsize>(data.size()));
		return p.u8string();
	}
	std::string text(const std::string &name, const std::string &t) const { return file(name, Bytes(t.begin(), t.end())); }
	fs::path path;
};

Bytes readFile(const std::string &path)
{
	std::ifstream in(fs::u8path(path), std::ios::binary);
	return Bytes(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The same disc, saying it has `sectors`.
Bytes saying(uint32_t sectors, uint32_t sectorSize = 2352, uint32_t dataOffset = 24)
{
	Bytes out = disc("BOOT = cdrom:\\SCES_014.20;1\r\n", sectorSize, dataOffset);
	std::memcpy(out.data() + 16 * sectorSize + dataOffset + 80, &sectors, 4);
	return out;
}

void append(Bytes &to, const Bytes &more)
{
	to.insert(to.end(), more.begin(), more.end());
}

std::string msf(size_t sectors)
{
	char t[32];
	std::snprintf(t, sizeof t, "%02d:%02d:%02d", int(sectors / 4500), int(sectors / 75 % 60), int(sectors % 75));
	return t;
}

// The emulator files after the download, stand-ins for the real ones.
EmulatorInfo emulators(const Folder &folder)
{
	ParamSfo sfo;
	sfo.setString("TITLE", "Something", 128);
	folder.file("emus/emus/Jak v2/eboot.bin", noise(1000, 5));
	folder.file("emus/emus/Jak v2/ps2-emu-compiler.self", noise(1000, 6));
	folder.file("emus/emus/Jak v2/sce_sys/param.sfo", sfo.serialize());
	folder.text("emus/emus/Jak v2/config-emu-ps4.txt", "--host-audio=1\n--max-disc-num=1\n");
	folder.file("emus/emus/ps1hd/eboot.bin", noise(1000, 7));
	return findEmulators((folder.path / "emus").u8string());
}

struct Prepared
{
	bool ok = false;
	PkgRequest request;
	ClassicResult result;
	std::string error;
	const PkgSource *source(const std::string &target) const
	{
		for(const PkgSource &s : request.files)
			if(s.targetPath == target)
				return &s;
		return nullptr;
	}
	std::string text(const std::string &target) const
	{
		const PkgSource *s = source(target);
		return s ? std::string(s->data.begin(), s->data.end()) : "(no " + target + ")";
	}
};

Prepared prepare(const DiscInfo &disc, const EmulatorInfo &emus, const std::string &title = {})
{
	Prepared p;
	ClassicOptions options;
	options.title = title;
	options.now = 1577836800;
	p.ok = prepareClassic(disc, emus, options, &p.request, &p.result, &p.error);
	return p;
}

Bytes package(const DiscInfo &disc, const EmulatorInfo &emus, const Folder &folder)
{
	ClassicOptions options;
	options.title = "Game";
	options.now = 1577836800;
	options.outputDir = (folder.path / "out").u8string();
	ClassicResult result;
	std::string error;
	CHECK(convertClassic(disc, emus, options, {}, &result, &error));
	CHECK_EQ(error, std::string());
	return readFile(result.pkgPath);
}

// What a list of parts reads as, from its first byte to its last.
Bytes readParts(const std::vector<DiscPart> &parts)
{
	Bytes out;
	for(const DiscPart &part : parts)
	{
		const Bytes file = part.path.empty() ? Bytes(static_cast<size_t>(part.size), 0) : readFile(part.path);
		const auto from = file.begin() + static_cast<std::ptrdiff_t>(part.offset);
		out.insert(out.end(), from, from + static_cast<std::ptrdiff_t>(part.size));
	}
	return out;
}

const char *kPlainCue = "FILE \"disc1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n";

} // namespace

ORBISLINK_TEST(a_disc_in_the_recycle_bin_is_not_found)
{
	const Folder folder("bin");
	for(const char *bin : { "$Recycle.Bin", ".Trash-1000", "#recycle", "System Volume Information" })
	{
		fs::create_directories(folder.path / bin / "files");
		folder.file(std::string(bin) + "/files/Gone.bin", disc(kPs1Cnf));
	}
	CHECK(scanFolder(folder.path.u8string()).empty());
	folder.file("Here.bin", disc(kPs1Cnf));
	CHECK_EQ(scanFolder(folder.path.u8string()).size(), size_t(1));
}

#ifndef _WIN32
// A pipe is opened only when somebody writes to it: the reading of the folder would never end.
ORBISLINK_TEST(a_pipe_called_as_a_cue_sheet_is_not_opened)
{
	Folder folder("pipe");
	const std::vector<uint8_t> image = orbislink_test::disc(kPs2Cnf);
	std::ofstream(folder.path / "x.bin", std::ios::binary).write(reinterpret_cast<const char *>(image.data()), static_cast<std::streamsize>(image.size()));
	CHECK_EQ(mkfifo((folder.path / "x.cue").c_str(), 0600), 0);
	CHECK_EQ(inspectDisc((folder.path / "x.bin").u8string()).platform, std::string("ps2"));
}
#endif

ORBISLINK_TEST(reads_cue_sheets_however_they_are_written)
{
	const std::string body = "  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n";
	std::string utf16 = "\xFF\xFE";
	for(char c : "FILE \"Game.bin\" BINARY\n" + body)
		utf16 += std::string(1, c) + '\0';
	const std::string sheets[] = {
		"FILE \"Game.bin\" BINARY\n" + body,
		"\xEF\xBB\xBF" "FILE \"Game.bin\" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n",
		"FILE \"Game.bin\" BINARY\r  TRACK 01 MODE2/2352\r    INDEX 01 00:00:00\r",
		"file\t\"Game.bin\"\tbinary\n\ttrack\t01\tmode2/2352\n\t\tindex\t01\t00:00:00\n",
		"REM made by hand\nFILE Game.bin BINARY\n" + body,
		"FILE \"C:\\Rips\\Game.bin\" BINARY\n" + body,
		"FILE \".\\Game.bin\" BINARY\n" + body,
		"FILE \"/home/someone/GAME.BIN\" BINARY\n" + body,
		utf16,
		"FILE \"Game.bin\" BINARY\n", // names its image and no more
	};
	const Folder folder("cues");
	const std::string bin = folder.file("Game.bin", disc(kPs1Cnf));
	const EmulatorInfo emus = emulators(folder);
	for(const std::string &sheet : sheets)
	{
		// Not called like its .bin, so only the name in it can find it.
		const DiscInfo info = inspectDisc(folder.text("Sheet.cue", sheet));
		CHECK_EQ(info.problem, std::string());
		CHECK(fs::equivalent(fs::u8path(info.path), fs::u8path(bin)));
		CHECK(info.parts.empty());
		CHECK_EQ(prepare(info, emus).text("data/disc1.cue"), std::string(kPlainCue));
		CHECK_EQ(scanFolder(folder.path.u8string()).size(), size_t(1));
	}

	// A name in Windows-1252, and one with spaces and no quotes.
	const std::string accents = folder.file(u8"Astérix a €.bin", disc(kPs1Cnf));
	CHECK_EQ(inspectDisc(folder.text("Sheet.cue", "FILE \"Ast\xE9rix a \x80.bin\" BINARY\n" + body)).path, accents);
	CHECK_EQ(inspectDisc(folder.text("Sheet.cue", u8"FILE Astérix a €.bin BINARY\n" + body)).path, accents);

	// All the names, without the folders written before them.
	const std::vector<std::string> names = cueFileNames("FILE \"..\\..\\a b.bin\" BINARY\nFILE /x/c.bin BINARY\n"
		"FILE \"..\" BINARY\nFILE \"D:D:d.bin\" BINARY\n");
	CHECK_EQ(names.size(), size_t(3));
	CHECK_EQ(names[0] + "|" + names[1] + "|" + names[2], std::string("a b.bin|c.bin|d.bin"));
	CHECK_EQ(cueImageName("FILE \"..\\..\\a b.bin\" BINARY\n"), std::string("a b.bin"));
	CHECK_EQ(cueImageName("no cue at all"), std::string());
}

ORBISLINK_TEST(tracks_in_files_of_their_own_join_into_the_same_image)
{
	const Folder folder("join");
	std::mt19937 random(7);
	const auto upTo = [&](int most) { return static_cast<size_t>(1 + static_cast<int>(random() % static_cast<uint32_t>(most))); };
	for(int set = 0; set < 60; ++set)
	{
		// 0: a file per track, its pregap in it; 1: the pregap at the end of
		// the file before; 2: PREGAP lines, in no file; 3: one file for all.
		const int style = set % 4;
		const int count = static_cast<int>(upTo(6));
		std::vector<Bytes> files;
		std::string sheet;
		const auto open = [&]() {
			files.emplace_back();
			sheet += "FILE \"t" + std::to_string(files.size()) + ".bin\" BINARY\n";
		};
		const auto here = [&]() { return msf(files.back().size() / 2352); };
		Bytes whole;
		std::vector<std::pair<size_t, size_t>> starts; // where INDEX 00 and 01 must be
		for(int t = 1; t <= count; ++t)
		{
			const bool first = t == 1;
			const Bytes body = first ? disc(kPs1Cnf) : noise(upTo(12) * 2352, static_cast<uint32_t>(set * 10 + t));
			Bytes gap = first ? Bytes() : noise(upTo(9) * 2352, static_cast<uint32_t>(set * 10 + t + 5000));
			if(style == 2)
				std::fill(gap.begin(), gap.end(), uint8_t(0));
			starts.emplace_back(whole.size() / 2352, (whole.size() + gap.size()) / 2352);
			append(whole, gap);
			append(whole, body);
			if(first || style == 0 || style == 2)
				open();
			sheet += "  TRACK 0" + std::to_string(t) + (first ? " MODE2/2352\n" : " AUDIO\n");
			if(!first && style == 2)
				sheet += "    PREGAP " + msf(gap.size() / 2352) + "\n";
			else if(!first)
			{
				sheet += "    INDEX 00 " + here() + "\n";
				append(files.back(), gap);
				if(style == 1)
					open();
			}
			sheet += "    INDEX 01 " + here() + "\n";
			append(files.back(), body);
		}
		for(size_t f = 0; f < files.size(); ++f)
			folder.file("t" + std::to_string(f + 1) + ".bin", files[f]);
		const DiscInfo info = inspectDisc(folder.text("set.cue", sheet));
		CHECK_EQ(info.problem, std::string());
		CHECK(info.parts.empty() ? readFile(info.path) == whole : readParts(info.parts) == whole);
		CHECK_EQ(info.parts.empty(), files.size() == 1);
		CHECK_EQ(info.size, uint64_t(whole.size()));
		CHECK_EQ(info.tracks.size(), size_t(count));
		for(size_t t = 0; t < info.tracks.size(); ++t)
		{
			CHECK_EQ(info.tracks[t].index.size(), size_t(t == 0 ? 1 : 2));
			CHECK_EQ(size_t(info.tracks[t].index.front().at), starts[t].first);
			CHECK_EQ(size_t(info.tracks[t].index.back().at), starts[t].second);
			CHECK_EQ(info.tracks[t].index.back().number, 1);
		}
		// The sheet written reads back as the same tracks.
		CueSheet again;
		std::string error;
		CHECK(parseCue(writeCue(info.tracks, "x.bin"), &again, &error));
		CHECK_EQ(again.tracks.size(), size_t(count));
		CHECK_EQ(size_t(again.tracks.back().index.back().at), starts.back().second);
	}
}

ORBISLINK_TEST(a_disc_in_tracks_gives_the_package_of_its_single_bin)
{
	const Folder folder("tracks");
	const EmulatorInfo emus = emulators(folder);
	const Bytes data = disc(kPs1Cnf), gap(150 * 2352, 0), two = noise(77 * 2352, 2), three = noise(301 * 2352, 3);
	folder.file("set/Game (Track 1).bin", data);
	folder.file("set/Game (Track 2).bin", two);
	folder.file("set/Game (Track 3).bin", three);
	folder.text("set/Game.cue", "FILE \"Game (Track 1).bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"FILE \"Game (Track 2).bin\" BINARY\n  TRACK 02 AUDIO\n    PREGAP 00:02:00\n    INDEX 01 00:00:00\n"
		"FILE \"Game (Track 3).bin\" BINARY\n  TRACK 03 AUDIO\n    INDEX 00 00:00:00\n    INDEX 01 00:02:00\n");
	Bytes whole = data;
	for(const Bytes *b : {&gap, &two, &three})
		append(whole, *b);
	folder.file("one/Game.bin", whole);
	folder.text("one/Game.cue", "FILE \"Game.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"  TRACK 02 AUDIO\n    INDEX 00 00:00:20\n    INDEX 01 00:02:20\n"
		"  TRACK 03 AUDIO\n    INDEX 00 00:03:22\n    INDEX 01 00:05:22\n");
	const auto set = scanFolder((folder.path / "set").u8string());
	const auto one = scanFolder((folder.path / "one").u8string());
	CHECK_EQ(set.size(), size_t(1));
	CHECK_EQ(one.size(), size_t(1));
	const Prepared p = prepare(set[0], emus);
	CHECK(p.ok);
	CHECK_EQ(p.source("data/disc1.bin")->parts.size(), size_t(4));
	CHECK_EQ(p.text("data/disc1.cue"), prepare(one[0], emus).text("data/disc1.cue"));
	const Bytes a = package(set[0], emus, folder), b = package(one[0], emus, folder);
	CHECK(a == b);

	// A track that is there no more stops it before any work.
	fs::remove(folder.path / "set/Game (Track 3).bin");
	std::string error;
	ClassicOptions options;
	options.outputDir = (folder.path / "out").u8string();
	CHECK(!convertClassic(set[0], emus, options, {}, nullptr, &error));
	CHECK(error.find("Game (Track 3).bin") != std::string::npos);
}

// Parts of any size, across the blocks of 64 KB the packer reads and with
// the subchannel taken out of what they make together.
ORBISLINK_TEST(parts_read_as_the_file_they_make)
{
	const Folder folder("parts");
	ParamSfo sfo;
	sfo.setString("TITLE", "Something", 128);
	std::mt19937 random(11);
	for(int round = 0; round < 6; ++round)
	{
		Bytes whole;
		PkgSource split;
		split.targetPath = "data/disc1.bin";
		const std::string path = folder.file("pieces.bin", noise(200000, 100u + static_cast<uint32_t>(round)));
		const Bytes pieces = readFile(path);
		while(whole.size() < 600000)
		{
			const size_t size = random() % 5 == 0 ? random() % 3 : random() % 90000;
			const size_t offset = random() % (pieces.size() - size);
			const bool silence = random() % 4 == 0;
			split.parts.push_back({silence ? std::string() : path, silence ? 0 : offset, size});
			const auto from = pieces.begin() + static_cast<std::ptrdiff_t>(offset);
			append(whole, silence ? Bytes(size, 0) : Bytes(from, from + static_cast<std::ptrdiff_t>(size)));
		}
		PkgSource plain;
		plain.targetPath = split.targetPath;
		if(round % 2)
		{
			split.rawSectorSize = 2448;
			split.rawDataSize = 2352;
			for(size_t s = 0; s < whole.size() / 2448; ++s)
				append(plain.data, Bytes(whole.begin() + static_cast<std::ptrdiff_t>(s * 2448),
					whole.begin() + static_cast<std::ptrdiff_t>(s * 2448 + 2352)));
		}
		else
			plain.data = whole;
		Bytes made[2];
		for(int i = 0; i < 2; ++i)
		{
			PkgRequest request;
			request.contentId = "UP9000-SCES01420_00-SCES01420PS1FPKG";
			request.creationDate = "20200101";
			PkgSource param;
			param.targetPath = "sce_sys/param.sfo";
			param.data = sfo.serialize();
			request.files = {param, i == 0 ? split : plain};
			std::string error;
			CHECK(buildFakePkg(request, (folder.path / "p.pkg").u8string(), {}, &error));
			CHECK_EQ(error, std::string());
			made[i] = readFile((folder.path / "p.pkg").u8string());
		}
		CHECK(made[0] == made[1]);
	}
}

ORBISLINK_TEST(the_toc_is_the_one_cue2toc_makes)
{
	// Both compared with what cue2toc.py writes for the same cue sheets.
	const std::vector<DiscTrack> tracks = {{1, "MODE2/2352", {{1, 0}}}, {2, "AUDIO", {{0, 40}, {1, 75}}},
		{3, "AUDIO", {{0, 160}, {1, 310}}}};
	const std::vector<uint8_t> toc = {
		0x41, 0, 0xA0, 0, 0, 0, 0, 0x01, 0x20, 0x00, 0x01, 0, 0xA1, 0, 0, 0, 0, 0x03, 0x00, 0x00,
		0x01, 0, 0xA2, 0, 0, 0, 0, 0x00, 0x07, 0x25, 0x41, 0, 0x01, 0, 0, 0, 0, 0x00, 0x02, 0x00,
		0x01, 0, 0x02, 0x00, 0x02, 0x40, 0, 0x00, 0x02, 0x75, 0x01, 0, 0x03, 0x00, 0x04, 0x10, 0, 0x00, 0x06, 0x10};
	CHECK(writeToc(tracks, 400) == toc);
	const Folder folder("toc");
	const DiscInfo info = inspectDisc(folder.file("Game.bin", disc(kPs1Cnf)));
	const Prepared p = prepare(info, emulators(folder));
	const std::vector<uint8_t> one = {
		0x41, 0, 0xA0, 0, 0, 0, 0, 0x01, 0x20, 0x00, 0x01, 0, 0xA1, 0, 0, 0, 0, 0x01, 0x00, 0x00,
		0x01, 0, 0xA2, 0, 0, 0, 0, 0x00, 0x02, 0x20, 0x41, 0, 0x01, 0, 0, 0, 0, 0x00, 0x02, 0x00};
	CHECK(p.source("data/disc1.toc") && p.source("data/disc1.toc")->data == one);
}

ORBISLINK_TEST(refuses_tracks_it_cannot_join)
{
	const Folder folder("refused");
	const EmulatorInfo emus = emulators(folder);
	folder.file("1.bin", disc(kPs1Cnf));
	folder.file("2.bin", noise(5 * 2352, 2));
	folder.file("cut.bin", noise(5 * 2352 + 7, 2));
	folder.file("2.mp3", noise(5 * 2352, 2));
	folder.file("2.wav", noise(5 * 2352, 2));
	const std::string first = "FILE \"1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n";
	const std::string start = "  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n";
	const std::pair<std::string, std::string> cases[] = {
		{first + "FILE \"2.mp3\" MP3\n" + start, "2.mp3: compressed sound"},
		{first + "FILE \"2.mp3\" WAVE\n" + start, "2.mp3: not sound as a CD holds it"},
		{first + "FILE \"2.wav\" WAVE\n" + start, "2.wav: not sound as a CD holds it"},
		{first + "FILE \"2.bin\" MOTOROLA\n" + start, "2.bin: its bytes are swapped"},
		{first + "FILE \"3.bin\" BINARY\n" + start, "is not beside it: 3.bin"},
		{first + "FILE \"2.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:05\n", "2.bin: a track of the cue sheet starts"},
		{first + "FILE \"cut.bin\" BINARY\n" + start + "FILE \"2.bin\" BINARY\n  TRACK 03 AUDIO\n    INDEX 01 00:00:00\n",
			"cut.bin: not made of whole CD sectors"},
		{first + "FILE \"2.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:77:00\n", "a time in it is not valid"},
		{first + "FILE \"2.bin\" BINARY\n  TRACK 04 AUDIO\n    INDEX 01 00:00:00\n", "not numbered from 1"},
		{first + "FILE \"2.bin\" BINARY\n  TRACK 02 AUDIO\n", "a track has no start"},
		{first + "FILE \"2.bin\" BINARY\n" + start + "FILE \"1.bin\" BINARY\n", "goes back to a file"},
	};
	for(const auto &c : cases)
	{
		folder.text("Game.cue", c.first);
		// Shown in the folder with its reason, and refused with it.
		const auto found = scanFolder(folder.path.u8string());
		CHECK_EQ(found.size(), size_t(1));
		CHECK_EQ(found[0].platform, std::string("ps1"));
		CHECK(found[0].problem.find(c.second) != std::string::npos);
		const Prepared p = prepare(found[0], emus);
		CHECK(!p.ok);
		CHECK_EQ(p.error, found[0].problem);
	}

	// All in one file, the same faults cost the music and no more: such games
	// always converted.
	const std::string one = "FILE \"1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n";
	for(const std::string &sheet : {
			one + "  TRACK 02 AUDIO\n    INDEX 01 50:00:00\n",
			one + "  TRACK 02 AUDIO\n    INDEX 00 00:00:00\n",
			one + "  TRACK 02 AUDIO\n",
			std::string("FILE \"1.bin\" MOTOROLA\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n")})
	{
		const DiscInfo disc = inspectDisc(folder.text("Game.cue", sheet));
		CHECK_EQ(disc.problem, std::string());
		CHECK(!disc.notice.empty());
		const Prepared p = prepare(disc, emus);
		CHECK(p.ok);
		CHECK_EQ(p.text("data/disc1.cue"), std::string(kPlainCue));
	}
	const DiscInfo noted = inspectDisc(folder.text("Game.cue",
		"FILE \"1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00 ; start\n"));
	CHECK_EQ(noted.problem + noted.notice, std::string());

	// Tracks without a cue sheet that names them are not a whole game either.
	fs::remove(folder.path / "Game.cue");
	fs::rename(folder.path / "1.bin", folder.path / "Game (Track 01).bin");
	CHECK_EQ(inspectDisc((folder.path / "Game (Track 01).bin").u8string()).problem, std::string());
	fs::rename(folder.path / "2.bin", folder.path / "Game (Track 02).bin");
	CHECK(inspectDisc((folder.path / "Game (Track 01).bin").u8string()).problem.find("other tracks") != std::string::npos);
}

// A sheet that came with a game names files of the game: never one of the PC's
// own, which would go into the package.
// How big the disc says it is, against what the file holds.
ORBISLINK_TEST(an_image_cut_short_is_said_and_packed_all_the_same)
{
	Folder folder("cut");
	const EmulatorInfo emus = emulators(folder);
	const auto cut = [&](const std::string &path) {
		const DiscInfo disc = inspectDisc(path);
		CHECK_EQ(disc.problem, std::string());
		CHECK(prepare(disc, emus).ok);
		CHECK(disc.notice.empty() || disc.notice.find("smaller than the disc says") != std::string::npos);
		return !disc.notice.empty();
	};
	// It holds 20: two seconds less than what the disc says is nothing to speak of.
	for(const auto &[sectors, said] : { std::pair<uint32_t, bool> { 0, false }, { 20, false }, { 170, false }, { 171, true }, { 330000, true } })
	{
		folder.file("one.bin", saying(sectors));
		CHECK_EQ(cut((folder.path / "one.bin").u8string()), said);
		folder.file("one.iso", saying(sectors, 2048, 0));
		CHECK_EQ(cut((folder.path / "one.iso").u8string()), said);
	}

	// With a cue sheet: the file is to blame, not the sheet that names more than it holds.
	folder.file("1.bin", saying(330000));
	CHECK(cut(folder.text("Game.cue", "FILE \"1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"  TRACK 02 AUDIO\n    INDEX 01 50:00:00\n")));
	// A track in each file: all of them together are the disc.
	folder.file("1.bin", saying(200));
	const std::string tracks = "FILE \"1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"FILE \"2.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n";
	for(const size_t sound : { 29, 30 })
	{
		folder.file("2.bin", noise(sound * 2352, 2));
		CHECK_EQ(cut(folder.text("Game.cue", tracks)), sound == 29);
	}

	// Of a game on two discs, what is said of either is said of the game.
	Folder two("cut2");
	two.file("Game (Disc 1).bin", saying(20));
	two.file("Game (Disc 2).bin", saying(330000));
	const std::vector<DiscInfo> found = scanFolder(two.path.u8string());
	CHECK_EQ(found.size(), size_t(1));
	CHECK_EQ(found[0].moreDiscs.size(), size_t(1));
	CHECK(!found[0].notice.empty());
}

ORBISLINK_TEST(a_cue_sheet_never_names_a_file_outside_its_folder)
{
	const Folder folder("outside");
	const std::string secret = folder.file("secret.txt", noise(3 * 2352, 2));
	folder.file("game/g.bin", disc(kPs1Cnf));
	folder.file("game/tracks/2.bin", noise(3 * 2352, 2));
	for(const std::string &name : {secret, std::string("../secret.txt"), std::string("..\\secret.txt"),
		std::string("tracks/../../secret.txt"), std::string("tracks\\2.bin")})
	{
		const std::string cue = folder.text("game/g.cue", "FILE \"g.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
			"FILE \"" + name + "\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n");
		const bool inside = name == "tracks\\2.bin";
		CHECK_EQ(inspectDisc(cue).problem.empty(), inside);
		CHECK_EQ(cueFilePaths(cue).size(), size_t(inside ? 2 : 1));
	}
}

ORBISLINK_TEST(wav_tracks_give_their_sound)
{
	const Folder folder("wav");
	const auto le = [](Bytes &out, uint32_t v, int bytes) {
		for(int i = 0; i < bytes; ++i)
			out.push_back(static_cast<uint8_t>(v >> (8 * i)));
	};
	const auto wav = [&](const Bytes &sound, uint32_t rate) {
		Bytes out = {'R', 'I', 'F', 'F'};
		le(out, static_cast<uint32_t>(sound.size() + 48), 4);
		append(out, {'W', 'A', 'V', 'E', 'L', 'I', 'S', 'T', 3, 0, 0, 0, 'x', 'y', 'z', 0, 'f', 'm', 't', ' ', 16, 0, 0, 0});
		le(out, 1, 2);
		le(out, 2, 2);
		le(out, rate, 4);
		le(out, rate * 4, 4);
		le(out, 4, 2);
		le(out, 16, 2);
		append(out, {'d', 'a', 't', 'a'});
		le(out, static_cast<uint32_t>(sound.size()), 4);
		append(out, sound);
		return out;
	};
	const Bytes data = disc(kPs1Cnf), sound = noise(3 * 2352 + 400, 4), last = noise(2 * 2352, 5);
	folder.file("1.bin", data);
	folder.file("2.wav", wav(sound, 44100));
	folder.file("3.wav", wav(last, 44100));
	folder.file("4.wav", wav(last, 48000));
	std::string sheet = "FILE \"1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"FILE \"2.wav\" WAVE\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n"
		"FILE \"3.wav\" WAVE\n  TRACK 03 AUDIO\n    INDEX 01 00:00:00\n";
	const DiscInfo info = inspectDisc(folder.text("Game.cue", sheet));
	CHECK_EQ(info.problem, std::string());
	Bytes whole = data;
	append(whole, sound);
	append(whole, Bytes(2352 - 400, 0)); // to the end of its sector
	append(whole, last);
	CHECK(readParts(info.parts) == whole);
	CHECK_EQ(info.tracks[2].index[0].at, uint32_t(24));
	sheet += "FILE \"4.wav\" WAVE\n  TRACK 04 AUDIO\n    INDEX 01 00:00:00\n";
	CHECK(inspectDisc(folder.text("Game.cue", sheet)).problem.find("4.wav: not sound") != std::string::npos);
}

ORBISLINK_TEST(picking_the_image_takes_its_cue_sheet)
{
	const Folder folder("pick");
	Bytes image = disc(kPs1Cnf);
	append(image, noise(10 * 2352, 2));
	const std::string bin = folder.file("Game.bin", image);
	CHECK_EQ(inspectDisc(bin).listedPath, bin);
	CHECK(inspectDisc(bin).tracks.empty());
	// A sheet for another image changes nothing.
	folder.file("Other.bin", disc(kPs1Cnf));
	folder.text("Other.cue", "FILE \"Other.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
	CHECK_EQ(inspectDisc(bin).listedPath, bin);
	const std::string cue = folder.text("A name of its own.cue", "FILE \"Game.bin\" BINARY\n  TRACK 01 MODE2/2352\n"
		"    INDEX 01 00:00:00\n  TRACK 02 AUDIO\n    INDEX 01 00:00:20\n");
	CHECK_EQ(fs::u8path(inspectDisc(bin).listedPath), fs::u8path(cue));
	CHECK_EQ(inspectDisc(bin).tracks.size(), size_t(2));
	// The same file is the same text, however it is reached.
	const std::string around = (folder.path / "nothing" / ".." / "Other.bin").u8string();
	fs::create_directories(folder.path / "nothing");
	CHECK_EQ(inspectDisc(around).path, inspectDisc((folder.path / "Other.cue").u8string()).path);

	// Every file to send with a sheet.
	CHECK(cueFilePaths(cue) == std::vector<std::string>{bin});

	// The tracks joined into one .bin called like the sheet, which still
	// names them apart: nothing says where they start, so it is refused.
	const Folder old("old-cue");
	old.file("Game.bin", image);
	old.text("Game.cue", "FILE \"Game (Track 1).bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"FILE \"Game (Track 2).bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n");
	const auto found = scanFolder(old.path.u8string());
	CHECK_EQ(found.size(), size_t(1));
	CHECK(found[0].problem.find("is not beside it: Game (Track 1).bin") != std::string::npos);
}

ORBISLINK_TEST(the_track_mode_is_what_the_disc_is)
{
	const Folder folder("modes");
	const EmulatorInfo emus = emulators(folder);
	const struct
	{
		uint32_t sectorSize, dataOffset;
		const char *mode;
	} cases[] = {{2048, 0, "MODE1/2048"}, {2352, 24, "MODE2/2352"}, {2352, 16, "MODE1/2352"}, {2336, 8, "MODE2/2336"},
		{2448, 24, "MODE2/2352"}, {2448, 16, "MODE1/2352"}};
	for(const auto &c : cases)
	{
		Bytes image = disc(kPs1Cnf, c.sectorSize, c.dataOffset);
		// 147 sectors of 2048 bytes are also 128 of 2352; one byte more is
		// not a whole number of anything.
		image.resize(147u * c.sectorSize + (c.sectorSize == 2048 ? 0 : 1));
		const DiscInfo info = inspectDisc(folder.file("Game.bin", image));
		CHECK_EQ(info.sectorSize, c.sectorSize);
		CHECK_EQ(info.dataOffset, c.dataOffset);
		const Prepared p = prepare(info, emus);
		CHECK(p.text("data/disc1.cue").find(std::string("TRACK 01 ") + c.mode + "\n") != std::string::npos);
		CHECK_EQ(p.source("data/disc1.toc")->data[29], uint8_t(0x75 - 0x03)); // 147 sectors: 00:03:72
	}
}

ORBISLINK_TEST(images_with_subchannel_are_packed_without_it)
{
	const Folder folder("subchannel");
	const EmulatorInfo emus = emulators(folder);
	const Bytes raw = noise(500 * 2352, 9);
	// The same disc three ways: raw, raw with its subchannel, and its ISO.
	Bytes plain = disc(kPs1Cnf), with;
	append(plain, raw);
	for(size_t s = 0; s < plain.size() / 2352; ++s)
	{
		const auto at = plain.begin() + static_cast<std::ptrdiff_t>(s * 2352);
		with.insert(with.end(), at, at + 2352);
		append(with, noise(96, static_cast<uint32_t>(s)));
	}
	folder.file("a/Game.bin", plain);
	folder.file("b/Game.bin", with);
	const Bytes a = package(inspectDisc((folder.path / "a/Game.bin").u8string()), emus, folder);
	CHECK(a == package(inspectDisc((folder.path / "b/Game.bin").u8string()), emus, folder));

	folder.file("c/Game.iso", disc(kPs2Cnf, 2048, 0));
	folder.file("d/Game.bin", disc(kPs2Cnf, 2448, 24));
	const Bytes c = package(inspectDisc((folder.path / "c/Game.iso").u8string()), emus, folder);
	CHECK(c == package(inspectDisc((folder.path / "d/Game.bin").u8string()), emus, folder));
}

ORBISLINK_TEST(a_ps2_cd_in_tracks_stays_its_data_track)
{
	const Folder folder("ps2-tracks");
	const EmulatorInfo emus = emulators(folder);
	const Bytes data = disc(kPs2Cnf);
	folder.file("alone/Game (Track 1).bin", data);
	folder.file("set/Game (Track 1).bin", data);
	folder.file("set/Game (Track 2).mp3", noise(5000, 1));
	folder.text("set/Game.cue", "FILE \"Game (Track 1).bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"FILE \"Game (Track 2).mp3\" MP3\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n");
	const DiscInfo set = inspectDisc((folder.path / "set/Game.cue").u8string());
	CHECK_EQ(set.problem, std::string());
	CHECK(set.parts.empty());
	CHECK_EQ(fs::u8path(set.path), folder.path / "set/Game (Track 1).bin");
	CHECK(package(set, emus, folder)
		== package(inspectDisc((folder.path / "alone/Game (Track 1).bin").u8string()), emus, folder));
}

ORBISLINK_TEST(tells_the_disc_number_in_a_name)
{
	const std::pair<const char *, int> names[] = {{"Game (Disc 1).bin", 1}, {"Game (Disc 2) (Rev 1).bin", 2},
		{"Game (CD2).bin", 2}, {"Game (CD 2).bin", 2}, {"Game (Disk 3).iso", 3}, {"Game [Disc2].iso", 2},
		{"Game (Disc B).bin", 2}, {"Game - Disc 2.bin", 2}, {"Game - Disc 2 (USA).bin", 2}, {"Game [Disc1of3].bin", 1},
		{"Game (DVD 2 of 2).iso", 2}, {"Game (DVD5).iso", 0}, {"Game [DVD9].iso", 0}, {"Game CD2.bin", 0},
		{"Game (CD Audio).bin", 0}, {"Discworld 2.bin", 0}, {"Game (Disc Bonus).bin", 0}, {"Game.bin", 0}};
	for(const auto &n : names)
	{
		int number = -1;
		titleFromFileName(n.first, &number);
		CHECK_EQ(std::string(n.first) + std::to_string(number), std::string(n.first) + std::to_string(n.second));
	}
	// A single disc's title is what it always was.
	CHECK_EQ(titleFromFileName("Game - Disc 2.iso"), std::string("Game - Disc 2"));
	CHECK_EQ(titleWithoutDisc("Final Game - Second Edition [Disc1of3]"), std::string("Final Game - Second Edition"));
	CHECK_EQ(titleWithoutDisc("Final Game"), std::string("Final Game"));

	// A name of any length (a regular expression overflowed the stack here).
	const std::string spaces(300000, ' ');
	CHECK_EQ(titleFromFileName("SLUS_209.46" + spaces + "Name.iso"), std::string("Name"));
	CHECK_EQ(titleFromFileName("Name" + spaces + "Name.iso"), std::string("Name Name"));
}

ORBISLINK_TEST(groups_the_discs_of_a_game)
{
	const auto scan = [](const std::vector<std::string> &names, const std::string &playlist = {}) {
		const Folder folder("sets");
		for(const std::string &name : names)
			folder.file(name, disc(name.find("Europe") == std::string::npos ? kPs2Cnf : "BOOT2 = cdrom0:\\SLES_209.46;1\r\nVMODE = PAL\r\n",
				2048, 0));
		if(!playlist.empty())
			folder.text("List.m3u", playlist);
		std::string out;
		for(const DiscInfo &d : scanFolder(folder.path.u8string()))
		{
			out += d.title + "=" + d.fileName;
			for(const DiscInfo &more : d.moreDiscs)
				out += "+" + more.fileName;
			out += ";";
		}
		return out;
	};
	CHECK_EQ(scan({"Game (USA) (Disc 2).iso", "Game (USA) (Disc 1).iso"}),
		std::string("Game=Game (USA) (Disc 1).iso+Game (USA) (Disc 2).iso;"));
	// Each in a folder of its own, with something else after the number, or
	// with a serial in front.
	CHECK_EQ(scan({"1/Game (Disc 1) (Leon).iso", "2/game (disc 2) (Claire).iso"}),
		std::string("Game=Game (Disc 1) (Leon).iso+game (disc 2) (Claire).iso;"));
	CHECK_EQ(scan({"SLUS_209.46.Game (CD1).iso", "SLUS_209.47.Game (CD2).iso"}),
		std::string("Game=SLUS_209.46.Game (CD1).iso+SLUS_209.47.Game (CD2).iso;"));
	// A playlist only puts in order what was found, so it may name it anywhere:
	// from another folder, or by its full path.
	{
		const Folder folder("playlists");
		const std::string red = folder.file("a/Red.iso", disc(kPs2Cnf, 2048, 0));
		const std::string blue = folder.file("b/Blue.iso", disc(kPs2Cnf, 2048, 0));
		for(const auto &list : std::vector<std::pair<std::string, std::string>>{
				{"List.m3u", "a/Red.iso\nb\\Blue.iso\n"}, {"List.m3u", red + "\n" + blue + "\n"},
				{"lists/List.m3u", "../a/Red.iso\n..\\b\\Blue.iso\n"}, {"a/List.m3u", "Red.iso\n../b/Blue.iso\n"}})
		{
			const std::string playlist = folder.text(list.first, list.second);
			const auto found = scanFolder(folder.path.u8string());
			CHECK_EQ(found.size(), size_t(1));
			CHECK_EQ(found[0].fileName, std::string("Red.iso"));
			fs::remove(fs::u8path(playlist));
		}
	}
	// Numbered titles, not one game.
	CHECK(scan({"Magazine Demo Disc 1.iso", "Magazine Demo Disc 2.iso"}).find('+') == std::string::npos);
	// Any doubt leaves them apart: a gap, a total not reached, a repeat, no
	// first disc, another region, too many.
	CHECK_EQ(scan({"Game (Disc 1).iso", "Game (Disc 3).iso"}), std::string("Game=Game (Disc 1).iso;Game=Game (Disc 3).iso;"));
	CHECK_EQ(scan({"Game (Disc 1 of 3).iso", "Game (Disc 2 of 3).iso"}),
		std::string("Game=Game (Disc 1 of 3).iso;Game=Game (Disc 2 of 3).iso;"));
	CHECK_EQ(scan({"(Disc 1) Game.iso", "(Disc 2) Other.iso"}),
		std::string("Game=(Disc 1) Game.iso;Other=(Disc 2) Other.iso;"));
	CHECK_EQ(scan({"Game CD2.iso"}), std::string("Game CD2=Game CD2.iso;"));
	CHECK_EQ(scan({"Game (Disc 1) (USA).iso", "Game (Disc 2) (Europe).iso"}),
		std::string("Game=Game (Disc 1) (USA).iso;Game=Game (Disc 2) (Europe).iso;"));
	CHECK(scan({"Game (Disc 1).iso", "Game (Disc 2).iso", "b/Game (Disc 2).iso"}).find('+') == std::string::npos);
	CHECK(scan({"Game (Disc 1).iso", "Game (Disc 2).iso", "Game (Disc 3).iso", "Game (Disc 4).iso", "Game (Disc 5).iso",
		"Game (Disc 6).iso"}).find('+') == std::string::npos);
	// A playlist says it over the names.
	CHECK_EQ(scan({"Red.iso", "Blue.iso"}, "#EXTM3U\r\nRed.iso\r\n.\\blue.ISO\r\n"), std::string("List=Red.iso+Blue.iso;"));
	CHECK_EQ(scan({"Red.iso", "Blue.iso"}, "Red.iso\nGreen.iso\n"), std::string("Blue=Blue.iso;Red=Red.iso;"));
}

ORBISLINK_TEST(packs_the_discs_of_a_game_together)
{
	const Folder folder("pack-sets");
	const EmulatorInfo emus = emulators(folder);
	folder.file("ps1/Game (Disc 1).bin", disc(kPs1Cnf));
	folder.file("ps1/Game (Disc 2).bin", disc("BOOT = cdrom:\\SCES_114.20;1\r\n"));
	folder.file("ps2/Game (Disc 1).iso", disc(kPs2Cnf, 2048, 0));
	folder.file("ps2/Game (Disc 2).bin", disc(kPs2Cnf));
	folder.file("ps2/Game (Disc 3).iso", disc(kPs2Cnf, 2048, 0));
	const auto ps1 = scanFolder((folder.path / "ps1").u8string());
	const auto ps2 = scanFolder((folder.path / "ps2").u8string());
	CHECK_EQ(ps1.size(), size_t(1));
	CHECK_EQ(ps2.size(), size_t(1));
	CHECK_EQ(ps1[0].discNumber, 0);
	CHECK_EQ(ps1[0].moreDiscs.at(0).discNumber, 2);

	const Prepared one = prepare(ps1[0], emus);
	CHECK(one.ok);
	CHECK_EQ(one.text("config-title.txt"), std::string("--ps4-trophies=0\n--ps5-uds=0\n--trophies=0\n--ps1-title-id=SCES01420\n"
		"--image=\"data/disc1.bin\"\n--image0=\"data/disc1.bin\"\n--imageName0=\"Disc 1\"\n"
		"--image1=\"data/disc2.bin\"\n--imageName1=\"Disc 2\"\n"));
	CHECK_EQ(one.text("data/disc1.cue"), std::string(kPlainCue));
	CHECK(one.text("data/disc2.cue").find("FILE \"disc2.bin\" BINARY\n") == 0);
	CHECK(one.source("data/disc2.toc") != nullptr);
	CHECK(one.source("data/disc2.bin")->sourcePath.find("Disc 2") != std::string::npos);
	CHECK_EQ(one.result.titleId, std::string("SCES01420"));
	CHECK_EQ(one.result.title, std::string("Game"));

	const Prepared two = prepare(ps2[0], emus);
	CHECK(two.ok);
	CHECK_EQ(two.text("config-emu-ps4.txt"), std::string("--host-audio=1\n--max-disc-num=3\n--ps2-title-id=SLUS-20946\n"));
	CHECK(two.source("image/disc01.iso")->sourcePath.find("Disc 1") != std::string::npos);
	CHECK_EQ(two.source("image/disc02.iso")->rawSectorSize, uint32_t(2352));
	CHECK_EQ(two.source("image/disc03.iso")->rawSectorSize, uint32_t(0));
	CHECK(!package(ps2[0], emus, folder).empty());

	// Split again, disc 1 is the package it always was.
	DiscInfo alone = ps1[0];
	alone.moreDiscs.clear();
	CHECK(package(alone, emus, folder) == package(inspectDisc(alone.path), emus, folder));

	DiscInfo many = ps1[0];
	many.moreDiscs.resize(4, many.moreDiscs[0]);
	CHECK(prepare(many, emus).error.find("more discs than a package holds (4)") != std::string::npos);
	many.moreDiscs = {ps2[0]};
	CHECK(!prepare(many, emus).ok);
	many.moreDiscs = {alone};
	many.moreDiscs[0].problem = "it is broken";
	CHECK(prepare(many, emus).error.find("it is broken") != std::string::npos);
}

ORBISLINK_TEST(a_ps1_disc_without_a_serial_takes_the_one_in_its_name)
{
	const Folder folder("serials");
	const EmulatorInfo emus = emulators(folder);
	const DiscInfo early = inspectDisc(folder.file("Early Game (Europe) [SCES-00123].bin", disc("")));
	CHECK_EQ(early.platform, std::string("ps1"));
	CHECK_EQ(early.serial, std::string("SCES-00123"));
	CHECK_EQ(early.titleId, std::string("SCES00123"));
	CHECK_EQ(early.region, std::string("Europe"));
	CHECK_EQ(early.video, std::string("PAL"));
	CHECK(prepare(early, emus).ok);
	const DiscInfo named = inspectDisc(folder.file("SLPS_001.23.Named.bin", disc("BOOT = cdrom:\\MAIN.EXE;1\r\n")));
	CHECK_EQ(named.serial, std::string("SLPS-00123"));
	CHECK(named.bootFile.empty());
	// The disc's own word goes first, and a word with a number is no serial.
	CHECK_EQ(inspectDisc(folder.file("SLUS-99999 Game.bin", disc(kPs1Cnf))).serial, std::string("SCES-01420"));
	const DiscInfo none = inspectDisc(folder.file("Best Game20000 of 1998.bin", disc("BOOT = cdrom:\\MAIN.EXE;1\r\n")));
	CHECK(none.serial.empty());
	CHECK(prepare(none, emus).error.find("put it in front of the file's name") != std::string::npos);
	CHECK(prepare(none, emus).error.find("PS2") == std::string::npos);
	// A PS2 disc of software keeps its own reason, whatever its name.
	const DiscInfo tool = inspectDisc(folder.file("SLUS-20946 Tool.iso", disc("BOOT2 = cdrom0:\\RUNTIME.ELF;1\r\n", 2048, 0)));
	CHECK(tool.serial.empty());
	CHECK(prepare(tool, emus).error.find("PS2 Linux") != std::string::npos);
}

ORBISLINK_TEST(region_and_tv_standard_come_from_the_disc)
{
	const std::pair<const char *, const char *> serials[] = {{"PAPX-90000", "Japan"}, {"PCPX-96000", "Japan"},
		{"SCAJ-20000", "Asia"}, {"SLAJ-25000", "Asia"}, {"SLKA-25000", "Asia"}, {"SCCS-40000", "Asia"},
		{"TCES-50000", "Europe"}, {"SLUS-20946", "USA"}, {"PBPX-95000", ""}, {"LUS -20946", ""}, {"", ""}};
	for(const auto &s : serials)
		CHECK_EQ(regionOfSerial(s.first), std::string(s.second));

	const Folder folder("regions");
	const auto look = [&](const std::string &cnf, const std::string &licence = {}) {
		const DiscInfo d = inspectDisc(folder.file("Game.bin", disc(cnf, 2352, 24, licence)));
		return d.region + "/" + d.video;
	};
	const std::string by = "          Licensed  by          Sony Computer Entertainment ";
	// PS2: VMODE before or after the boot line, over what the serial says.
	CHECK_EQ(look("BOOT2 = cdrom0:\\SLES_500.01;1\r\nVMODE = NTSC\r\n"), std::string("Europe/NTSC"));
	CHECK_EQ(look("VMODE = PAL\r\nBOOT2 = cdrom0:\\SLES_500.01;1\r\n"), std::string("Europe/PAL"));
	CHECK_EQ(look("BOOT2 = cdrom0:\\SCAJ_200.01;1\r\n"), std::string("Asia/NTSC"));
	CHECK_EQ(look("BOOT2 = cdrom0:\\ABCD_200.01;1\r\n"), std::string("/"));
	// PS1: the licence, then the serial.
	CHECK_EQ(look(kPs1Cnf, by + "Euro pe   "), std::string("Europe/PAL"));
	CHECK_EQ(look(kPs1Cnf, by + "Amer  ica "), std::string("Europe/NTSC"));
	CHECK_EQ(look(kPs1Cnf), std::string("Europe/PAL"));
	CHECK_EQ(look("", by + "Inc.      "), std::string("Japan/NTSC"));
	CHECK_EQ(look(""), std::string("/"));
}

ORBISLINK_TEST(notes_what_it_cannot_carry_or_convert)
{
	const Folder folder("notes");
	folder.file("Game.bin", disc(kPs1Cnf));
	CHECK(!inspectDisc((folder.path / "Game.bin").u8string()).subchannelFile);
	folder.file("Game.sbi", Bytes(4, 1));
	for(const char *name : {"a/One.chd", "Two.CSO", "Three.zso", "Four.mdf", "Five.bin.ecm", "Six.nrg", "EBOOT.PBP", "Seven.zip", "Eight.txt"})
		folder.file(name, Bytes(10, 1));
	std::vector<std::string> notYet;
	auto found = scanFolder(folder.path.u8string(), {}, &notYet);
	CHECK_EQ(found.size(), size_t(1));
	readKeys(&found[0]);
	CHECK(found[0].subchannelFile);
	CHECK_EQ(notYet.size(), size_t(7));
	CHECK(std::is_sorted(notYet.begin(), notYet.end()));
	CHECK(std::any_of(notYet.begin(), notYet.end(), [](const std::string &p) { return p.find("One.chd") != std::string::npos; }));
}

// The key is in which of 32 sectors have a damaged subchannel. 0x8EE2 here.
ORBISLINK_TEST(a_libcrypt_key_is_read_from_what_is_beside_the_disc)
{
	const std::vector<uint32_t> changed = {14105, 14649, 14899, 15056, 15242, 15312, 15378, 16101};
	constexpr uint16_t key = 0x8EE2;
	const auto bcd = [](uint32_t n) { return static_cast<char>(n / 10 * 16 + n % 10); };
	const auto sbi = [&](size_t count, char kind, size_t length) {
		std::string out("SBI\0", 4);
		for(size_t i = 0; i < count; ++i)
			for(const uint32_t sector : {changed[i], changed[i] + 5})
				out += std::string{bcd(sector / 75 / 60), bcd(sector / 75 % 60), bcd(sector % 75), kind} + std::string(length, 'q');
		return out;
	};
	CHECK_EQ(libcryptOfSbi(sbi(8, 1, 10)), key);
	CHECK_EQ(libcryptOfSbi(sbi(8, 2, 3)), key);
	CHECK_EQ(libcryptOfSbi(sbi(7, 1, 10)), 0);
	CHECK_EQ(libcryptOfSbi(sbi(8, 4, 3)), 0);
	CHECK_EQ(libcryptOfSbi(sbi(8, 1, 10).substr(0, 200)), 0);
	CHECK_EQ(libcryptOfSbi("SBI"), 0);

	// The subchannel of 16200 sectors, a part after the other or mixed. `off`: the place each says it has is so much further.
	const auto subchannel = [&](bool mixed, bool isProtected, uint32_t off = 0) {
		std::string all;
		for(uint32_t sector = 150; sector < 16200; ++sector)
		{
			const uint32_t at = sector + off;
			uint8_t q[12] = {0x41, 1, 1, static_cast<uint8_t>(sector), static_cast<uint8_t>(sector >> 8), 0, 0,
				static_cast<uint8_t>(bcd(at / 75 / 60)), static_cast<uint8_t>(bcd(at / 75 % 60)), static_cast<uint8_t>(bcd(at % 75))};
			if(sector == 14106) // now and then the disc's own number, which has no place
				q[0] = 0x42, q[7] = 0x99;
			uint16_t crc = 0;
			for(int bit = 0; bit < 80; ++bit)
			{
				const bool top = ((crc >> 15) & 1) != ((q[bit / 8] >> (7 - bit % 8)) & 1);
				crc = static_cast<uint16_t>((crc << 1) ^ (top ? 0x1021 : 0));
			}
			q[10] = static_cast<uint8_t>(~crc >> 8);
			q[11] = static_cast<uint8_t>(~crc);
			if(isProtected && std::any_of(changed.begin(), changed.end(), [&](uint32_t c) { return sector == c || sector == c + 5; }))
				q[3] ^= 0x10;
			std::string one(96, '\0');
			for(size_t i = 0; i < 96; ++i)
				if(mixed)
					one[i] = static_cast<char>(((q[i / 8] >> (7 - i % 8)) & 1) << 6);
				else if(i < 12)
					one[12 + i] = static_cast<char>(q[i]);
			all += one;
		}
		return all;
	};
	const auto read = [](const std::string &all, uint16_t *out) {
		return libcryptOfSubchannel([&](uint32_t sector, uint8_t *to) {
			if((sector + 1) * size_t(96) > all.size())
				return false;
			std::copy_n(all.begin() + sector * 96, 96, to);
			return true;
		}, out);
	};
	for(const bool mixed : {false, true})
	{
		uint16_t found = 1;
		CHECK(read(subchannel(mixed, true), &found));
		CHECK_EQ(found, key);
		CHECK(read(subchannel(mixed, false), &found));
		CHECK_EQ(found, 0);
	}
	uint16_t none = 0;
	CHECK(!read(std::string(16200 * 96, 'x'), &none));
	CHECK(!read(subchannel(false, true).substr(0, 96 * 15000), &none));
	// One that starts at another sector says nothing of these.
	for(const bool mixed : {false, true})
		CHECK(!read(subchannel(mixed, true, 150), &none));

	// Beside a disc: then there is nothing to warn of.
	const Folder folder("libcrypt");
	const auto put = [&](const char *name, const std::string &data) { folder.file(name, Bytes(data.begin(), data.end())); };
	folder.file("Game.bin", disc(kPs1Cnf));
	put("Game.sbi", sbi(8, 1, 10));
	DiscInfo info = inspectDisc((folder.path / "Game.bin").u8string());
	CHECK_EQ(info.libcrypt, key);
	CHECK(!info.subchannelFile);
	put("Game.sbi", "nothing");
	CHECK(inspectDisc((folder.path / "Game.bin").u8string()).subchannelFile);
	put("Game.sub", subchannel(false, true));
	info = inspectDisc((folder.path / "Game.bin").u8string());
	CHECK_EQ(info.libcrypt, key);
	CHECK(!info.subchannelFile);
	// In the image itself.
	Bytes image = disc(kPs1Cnf, 2448, 24);
	image.resize(size_t(16200) * 2448);
	const std::string all = subchannel(true, true);
	for(size_t s = 0; s * 96 < all.size(); ++s)
		std::copy_n(all.begin() + static_cast<std::ptrdiff_t>(s * 96), 96, image.begin() + static_cast<std::ptrdiff_t>(s * 2448 + 2352));
	folder.file("Whole.bin", image);
	CHECK_EQ(inspectDisc((folder.path / "Whole.bin").u8string()).libcrypt, key);
	// One made again by a program that does not keep it says nothing against
	// the file beside it.
	const std::string clean = subchannel(true, false);
	for(size_t s = 0; s * 96 < clean.size(); ++s)
		std::copy_n(clean.begin() + static_cast<std::ptrdiff_t>(s * 96), 96, image.begin() + static_cast<std::ptrdiff_t>(s * 2448 + 2352));
	folder.file("Clean.bin", image);
	CHECK_EQ(inspectDisc((folder.path / "Clean.bin").u8string()).libcrypt, 0);
	put("Clean.sbi", sbi(8, 1, 10));
	CHECK_EQ(inspectDisc((folder.path / "Clean.bin").u8string()).libcrypt, key);

	// A clean one hides neither the key of another file nor a file that is not whole.
	folder.file("Tracks (Track 1).bin", disc(kPs1Cnf));
	put("Tracks.cue", "FILE \"Tracks (Track 1).bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
	put("Tracks.sub", subchannel(false, false));
	const std::string tracks = (folder.path / "Tracks.cue").u8string();
	CHECK(!inspectDisc(tracks).subchannelFile);
	put("Tracks (Track 1).sbi", sbi(8, 1, 10).substr(0, 60));
	CHECK(inspectDisc(tracks).subchannelFile);
	put("Tracks (Track 1).sbi", sbi(8, 1, 10));
	info = inspectDisc(tracks);
	CHECK_EQ(info.libcrypt, key);
	CHECK(!info.subchannelFile);
	// Names in another case, as on Windows.
	folder.file("upper.bin", disc(kPs1Cnf));
	put("UPPER.Sbi", sbi(8, 1, 10));
	CHECK_EQ(inspectDisc((folder.path / "upper.bin").u8string()).libcrypt, key);
}

ORBISLINK_TEST(says_when_the_emulator_files_are_not_whole)
{
	const Folder folder("emulators");
	const std::string dir = (folder.path / "emus").u8string();
	const fs::path emus = folder.path / "emus/emus";
	CHECK(emulatorsComplete(emulators(folder)));
	CHECK(hasClassicsAssets(dir));
	CHECK(!hasClassicsAssets(std::string()));
	// Another emulator before "ps1hd" in the alphabet is not the PS1 one.
	folder.file("emus/emus/another/eboot.bin", noise(10, 1));
	CHECK_EQ(fs::u8path(findEmulators(dir).ps1Dir).filename().u8string(), std::string("ps1hd"));
	fs::remove(emus / "ps1hd/eboot.bin");
	CHECK_EQ(fs::u8path(findEmulators(dir).ps1Dir).filename().u8string(), std::string("another"));
	fs::remove_all(emus / "another");
	CHECK(!hasClassicsAssets(dir));
	// A PS2 emulator that lost its compiler does not become the PS1 one.
	emulators(folder);
	fs::remove_all(emus / "ps1hd");
	fs::remove(emus / "Jak v2/ps2-emu-compiler.self");
	CHECK(!findEmulators(dir).hasPs1());
	CHECK(!findEmulators(dir).hasPs2());
	for(const char *file : {"ps2-emu-compiler.self", "sce_sys/param.sfo", "eboot.bin"})
	{
		CHECK(emulatorsComplete(emulators(folder)));
		fs::remove(emus / "Jak v2" / file);
		CHECK(!hasClassicsAssets(dir));
	}
}

ORBISLINK_TEST(the_space_asked_for_covers_the_package)
{
	const Folder folder("space");
	ParamSfo sfo;
	sfo.setString("TITLE", "Something", 128);
	const auto check = [&](int files, size_t size, bool folders, PkgSource::Part big) {
		PkgRequest request;
		request.contentId = "UP9000-SCES01420_00-SCES01420PS1FPKG";
		request.creationDate = "20200101";
		request.files.resize(static_cast<size_t>(files) + 2);
		request.files[0].targetPath = "sce_sys/param.sfo";
		request.files[0].data = sfo.serialize();
		request.files[1].targetPath = "data/big.bin";
		request.files[1].parts = {big, {std::string(), 0, 100}};
		for(int i = 0; i < files; ++i)
		{
			PkgSource &s = request.files[static_cast<size_t>(i) + 2];
			s.targetPath = (folders ? "d" + std::to_string(i / 3) + "/x/" : std::string("d/")) + std::to_string(i);
			s.data = Bytes(size, 1);
		}
		std::string error;
		const std::string out = (folder.path / "p.pkg").u8string();
		CHECK(buildFakePkg(request, out, {}, &error));
		const uint64_t made = fs::file_size(fs::u8path(out)), asked = packageSpaceNeeded(request);
		// Enough, without the slack for what else the disk is used for...
		CHECK(asked - (24u << 20) >= made);
		// ...and not so much that a disk with room is refused.
		CHECK(asked <= made + (40u << 20));
	};
	check(700, 100, false, {});
	check(300, 70000, true, {});
	check(0, 0, false, {std::string(), 0, 40u << 20});
}

TEST_MAIN()
