// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/pkg/sfo_parser.h"
#include "orbislink/saves/save_platform.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbislink {

// A decrypted save folder, as Apollo Save Tool, HTOS or GarlicTransfer
// export it: the game's own files, plus sce_sys/param.sfo (always),
// sce_sys/keystone and sce_sys/icon0.png (usually), and for a PS5 export
// sometimes a chives.json.
//
// What a PC can do with one: read it, copy it, and rewrite the owner in its
// param.sfo (ACCOUNT_ID, and the user id and console tie in PARAMS when it
// has that block, as PS4 saves do, as Apollo does). What it cannot do: turn
// it back into an encrypted save image. That takes keys only the console
// has, so a folder re-signed here still has to go through a console
// (Apollo, a save helper; "Prepare for use" sends it to a PS5's) before a game
// can load it. Every result below says so; none claims a full re-sign.

// Limits on what is read or copied: the folder comes from anywhere.
struct DecryptedSaveLimits
{
	uint64_t maxTotalBytes = 4ull * 1024 * 1024 * 1024;
	uint64_t maxFiles = 20000;
	uint64_t maxParamSfoBytes = 1024 * 1024;
	int maxDepth = 32;
	// Polled between files while copying: true stops, and nothing is left.
	std::function<bool()> cancel;
};

struct DecryptedSaveInfo
{
	std::string folder;
	bool hasParamSfo = false;
	bool hasKeystone = false;
	bool hasIcon = false;
	bool hasChivesJson = false;
	std::string titleId;
	std::string mainTitle;
	std::string subTitle;
	std::string detail;
	std::string saveDirectory; // SAVEDATA_DIRECTORY
	std::string accountIdHex;  // stored order; empty when missing
	SfoAccountFormat accountFormat = SfoAccountFormat::Missing;
	SavePlatformResult platform;
	uint64_t totalBytes = 0;
	uint64_t fileCount = 0;
	// Things to show without failing: no keystone, no icon, ...
	std::vector<std::string> notes;
};

// Whether `folder` is a decrypted save, and what it says about itself.
// False, with why, when sce_sys/param.sfo is missing or unreadable, or the
// folder holds a link, a special file, or more than the limits allow.
bool inspectDecryptedSave(const std::string &folder, DecryptedSaveInfo *info, std::string *error = nullptr,
	const DecryptedSaveLimits &limits = DecryptedSaveLimits());

// Copies the folder to `destination`, which must not exist yet: everything
// goes to a hidden folder beside it first and is renamed into place only
// once complete and checked, so a failure or a cancel leaves nothing behind.
// The source is only read. Links are refused, never followed.
bool duplicateDecryptedSave(const std::string &source, const std::string &destination, std::string *error = nullptr,
	const DecryptedSaveLimits &limits = DecryptedSaveLimits());

// What to rewrite in the copy's param.sfo.
struct OfflineResignRequest
{
	// The new owner, 16 hex digits in param.sfo's byte order (required).
	std::string accountIdHex;
	// Apollo's extras in the PARAMS block (see save_sfo_params.h); 0 / unset
	// leaves them alone. Like Apollo, they are written whenever param.sfo
	// has a PARAMS entry longer than 0x50 bytes, whatever the platform (in
	// practice PS4 saves), and refused when it has not.
	uint32_t userId = 0;
	bool setPsid = false;
	std::array<uint8_t, 16> psid {};
	bool copyTitleId = false;
};

// Always "metadata only": a PC cannot encrypt a save.
constexpr const char *kOfflineResignNotice = "Metadata re-signed on a decrypted save; it still has to be "
											 "encrypted by a console to be used.";

struct OfflineResignResult
{
	bool ok = false;
	std::string folder; // the new copy
	// On success, kOfflineResignNotice (a Messages text).
	std::string message;
	// Never true here: OrbisLink re-signs the metadata of a decrypted copy,
	// not the save itself.
	bool fullResign = false;
	bool needsConsoleEncryption = true;
	std::string accountIdBefore;
	std::string accountIdAfter;
	// Which fields changed: "ACCOUNT_ID", "PARAMS.user_id", "PARAMS.psid_hmac",
	// "PARAMS.title_id_2".
	std::vector<std::string> changed;
	std::string error;
};

// Copies `source` to `destination` (as duplicateDecryptedSave) and rewrites
// the copy's param.sfo for `request`, then reads it back to check that the
// new owner is there and nothing else of the file moved. The original is
// never written. On any failure nothing is left at `destination`.
OfflineResignResult resignDecryptedSaveCopy(const std::string &source, const std::string &destination,
	const OfflineResignRequest &request, const DecryptedSaveLimits &limits = DecryptedSaveLimits());

} // namespace orbislink
