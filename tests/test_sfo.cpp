// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/pkg/sfo_parser.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <sstream>

using namespace orbislink;
using namespace orbislink_test;

ORBISLINK_TEST(reads_text_entries)
{
	const auto data = buildSfo({ { "CATEGORY", "gp" }, { "TITLE", "Accented Game ção" },
		{ "TITLE_ID", "CUSA00123" } });
	Sfo sfo;
	std::string error;
	CHECK(sfo.parse(data, &error));
	CHECK(error.empty());
	CHECK_EQ(sfo.stringValue("TITLE"), std::string("Accented Game ção"));
	CHECK_EQ(sfo.stringValue("TITLE_ID"), std::string("CUSA00123"));
	CHECK_EQ(sfo.stringValue("CATEGORY"), std::string("gp"));
	CHECK_EQ(sfo.stringValue("MISSING", "default"), std::string("default"));
}

ORBISLINK_TEST(rejects_invalid_magic)
{
	auto data = buildSfo({ { "TITLE", "x" } });
	data[1] = 'X';
	Sfo sfo;
	std::string error;
	CHECK(!sfo.parse(data, &error));
	CHECK(!error.empty());
}

ORBISLINK_TEST(rejects_short_file)
{
	std::vector<uint8_t> data = { 0x00, 'P', 'S', 'F' };
	Sfo sfo;
	CHECK(!sfo.parse(data, nullptr));
}

ORBISLINK_TEST(ignores_out_of_bounds_entry)
{
	auto data = buildSfo({ { "TITLE", "Good" }, { "TITLE_ID", "CUSA00001" } });
	// Corrupts the second entry's value_offset to beyond the end of the file.
	putLE32(data, 0x14 + 0x10 + 0x0C, 0x7FFFFFFF);
	Sfo sfo;
	CHECK(sfo.parse(data, nullptr));
	CHECK_EQ(sfo.stringValue("TITLE"), std::string("Good"));
	CHECK(sfo.find("TITLE_ID") == nullptr);
}

ORBISLINK_TEST(implausible_entry_count)
{
	auto data = buildSfo({ { "TITLE", "x" } });
	putLE32(data, 0x10, 999999);
	Sfo sfo;
	std::string error;
	CHECK(!sfo.parse(data, &error));
}

// The save's owner, ACCOUNT_ID, rewritten in place: 8 bytes, nothing else
// of the file changes.
ORBISLINK_TEST(patches_the_account_id_in_place)
{
	const auto original = buildSfo({ { "ACCOUNT_ID_OLD", "zzzzzzz" }, { "MAINTITLE", "Orbis Racing" },
		{ "ACCOUNT_ID", "ABCDEFG" }, { "SUBTITLE", "Slot 1" } });
	auto data = original;
	const std::vector<uint8_t> account = { 0xef, 0xcd, 0xab, 0x89, 0x67, 0x45, 0x23, 0x01 };
	std::string error;
	CHECK(patchSfoBytes(data, "ACCOUNT_ID", account, &error));
	CHECK_EQ(data.size(), original.size());
	Sfo sfo;
	CHECK(sfo.parse(data, &error));
	CHECK(sfo.find("ACCOUNT_ID")->value == account);
	// A key that only starts the same is another key.
	CHECK_EQ(sfo.stringValue("ACCOUNT_ID_OLD"), std::string("zzzzzzz"));
	CHECK_EQ(sfo.stringValue("MAINTITLE"), std::string("Orbis Racing"));
	CHECK_EQ(sfo.stringValue("SUBTITLE"), std::string("Slot 1"));
	size_t changed = 0;
	for(size_t i = 0; i < data.size(); ++i)
		changed += data[i] != original[i];
	CHECK(changed <= account.size());
}

ORBISLINK_TEST(refuses_a_patch_that_does_not_fit)
{
	const std::vector<uint8_t> account(8, 0x11);
	std::string error;
	// No such key.
	auto data = buildSfo({ { "TITLE", "x" } });
	const auto before = data;
	CHECK(!patchSfoBytes(data, "ACCOUNT_ID", account, &error));
	CHECK(data == before);
	// A value too short for 8 bytes.
	data = buildSfo({ { "ACCOUNT_ID", "abc" } });
	CHECK(!patchSfoBytes(data, "ACCOUNT_ID", account, &error));
	// A value said to run past the end of the file.
	data = buildSfo({ { "ACCOUNT_ID", "ABCDEFGH" } });
	putLE32(data, 0x14 + 0x0C, 0x7FFFFFF0);
	const auto corrupt = data;
	CHECK(!patchSfoBytes(data, "ACCOUNT_ID", account, &error));
	CHECK(data == corrupt);
	// A length over its room.
	data = buildSfo({ { "ACCOUNT_ID", "ABCDEFGH" } });
	putLE32(data, 0x14 + 0x04, 64);
	CHECK(!patchSfoBytes(data, "ACCOUNT_ID", account, &error));
	// Not a PARAM.SFO.
	std::vector<uint8_t> junk(64, 0x41);
	CHECK(!patchSfoBytes(junk, "ACCOUNT_ID", account, &error));
	// The same key twice.
	data = buildSfo({ { "ACCOUNT_ID", "ABCDEFGH" }, { "ACCOUNT_ID", "IJKLMNOP" } });
	CHECK(!patchSfoBytes(data, "ACCOUNT_ID", account, &error));
}

TEST_MAIN()
