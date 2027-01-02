// SPDX-License-Identifier: LGPL-3.0-only
//
// Builds a fake-signed PS4 application PKG (CNT, content type GD) from a set
// of files, the way LibOrbisPkg's PkgBuilder does (PKG/PkgBuilder.cs, Pkg.cs,
// Entry.cs, PkgWriter.cs, PlayGo/ChunkDat.cs, Rif/LicenseDat.cs, maxton,
// LGPL-3.0). Consoles with a homebrew enabler that accepts fake packages
// install it like any other.
#pragma once

#include "orbislink/fpkg/fpkg_crypto.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbislink::fpkg {

struct PkgSource
{
	// Path inside the package, "eboot.bin", "sce_sys/param.sfo"...
	std::string targetPath;
	// Either a file on disk...
	std::string sourcePath;
	// ...or bytes already in memory (used when sourcePath is empty).
	Bytes data;
	// A raw CD image on disk (2352 or 2336 bytes a sector) taken as the
	// plain ISO inside it: of each sector, the 2048 bytes of data at
	// `rawDataOffset`. 0 for a file taken as it is.
	uint32_t rawSectorSize = 0;
	uint32_t rawDataOffset = 0;
	// Or more or less than those 2048: 2352 of a 2448-byte sector leaves its
	// subchannel out.
	uint32_t rawDataSize = 2048;
	// Or several stretches of files, one after the other: used instead of
	// sourcePath when not empty. An empty path is that many zeros. The raw
	// sector sizes above then count in the whole of them.
	struct Part
	{
		std::string path;
		uint64_t offset = 0;
		uint64_t size = 0;
	};
	std::vector<Part> parts;
};

struct PkgRequest
{
	std::string contentId;                          // 36 characters
	std::string passcode = std::string(32, '0');    // 32 characters
	// Seconds since 1970 written on every file of the image.
	int64_t volumeTime = 0;
	// "c_date=" of PUBTOOLINFO, as yyyyMMdd; an optional HHmmss adds c_time.
	std::string creationDate;
	std::string creationTime;
	// The files in folders of sce_sys that a package can hold as entries of
	// its own (trophy/, changeinfo/, keymap_rp/, app/) become entries. Off,
	// they are plain files of the image. The PS1 emulator has such a file, and
	// its packages work as they are: leave it off for converted discs. The app
	// leaves it off for folders too: no console was tried with it yet.
	bool systemFolders = false;
	// In the name the package has until it is whole: one that another OrbisLink makes in that folder is told apart.
	std::string maker;
	// Asked once the package is whole, when its place may have been taken since: where it goes. Without it, outputPath.
	std::function<std::string()> lastPath;
	// Must include sce_sys/param.sfo.
	std::vector<PkgSource> files;
};

// stage: "prepare", "image" (the bulk, bytes of the image), "digest",
// "finish". Return false to cancel.
using PkgProgress = std::function<bool(const std::string &stage, uint64_t done, uint64_t total)>;

bool buildFakePkg(const PkgRequest &request, const std::string &outputPath,
	const PkgProgress &progress, std::string *error);

} // namespace orbislink::fpkg
