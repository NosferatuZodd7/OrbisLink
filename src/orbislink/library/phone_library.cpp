// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/phone_library.h"

#include "orbislink/common/util.h"

#include <algorithm>
#include <utility>

namespace orbislink {
namespace library {

namespace {

constexpr std::chrono::seconds kPromised(10);

const char *gameCode(GameThere there)
{
	switch(there)
	{
		case GameThere::Installed: return "installed";
		case GameThere::Queued: return "queued";
		case GameThere::Unknown: return "unknown";
		case GameThere::No: break;
	}
	return "";
}

// Text that is another whenever the list is: every field, none run into the next.
void say(std::string *text, const std::string &field) { *text += std::to_string(field.size()) + ":" + field; }

std::string saysInstalled(const std::vector<InstalledTitle> *titles)
{
	if(!titles)
		return "?";
	std::string text;
	for(const InstalledTitle &title : *titles)
	{
		say(&text, title.titleId);
		say(&text, title.version);
		for(const InstalledPart &part : title.parts)
			say(&text, part.kind + "/" + part.label + "/" + std::to_string(part.size));
	}
	return text;
}

std::string saysQueued(const std::vector<InstallPackage> &queued)
{
	std::string text;
	for(const InstallPackage &one : queued)
		for(const std::string &field : { one.kind, one.titleId, one.title, one.version, one.label, std::to_string(one.size) })
			say(&text, field);
	return text;
}

} // namespace

const char *refusalText(Refusal refusal)
{
	switch(refusal)
	{
		case Refusal::Installed: return "already installed on that console";
		case Refusal::Queued: return "already in the queue";
		case Refusal::Older: return "that console has a newer version";
		case Refusal::OnlyPs5: return "only for PS5";
		case Refusal::NoGame: return "the game is not on that console";
		case Refusal::NoRoom: return "Not enough space on the console";
		case Refusal::None: break;
	}
	return "";
}

InstallPackage packageOf(const SharedItem &item)
{
	InstallPackage package;
	package.kind = item.kind;
	package.titleId = item.titleId;
	package.title = item.title;
	package.version = item.version;
	package.label = item.label;
	package.platform = item.platform;
	package.size = item.size;
	return package;
}

PhoneLibrary::PhoneLibrary(const SharedFolders &folders) : folders_(folders) {}

void PhoneLibrary::setConsole(const Console &console)
{
	const std::lock_guard<std::mutex> lock(mutex_);
	const bool other = console.id != console_.id;
	if(other)
	{
		installed_.reset();
		installedSays_ = saysInstalled(nullptr);
		queued_.clear();
		queuedSays_.clear();
		promised_.clear();
	}
	// The list says nothing of its room, nor of whether it is on.
	if(other || console.platform != console_.platform)
		++changes_;
	console_ = console;
}

void PhoneLibrary::setInstalled(const std::string &console, std::shared_ptr<const std::vector<InstalledTitle>> titles)
{
	std::string says = saysInstalled(titles.get());
	const std::lock_guard<std::mutex> lock(mutex_);
	if(console != console_.id)
		return;
	installed_ = std::move(titles);
	if(says != installedSays_)
		++changes_;
	installedSays_ = std::move(says);
}

void PhoneLibrary::setQueue(std::vector<InstallPackage> queued)
{
	std::string says = saysQueued(queued);
	const std::lock_guard<std::mutex> lock(mutex_);
	queued_ = std::move(queued);
	const auto now = std::chrono::steady_clock::now();
	promised_.erase(std::remove_if(promised_.begin(), promised_.end(), [&](const Promised &one) {
		InstallTarget there;
		there.queued = queued_;
		return one.until <= now || refusalOf(one.package, there) == Refusal::Queued;
	}), promised_.end());
	if(says != queuedSays_)
		++changes_;
	queuedSays_ = std::move(says);
}

InstallTarget PhoneLibrary::target() const
{
	InstallTarget target;
	target.platform = console_.platform;
	target.installed = installed_.get();
	target.queued = queued_;
	const auto now = std::chrono::steady_clock::now();
	for(const Promised &one : promised_)
		if(one.until > now)
			target.queued.push_back(one.package);
	target.freeBytes = console_.freeBytes;
	return target;
}

std::string PhoneLibrary::rev(const std::string &folders) const { return folders + "." + std::to_string(changes_); }

Json PhoneLibrary::listing() const
{
	Json list = folders_.listing();
	const std::string folders = list["rev"].toString();
	const std::map<std::string, SharedItem> known = [this]() {
		std::map<std::string, SharedItem> items;
		for(SharedItem &item : folders_.items())
		{
			std::string id = item.id;
			items.emplace(std::move(id), std::move(item));
		}
		return items;
	}();

	std::string now;
	InstallTarget all;
	std::shared_ptr<const std::vector<InstalledTitle>> titles; // kept while `all` points at it
	{
		const std::lock_guard<std::mutex> lock(mutex_);
		now = rev(folders);
		if(listed_ && listedAs_ == now)
			return *listed_;
		all = target();
		titles = installed_;
	}

	// Of each title only what is its own, so that a long list is not looked
	// through whole for every item.
	std::map<std::string, std::vector<InstalledTitle>> installed;
	std::map<std::string, std::vector<InstallPackage>> queued;
	if(titles)
		for(const InstalledTitle &title : *titles)
			installed[toLower(title.titleId)].push_back(title);
	for(const InstallPackage &one : all.queued)
		queued[toLower(one.titleId)].push_back(one);
	static const std::vector<InstalledTitle> kNone;

	Json items = Json::makeArray();
	for(const Json &from : list["items"].items())
	{
		Json item = from;
		const auto shared = known.find(from["id"].toString());
		if(shared != known.end())
		{
			const std::string title = toLower(shared->second.titleId);
			const auto here = installed.find(title);
			const auto coming = queued.find(title);
			InstallTarget target;
			target.platform = all.platform;
			target.installed = !titles ? nullptr : here == installed.end() ? &kNone : &here->second;
			if(coming != queued.end())
				target.queued = coming->second;
			// Without its game is for the page to say, with the whole of the game in sight.
			const Refusal refusal = refusalOf(packageOf(shared->second), target);
			item.set("refusal", Json::fromString(refusal == Refusal::NoGame ? "" : refusalCode(refusal)));
			item.set("game", Json::fromString(gameCode(gameThere(shared->second.titleId, target))));
		}
		items.push(item);
	}
	list.set("items", items);
	list.set("rev", Json::fromString(now));

	const std::lock_guard<std::mutex> lock(mutex_);
	listedAs_ = now;
	listed_ = std::make_shared<const Json>(list);
	return list;
}

Json PhoneLibrary::summary() const
{
	Json value = folders_.summary();
	const std::lock_guard<std::mutex> lock(mutex_);
	value.set("rev", Json::fromString(rev(value["rev"].toString())));
	return value;
}

PhoneLibrary::Order PhoneLibrary::order(const std::string &console, const std::vector<std::string> &ids)
{
	Order order;
	std::vector<SharedItem> asked;
	std::vector<InstallPackage> packages;
	for(const std::string &id : ids)
	{
		SharedItem item;
		if(!folders_.resolve(id, &item, &order.error))
		{
			order.unknown = true;
			return order;
		}
		packages.push_back(packageOf(item));
		asked.push_back(std::move(item));
	}

	const std::lock_guard<std::mutex> lock(mutex_);
	if(console_.id.empty() || console != console_.id)
	{
		order.unknown = true;
		order.error = "the PC is connected to another console";
		return order;
	}
	if(!console_.on)
	{
		order.error = "The console is off or not on the network.";
		return order;
	}
	const InstallPlan plan = whatGoes(packages, target());
	order.error = refusalText(plan.nothing);
	for(const size_t place : plan.goes)
	{
		order.goes.push_back(asked[place]);
		promised_.push_back({ packages[place], std::chrono::steady_clock::now() + kPromised });
	}
	return order;
}

Refusal PhoneLibrary::refusal(const InstallPackage &package, const std::vector<InstallPackage> &along) const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	return refusalOf(package, target(), along);
}

PhoneLibrary::Face PhoneLibrary::face(const std::string &titleId) const
{
	const std::string folders = folders_.summary()["rev"].toString();
	std::shared_ptr<const std::map<std::string, Face>> faces;
	std::shared_ptr<const std::vector<InstalledTitle>> titles;
	std::string now;
	{
		const std::lock_guard<std::mutex> lock(mutex_);
		now = rev(folders);
		if(facesOf_ == now)
			faces = faces_;
		titles = installed_;
	}
	if(!faces)
	{
		std::map<std::string, Face> made;
		std::map<std::string, int> from; // whose name it is: the game's is the best, then its update's
		for(const SharedItem &item : folders_.items())
		{
			const int rank = item.kind == "game" || item.kind == "disc" ? 3 : item.kind == "update" ? 1 : 0;
			if(item.titleId.empty() || rank == 0)
				continue;
			const std::string key = toLower(item.titleId);
			Face &face = made[key];
			if(rank > from[key])
			{
				from[key] = rank;
				face.title = item.title;
			}
			if(!item.cover.empty() && (face.cover.empty() || rank == 3))
			{
				face.id = item.id;
				face.cover = item.cover;
			}
		}
		if(titles)
			for(const InstalledTitle &title : *titles)
				if(!title.title.empty() && from[toLower(title.titleId)] < 2)
					made[toLower(title.titleId)].title = title.title;
		faces = std::make_shared<const std::map<std::string, Face>>(std::move(made));
		const std::lock_guard<std::mutex> lock(mutex_);
		facesOf_ = now;
		faces_ = faces;
	}
	const auto found = faces->find(toLower(titleId));
	return found == faces->end() ? Face() : found->second;
}

} // namespace library
} // namespace orbislink
