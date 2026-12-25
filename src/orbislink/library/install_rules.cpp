// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/install_rules.h"

#include "orbislink/common/util.h"

#include <algorithm>

namespace orbislink {
namespace library {

namespace {

bool sameId(const std::string &a, const std::string &b) { return !a.empty() && toLower(a) == toLower(b); }

bool extra(const InstallPackage &package) { return package.kind == "update" || package.kind == "addon"; }

bool whole(const InstallPackage &package) { return package.kind == "game" || package.kind == "disc"; }

int order(const InstallPackage &package) { return package.kind == "update" ? 1 : package.kind == "addon" ? 2 : 0; }

const InstalledTitle *find(const InstallTarget &target, const std::string &titleId)
{
	if(!target.installed)
		return nullptr;
	const auto found = std::find_if(target.installed->begin(), target.installed->end(),
		[&](const InstalledTitle &title) { return sameId(title.titleId, titleId); });
	return found == target.installed->end() ? nullptr : &*found;
}

// The same thing, maybe in another file. Where one of the two versions is not
// known, an update of the same size is the same one, as in pendingExtras().
bool same(const InstallPackage &a, const InstallPackage &b)
{
	if(whole(a) && whole(b) && sameId(a.titleId, b.titleId))
		return true; // it goes by its title ID alone
	if(a.kind != b.kind || toLower(a.titleId) != toLower(b.titleId))
		return false;
	if(a.kind == "update")
		return a.version.empty() || b.version.empty() ? a.size == b.size : compareVersions(a.version, b.version) == 0;
	if(a.kind == "addon")
		return a.label.empty() || b.label.empty() ? a.title == b.title && a.size == b.size
												  : toLower(a.label) == toLower(b.label);
	return a.title == b.title && a.size == b.size; // a theme often says no version
}

// Of these two only `other` goes: it is a newer one of the same thing, and an
// update without a version may be older than any other.
bool newer(const InstallPackage &other, const InstallPackage &package)
{
	const bool rivals = package.kind == "update" ? other.kind == "update" && sameId(other.titleId, package.titleId)
												 : same(package, other);
	return rivals && compareVersions(other.version, package.version) > 0;
}

bool installedThere(const InstallPackage &package, const InstalledTitle &title)
{
	// What the console lists is there, also when none of its files can be read.
	if(whole(package))
		return true;
	return extra(package) && std::any_of(title.parts.begin(), title.parts.end(), [&](const InstalledPart &part) {
		if(package.kind == "addon")
			return part.kind == "addon" && !package.label.empty() && toLower(part.label) == toLower(package.label);
		return part.kind == "patch"
			&& (package.version.empty() || title.version.empty() ? part.size == package.size
																 : compareVersions(package.version, title.version) == 0);
	});
}

} // namespace

bool canBeSeen(const InstallPackage &package)
{
	return whole(package) || package.kind == "update" || (package.kind == "addon" && !package.label.empty());
}

const char *refusalCode(Refusal refusal)
{
	switch(refusal)
	{
		case Refusal::Installed: return "installed";
		case Refusal::Queued: return "queued";
		case Refusal::Older: return "old";
		case Refusal::OnlyPs5: return "type";
		case Refusal::NoGame: return "nogame";
		case Refusal::NoRoom: return "space";
		case Refusal::None: break;
	}
	return "";
}

GameThere gameThere(const std::string &titleId, const InstallTarget &target)
{
	if(find(target, titleId))
		return GameThere::Installed;
	if(std::any_of(target.queued.begin(), target.queued.end(),
		   [&](const InstallPackage &other) { return whole(other) && sameId(other.titleId, titleId); }))
		return GameThere::Queued;
	return target.installed ? GameThere::No : GameThere::Unknown;
}

Refusal refusalOf(const InstallPackage &package, const InstallTarget &target, const std::vector<InstallPackage> &along)
{
	if(package.platform == "ps5" && target.platform == "ps4")
		return Refusal::OnlyPs5;
	const InstalledTitle *title = find(target, package.titleId);
	if(title && installedThere(package, *title))
		return Refusal::Installed;
	if(std::any_of(target.queued.begin(), target.queued.end(),
		   [&](const InstallPackage &other) { return same(package, other); }))
		return Refusal::Queued;
	if(package.kind == "update" && !package.version.empty())
	{
		// A game whose own version is as new needs no such update either.
		const int there = title && !title->version.empty() ? compareVersions(title->version, package.version) : -1;
		if(there >= 0)
			return there == 0 ? Refusal::Installed : Refusal::Older;
		for(const InstallPackage &other : target.queued)
			if((other.kind == "update" || whole(other)) && sameId(other.titleId, package.titleId) && !other.version.empty())
			{
				const int ahead = compareVersions(other.version, package.version);
				if(ahead >= 0)
					return ahead == 0 ? Refusal::Queued : Refusal::Older;
			}
	}
	// One without a version, after another that says it.
	if(std::any_of(target.queued.begin(), target.queued.end(),
		   [&](const InstallPackage &other) { return newer(other, package); }))
		return Refusal::Older;
	if(extra(package) && gameThere(package.titleId, target) == GameThere::No
		&& std::none_of(along.begin(), along.end(),
			[&](const InstallPackage &other) { return whole(other) && sameId(other.titleId, package.titleId); }))
		return Refusal::NoGame;
	return Refusal::None;
}

InstallPlan whatGoes(const std::vector<InstallPackage> &asked, const InstallTarget &target)
{
	InstallPlan plan;
	int64_t size = 0;
	InstallTarget after = target; // with what goes already in its queue: the same thing asked twice goes once
	std::vector<size_t> places(asked.size());
	for(size_t i = 0; i < places.size(); ++i)
		places[i] = i;
	std::stable_sort(places.begin(), places.end(), [&](size_t a, size_t b) { return order(asked[a]) < order(asked[b]); });
	plan.each.resize(asked.size(), Refusal::None);
	for(const size_t place : places)
	{
		plan.each[place] = refusalOf(asked[place], after);
		if(plan.each[place] == Refusal::None && std::any_of(asked.begin(), asked.end(), [&](const InstallPackage &other) {
			   return newer(other, asked[place]) && refusalOf(other, after) == Refusal::None;
		   }))
			plan.each[place] = Refusal::Older;
		if(plan.each[place] != Refusal::None)
			continue;
		plan.goes.push_back(place);
		after.queued.push_back(asked[place]);
		size += asked[place].size;
	}
	int64_t queued = 0;
	for(const InstallPackage &other : target.queued)
		queued += other.size;
	if(!plan.goes.empty() && target.freeBytes >= 0 && size > target.freeBytes - queued)
	{
		plan.missingBytes = size - (target.freeBytes - queued); // what is queued may not fit by itself already
		plan.nothing = Refusal::NoRoom;
		plan.goes.clear();
	}
	else if(plan.goes.empty())
		// Something other than "it is there" says more, when there is one.
		for(const Refusal refusal : plan.each)
			if(plan.nothing == Refusal::None || plan.nothing == Refusal::Installed)
				plan.nothing = refusal;
	return plan;
}

} // namespace library
} // namespace orbislink
