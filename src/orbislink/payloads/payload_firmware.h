// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

namespace orbislink {
namespace payloads {

// The newest PS5 firmware a payload starts on (0x1422 is 14.22), read from the
// file itself; 0 when the file does not say.
//
// What is built with the ps5-payload-sdk compares, before its own code runs,
// the console's firmware with each one the kit knew then, and ends at once,
// with no message, on any other (the kit's crt/kernel.c). Those compares are
// found in the file's code and followed, as the console would: firmwares every
// list has must be taken, and numbers no list has must all be refused, in the
// same place. So a payload's own table of some firmwares says nothing, and
// neither does a file whose list was changed by hand to take newer ones.
// Tried on some 90 released payloads and 3500 other programs (December 2026).
uint16_t newestFirmware(const std::vector<uint8_t> &file);

} // namespace payloads
} // namespace orbislink
