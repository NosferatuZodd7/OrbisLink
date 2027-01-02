// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A PS1 or PS2 disc into a PS4 "Classics" package: the official emulator,
// the disc and a few lines of emulator configuration, packed with the fake
// PKG builder.
//
// PS2 discs follow easy-ps2-fpkg step by step; PS1 discs, PS Classics fPKG
// Builder. The emulators are not part of OrbisLink: like easy-ps2-fpkg, it
// downloads them once (see classics_assets.h).
#pragma once

#include "orbislink/fpkg/disc_scanner.h"
#include "orbislink/fpkg/pkg_builder.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace orbislink::fpkg {

struct EmulatorInfo
{
	std::string ps2Dir;       // emus/Jak v2: eboot.bin and ps2-emu-compiler.self
	std::string ps2Name;      // its folder name ("Jak v2"...)
	std::string ps1Dir;       // emus/ps1hd
	std::string luaInclude;   // the shared lua_include
	std::string titleDatabase; // ps2ids.txt
	std::string ps1TitleDatabase; // ps1ids.txt
	std::map<std::string, std::string> ps2Dirs; // every PS2 emulator there: name ("Rogue v1") → folder
	std::string configsDir;       // ps2-configs (widescreen.dat), or empty
	bool hasPs2() const { return !ps2Dir.empty(); }
	bool hasPs1() const { return !ps1Dir.empty(); }
};

// The emulators in a folder of downloaded files.
EmulatorInfo findEmulators(const std::string &folder);

// Whether both are there with what a package cannot do without. When not,
// the files are to be downloaded again.
bool emulatorsComplete(const EmulatorInfo &emulators);

// The game's name from ps2ids.txt ("SLUS20946;Title") or ps1ids.txt
// ("SLPS-00965;Title"), or empty.
std::string lookupTitle(const std::string &databasePath, const std::string &titleId);

struct ClassicOptions
{
	std::string title;       // empty: the disc's
	std::string outputDir;
	Bytes icon;              // icon0.png, 512×512; empty keeps the emulator's
	Bytes background;        // pic0.png / pic1.png, 1920×1080; may be empty
	int64_t now = 0;         // seconds since 1970 (the package's dates)
	std::string maker;       // PkgRequest's
	// The game's settings; empty or false leaves each to the app, which knows
	// what some games need (classic_settings.h).
	bool knownSettings = true; // PS2: the ones the app has for this game
	std::string emulator;    // PS2: one of EmulatorInfo::ps2Dirs
	std::string displayMode; // PS2: "full", "4:3" or "16:9"
	bool widescreen = false; // PS2: the game's 16:9 patch, when there is one
	std::vector<std::string> patches; // PS2: others made for this disc, by GamePatch::name
	std::string pnach;       // PS2: what PCSX2's collection has for this disc (patchFileName), or empty
	std::string pad;         // PS1: "stick" (the left stick as the D-pad) or "analog"
	bool sixtyHertz = false; // PS1: a European game at the speed of the others
	bool skipLogos = false;  // PS1
	std::string script;      // PS1: the path of a Lua script of the user's
	std::vector<std::string> configLines; // the user's own lines, over everything else
	std::string fileName;    // the package's; empty: packageFileName()
	std::function<std::string()> lastFileName; // asked again once it is whole (PkgRequest::lastPath)
};

struct ClassicResult
{
	std::string pkgPath;
	std::string contentId;
	std::string titleId;
	std::string title;
	// What was asked for and is not in the package, each with why.
	std::vector<std::string> leftOut;
	// The same of what the app puts there by itself: the package is what was asked for.
	std::vector<std::string> notes;
};

// "Some-Game_SLUS20946.pkg": letters, digits and dashes only.
std::string packageFileName(const std::string &title, const std::string &titleId);

// Why no package can be made of this disc, or empty.
std::string whyNotConverted(const DiscInfo &disc);

// What goes into the package, without building it (the tests look at it).
bool prepareClassic(const DiscInfo &disc, const EmulatorInfo &emulators,
	const ClassicOptions &options, PkgRequest *request, ClassicResult *result, std::string *error);

// The room a package of these files takes on the disk, a little over: every
// file fills whole blocks of 64 KB, and the package adds its own tables.
uint64_t packageSpaceNeeded(const PkgRequest &request);

// Packs the disc, and with it the others of its game (DiscInfo::moreDiscs).
bool convertClassic(const DiscInfo &disc, const EmulatorInfo &emulators,
	const ClassicOptions &options, const PkgProgress &progress, ClassicResult *result,
	std::string *error);

} // namespace orbislink::fpkg
