// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace orbislink {

// The sealed key of an encrypted PS4 or PS5 save ("pfsSKKey"): the save's
// own key, encrypted with keys only the console holds. OrbisLink cannot
// open it; it only reads what is written in the clear around it.
//
// Layout (HTOS utils/orbis.py, class PfsSKKey, lines 142-160):
//   0x00  8  magic "pfsSKKey"
//   0x08  8  keyset version: a little-endian u16 at 0x08..0x09, the rest
//            zero (GarlicTransfer poc/local_worker/src/ps5/savedata.c:
//            155-156, garlic-worker v1.6.6, logs it as key[9] << 8 | key[8];
//            Apollo reads byte 0x08 alone, source/exec_cmd.c:330)
//   0x10 16  IV
//   0x20 32  encrypted key
//   0x40 32  SHA-256
// 0x60 bytes in all. A PS4 save keeps it in a separate 96-byte file
// "<dir>.bin" beside its image; a PS5 save keeps it inside the image, at
// offset 0x800 (GarlicTransfer poc/local_worker/src/ps5/savedata.c:68-70
// and 157-199, garlic-worker v1.6.6).
constexpr size_t kSealedKeySize = 0x60;
constexpr uint64_t kPs5SealedKeyOffset = 0x800;
extern const char kSealedKeyMagic[8]; // "pfsSKKey", no terminator

struct SealedKeyInfo
{
	uint16_t keysetVersion = 0;
	// The oldest PS4 firmware that can open a save sealed with this keyset
	// ("Any", "4.50+", ... "8.00+"), or empty when the keyset is not in the
	// table. Only meaningful for PS4 saves: the table is PS4 firmware.
	std::string minimumPs4Firmware;
	std::array<uint8_t, 16> iv {};
	std::array<uint8_t, 32> encryptedKey {};
	std::array<uint8_t, 32> sha256 {};
	// True when bytes 0x0A..0x0F (after the u16 keyset) are not all zero:
	// the key still parses, but it is unusual and worth showing.
	bool reservedBytesSet = false;
};

// Whether `data` starts with the magic "pfsSKKey".
bool sealedKeyHasMagic(const uint8_t *data, size_t size);

// Parses one sealed key. `size` must be at least kSealedKeySize; only the
// first kSealedKeySize bytes are read. False, with why, for a short buffer
// or a wrong magic.
bool parseSealedKey(const uint8_t *data, size_t size, SealedKeyInfo *info, std::string *error = nullptr);

// Reads a PS4 companion "<dir>.bin": it must be exactly kSealedKeySize
// bytes and a valid sealed key. `path` is UTF-8.
bool readSealedKeyFile(const std::string &path, SealedKeyInfo *info, std::string *error = nullptr);

// Reads the sealed key a PS5 image carries at kPs5SealedKeyOffset. False
// when the image is too short or there is no key exactly there. `path` is UTF-8.
bool readEmbeddedSealedKey(const std::string &imagePath, SealedKeyInfo *info, std::string *error = nullptr);

// The oldest PS4 firmware for a keyset version, from Apollo Save Tool's
// table (bucanero/apollo-ps4, source/orbis_jbc.c:217-223, GPL-3.0):
// 1 "Any", 2 "4.50+", 3 "4.70+", 4 "5.00+", 5 "5.50+", 6 "6.00+",
// 7 "6.50+", 8 "7.00+", 9 "7.50+", 10 "8.00+". Empty for anything else.
std::string sealedKeyMinimumPs4Firmware(uint16_t keysetVersion);

} // namespace orbislink
