// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/saves/save_platform.h"
#include "save_fixtures.h"
#include "test_support.h"

using namespace orbislink;
using namespace orbislink_test;

namespace {

const std::vector<uint8_t> kAccount = { 0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe };

// The same game on both consoles, with made-up serials shaped like its real
// ones: a PS4 save (CUSA, PFS version 1, key in "<dir>.bin") and a PS5 save
// (PPSA, PFS version 2, key inside the image at 0x800).
struct TwoSaves
{
	SaveTempDir dir;
	SavePlatformInputs ps4;
	SavePlatformInputs ps5;
	TwoSaves()
	{
		writeBytes(dir.path / "ps4" / "SAVEDATA00", pfsImage(1, false));
		writeBytes(dir.path / "ps4" / "SAVEDATA00.bin", sealedKeyBytes(9));
		writeBytes(dir.path / "ps5" / "SAVEDATA00", pfsImage(2, true));
		ps4.imagePath = (dir.path / "ps4" / "SAVEDATA00").u8string();
		ps4.companionKeyPath = ps4.imagePath + ".bin";
		ps4.titleId = "CUSA28863";
		ps4.folderKind = SaveFolderKind::Savedata;
		ps5.imagePath = (dir.path / "ps5" / "SAVEDATA00").u8string();
		ps5.companionKeyPath = ps5.imagePath + ".bin"; // not there, as on PS5
		ps5.titleId = "PPSA04609";
		ps5.folderKind = SaveFolderKind::SavedataProspero;
	}
};

bool hasSign(const SavePlatformResult &result, const std::string &source, PlatformSign says)
{
	for(const PlatformIndicator &i : result.indicators)
		if(i.source == source && i.says == says)
			return true;
	return false;
}

} // namespace

ORBISLINK_TEST(elden_ring_ps4_and_ps5_never_confused)
{
	TwoSaves saves;
	const SavePlatformResult ps4 = SavePlatformDetector::detect(saves.ps4);
	const SavePlatformResult ps5 = SavePlatformDetector::detect(saves.ps5);
	CHECK(ps4.platform == DetectedSavePlatform::Ps4Confirmed);
	CHECK(ps5.platform == DetectedSavePlatform::Ps5Confirmed);
	CHECK(ps4.confidence >= 90);
	CHECK(ps5.confidence >= 90);
	CHECK(hasSign(ps4, "image header", PlatformSign::Ps4));
	CHECK(hasSign(ps4, "key file", PlatformSign::Ps4));
	CHECK(hasSign(ps5, "image header", PlatformSign::Ps5));
	CHECK(hasSign(ps5, "sealed key", PlatformSign::Ps5));
	CHECK(!ps4.summary.empty());
	for(const PlatformIndicator &i : ps4.indicators)
		CHECK(!i.detail.empty());
}

// The serial swapped between the two: the files win nothing silently.
ORBISLINK_TEST(swapped_title_ids_are_ambiguous)
{
	TwoSaves saves;
	std::swap(saves.ps4.titleId, saves.ps5.titleId);
	CHECK(SavePlatformDetector::detect(saves.ps4).platform == DetectedSavePlatform::Ambiguous);
	CHECK(SavePlatformDetector::detect(saves.ps5).platform == DetectedSavePlatform::Ambiguous);
	CHECK_EQ(SavePlatformDetector::detect(saves.ps4).confidence, 0);
}

ORBISLINK_TEST(folder_kind_contradictions_are_ambiguous)
{
	TwoSaves saves;
	saves.ps4.folderKind = SaveFolderKind::SavedataProspero;
	saves.ps5.folderKind = SaveFolderKind::Savedata;
	CHECK(SavePlatformDetector::detect(saves.ps4).platform == DetectedSavePlatform::Ambiguous);
	CHECK(SavePlatformDetector::detect(saves.ps5).platform == DetectedSavePlatform::Ambiguous);
	// Title and folder alone disagreeing, with no file at all.
	SavePlatformInputs weak;
	weak.titleId = "CUSA00001";
	weak.folderKind = SaveFolderKind::SavedataProspero;
	CHECK(SavePlatformDetector::detect(weak).platform == DetectedSavePlatform::Ambiguous);
}

// A PS4 image with a key inside it as well as a key file: two strong signs
// that disagree.
ORBISLINK_TEST(strong_signs_disagreeing_are_ambiguous)
{
	TwoSaves saves;
	writeBytes(saves.ps4.imagePath, pfsImage(1, true));
	CHECK(SavePlatformDetector::detect(saves.ps4).platform == DetectedSavePlatform::Ambiguous);
	// A PS5 image next to a valid PS4 key file.
	writeBytes(saves.ps5.companionKeyPath, sealedKeyBytes(3));
	CHECK(SavePlatformDetector::detect(saves.ps5).platform == DetectedSavePlatform::Ambiguous);
}

// Regional serials: PCJS and the like are seen on both consoles and say
// nothing; the files still decide.
ORBISLINK_TEST(regional_title_ids)
{
	CHECK(SavePlatformDetector::titleIdSign("CUSA28863") == PlatformSign::Ps4);
	CHECK(SavePlatformDetector::titleIdSign("PPSA04609") == PlatformSign::Ps5);
	CHECK(SavePlatformDetector::titleIdSign("ELJM30000") == PlatformSign::Ps5);
	CHECK(SavePlatformDetector::titleIdSign("PCJS66061") == PlatformSign::Neutral);
	CHECK(SavePlatformDetector::titleIdSign("PLAS10000") == PlatformSign::Neutral);
	CHECK(SavePlatformDetector::titleIdSign("PCAS00001") == PlatformSign::Neutral);
	CHECK(SavePlatformDetector::titleIdSign("cusa28863") == PlatformSign::Neutral);
	CHECK(SavePlatformDetector::titleIdSign("CUSA2886") == PlatformSign::Neutral);
	CHECK(SavePlatformDetector::titleIdSign("CUSA2886X") == PlatformSign::Neutral);

	TwoSaves saves;
	saves.ps4.titleId = "PCJS66061";
	saves.ps5.titleId = "PCJS66061";
	CHECK(SavePlatformDetector::detect(saves.ps4).platform == DetectedSavePlatform::Ps4Confirmed);
	CHECK(SavePlatformDetector::detect(saves.ps5).platform == DetectedSavePlatform::Ps5Confirmed);
}

// A title id alone is weak: never confirmed.
ORBISLINK_TEST(title_alone_is_only_a_lean)
{
	SavePlatformInputs ps4;
	ps4.titleId = "CUSA28863";
	const auto a = SavePlatformDetector::detect(ps4);
	CHECK(a.platform == DetectedSavePlatform::Unknown);
	CHECK(a.lean == PlatformSign::Ps4);
	CHECK(a.confidence > 0 && a.confidence < 50);
	SavePlatformInputs ps5;
	ps5.titleId = "PPSA04609";
	ps5.folderKind = SaveFolderKind::SavedataProspero;
	const auto b = SavePlatformDetector::detect(ps5);
	CHECK(b.platform == DetectedSavePlatform::Unknown);
	CHECK(b.lean == PlatformSign::Ps5);
	const auto none = SavePlatformDetector::detect(SavePlatformInputs());
	CHECK(none.platform == DetectedSavePlatform::Unknown);
	CHECK(none.lean == PlatformSign::Neutral);
	CHECK_EQ(none.confidence, 0);
}

// One strong sign (the image, no key file given) is not enough.
ORBISLINK_TEST(one_strong_sign_is_not_confirmed)
{
	TwoSaves saves;
	saves.ps4.companionKeyPath.clear();
	saves.ps4.titleId.clear();
	saves.ps4.folderKind = SaveFolderKind::Unknown;
	const auto result = SavePlatformDetector::detect(saves.ps4);
	CHECK(result.platform == DetectedSavePlatform::Unknown);
	CHECK(result.lean == PlatformSign::Ps4);
}

// The game's name is never read: a PS4 param.sfo naming "PS5" stays PS4.
ORBISLINK_TEST(game_name_is_ignored)
{
	SavePlatformInputs inputs;
	inputs.paramSfo = saveSfo(false, "CUSA28863", kAccount, "ELDEN RING PS5 Edition");
	const auto result = SavePlatformDetector::detect(inputs);
	CHECK(result.platform == DetectedSavePlatform::Ps4Confirmed);
	inputs.paramSfo = saveSfo(true, "PPSA04609", kAccount, "ELDEN RING (PS4)");
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::Ps5Confirmed);
}

// Decrypted saves: FORMAT and the ACCOUNT_ID format are two strong signs.
ORBISLINK_TEST(decrypted_param_sfo)
{
	SavePlatformInputs inputs;
	inputs.paramSfo = saveSfo(true, "PPSA04609", kAccount);
	inputs.hasChivesJson = true;
	const auto ps5 = SavePlatformDetector::detect(inputs);
	CHECK(ps5.platform == DetectedSavePlatform::Ps5Confirmed);
	CHECK(hasSign(ps5, "chives.json", PlatformSign::Ps5));
	// A PS4 param.sfo next to a chives.json: disagreement.
	inputs.paramSfo = saveSfo(false, "CUSA28863", kAccount);
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::Ambiguous);
	// A param.sfo that is not one.
	inputs.paramSfo = std::vector<uint8_t>(64, 0x41);
	inputs.hasChivesJson = false;
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::Corrupted);
}

ORBISLINK_TEST(truncated_and_garbage_images_are_corrupted)
{
	SaveTempDir dir;
	SavePlatformInputs inputs;
	inputs.imagePath = dir.str("img");
	// Missing.
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::Corrupted);
	// Empty, a few bytes, a header only.
	writeBytes(dir.path / "img", {});
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::Corrupted);
	writeBytes(dir.path / "img", { 0x01, 0x00, 0x00 });
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::Corrupted);
	auto image = pfsImage(2, true);
	writeBytes(dir.path / "img", std::vector<uint8_t>(image.begin(), image.begin() + 0x900));
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::Corrupted);
	// Right first byte, no PFS magic.
	std::vector<uint8_t> garbage(0x10000, 0x5A);
	garbage[0] = 0x01;
	writeBytes(dir.path / "img", garbage);
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::Corrupted);
	// A PS5 image whose key is missing, or moved by a few bytes.
	writeBytes(dir.path / "img", pfsImage(2, false));
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::Corrupted);
	image = pfsImage(2, false);
	const auto key = sealedKeyBytes(11);
	std::copy(key.begin(), key.end(), image.begin() + 0x804);
	writeBytes(dir.path / "img", image);
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::Corrupted);
	// A broken key file beside a good PS4 image.
	writeBytes(dir.path / "img", pfsImage(1, false));
	inputs.companionKeyPath = dir.str("img.bin");
	writeBytes(dir.path / "img.bin", std::vector<uint8_t>(0x60, 0));
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::Corrupted);
	// An impossible block size.
	image = pfsImage(1, false);
	image[0x20] = 0x33;
	writeBytes(dir.path / "img", image);
	inputs.companionKeyPath.clear();
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::Corrupted);
}

ORBISLINK_TEST(unknown_pfs_version_is_unsupported)
{
	SaveTempDir dir;
	writeBytes(dir.path / "img", pfsImage(3, false));
	SavePlatformInputs inputs;
	inputs.imagePath = dir.str("img");
	CHECK(SavePlatformDetector::detect(inputs).platform == DetectedSavePlatform::UnsupportedFormat);
}

ORBISLINK_TEST(folder_kind_from_console_path)
{
	CHECK(SavePlatformDetector::folderKindFromPath("/user/home/1a2b3c4d/savedata/CUSA28863")
		== SaveFolderKind::Savedata);
	CHECK(SavePlatformDetector::folderKindFromPath("/user/home/1a2b3c4d/savedata_prospero/PPSA04609")
		== SaveFolderKind::SavedataProspero);
	CHECK(SavePlatformDetector::folderKindFromPath("/data/savedata_backup/x") == SaveFolderKind::Unknown);
	CHECK(SavePlatformDetector::folderKindFromPath("") == SaveFolderKind::Unknown);
}

TEST_MAIN()
