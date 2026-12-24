// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A game is one entry of a library: the game, its updates and its DLC, never
// apart. The same rule in this app's window, on the phone page and in the TV
// app, held to one table of cases: tests/fixtures/title_groups.tsv.

#include "orbislink/library/installed_titles.h"

#include <cstdint>
#include <string>
#include <vector>

namespace orbislink {
namespace library {

// A package that can be installed, as its header says.
struct GroupPackage
{
	std::string id;      // the caller's: a path, a shared item's identifier
	std::string kind;    // "game", "update", "dlc"; anything else is an entry of its own
	std::string titleId; // "CUSA00001"; without one it is an entry of its own too
	std::string title;   // a DLC's is its own name, not the game's
	std::string version;
	std::string label;   // a DLC's: contentLabel()
	int64_t size = 0;
};

struct GroupPart
{
	std::string id;      // empty: the console has it, this side has no package of it
	std::string title;
	std::string version;
	std::string label;
	int64_t size = 0;
	bool installed = false;
	bool chosen = false; // what the console lacks: ticked when the list opens
};

struct TitleGroup
{
	enum class State
	{
		Ready,
		Complete,  // nothing here that the console lacks
		NeedsGame, // an update or DLC of a game that is neither here nor on the console
		Unknown,   // what the console has was not read: nothing is said to be installed or missing
	};
	std::string titleId; // empty for an entry of its own
	std::string title;
	State state = State::Ready;
	bool installed = false;         // the game is on the console
	std::vector<GroupPart> games;   // the newest first; more than one is copies of it
	std::vector<GroupPart> updates; // the newest first: it brings all the ones before it
	std::vector<GroupPart> dlc;     // in the order they came
	// What is chosen, in the only order that installs: game, update, DLC.
	std::vector<std::string> chosen() const;
};

// In the order their first package came. Regions of a game have title IDs of
// their own and are not joined; the same DLC, update or game twice counts once.
// `installed` null: not known (the console is off, or its FTP does not answer),
// which is not the same as a console with nothing on it.
std::vector<TitleGroup> groupTitles(const std::vector<GroupPackage> &packages,
	const std::vector<InstalledTitle> *installed);

} // namespace library
} // namespace orbislink
