// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/title_groups.h"

#include "orbislink/common/util.h"

#include <algorithm>
#include <map>
#include <set>

namespace orbislink {
namespace library {

namespace {

bool newer(const GroupPart &a, const GroupPart &b) { return compareVersions(a.version, b.version) > 0; }

// The same thing in another file: a DLC by its label, or by its name too where
// it has none; the rest by version and size.
bool same(const GroupPart &a, const GroupPart &b, bool dlc)
{
	return dlc && !a.label.empty() ? toLower(a.label) == toLower(b.label)
								   : a.label == b.label && a.size == b.size && compareVersions(a.version, b.version) == 0
			&& (!dlc || a.title == b.title);
}

void add(std::vector<GroupPart> *parts, const GroupPart &part, bool dlc)
{
	const auto twin = std::find_if(parts->begin(), parts->end(),
		[&](const GroupPart &other) { return same(other, part, dlc); });
	if(twin == parts->end())
		parts->push_back(part);
	else if(dlc && newer(part, *twin))
		*twin = part;
}

// What the console has of it: marked where it is here too, else added.
void mark(TitleGroup *group, const InstalledTitle &title)
{
	for(const InstalledPart &have : title.parts)
	{
		const bool dlc = have.kind == "addon";
		if(have.kind == "app")
			group->installed = true;
		std::vector<GroupPart> &parts = dlc ? group->dlc : have.kind == "patch" ? group->updates : group->games;
		bool here = false;
		for(GroupPart &part : parts)
			// A game goes by its title ID alone, an update by its version; by
			// its size only when one of the two does not say it.
			if(have.kind == "app" || (dlc ? toLower(part.label) == toLower(have.label)
					: part.version.empty() || title.version.empty() ? part.size == have.size
																	: compareVersions(part.version, title.version) == 0))
				here = part.installed = true;
		if(here)
			continue;
		GroupPart part;
		part.version = have.kind == "patch" ? title.version : std::string();
		part.label = have.label;
		part.size = have.size;
		part.installed = true;
		parts.push_back(part);
	}
	// What the console lists is there, also when none of its files says "app": one it
	// starts by itself, or whose folder did not open.
	group->installed = true;
	for(GroupPart &part : group->games)
		part.installed = true;
}

void choose(TitleGroup *group, const std::string &installedVersion, bool known)
{
	const bool gameHere = std::any_of(group->games.begin(), group->games.end(),
		[](const GroupPart &part) { return !part.id.empty(); });
	if(known && !group->installed && !gameHere)
	{
		group->state = TitleGroup::State::NeedsGame;
		return;
	}
	if(!group->installed && gameHere)
		group->games.front().chosen = true;
	const std::string version = group->installed || !gameHere ? installedVersion : group->games.front().version;
	if(!group->updates.empty())
	{
		GroupPart &newest = group->updates.front();
		newest.chosen = !newest.id.empty() && !newest.installed && compareVersions(newest.version, version) > 0;
	}
	for(GroupPart &part : group->dlc)
		part.chosen = !part.id.empty() && !part.installed;
	group->state = !known ? TitleGroup::State::Unknown
		: group->chosen().empty() ? TitleGroup::State::Complete : TitleGroup::State::Ready;
}

} // namespace

std::vector<std::string> TitleGroup::chosen() const
{
	std::vector<std::string> ids;
	for(const std::vector<GroupPart> *parts : { &games, &updates, &dlc })
		for(const GroupPart &part : *parts)
			if(part.chosen)
				ids.push_back(part.id);
	return ids;
}

std::vector<TitleGroup> groupTitles(const std::vector<GroupPackage> &packages,
	const std::vector<InstalledTitle> *installed)
{
	std::map<std::string, const InstalledTitle *> onConsole;
	if(installed)
		for(const InstalledTitle &title : *installed)
			onConsole.emplace(toLower(title.titleId), &title);

	std::vector<TitleGroup> groups;
	std::map<std::string, size_t> places;
	std::set<size_t> named; // the groups with their game's own name
	for(const GroupPackage &package : packages)
	{
		GroupPart part;
		part.id = package.id;
		part.title = package.title;
		part.version = package.version;
		part.label = package.label;
		part.size = package.size;
		const bool game = package.kind == "game", update = package.kind == "update", dlc = package.kind == "dlc";
		if(package.titleId.empty() || !(game || update || dlc))
		{
			TitleGroup alone;
			alone.title = package.title;
			part.chosen = true;
			alone.games.push_back(part);
			groups.push_back(alone);
			continue;
		}
		const auto place = places.emplace(toLower(package.titleId), groups.size());
		if(place.second)
		{
			groups.emplace_back();
			groups.back().titleId = package.titleId;
		}
		TitleGroup &group = groups[place.first->second];
		// The first copy of the game that says a name names it, then the first
		// update that does; a DLC's name is not it.
		if(!package.title.empty() && !dlc && ((game && named.insert(place.first->second).second) || group.title.empty()))
			group.title = package.title;
		add(game ? &group.games : update ? &group.updates : &group.dlc, part, dlc);
	}

	for(TitleGroup &group : groups)
	{
		if(group.titleId.empty())
			continue;
		const auto title = onConsole.find(toLower(group.titleId));
		if(title != onConsole.end())
		{
			mark(&group, *title->second);
			if(group.title.empty())
				group.title = title->second->title;
		}
		if(group.title.empty())
			group.title = group.titleId;
		std::stable_sort(group.games.begin(), group.games.end(), newer);
		std::stable_sort(group.updates.begin(), group.updates.end(), newer);
		choose(&group, title == onConsole.end() ? std::string() : title->second->version, installed != nullptr);
	}
	return groups;
}

} // namespace library
} // namespace orbislink
