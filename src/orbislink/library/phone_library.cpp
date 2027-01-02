// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/phone_library.h"

#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace orbislink {
namespace library {

namespace {

// The queue did not take what was asked for, if it says nothing of it by then.
constexpr std::chrono::seconds kPromised(10);
constexpr const char *kOtherConsole = "the PC is connected to another console";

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
		for(const std::string &kind : title.unread)
			say(&text, "?" + kind);
	}
	return text;
}

bool unread(const InstalledTitle &title, const std::string &kind, const std::string &label)
{
	return title.unread.count(kind) != 0 || title.unread.count(kind + "/" + label) != 0;
}

// What `titles` could not say of a game, as it was known before.
std::shared_ptr<const std::vector<InstalledTitle>> filledIn(std::shared_ptr<const std::vector<InstalledTitle>> titles,
	const std::vector<InstalledTitle> *before)
{
	if(!titles || !before || std::all_of(titles->begin(), titles->end(), [](const InstalledTitle &one) { return one.unread.empty(); }))
		return titles;
	auto filled = std::make_shared<std::vector<InstalledTitle>>(*titles);
	for(InstalledTitle &title : *filled)
	{
		const auto was = std::find_if(before->begin(), before->end(), [&](const InstalledTitle &one) { return one.titleId == title.titleId; });
		if(title.unread.empty() || was == before->end())
			continue;
		for(const InstalledPart &part : was->parts)
			if(unread(title, part.kind, part.label) && std::none_of(title.parts.begin(), title.parts.end(),
				   [&part](const InstalledPart &one) { return one.path == part.path && one.kind == part.kind && one.label == part.label; }))
				title.parts.push_back(part);
	}
	return filled;
}

// Whether the console was not able to say if it has this. What was known of it
// before says so by itself.
bool unsure(const InstallPackage &package, const std::vector<InstalledTitle> *titles)
{
	return titles && std::any_of(titles->begin(), titles->end(), [&](const InstalledTitle &one) {
		return toLower(one.titleId) == toLower(package.titleId)
			&& ((package.kind == "addon" && unread(one, "addon", package.label))
				// A version, when there is one, says it without the folder.
				|| (package.kind == "update" && (package.version.empty() || one.version.empty()) && unread(one, "patch", {})));
	});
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
		case Refusal::Installed: return QT_TRANSLATE_NOOP("Messages", "already installed on that console");
		case Refusal::Queued: return QT_TRANSLATE_NOOP("Messages", "already in the queue");
		case Refusal::Older: return QT_TRANSLATE_NOOP("Messages", "that console has a newer version");
		case Refusal::OnlyPs5: return QT_TRANSLATE_NOOP("Messages", "only for PS5");
		case Refusal::NoGame: return QT_TRANSLATE_NOOP("Messages", "the game is not on that console");
		case Refusal::NoRoom: return QT_TRANSLATE_NOOP("Messages", "Not enough space on the console");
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
		freeBytes_ = -1;
		queued_.clear();
		queuedSays_.clear();
		coming_.clear();
		open_.clear();
		failed_.clear();
		orders_.clear();
	}
	// The list does not say whether it is on.
	if(other || console.platform != console_.platform)
		++changes_;
	console_ = console;
}

void PhoneLibrary::setInstalled(const std::string &console, std::shared_ptr<const std::vector<InstalledTitle>> titles,
	int64_t freeBytes)
{
	const std::lock_guard<std::mutex> lock(mutex_);
	if(console != console_.id)
		return;
	installed_ = filledIn(std::move(titles), installed_.get());
	std::string says = saysInstalled(installed_.get());
	freeBytes_ = freeBytes;
	if(says != installedSays_)
		++changes_;
	installedSays_ = std::move(says);
	if(!installed_)
		return;
	InstallTarget there;
	there.installed = installed_.get();
	const size_t before = coming_.size();
	coming_.erase(std::remove_if(coming_.begin(), coming_.end(), [&there](const Coming &one) {
		const Refusal refusal = refusalOf(one.package, there);
		return one.arrived && (refusal == Refusal::Installed || refusal == Refusal::Older || !canBeSeen(one.package));
	}), coming_.end());
	if(coming_.size() != before)
		++changes_;
}

void PhoneLibrary::setJobs(const std::vector<Job> &jobs, bool readable, std::chrono::steady_clock::time_point now)
{
	const std::lock_guard<std::mutex> lock(mutex_);
	std::vector<InstallPackage> queued, settled;
	std::set<std::string> open, known;
	std::map<std::string, std::string> openOrder; // of each title
	failed_.clear();
	for(const Job &job : jobs)
		if(job.state == Job::State::Open && !job.package.titleId.empty() && orders_.count(job.id))
			openOrder.emplace(toLower(job.package.titleId), orders_[job.id]);
	const auto promised = [this](const InstallPackage &package) {
		InstallTarget it;
		it.queued = { package };
		return std::any_of(coming_.begin(), coming_.end(), [&it](const Coming &one) {
			return !one.arrived && refusalOf(one.package, it) == Refusal::Queued;
		});
	};
	for(const Job &job : jobs)
	{
		known.insert(job.id);
		// What was asked for a moment ago, over before it was seen open.
		const bool quick = !orders_.count(job.id) && job.state != Job::State::Open && promised(job.package);
		if(quick)
			settled.push_back(job.package);
		if(!orders_.count(job.id))
		{
			// New: with what is open of its game, or that came at the same time. One
			// that had ended when it was first seen may be from any day: by itself.
			const std::string fresh = "o" + std::to_string(nextOrder_++);
			orders_[job.id] = job.package.titleId.empty() || job.state != Job::State::Open
				? fresh : openOrder.emplace(toLower(job.package.titleId), fresh).first->second;
		}
		if(job.state == Job::State::Open)
		{
			open.insert(job.id);
			queued.push_back(job.package);
		}
		else if(job.state == Job::State::Failed)
			failed_[job.id] = job;
		else if(quick || open_.count(job.id))
			coming_.push_back({ job.package, now + kArrives, true });
	}
	for(auto it = orders_.begin(); it != orders_.end();)
		it = known.count(it->first) ? std::next(it) : orders_.erase(it);
	open_ = std::move(open);

	std::string says = saysQueued(queued);
	queued_ = std::move(queued);
	if(says != queuedSays_)
		++changes_;
	queuedSays_ = std::move(says);
	InstallTarget there, over;
	there.queued = queued_;
	over.queued = std::move(settled);
	for(Coming &one : coming_)
		if(one.arrived && !readable)
			one.until = now + kArrives;
	const size_t before = coming_.size();
	coming_.erase(std::remove_if(coming_.begin(), coming_.end(), [&](const Coming &one) {
		// A job of the same thing stands for it: what was copied there is then installed.
		return one.until <= now || refusalOf(one.package, there) == Refusal::Queued
			|| (!one.arrived && refusalOf(one.package, over) == Refusal::Queued);
	}), coming_.end());
	if(coming_.size() != before)
		++changes_;
}

bool PhoneLibrary::arrivals() const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	return std::any_of(coming_.begin(), coming_.end(), [](const Coming &one) { return one.arrived; });
}

std::string PhoneLibrary::orderOf(const std::string &jobId) const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	const auto order = orders_.find(jobId);
	return order == orders_.end() ? std::string() : order->second;
}

bool PhoneLibrary::again(const std::string &jobId) const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	const auto job = failed_.find(jobId), none = failed_.end();
	if(job == none)
		return false;
	std::vector<InstallPackage> along;
	for(const auto &[id, other] : failed_)
		if(orders_.at(id) == orders_.at(jobId))
			along.push_back(other.package);
	return refusalOf(job->second.package, target(), along) == Refusal::None;
}

InstallTarget PhoneLibrary::target() const
{
	InstallTarget target;
	target.platform = console_.platform;
	target.installed = installed_.get();
	target.queued = queued_;
	const auto now = std::chrono::steady_clock::now();
	for(const Coming &one : coming_)
		if(one.until > now)
			target.queued.push_back(one.package);
	target.freeBytes = freeBytes_;
	return target;
}

int64_t PhoneLibrary::room() const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	int64_t room = freeBytes_;
	if(room >= 0)
		for(const InstallPackage &one : target().queued)
			room -= one.size;
	return freeBytes_ < 0 ? -1 : std::max<int64_t>(0, room);
}

bool PhoneLibrary::known() const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	return installed_ != nullptr;
}

std::string PhoneLibrary::rev(const std::string &folders) const { return folders + "." + std::to_string(changes_); }

std::shared_ptr<const Json> PhoneLibrary::made() const
{
	std::string now;
	InstallTarget all;
	InstallTarget waiting; // without what the queue is done with
	std::shared_ptr<const std::vector<InstalledTitle>> titles; // kept while `all` points at it
	{
		const std::string folders = folders_.summary()["rev"].toString();
		const std::lock_guard<std::mutex> lock(mutex_);
		now = rev(folders);
		if(listed_ && listedAs_ == now)
			return listed_;
	}
	Json list = folders_.listing();
	const std::vector<SharedItem> items = folders_.items();
	{
		const std::string folders = list["rev"].toString();
		const std::lock_guard<std::mutex> lock(mutex_);
		now = rev(folders);
		all = target();
		for(const Coming &one : coming_)
			if(!one.arrived)
				waiting.queued.push_back(one.package);
		waiting.queued.insert(waiting.queued.end(), queued_.begin(), queued_.end());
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

	std::map<std::string, const SharedItem *> known;
	std::map<std::string, Face> faces;
	std::map<std::string, int> from; // whose name it is: the game's is the best, then its update's
	for(const SharedItem &item : items)
	{
		known.emplace(item.id, &item);
		const int rank = item.kind == "game" || item.kind == "disc" ? 3 : item.kind == "update" ? 1 : 0;
		if(item.titleId.empty() || rank == 0)
			continue;
		const std::string key = toLower(item.titleId);
		Face &face = faces[key];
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
				faces[toLower(title.titleId)].title = title.title;

	Json marked = Json::makeArray();
	for(const Json &one : list["items"].items())
	{
		Json item = one;
		const auto shared = known.find(one["id"].toString());
		if(shared != known.end())
		{
			const std::string title = toLower(shared->second->titleId);
			const auto here = installed.find(title);
			const auto coming = queued.find(title);
			InstallTarget target;
			target.platform = all.platform;
			target.installed = !titles ? nullptr : here == installed.end() ? &kNone : &here->second;
			if(coming != queued.end())
				target.queued = coming->second;
			// Without its game is for the page to say, with the whole of the game in sight.
			const InstallPackage package = packageOf(*shared->second);
			const Refusal refusal = refusalOf(package, target);
			const bool arriving = refusal == Refusal::Queued && refusalOf(package, waiting) != Refusal::Queued;
			item.set("refusal", Json::fromString(refusal == Refusal::NoGame ? "" : arriving ? "arriving" : refusalCode(refusal)));
			item.set("game", Json::fromString(gameCode(refusal != Refusal::Installed && unsure(package, target.installed) ? GameThere::Unknown : gameThere(package.titleId, target))));
		}
		marked.push(item);
	}
	list.set("items", marked);
	list.set("rev", Json::fromString(now));

	const std::lock_guard<std::mutex> lock(mutex_);
	listedAs_ = now;
	listed_ = std::make_shared<const Json>(std::move(list));
	faces_ = std::make_shared<const std::map<std::string, Face>>(std::move(faces));
	return listed_;
}

Json PhoneLibrary::listing() const { return *made(); }

void PhoneLibrary::refresh() const { made(); }

Json PhoneLibrary::summary() const
{
	Json value = folders_.summary();
	const std::lock_guard<std::mutex> lock(mutex_);
	value.set("rev", Json::fromString(rev(value["rev"].toString())));
	return value;
}

PhoneLibrary::Taken PhoneLibrary::takeLocked(const std::string &console, const std::vector<InstallPackage> &packages, bool all)
{
	Taken taken;
	if(!console_.id.empty() && console != console_.id)
	{
		taken.error = kOtherConsole;
		return taken;
	}
	if(console_.id.empty() || !console_.on)
	{
		taken.error = QT_TRANSLATE_NOOP("Messages", "The console is off or not on the network.");
		return taken;
	}
	const InstallPlan plan = whatGoes(packages, target());
	taken.error = refusalText(plan.nothing);
	if(all && taken.error.empty())
		if(const auto kept = std::find_if(plan.each.begin(), plan.each.end(), [](Refusal one) { return one != Refusal::None; });
			kept != plan.each.end())
			taken.error = refusalText(*kept);
	if(!taken.error.empty())
		return taken;
	taken.goes = plan.goes;
	for(const size_t place : plan.goes)
		coming_.push_back({ packages[place], std::chrono::steady_clock::now() + kPromised, false });
	if(!plan.goes.empty())
		++changes_;
	return taken;
}

std::string PhoneLibrary::elsewhere(const std::string &console) const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	return console == console_.id ? "" : kOtherConsole;
}

PhoneLibrary::Taken PhoneLibrary::take(const std::string &console, const std::vector<InstallPackage> &packages, bool all)
{
	const std::lock_guard<std::mutex> lock(mutex_);
	return takeLocked(console, packages, all);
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
		order.error = kOtherConsole;
		return order;
	}
	const Taken taken = takeLocked(console, packages);
	order.error = taken.error;
	for(const size_t place : taken.goes)
		order.goes.push_back(asked[place]);
	return order;
}

std::vector<std::string> PhoneLibrary::retry(const std::string &console, const std::vector<std::string> &jobIds, std::string *error)
{
	const std::lock_guard<std::mutex> lock(mutex_);
	std::vector<InstallPackage> packages;
	std::vector<std::string> ids, goes;
	for(const std::string &id : jobIds)
	{
		const auto job = failed_.find(id);
		if(job == failed_.end())
			continue;
		ids.push_back(id);
		packages.push_back(job->second.package);
	}
	const Taken taken = takeLocked(console, packages);
	*error = taken.error;
	for(const size_t place : taken.goes)
		goes.push_back(ids[place]);
	return goes;
}

std::pair<std::string, std::string> PhoneLibrary::stands(const InstallPackage &package) const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	const InstallTarget now = target();
	const Refusal refusal = refusalOf(package, now);
	return { refusal == Refusal::NoGame ? "" : refusalCode(refusal),
		gameCode(refusal != Refusal::Installed && unsure(package, now.installed) ? GameThere::Unknown : gameThere(package.titleId, now)) };
}

std::vector<GameParts> PhoneLibrary::games(const std::vector<NamedPackage> &packages) const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	return gamesOf(packages, target());
}

std::string PhoneLibrary::refusal(const InstallPackage &package) const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	return refusalCode(refusalOf(package, target()));
}

std::string PhoneLibrary::whyNotAgain(const std::string &jobId) const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	const auto job = failed_.find(jobId);
	const Refusal refusal = job == failed_.end() ? Refusal::None : refusalOf(job->second.package, target());
	return refusal == Refusal::None ? std::string() : refusalText(refusal);
}

uint64_t PhoneLibrary::changes() const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	return changes_;
}

PhoneLibrary::Face PhoneLibrary::face(const std::string &titleId) const
{
	const std::lock_guard<std::mutex> lock(mutex_);
	if(!faces_)
		return Face();
	const auto found = faces_->find(toLower(titleId));
	return found == faces_->end() ? Face() : found->second;
}

} // namespace library
} // namespace orbislink
