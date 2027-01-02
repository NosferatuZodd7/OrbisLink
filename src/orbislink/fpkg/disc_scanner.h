// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Finds PS1 and PS2 discs in a folder and says what each one is, from the
// disc itself: the boot line of SYSTEM.CNF (BOOT2 on a PS2, BOOT on a PS1)
// carries the game's serial, and the serial its region.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbislink::fpkg {

// A stretch of a CD image made of several files: `size` bytes of `path` from
// `offset`, or that many zeros when `path` is empty (a pregap no file holds).
struct DiscPart
{
	std::string path;
	uint64_t offset = 0;
	uint64_t size = 0;
};

// A track of a CD image, from its cue sheet.
struct DiscTrack
{
	struct Index
	{
		int number = 0;  // 0 where its pregap starts, 1 where it does
		uint32_t at = 0; // sectors from the start of the image
	};
	int number = 0;
	std::string mode; // "MODE2/2352", "AUDIO"...
	std::vector<Index> index;
};

struct DiscInfo
{
	std::string path;      // the file to convert (the .bin of a .cue)
	std::string listedPath; // what was found in the folder (.cue, .iso...)
	std::string fileName;
	std::string platform;  // "ps1", "ps2", or empty when unknown
	std::string serial;    // "SLUS-20946"
	std::string titleId;   // "SLUS20946"
	std::string region;    // "USA", "Europe", "Japan", "Asia" or empty
	std::string title;     // from the file name, tidied
	std::string format;    // "iso", "bin", "img"
	uint64_t size = 0;
	// How the image holds its sectors: 2048 bytes each (a plain ISO), or a
	// raw CD's 2352 (2336, or 2448 with its subchannel) with the 2048 of
	// data at `dataOffset`.
	uint32_t sectorSize = 2048;
	uint32_t dataOffset = 0;
	uint32_t sectors = 0;  // how many the disc itself says it has; 0 for not said
	int discNumber = 0;    // from "(Disc 2)" in the name, 0 if none
	// What SYSTEM.CNF starts when it is not a game's serial ("RUNTIME.ELF"):
	// a disc of software or a tool (PS2 Linux, a demo disc), not a game.
	std::string bootFile;
	std::string problem;   // why it cannot be read, if it cannot
	std::string video;     // "PAL", "NTSC" or empty: what the disc says, not a guess from the region
	// The image in order, when it is not `path` as it is (one file per track).
	std::vector<DiscPart> parts;
	// A PS1 disc's tracks, places counted in the whole image; empty without a
	// cue sheet (one data track then).
	std::vector<DiscTrack> tracks;
	// A .sbi or .sub beside the image that does not give its key: data of the
	// original a package cannot carry.
	bool subchannelFile = false;
	// The LibCrypt key a PS1 disc's subchannel gives, or 0: all a package needs of it.
	uint16_t libcrypt = 0;
	// Not a problem, but to be said: something of the disc is left out.
	std::string notice;
	// The other discs of the game, disc 2 first; empty for a game on one disc.
	std::vector<DiscInfo> moreDiscs;
};

// Reads one disc image (or cue sheet). A .bin or .img with a cue sheet beside
// it that names it is read, and listed, as that cue sheet. `platform` is set
// even when a `problem` keeps the disc from being converted.
DiscInfo inspectDisc(const std::string &path);

// The names, in lower case, of the files beside a disc that may have its key.
std::vector<std::string> keyFileNames(const DiscInfo &disc);

// `libcrypt` and `subchannelFile` of its discs, read again: a file may have
// been put beside one since. scanFolder() leaves them out: each disc reads its folder.
void readKeys(DiscInfo *disc);

// The same as inspectDisc, from any source of bytes (a file on the console, read in
// pieces): `read` fills `out` with `size` bytes from `offset`.
using ByteReader = std::function<bool(uint64_t offset, uint8_t *out, size_t size)>;
DiscInfo inspectDisc(const std::string &fileName, uint64_t size, const ByteReader &read);

// The image a cue sheet names (its first FILE line), without any folder
// written there. All of them: cueFileNames() in cue_sheet.h.
std::string cueImageName(const std::string &cueText);

// Walks `folder` (and up to three levels below) for disc images. `progress`
// gets each file as it is looked at; returning false stops the scan. The
// discs of one game come as one, in the `moreDiscs` of its disc 1, when they
// are all there and nothing is in doubt; each on its own otherwise.
// (Such a disc has the title without the disc's number, and discNumber 0.)
// `notYet` gets the images found in a format that cannot be converted
// (.chd, .cso...).
std::vector<DiscInfo> scanFolder(const std::string &folder,
	const std::function<bool(const std::string &)> &progress = {}, std::vector<std::string> *notYet = nullptr);

// How many discs one package can hold: 4 for a PS1 game, 5 for a PS2 one.
size_t maxDiscs(const std::string &platform);

// "SLUS_209.46" or "SLUS-20946" → "SLUS-20946"; empty if it is not a serial.
std::string normaliseSerial(const std::string &text);
std::string regionOfSerial(const std::string &serial);
// "God of War (USA) (Disc 1).iso" → "God of War"
std::string titleFromFileName(const std::string &fileName, int *discNumber = nullptr);
// "Final Game [Disc1of3]" → "Final Game": the name of a set, from its disc 1's.
std::string titleWithoutDisc(const std::string &title);

} // namespace orbislink::fpkg
