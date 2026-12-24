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
	// raw CD's 2352 (or 2336) with the 2048 of data at `dataOffset`.
	uint32_t sectorSize = 2048;
	uint32_t dataOffset = 0;
	int discNumber = 0;    // from "(Disc 2)" in the name, 0 if none
	// What SYSTEM.CNF starts when it is not a game's serial ("RUNTIME.ELF"):
	// a disc of software or a tool (PS2 Linux, a demo disc), not a game.
	std::string bootFile;
	std::string problem;   // why it cannot be read, if it cannot
};

// Reads one disc image (or cue sheet).
DiscInfo inspectDisc(const std::string &path);

// The same, from any source of bytes (a file on the console, read in
// pieces): `read` fills `out` with `size` bytes from `offset`.
using ByteReader = std::function<bool(uint64_t offset, uint8_t *out, size_t size)>;
DiscInfo inspectDisc(const std::string &fileName, uint64_t size, const ByteReader &read);

// The image a cue sheet names (its first FILE line), always in the sheet's own
// folder: as written there, or the last name of a path that leaves it. "" when it
// names none.
std::string cueImageName(const std::string &cueText);

// Walks `folder` (and up to three levels below) for disc images. `progress`
// gets each file as it is looked at; returning false stops the scan.
std::vector<DiscInfo> scanFolder(const std::string &folder,
	const std::function<bool(const std::string &)> &progress = {});

// "SLUS_209.46" or "SLUS-20946" → "SLUS-20946"; empty if it is not a serial.
std::string normaliseSerial(const std::string &text);
std::string regionOfSerial(const std::string &serial);
// "God of War (USA) (Disc 1).iso" → "God of War"
std::string titleFromFileName(const std::string &fileName, int *discNumber = nullptr);

} // namespace orbislink::fpkg
