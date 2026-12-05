// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace orbislink {

// Tells a PS4 save from a PS5 save, from what the files say, never from the
// game's name: the same game (Elden Ring, say) has a PS4 save and a PS5 save
// that are not interchangeable, and a wrong guess sends a save to the wrong
// console or the wrong tool. So the answer is "confirmed" only when two
// strong signs agree and nothing disagrees; any disagreement is reported as
// such, with every sign listed, for the user to see.
//
// Signs, and where they come from (GarlicTransfer poc/local_worker/src/ps5/,
// garlic-worker v1.6.6, at the commit garlic_helper.h names):
//  strong  PFS superblock of the image: u64 version at 0 (1 = PS4, 2 = PS5)
//          with the u64 magic 20130315 at 8 (chives.c:33-37; its first byte
//          alone is what savedata.c:56-65 detect_is_ps4 reads)
//  strong  where the sealed key "pfsSKKey" is: a 96-byte "<dir>.bin" beside
//          the image (PS4) or inside the image at 0x800 (PS5)
//          (savedata.c:68-70, 157-199). A PS5 image without it there,
//          or with it a few bytes off, is damaged (savedata.c:188-198).
//  strong  param.sfo FORMAT: "obs" on PS4, "ppr" on PS5 (worker.c:900-901)
//  strong  param.sfo ACCOUNT_ID format: 0x0404 on PS4, 0x0004 on PS5
//  weak    the title id's prefix (CUSA... PS4, PPSA... PS5)
//  weak    the console folder: savedata (PS4) or savedata_prospero (PS5)
//  weak    a chives.json beside a decrypted PS5 export (GarlicTransfer)
//  weak    a version-1 image with no sealed key at 0x800 (as on PS4)
//  weak    "PS5PARAM" in the clear at 0xC00. On a console image that blob is
//          encrypted (savedata.c:660-664), so its absence says nothing.
// Named apart from save_vault.h's SavePlatform (which game a vault save is
// of): both are used together, in the Save vault's controller.
enum class DetectedSavePlatform
{
	Ps4Confirmed,
	Ps5Confirmed,
	Unknown,           // not enough to confirm; see SavePlatformResult::lean
	Ambiguous,         // signs disagree: nothing is picked
	Corrupted,         // an image or key that cannot be what it claims
	UnsupportedFormat, // a PFS image of a version this does not know
};

enum class SaveFolderKind
{
	Unknown,
	Savedata,         // /user/home/<user>/savedata/<TITLE>
	SavedataProspero, // /user/home/<user>/savedata_prospero/<TITLE>
};

enum class PlatformSign
{
	Ps4,
	Ps5,
	Neutral, // looked at, says nothing either way
	Damaged, // looked at, and it is broken
	Unsupported,
};

struct PlatformIndicator
{
	std::string source; // "image header", "sealed key", "param.sfo FORMAT", ...
	PlatformSign says = PlatformSign::Neutral;
	bool strong = false;
	std::string detail; // for the user; a Messages text, with values after ": "
};

struct SavePlatformInputs
{
	// Paths in UTF-8; empty when not known.
	std::string imagePath;
	std::string companionKeyPath; // "<dir>.bin"
	std::string titleId;
	SaveFolderKind folderKind = SaveFolderKind::Unknown;
	std::vector<uint8_t> paramSfo; // a decrypted param.sfo, when there is one
	bool hasChivesJson = false;
};

struct SavePlatformResult
{
	DetectedSavePlatform platform = DetectedSavePlatform::Unknown;
	// 0 to 100: how sure. 0 for Ambiguous, Corrupted and UnsupportedFormat.
	int confidence = 0;
	// For Unknown: which way the signs lean (Neutral when they do not).
	PlatformSign lean = PlatformSign::Neutral;
	std::vector<PlatformIndicator> indicators;
	// One line for the user (a Messages text).
	std::string summary;

	bool isPs4() const { return platform == DetectedSavePlatform::Ps4Confirmed; }
	bool isPs5() const { return platform == DetectedSavePlatform::Ps5Confirmed; }
};

class SavePlatformDetector
{
public:
	static SavePlatformResult detect(const SavePlatformInputs &inputs);
	// Weak sign from a title id alone (4 capital letters + 5 digits): Ps4
	// for CUSA, Ps5 for PPSA and the PS5 Asian series ECAS/ELAS/ELJM/ELJS
	// (as src/orbislink/library/installed_titles.cpp counts them). The older
	// regional series (PCAS, PCJS, PCKS, PLAS, PLJS, PLJM) began on PS4 but
	// are seen on PS5 titles too, so they say Neutral: a Japanese save must
	// not be called a PS4 save for its prefix.
	static PlatformSign titleIdSign(const std::string &titleId);
	// "savedata" / "savedata_prospero" from a console path, by its folders.
	static SaveFolderKind folderKindFromPath(const std::string &consolePath);
};

const char *savePlatformName(DetectedSavePlatform platform);

} // namespace orbislink
