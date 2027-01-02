// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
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

// Whether a file is a kstuff by its name; kstuff-toggle is a switch for one.
bool isKstuff(const std::string &fileName);
// Whether it is nexHEN for the PS5, as its author names it or without the console's name.
bool isNexHen(const std::string &fileName);
// Whether it is an enabler for the PS5 (nexHEN, etaHEN, OnionHEN, HyperHEN): no other is to be loaded over it.
bool isPs5Enabler(const std::string &fileName);
// That version's own kstuff stops before firmware 14.00 (one not known counts as such): kstuff-14xx goes with it there.
bool nexHenNeedsKstuff14(const std::string &version);

// Whether a kstuff, by its file's name, is the one for other firmware than
// this PS5's (0: not known, so false). Its own list of firmwares does not say:
// both files of kstuff-ng 1.06 have 14.42 in it. The ones made for 14.x have
// the name of their part for it, "kelf_notf", left in them (kstuff-14xx.elf,
// kstuff-ng-p2k 1.06.4, ElKerninoStuff 0.1.4 and 0.2.0), and kstuff-lite 1.11,
// kstuff-ng 1.05 and 1.06's kstuff.elf do not (January 2027). One file for
// every firmware has it too, so below 14.00 only 1.06's kstuff-14xx.elf
// itself is wrong, by its SHA-256.
bool wrongKstuff(const std::string &fileName, const std::vector<uint8_t> &file, uint16_t firmware);

// Of the files that start by themselves, the others that load a kstuff when `fileName` does too, by their names: the
// kstuffs, and nexHEN and Titan Core with the one inside them. Not nexHEN up to 1.50, by its name, beside a kstuff made
// for 14.x on that firmware: its own stops at 13.60.
std::vector<std::string> otherKstuffs(const std::string &fileName, const std::vector<std::string> &starting, uint16_t firmware);
// One is nexHEN with no version in its name, as its author names it, and the other a kstuff made for 14.x on that firmware:
// nexHEN 1.50 needs it, and 2.00 has its own.
bool nexHenMayNeed(const std::string &one, const std::string &other, uint16_t firmware);

} // namespace payloads
} // namespace orbislink
