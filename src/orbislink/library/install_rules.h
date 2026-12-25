// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What may go to a console, whoever asks and by whichever door: the library,
// a file received from a phone, a job tried again. What is installed there or
// on its way is not sent a second time, and an update or a DLC goes nowhere
// without its game. The rules are in tools/phone-drawing/RULES.md.

#include "orbislink/library/installed_titles.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace orbislink {
namespace library {

struct InstallPackage
{
	std::string kind;     // "game", "disc" (made into one), "update", "addon"; anything else stands by itself
	std::string titleId;
	std::string title;    // tells two add-ons apart where one has no label
	std::string version;
	std::string label;    // an add-on's: contentLabel()
	std::string platform; // "ps4", "ps5"; empty when not known
	int64_t size = 0;
};

// One console as it is now.
struct InstallTarget
{
	std::string platform; // "ps4", "ps5"; empty when not known
	// What is installed; null when it could not be read, which is not nothing.
	const std::vector<InstalledTitle> *installed = nullptr;
	std::vector<InstallPackage> queued; // waiting for this console, or going there now
	int64_t freeBytes = -1;             // -1: not known
};

enum class Refusal
{
	None,
	Installed,
	Queued,
	Older,   // the console has a newer one, or one is on its way or goes with it
	OnlyPs5, // a PS5 package, for a PS4
	NoGame,  // an update or a DLC of a game that is neither there, nor on its way, nor goes with it
	NoRoom,
};
// As the phone page reads it: "", "installed", "queued", "old", "type", "nogame", "space".
const char *refusalCode(Refusal refusal);

// Whether what a console says it has can show this: of a theme it says nothing.
bool canBeSeen(const InstallPackage &package);

enum class GameThere
{
	No,
	Installed,
	Queued,
	Unknown, // the console was not read
};
GameThere gameThere(const std::string &titleId, const InstallTarget &target);

// Why this one does not go; `along` is what was asked for together with it.
// Room is not looked at: it is a matter of all that goes (whatGoes).
Refusal refusalOf(const InstallPackage &package, const InstallTarget &target,
	const std::vector<InstallPackage> &along = {});

struct InstallPlan
{
	std::vector<size_t> goes;      // places in what was asked, in the order that installs: game, update, DLC
	std::vector<Refusal> each;     // for each one asked, in the order they were asked
	Refusal nothing = Refusal::None; // why none goes; None when some does
	int64_t missingBytes = 0;      // with NoRoom: how much more room it needs
};
InstallPlan whatGoes(const std::vector<InstallPackage> &asked, const InstallTarget &target);

} // namespace library
} // namespace orbislink
