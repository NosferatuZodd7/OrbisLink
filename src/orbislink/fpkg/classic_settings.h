// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What a PS1 or PS2 game needs of its emulator beyond the disc: the settings
// known for some games, and the ones the user chose. A game with neither gets
// the emulator's own config, unchanged.
#pragma once

#include "orbislink/fpkg/classic_converter.h"
#include "orbislink/fpkg/game_patch.h"

#include <string>
#include <vector>

namespace orbislink::fpkg {

// Whether the app has settings of its own for this PS2 serial ("SLES-52631").
bool hasKnownSettings(const std::string &serial);

// The name PCSX2's collection has this PS2 disc's patches under
// ("SLUS-20946_54781307.pnach"), or empty. The disc is read for it.
std::string patchFileName(const DiscInfo &disc);

// The patches for this very disc: its 16:9 one first (only one, from `pnach`
// or else from the emulator files), then the others of `pnach`, the text of
// that file. The disc is read for it.
std::vector<GamePatch> discPatches(const DiscInfo &disc, const EmulatorInfo &emulators, const std::string &pnach);

// Two of the patches chosen that cannot be used together, said; or empty.
std::string clashOf(const std::vector<GamePatch> &offered, const ClassicOptions &options);

// Whether the discs of a PS1 game have different LibCrypt keys.
bool keysDiffer(const DiscInfo &disc);

// Whether one of the user's lines is a LibCrypt key: it is then for every disc.
bool hasOwnKey(const std::vector<std::string> &lines);

// A Lua script of the user's, whole; false, with why, when it is not one.
bool readUserScript(const std::string &path, std::string *script, std::string *error);

// The options of the user's lines that the PS1 emulator in this folder does
// not have: it says nothing of them, and they do nothing.
std::vector<std::string> unknownOptions(const std::string &ps1Dir, const std::vector<std::string> &lines);

// The folder of the PS2 emulator to use: the user's choice, else the one the
// game is known to need, else the default. Empty when there is none.
std::string ps2EmulatorFor(const DiscInfo &disc, const EmulatorInfo &emulators, const ClassicOptions &options);

// The game's settings put into the emulator's config (and any file they need,
// into the request): the known ones first, the user's over them. False, with
// why, when a line of the user's would break the package. `leftOut` gets what
// was chosen and could not be used, `notes` what nobody chose (ClassicResult).
bool applyPs2Settings(const DiscInfo &disc, const EmulatorInfo &emulators, const ClassicOptions &options,
	std::vector<std::string> *config, PkgRequest *request, std::string *error, std::vector<std::string> *leftOut,
	std::vector<std::string> *notes);
bool applyPs1Settings(const DiscInfo &disc, const ClassicOptions &options, std::vector<std::string> *config,
	PkgRequest *request, std::string *error, std::vector<std::string> *leftOut);

} // namespace orbislink::fpkg
