// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What a PS1 or PS2 game needs of its emulator beyond the disc: the settings
// known for some games, and the ones the user chose. A game with neither gets
// the emulator's own config, unchanged.
#pragma once

#include "orbislink/fpkg/classic_converter.h"

#include <string>
#include <vector>

namespace orbislink::fpkg {

// Whether the app has settings of its own for this PS2 serial ("SLES-52631").
bool hasKnownSettings(const std::string &serial);

// Whether the emulator files have a 16:9 patch for this very disc.
bool hasWidescreenPatch(const DiscInfo &disc, const EmulatorInfo &emulators);

// The folder of the PS2 emulator to use: the user's choice, else the one the
// game is known to need, else the default. Empty when there is none.
std::string ps2EmulatorFor(const DiscInfo &disc, const EmulatorInfo &emulators, const ClassicOptions &options);

// The game's settings put into the emulator's config (and any file they need,
// into the request): the known ones first, the user's over them. False, with
// why, when a line of the user's would break the package.
bool applyPs2Settings(const DiscInfo &disc, const EmulatorInfo &emulators, const ClassicOptions &options,
	std::vector<std::string> *config, PkgRequest *request, std::string *error);
bool applyPs1Settings(const DiscInfo &disc, const ClassicOptions &options, std::vector<std::string> *config,
	std::string *error);

} // namespace orbislink::fpkg
