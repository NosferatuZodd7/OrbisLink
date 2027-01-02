// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/game_parts.h"

#include "orbislink/common/util.h"
#include "orbislink/library/title_groups.h"

#include <algorithm>
#include <map>

namespace orbislink {
namespace library {

const char *stateCode(GameParts::State state)
{
	switch(state)
	{
		case GameParts::State::New: return "new";
		case GameParts::State::Missing: return "missing";
		case GameParts::State::Queued: return "queued";
		case GameParts::State::Complete: return "complete";
		case GameParts::State::NeedsGame: return "nogame";
		case GameParts::State::Unknown: return "unknown";
		case GameParts::State::Refused: return "type";
	}
	return "";
}

std::vector<GameParts> gamesOf(const std::vector<NamedPackage> &packages, const InstallTarget &target)
{
	std::vector<GroupPackage> plain;
	std::map<std::string, const NamedPackage *> byId;
	// Of each title only what is its own, so that a long list is not gone through whole for every game.
	std::map<std::string, std::vector<const NamedPackage *>> ofTitle;
	std::map<std::string, std::vector<InstalledTitle>> has;
	std::map<std::string, std::vector<InstallPackage>> queued;
	if(target.installed)
		for(const InstalledTitle &title : *target.installed)
			has[toLower(title.titleId)].push_back(title);
	for(const InstallPackage &one : target.queued)
		queued[toLower(one.titleId)].push_back(one);
	for(const NamedPackage &one : packages)
	{
		const InstallPackage &package = one.package;
		plain.push_back({ one.id, package.kind == "addon" ? "dlc" : package.kind, package.titleId, package.title,
			package.version, package.label, package.size });
		byId[one.id] = &one;
		ofTitle[toLower(package.titleId)].push_back(&one);
	}
	std::vector<GameParts> games;
	for(const TitleGroup &group : groupTitles(plain, target.installed))
	{
		const std::string titleId = toLower(group.titleId);
		InstallTarget own = target;
		own.installed = target.installed ? &has[titleId] : nullptr;
		own.queued = queued[titleId];
		GameParts game;
		game.titleId = group.titleId;
		game.title = group.title;
		std::vector<InstallPackage> along;
		for(const GroupPart &part : group.games)
			if(!part.id.empty())
				along.push_back(byId[part.id]->package);
		const GameThere there = gameThere(group.titleId, own);
		game.reach = there == GameThere::Installed || there == GameThere::Queued;
		std::string installed;
		for(const InstalledTitle &title : has[titleId])
			installed = title.version;

		std::string going; // the version of the game that goes, or of the update
		const auto add = [&](const std::vector<GroupPart> &from, const char *kind) {
			bool taken = false;
			for(const GroupPart &one : from)
			{
				GamePart part;
				part.kind = kind;
				part.title = one.title;
				part.version = one.version;
				part.label = one.label;
				part.size = one.size;
				if(one.id.empty())
					part.why = "installed";
				else
				{
					const InstallPackage &package = byId[one.id]->package;
					part.ids.push_back(one.id);
					part.why = refusalCode(refusalOf(package, own, along));
					if(package.kind == "update")
					{
						part.there = installed;
						// Of two with no version neither is known to bring the other.
						if(part.why.empty() && !going.empty() && (taken || !part.version.empty()) && compareVersions(going, part.version) >= 0)
						{
							part.why = "covered";
							part.there = going;
						}
					}
					part.chosen = part.why.empty() && (!taken || package.kind != "game"); // one copy of the game is enough
					taken = taken || part.chosen;
					if(part.chosen && package.kind != "addon")
						going = part.version;
				}
				game.lacks += part.chosen ? 1 : 0;
				game.parts.push_back(part);
			}
		};
		add(group.games, "game");
		add(group.updates, "update");
		// The older one there is said by the one that goes over it.
		if(std::any_of(game.parts.begin(), game.parts.end(), [](const GamePart &part) { return part.kind == "update" && part.chosen; }))
			game.parts.erase(std::remove_if(game.parts.begin(), game.parts.end(),
				[](const GamePart &part) { return part.kind == "update" && part.ids.empty(); }), game.parts.end());
		add(group.dlc, "addon");
		// The copies groupTitles() counted once.
		for(const NamedPackage *const copy : ofTitle[titleId])
		{
			const NamedPackage &one = *copy;
			if(std::any_of(game.parts.begin(), game.parts.end(), [&](const GamePart &part) {
					   return std::find(part.ids.begin(), part.ids.end(), one.id) != part.ids.end();
				   }))
				continue;
			const auto twin = std::find_if(game.parts.begin(), game.parts.end(), [&](const GamePart &part) {
				if(part.ids.empty() || part.kind != one.package.kind)
					return false;
				const InstallPackage &other = byId[part.ids.front()]->package;
				return part.kind == "addon" && !other.label.empty() ? toLower(other.label) == toLower(one.package.label)
					: other.size == one.package.size && compareVersions(other.version, one.package.version) == 0;
			});
			if(twin != game.parts.end())
				twin->ids.push_back(one.id);
		}

		const auto any = [&game](const char *why) {
			return std::any_of(game.parts.begin(), game.parts.end(), [why](const GamePart &part) { return part.why == why; });
		};
		using State = GameParts::State;
		game.state = any("nogame") ? State::NeedsGame
			: game.lacks > 0 ? (!target.installed ? State::Unknown : game.reach ? State::Missing : State::New)
			: any("queued") ? State::Queued
			: any("type") ? State::Refused
			: target.installed ? State::Complete : State::Unknown;
		games.push_back(std::move(game));
	}
	return games;
}

} // namespace library
} // namespace orbislink
