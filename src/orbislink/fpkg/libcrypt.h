// SPDX-License-Identifier: AGPL-3.0-or-later
//
// LibCrypt, the protection of many European PS1 games: a key of 16 bits,
// kept in the subchannel of 32 sectors of the original disc. An image has no
// subchannel, but a .sbi or .sub file beside it may; the PS1 emulator takes
// the key as a setting. (Described at psx-spx.consoledev.net/cdromformat.)
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace orbislink::fpkg {

// The key of a .sbi file, which lists the sectors that are different; 0 when
// it has none.
uint16_t libcryptOfSbi(const std::string &sbi);

// The same from the subchannel itself: `read` gives the 96 bytes of a sector,
// counted from the start of the image. False when it cannot be made out; a
// disc without the protection has the key 0.
bool libcryptOfSubchannel(const std::function<bool(uint32_t sector, uint8_t *out)> &read, uint16_t *key);

} // namespace orbislink::fpkg
