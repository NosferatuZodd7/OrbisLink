// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/saves/save_sealed_key.h"
#include "save_fixtures.h"
#include "test_support.h"

using namespace orbislink;
using namespace orbislink_test;

ORBISLINK_TEST(parses_a_sealed_key)
{
	const auto bytes = sealedKeyBytes(7);
	SealedKeyInfo key;
	std::string error;
	CHECK(parseSealedKey(bytes.data(), bytes.size(), &key, &error));
	CHECK_EQ(key.keysetVersion, 7);
	CHECK_EQ(key.minimumPs4Firmware, std::string("6.50+"));
	CHECK(!key.reservedBytesSet);
	CHECK_EQ(static_cast<int>(key.iv[0]), static_cast<int>(bytes[0x10]));
	CHECK_EQ(static_cast<int>(key.encryptedKey[31]), static_cast<int>(bytes[0x3F]));
	CHECK_EQ(static_cast<int>(key.sha256[0]), static_cast<int>(bytes[0x40]));
}

// Apollo's table, source/orbis_jbc.c:217-223.
ORBISLINK_TEST(firmware_table)
{
	CHECK_EQ(sealedKeyMinimumPs4Firmware(0), std::string());
	CHECK_EQ(sealedKeyMinimumPs4Firmware(1), std::string("Any"));
	CHECK_EQ(sealedKeyMinimumPs4Firmware(2), std::string("4.50+"));
	CHECK_EQ(sealedKeyMinimumPs4Firmware(3), std::string("4.70+"));
	CHECK_EQ(sealedKeyMinimumPs4Firmware(4), std::string("5.00+"));
	CHECK_EQ(sealedKeyMinimumPs4Firmware(5), std::string("5.50+"));
	CHECK_EQ(sealedKeyMinimumPs4Firmware(6), std::string("6.00+"));
	CHECK_EQ(sealedKeyMinimumPs4Firmware(8), std::string("7.00+"));
	CHECK_EQ(sealedKeyMinimumPs4Firmware(9), std::string("7.50+"));
	CHECK_EQ(sealedKeyMinimumPs4Firmware(10), std::string("8.00+"));
	CHECK_EQ(sealedKeyMinimumPs4Firmware(11), std::string());
	CHECK_EQ(sealedKeyMinimumPs4Firmware(0x0100), std::string());
}

// The keyset is a u16: a high byte set must not be read as a small keyset.
ORBISLINK_TEST(keyset_is_sixteen_bits)
{
	auto bytes = sealedKeyBytes(0x0102);
	SealedKeyInfo key;
	CHECK(parseSealedKey(bytes.data(), bytes.size(), &key));
	CHECK_EQ(key.keysetVersion, 0x0102);
	CHECK(key.minimumPs4Firmware.empty());
	bytes[0x0C] = 1;
	CHECK(parseSealedKey(bytes.data(), bytes.size(), &key));
	CHECK(key.reservedBytesSet);
}

ORBISLINK_TEST(rejects_bad_keys)
{
	auto bytes = sealedKeyBytes(1);
	std::string error;
	CHECK(!parseSealedKey(bytes.data(), 0x5F, nullptr, &error));
	CHECK(!error.empty());
	CHECK(!parseSealedKey(nullptr, 0x60, nullptr, &error));
	bytes[3] = 'x';
	CHECK(!parseSealedKey(bytes.data(), bytes.size(), nullptr, &error));
	CHECK(!sealedKeyHasMagic(bytes.data(), bytes.size()));
}

ORBISLINK_TEST(reads_a_companion_file_of_exactly_96_bytes)
{
	SaveTempDir dir;
	writeBytes(dir.path / "SAVEDATA00.bin", sealedKeyBytes(4));
	SealedKeyInfo key;
	std::string error;
	CHECK(readSealedKeyFile(dir.str("SAVEDATA00.bin"), &key, &error));
	CHECK_EQ(key.minimumPs4Firmware, std::string("5.00+"));

	auto longer = sealedKeyBytes(4);
	longer.push_back(0);
	writeBytes(dir.path / "long.bin", longer);
	CHECK(!readSealedKeyFile(dir.str("long.bin"), &key, &error));
	auto shorter = sealedKeyBytes(4);
	shorter.pop_back();
	writeBytes(dir.path / "short.bin", shorter);
	CHECK(!readSealedKeyFile(dir.str("short.bin"), &key, &error));
	CHECK(!readSealedKeyFile(dir.str("missing.bin"), &key, &error));
}

ORBISLINK_TEST(reads_the_key_inside_a_ps5_image)
{
	SaveTempDir dir;
	writeBytes(dir.path / "ps5", pfsImage(2, true));
	writeBytes(dir.path / "ps4", pfsImage(1, false));
	writeBytes(dir.path / "tiny", std::vector<uint8_t>(0x820, 0));
	SealedKeyInfo key;
	std::string error;
	CHECK(readEmbeddedSealedKey(dir.str("ps5"), &key, &error));
	CHECK_EQ(key.keysetVersion, 11);
	CHECK(!readEmbeddedSealedKey(dir.str("ps4"), &key, &error));
	CHECK(!readEmbeddedSealedKey(dir.str("tiny"), &key, &error));
}

TEST_MAIN()
