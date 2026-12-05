// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/saves/save_sfo_params.h"

#include "orbislink/common/bytes.h"
#include "orbislink/update/sha256.h"

#include <algorithm>

namespace orbislink {

namespace {

// psdevwiki.com/ps4/Keys#param.sfo_OpenPSID_HMAC-SHA256_Key, as Apollo
// carries it (source/sfo.c:10-11).
const uint8_t kPsidHmacKey[16] = { 0x13, 0xD1, 0xDF, 0x06, 0x75, 0xC9, 0xFD, 0x95, 0x0A, 0x17, 0xE5, 0x64, 0xC2,
	0x77, 0x7F, 0x2C };

constexpr size_t kUserIdOffset = 0x04;
constexpr size_t kPsidHmacOffset = 0x08;
constexpr size_t kTitleId1Offset = 0x2C;
constexpr size_t kTitleId2Offset = 0x3C;
constexpr size_t kTitleIdSize = 0x10;

bool fail(std::string *error, const char *message)
{
	if(error)
		*error = message;
	return false;
}

int hexValue(char c)
{
	if(c >= '0' && c <= '9')
		return c - '0';
	if(c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if(c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

std::array<uint8_t, 32> digest(Sha256 &hash)
{
	const std::string hex = hash.hex();
	std::array<uint8_t, 32> out {};
	for(size_t i = 0; i < out.size(); ++i)
		out[i] = static_cast<uint8_t>(hexValue(hex[2 * i]) << 4 | hexValue(hex[2 * i + 1]));
	return out;
}

// PARAMS, checked as Apollo checks it: present and longer than 0x50 bytes.
const SfoField *paramsField(const SfoEditor &sfo, std::string *error)
{
	const SfoField *field = sfo.field("PARAMS");
	if(!field)
	{
		fail(error, "PARAM.SFO has no PARAMS");
		return nullptr;
	}
	if(field->length < kSaveParamsMinimumLength)
	{
		fail(error, "PARAM.SFO PARAMS is too short");
		return nullptr;
	}
	return field;
}

std::string fixedText(const uint8_t *p, size_t size)
{
	return readFixedString(p, size);
}

} // namespace

std::array<uint8_t, 32> saveHmacSha256(const uint8_t *key, size_t keySize, const uint8_t *message, size_t size)
{
	uint8_t block[64] = {};
	if(keySize > sizeof(block))
	{
		Sha256 hash;
		hash.update(key, keySize);
		const auto hashed = digest(hash);
		std::copy(hashed.begin(), hashed.end(), block);
	}
	else if(keySize > 0)
		std::copy(key, key + keySize, block);

	uint8_t inner[64];
	uint8_t outer[64];
	for(size_t i = 0; i < sizeof(block); ++i)
	{
		inner[i] = static_cast<uint8_t>(block[i] ^ 0x36);
		outer[i] = static_cast<uint8_t>(block[i] ^ 0x5c);
	}
	Sha256 first;
	first.update(inner, sizeof(inner));
	if(size > 0)
		first.update(message, size);
	const auto innerDigest = digest(first);
	Sha256 second;
	second.update(outer, sizeof(outer));
	second.update(innerDigest.data(), innerDigest.size());
	return digest(second);
}

std::array<uint8_t, 32> openPsidHmac(const std::array<uint8_t, kOpenPsidSize> &psid)
{
	return saveHmacSha256(kPsidHmacKey, sizeof(kPsidHmacKey), psid.data(), psid.size());
}

bool parseOpenPsidHex(const std::string &hex, std::array<uint8_t, kOpenPsidSize> *psid)
{
	if(hex.size() != kOpenPsidSize * 2)
		return false;
	std::array<uint8_t, kOpenPsidSize> out {};
	for(size_t i = 0; i < out.size(); ++i)
	{
		const int high = hexValue(hex[2 * i]);
		const int low = hexValue(hex[2 * i + 1]);
		if(high < 0 || low < 0)
			return false;
		out[i] = static_cast<uint8_t>(high << 4 | low);
	}
	if(psid)
		*psid = out;
	return true;
}

bool readSaveParams(const SfoEditor &sfo, SaveParamsInfo *info, std::string *error)
{
	const SfoField *field = paramsField(sfo, error);
	if(!field)
		return false;
	const uint8_t *p = sfo.data().data() + field->valueOffset;
	SaveParamsInfo out;
	out.version = readLE32(p);
	out.userId = readLE32(p + kUserIdOffset);
	std::copy(p + kPsidHmacOffset, p + kPsidHmacOffset + 32, out.psidHmac.begin());
	out.counterId = readLE32(p + 0x28);
	out.titleId1 = fixedText(p + kTitleId1Offset, kTitleIdSize);
	out.titleId2 = fixedText(p + kTitleId2Offset, kTitleIdSize);
	if(info)
		*info = out;
	return true;
}

bool patchSaveParamsUserId(SfoEditor &sfo, uint32_t userId, std::string *error)
{
	if(userId == 0)
		return fail(error, "a user id of 0 belongs to no one");
	if(!paramsField(sfo, error))
		return false;
	const uint8_t bytes[4] = { static_cast<uint8_t>(userId), static_cast<uint8_t>(userId >> 8),
		static_cast<uint8_t>(userId >> 16), static_cast<uint8_t>(userId >> 24) };
	return sfo.writeWithin("PARAMS", kUserIdOffset, bytes, sizeof(bytes), error);
}

bool patchSaveParamsPsid(SfoEditor &sfo, const std::array<uint8_t, kOpenPsidSize> &psid, std::string *error)
{
	if(!paramsField(sfo, error))
		return false;
	const auto mac = openPsidHmac(psid);
	return sfo.writeWithin("PARAMS", kPsidHmacOffset, mac.data(), mac.size(), error);
}

bool patchSaveParamsTitleCopy(SfoEditor &sfo, std::string *error)
{
	const SfoField *field = paramsField(sfo, error);
	if(!field)
		return false;
	const uint8_t *p = sfo.data().data() + field->valueOffset;
	uint8_t title[kTitleIdSize];
	std::copy(p + kTitleId1Offset, p + kTitleId1Offset + kTitleIdSize, title);
	return sfo.writeWithin("PARAMS", kTitleId2Offset, title, sizeof(title), error);
}

} // namespace orbislink
