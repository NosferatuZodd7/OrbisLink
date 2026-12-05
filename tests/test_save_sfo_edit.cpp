// SPDX-License-Identifier: AGPL-3.0-or-later
// SfoEditor (sfo_parser.h) and the PARAMS patches ported from Apollo
// (save_sfo_params.h), on synthetic param.sfo files.
#include "orbislink/pkg/sfo_parser.h"
#include "orbislink/saves/save_sfo_params.h"
#include "save_fixtures.h"
#include "test_fixtures.h"
#include "test_support.h"

using namespace orbislink;
using namespace orbislink_test;

namespace {

const std::vector<uint8_t> kAccount = { 0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe };

size_t differences(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b)
{
	size_t n = 0;
	for(size_t i = 0; i < a.size() && i < b.size(); ++i)
		n += a[i] != b[i];
	return n;
}

// Every byte that differs lies in [from, from + size).
bool changedOnlyWithin(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b, size_t from, size_t size)
{
	if(a.size() != b.size())
		return false;
	for(size_t i = 0; i < a.size(); ++i)
		if(a[i] != b[i] && (i < from || i >= from + size))
			return false;
	return true;
}

std::string hexOf(const std::array<uint8_t, 32> &bytes)
{
	return sfoBytesToHex(bytes.data(), bytes.size());
}

} // namespace

ORBISLINK_TEST(reads_every_entry_with_its_format)
{
	const auto data = saveSfo(false, "CUSA28863", kAccount);
	SfoEditor sfo;
	std::string error;
	CHECK(sfo.load(data, &error));
	CHECK_EQ(sfo.fields().size(), size_t(10));
	CHECK_EQ(sfo.fields()[0].key, std::string("ACCOUNT_ID"));
	CHECK_EQ(sfo.fields()[0].format, kSfoFormatInteger);
	CHECK_EQ(sfo.field("PARAMS")->format, kSfoFormatUtf8Special);
	CHECK_EQ(sfo.field("PARAMS")->length, 0x400u);
	CHECK_EQ(sfo.field("DETAIL")->format, kSfoFormatUtf8);
	CHECK_EQ(sfo.field("DETAIL")->maxLength, 0x400u);
	std::string text;
	CHECK(sfo.getString("MAINTITLE", &text));
	CHECK_EQ(text, std::string("Synthetic Ring"));
	CHECK(sfo.getString("ATTRIBUTE", &text));
	CHECK_EQ(text, std::string());
	uint64_t account = 0;
	CHECK(sfo.getUint64("ACCOUNT_ID", &account));
	CHECK_EQ(account, 0xfedcba9876543210ull);
	CHECK(!sfo.getInt32("ACCOUNT_ID", nullptr)); // 8 bytes, not 4
	CHECK(!sfo.getString("ACCOUNT_ID", nullptr));
	CHECK(!sfo.getString("NOPE", nullptr));

	// The plain builder of the other SFO tests: an int32 entry.
	SfoEditor ints;
	CHECK(ints.load(buildSfo({ { "TITLE", "x" } }, { { "APP_VER_NUM", 0x01020304 } }), &error));
	uint32_t value = 0;
	CHECK(ints.getInt32("APP_VER_NUM", &value));
	CHECK_EQ(value, 0x01020304u);
}

ORBISLINK_TEST(loading_is_strict)
{
	std::string error;
	SfoEditor sfo;
	auto data = saveSfo(false, "CUSA28863", kAccount);
	putLE32(data, 0x14 + 0x10 + 0x0C, 0x7FFFFFFF); // the second value far outside
	CHECK(!sfo.load(data, &error));
	CHECK(sfo.fields().empty());
	data = buildRawSfo({ sfoText("TITLE_ID", "CUSA00001"), sfoText("TITLE_ID", "CUSA00002") });
	CHECK(!sfo.load(data, &error));
	data = saveSfo(false, "CUSA28863", kAccount);
	putLE32(data, 0x14 + 0x04, 0x1000); // length over its room
	CHECK(!sfo.load(data, &error));
	CHECK(!sfo.load(std::vector<uint8_t>(0x10, 0), &error));
	data = saveSfo(false, "CUSA28863", kAccount);
	putLE32(data, 0x10, 0x10000);
	CHECK(!sfo.load(data, &error));
}

ORBISLINK_TEST(typed_setters_never_resize)
{
	const auto original = saveSfo(false, "CUSA28863", kAccount);
	SfoEditor sfo;
	std::string error;
	CHECK(sfo.load(original, &error));

	CHECK(sfo.setString("SUBTITLE", "Slot 2 - Limgrave", &error));
	CHECK_EQ(sfo.data().size(), original.size());
	std::string text;
	CHECK(sfo.getString("SUBTITLE", &text));
	CHECK_EQ(text, std::string("Slot 2 - Limgrave"));
	CHECK_EQ(sfo.field("SUBTITLE")->length, 18u);
	// Back to a shorter text: the rest of the room is zeroed.
	CHECK(sfo.setString("SUBTITLE", "S", &error));
	CHECK(sfo.getString("SUBTITLE", &text));
	CHECK_EQ(text, std::string("S"));
	const size_t at = sfo.field("SUBTITLE")->valueOffset;
	for(size_t i = 1; i < 0x80; ++i)
		CHECK_EQ(static_cast<int>(sfo.data()[at + i]), 0);
	// Room for 0x80 bytes: 0x7F characters and the NUL fit, 0x80 do not.
	CHECK(sfo.setString("SUBTITLE", std::string(0x7F, 'a'), &error));
	CHECK(!sfo.setString("SUBTITLE", std::string(0x80, 'a'), &error));
	CHECK(!sfo.setString("SUBTITLE", std::string("a\0b", 3), &error));
	CHECK(!sfo.setString("ACCOUNT_ID", "x", &error)); // not text
	CHECK(!sfo.setString("NOPE", "x", &error));

	CHECK(!sfo.setInt32("ACCOUNT_ID", 1, &error)); // 8 bytes
	CHECK(!sfo.setBytes("ACCOUNT_ID", std::vector<uint8_t>(7, 1), &error));
	CHECK(!sfo.setBytes("ACCOUNT_ID", std::vector<uint8_t>(9, 1), &error));
	CHECK(!sfo.writeWithin("PARAMS", 0x3FF, kAccount.data(), 2, &error));
	CHECK_EQ(sfo.data().size(), original.size());

	SfoEditor ints;
	CHECK(ints.load(buildSfo({ { "TITLE", "x" } }, { { "PARENTAL_LEVEL", 1 } }), &error));
	CHECK(ints.setInt32("PARENTAL_LEVEL", 9, &error));
	uint32_t value = 0;
	CHECK(ints.getInt32("PARENTAL_LEVEL", &value));
	CHECK_EQ(value, 9u);
}

// ACCOUNT_ID in both formats: the same 8 bytes, the format kept.
ORBISLINK_TEST(account_id_in_both_formats)
{
	for(const bool ps5 : { false, true })
	{
		const auto original = saveSfo(ps5, ps5 ? "PPSA04609" : "CUSA28863", kAccount);
		SfoEditor sfo;
		std::string error;
		CHECK(sfo.load(original, &error));
		CHECK(sfo.accountIdFormat() == (ps5 ? SfoAccountFormat::Ps5Binary : SfoAccountFormat::Ps4Integer));
		std::string hex;
		CHECK(sfo.getAccountId(&hex));
		CHECK_EQ(hex, std::string("1032547698badcfe"));
		CHECK(sfo.setAccountId("0123456789ABCDEF", &error));
		CHECK(sfo.getAccountId(&hex));
		CHECK_EQ(hex, std::string("0123456789abcdef"));
		CHECK(sfo.accountIdFormat() == (ps5 ? SfoAccountFormat::Ps5Binary : SfoAccountFormat::Ps4Integer));
		const size_t at = sfo.field("ACCOUNT_ID")->valueOffset;
		CHECK(changedOnlyWithin(original, sfo.data(), at, 8));
		CHECK_EQ(sfo.data()[at], 0x01);
		CHECK_EQ(sfo.data()[at + 7], 0xEF);
	}
}

ORBISLINK_TEST(invalid_account_ids_are_refused)
{
	const auto original = saveSfo(false, "CUSA28863", kAccount);
	SfoEditor sfo;
	std::string error;
	CHECK(sfo.load(original, &error));
	for(const char *bad : { "", "0123456789abcde", "0123456789abcdef0", "0123456789abcdeg", "0x23456789abcdef",
			"0000000000000000", " 123456789abcdef" })
	{
		error.clear();
		CHECK(!sfo.setAccountId(bad, &error));
		CHECK(!error.empty());
	}
	CHECK(sfo.data() == original);
	// No ACCOUNT_ID, or one of another size or format.
	SfoEditor other;
	CHECK(other.load(buildRawSfo({ sfoText("TITLE_ID", "CUSA00001") }), &error));
	CHECK(other.accountIdFormat() == SfoAccountFormat::Missing);
	CHECK(!other.setAccountId("0123456789abcdef", &error));
	CHECK(other.load(buildRawSfo({ sfoRaw("ACCOUNT_ID", 0x0404, { 1, 2, 3, 4 }) }), &error));
	CHECK(other.accountIdFormat() == SfoAccountFormat::Unexpected);
	CHECK(!other.setAccountId("0123456789abcdef", &error));
	CHECK(other.load(buildRawSfo({ sfoRaw("ACCOUNT_ID", 0x0204, kAccount) }), &error));
	CHECK(other.accountIdFormat() == SfoAccountFormat::Unexpected);
	CHECK(!other.getAccountId(nullptr));
}

ORBISLINK_TEST(account_number_and_stored_hex)
{
	CHECK_EQ(sfoAccountHexFromNumber(0xfedcba9876543210ull), std::string("1032547698badcfe"));
	uint64_t number = 0;
	CHECK(sfoAccountNumberFromHex("1032547698badcfe", &number));
	CHECK_EQ(number, 0xfedcba9876543210ull);
	CHECK(!sfoAccountNumberFromHex("xyz", &number));
}

// RFC 4231 test cases 1 and 6 (a key longer than the block).
ORBISLINK_TEST(hmac_sha256_vectors)
{
	const std::vector<uint8_t> key1(20, 0x0b);
	const std::string data1 = "Hi There";
	CHECK_EQ(hexOf(saveHmacSha256(key1.data(), key1.size(), reinterpret_cast<const uint8_t *>(data1.data()),
				 data1.size())),
		std::string("b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"));
	const std::vector<uint8_t> key6(131, 0xaa);
	const std::string data6 = "Test Using Larger Than Block-Size Key - Hash Key First";
	CHECK_EQ(hexOf(saveHmacSha256(key6.data(), key6.size(), reinterpret_cast<const uint8_t *>(data6.data()),
				 data6.size())),
		std::string("60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));
}

// Apollo's user id / PSID / title id patches: only their bytes change.
ORBISLINK_TEST(apollo_params_patches)
{
	const auto original = saveSfo(false, "CUSA28863", kAccount);
	SfoEditor sfo;
	std::string error;
	CHECK(sfo.load(original, &error));
	SaveParamsInfo params;
	CHECK(readSaveParams(sfo, &params, &error));
	CHECK_EQ(params.userId, 0x10000001u);
	CHECK_EQ(params.titleId1, std::string("CUSA28863"));
	const size_t at = sfo.field("PARAMS")->valueOffset;

	CHECK(patchSaveParamsUserId(sfo, 0x1234abcd, &error));
	CHECK(changedOnlyWithin(original, sfo.data(), at + 4, 4));
	CHECK(!patchSaveParamsUserId(sfo, 0, &error));

	std::array<uint8_t, 16> psid {};
	CHECK(parseOpenPsidHex("000102030405060708090a0b0c0d0e0f", &psid));
	CHECK(!parseOpenPsidHex("000102030405060708090a0b0c0d0e0", &psid));
	CHECK(!parseOpenPsidHex("000102030405060708090a0b0c0d0eXX", &psid));
	CHECK(patchSaveParamsPsid(sfo, psid, &error));
	CHECK(readSaveParams(sfo, &params, &error));
	CHECK_EQ(params.userId, 0x1234abcdu);
	// HMAC-SHA256 with the public OpenPSID key (computed independently).
	CHECK_EQ(hexOf(params.psidHmac), std::string("64b42a1c85d77735b452d50c4237e6eaab08594a2e7abd85c78ae68aac269be7"));
	CHECK(changedOnlyWithin(original, sfo.data(), at + 4, 36));
	CHECK_EQ(hexOf(openPsidHmac({})), std::string("dfd148815748da9f0b42d16f58909abbf83d43ef2c5f56be4384c47f31bd9783"));

	// title_id_1 over title_id_2.
	auto mismatched = buildRawSfo({ sfoRaw("PARAMS", 0x0004, saveParamsBlock(1, "CUSA00001", "CUSA99999")) });
	SfoEditor copy;
	CHECK(copy.load(mismatched, &error));
	CHECK(patchSaveParamsTitleCopy(copy, &error));
	CHECK(readSaveParams(copy, &params, &error));
	CHECK_EQ(params.titleId2, std::string("CUSA00001"));

	// PARAMS of 0x50 bytes or less is left alone, as Apollo does.
	SfoEditor shortParams;
	CHECK(shortParams.load(buildRawSfo({ sfoRaw("PARAMS", 0x0004, std::vector<uint8_t>(0x50, 0)) }), &error));
	const auto before = shortParams.data();
	CHECK(!patchSaveParamsUserId(shortParams, 5, &error));
	CHECK(!patchSaveParamsPsid(shortParams, psid, &error));
	CHECK(!readSaveParams(shortParams, &params, &error));
	CHECK(shortParams.data() == before);
	SfoEditor none;
	CHECK(none.load(buildRawSfo({ sfoText("TITLE_ID", "CUSA00001") }), &error));
	CHECK(!patchSaveParamsUserId(none, 5, &error));
	CHECK(differences(none.data(), buildRawSfo({ sfoText("TITLE_ID", "CUSA00001") })) == 0);
}

TEST_MAIN()
