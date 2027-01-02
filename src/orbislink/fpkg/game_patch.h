// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Patches of PS2 games, as parts of the one Lua script the emulator reads for
// a game: those of PCSX2's collection (.pnach), the 16:9 scripts that come
// with the emulator files and the app's own. What is read here comes from the
// network or from a file: a patch not wholly understood is not used.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace orbislink::fpkg {

struct GamePatch
{
	enum class Kind
	{
		Own, // a script of the app's
		Widescreen,
		FrameRate,
		Ntsc,
		Progressive,
		Blur,
		Bars,
	};
	Kind kind = Kind::Own;
	std::string name;    // as its authors call it: "60 FPS"
	std::string about;   // what they say of it
	std::string authors;
	std::string script;  // without its apiRequest line
	int api = 1;         // the version of the emulator's interface it needs, in tenths
	// Every byte of the game's memory it changes: to what, or -1 when that is
	// not always the same.
	std::map<uint32_t, int> bytes;
};

// The largest file of the collection has 79 KB.
constexpr size_t kMaxPnach = 256u << 10;

// Whether an answer from the network is a .pnach at all. Some of the
// collection's have nothing but notes in them.
bool isPnach(const std::string &text);

// The groups of a .pnach that can be offered, in its order: 16:9, frame rate,
// NTSC, 480p, blur and black bars. A group with anything in it that has no
// exact counterpart in the emulator is left out whole.
std::vector<GamePatch> readPnach(const std::string &text);

// A script of widescreen.dat, written again. False when it cannot be trusted:
// many are .pnach files converted line by line, some of them wrongly. `crc` is
// the game's.
bool readWidescreenScript(const std::string &lua, uint32_t crc, GamePatch *patch);

// A script of the app's own, as it is.
GamePatch ownScript(const std::string &lua);

// Whether both change one byte of the game, and not to the same value.
bool patchesClash(const GamePatch &a, const GamePatch &b);

// The one script with all of them, each on its own.
std::string joinPatches(const std::vector<const GamePatch *> &patches);

} // namespace orbislink::fpkg
