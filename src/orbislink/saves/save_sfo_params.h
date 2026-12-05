// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/pkg/sfo_parser.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace orbislink {

// The PARAMS entry of a PS4 save's param.sfo: a 1 KiB binary block that,
// besides ACCOUNT_ID, ties the save to a user and a console. Apollo Save
// Tool (bucanero/apollo-ps4, GPL-3.0) rewrites three things in it when it
// re-signs a decrypted save; the code below ports exactly those, from
// source/sfo.c:
//   struct sfo_param_params_s (lines 30-46):
//     0x00 u32 version, 0x04 u32 user_id, 0x08 u8 psid_hmac[32],
//     0x28 u32 counter_id, 0x2C char title_id_1[16], 0x3C char title_id_2[16]
//   sfo_patch_user_id (lines 386-397): writes user_id
//   sfo_patch_psid    (lines 399-411): psid_hmac = HMAC-SHA256(key, OpenPSID)
//   sfo_patch_titleid (lines 364-372): copies title_id_1 over title_id_2
// Apollo only touches PARAMS when it is longer than 0x50 bytes; so do we.
//
// The HMAC key is the published "param.sfo OpenPSID HMAC-SHA256 Key"
// (psdevwiki.com/ps4/Keys, also sfo.c:10-11). It is public, not a console
// secret: with it a PC can tie the metadata to a console, but it cannot
// encrypt the save; only the console can.
constexpr size_t kSaveParamsMinimumLength = 0x51;
constexpr size_t kOpenPsidSize = 16;

struct SaveParamsInfo
{
	uint32_t version = 0;
	uint32_t userId = 0;
	std::array<uint8_t, 32> psidHmac {};
	uint32_t counterId = 0;
	std::string titleId1;
	std::string titleId2;
};

// Reads PARAMS. False when the entry is missing or 0x50 bytes or shorter.
bool readSaveParams(const SfoEditor &sfo, SaveParamsInfo *info, std::string *error = nullptr);

// Apollo's sfo_patch_user_id: the console user id (a u32, little-endian, at
// PARAMS+0x04). Apollo skips 0; this refuses it.
bool patchSaveParamsUserId(SfoEditor &sfo, uint32_t userId, std::string *error = nullptr);

// Apollo's sfo_patch_psid: PARAMS+0x08 becomes HMAC-SHA256 of the 16-byte
// OpenPSID of the target console (an all-zero PSID is what Apollo's
// "remove console ID" option writes).
bool patchSaveParamsPsid(SfoEditor &sfo, const std::array<uint8_t, kOpenPsidSize> &psid,
	std::string *error = nullptr);

// Apollo's sfo_patch_titleid: title_id_1 copied over title_id_2.
bool patchSaveParamsTitleCopy(SfoEditor &sfo, std::string *error = nullptr);

// 32 hex digits, in the console's byte order (as Apollo shows it), into 16 bytes.
bool parseOpenPsidHex(const std::string &hex, std::array<uint8_t, kOpenPsidSize> *psid);

// HMAC-SHA256 (RFC 2104) over the core's own SHA-256: the core builds
// without OpenSSL.
std::array<uint8_t, 32> saveHmacSha256(const uint8_t *key, size_t keySize, const uint8_t *message, size_t size);
std::array<uint8_t, 32> openPsidHmac(const std::array<uint8_t, kOpenPsidSize> &psid);

} // namespace orbislink
