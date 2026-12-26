// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A game of the window's library: every package of it in one list, each with a
// mark to choose it or why it does not go to the console. The grouping is
// groupTitles()'s and the reasons are refusalOf()'s, so that what is offered
// here is what whatGoes() lets through.

#include "orbislink/library/install_rules.h"

#include <string>
#include <vector>

namespace orbislink {
namespace library {

struct GamePart
{
	std::vector<std::string> ids; // the same thing in several files: the first is the one that goes; none: only the console has it
	std::string kind;             // "game", "update", "addon"
	std::string title;
	std::string version;
	std::string label; // an add-on's: all that is known of one only the console has
	int64_t size = 0;
	// Empty: it may go. "installed", "queued", "old", "covered" (a newer update
	// here brings it), "nogame", "type".
	std::string why;
	std::string there; // the version the console has, or the update that covers it
	bool chosen = false;
};

struct GameParts
{
	enum class State
	{
		New,       // nothing of it is on the console
		Missing,   // it has the game, or will, and not all of this
		Queued,    // all it lacks is on its way
		Complete,
		NeedsGame, // updates or DLC of a game that is neither here nor there
		Unknown,   // the console was not read
		Refused,   // not for this console
	};
	std::string titleId;
	std::string title;
	State state = State::New;
	bool reach = false; // the game is on the console, or on its way: its extras go without it
	int lacks = 0;      // how many are chosen
	std::vector<GamePart> parts; // games, updates (the newest first), DLC
};

// "new", "missing", "queued", "complete", "nogame", "unknown", "type".
const char *stateCode(GameParts::State state);

struct NamedPackage
{
	std::string id;
	InstallPackage package; // with a title ID, and a game, an update or an add-on
};
std::vector<GameParts> gamesOf(const std::vector<NamedPackage> &packages, const InstallTarget &target);

} // namespace library
} // namespace orbislink
