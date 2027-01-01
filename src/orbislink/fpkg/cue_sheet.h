// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Cue sheets: which files a CD image is made of, where its tracks start, and
// the one image, cue sheet and table of contents a PS1 package gets from
// them. Read as leniently as they are written: with or without a byte order
// mark, tabs, any line ends, names without quotes, with a Windows path, in
// other upper and lower case or in Windows-1252.
#pragma once

#include "orbislink/fpkg/disc_scanner.h"

#include <cstdint>
#include <string>
#include <vector>

namespace orbislink::fpkg {

constexpr uint32_t kRawSector = 2352;
// The same with 96 bytes of subchannel after it.
constexpr uint32_t kRawSubSector = 2448;

struct CueSheet
{
	struct File
	{
		std::string name; // as written, in UTF-8
		std::string type; // "BINARY", "WAVE"... or empty
	};
	struct Index
	{
		int number = 0;
		size_t file = 0; // in `files`: not always the one its track began in
		uint32_t at = 0; // sectors from the start of that file
	};
	struct Track
	{
		int number = 0;
		std::string mode; // "MODE2/2352", "AUDIO"...
		uint32_t pregap = 0; // sectors of silence that no file holds
		std::vector<Index> index;
	};
	std::vector<File> files;
	std::vector<Track> tracks;
};

bool isUtf8(const std::string &s);

// False, with why, when it cannot be followed; `files` then has the names
// found all the same.
bool parseCue(const std::string &text, CueSheet *cue, std::string *error);

// The text of a cue sheet on this PC (its first 64 KB: a cue is a few
// lines, and a huge file is not one).
std::string readCueText(const std::string &cuePath);

// Every file a cue sheet names, once each, without the folders written there
// (what a cue from a console or a stranger names is only ever looked for
// beside it).
std::vector<std::string> cueFileNames(const std::string &cueText);

// Where a file named in a cue sheet (or a playlist) is on this PC: as written
// (never a full path or one with "..": what a sheet names is read, packed and
// sent), else beside the sheet, whatever its upper and lower case. Empty when
// it is nowhere.
std::string resolveCueFile(const std::string &cuePath, const std::string &name);

// The path a playlist's line writes, wherever it leads: only to compare with
// files already found, never to open.
std::string writtenPath(const std::string &listPath, const std::string &name);

// Every file of a cue sheet on this PC: one path per file it names, empty
// for one that is not there. A lone name that is not there stands for the
// .bin called like the sheet.
std::vector<std::string> cueFilePaths(const std::string &cuePath, const CueSheet &cue);
// The same, only the files that are there (to send a disc whole).
std::vector<std::string> cueFilePaths(const std::string &cuePath);

// The disc as one image: its stretches in order, and its tracks with their
// places in it. `paths` are cueFilePaths(), `sectorSize` and `dataOffset`
// those of the data track. False, with why, when the files cannot be joined.
bool joinTracks(const CueSheet &cue, const std::vector<std::string> &paths, uint32_t sectorSize,
	uint32_t dataOffset, std::vector<DiscPart> *parts, std::vector<DiscTrack> *tracks, std::string *error);

// "MODE2/2352"... for a data track whose sectors are held like this.
std::string trackMode(uint32_t sectorSize, uint32_t dataOffset);

// The cue sheet of a joined image.
std::string writeCue(const std::vector<DiscTrack> &tracks, const std::string &imageName);

// Its table of contents as the PS1 emulator reads it (disc1.toc), the bytes
// PS Classics fPKG Builder's cue2toc makes of that cue sheet.
std::vector<uint8_t> writeToc(const std::vector<DiscTrack> &tracks, uint64_t sectors);

} // namespace orbislink::fpkg
