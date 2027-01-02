// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The library as a phone sees it: what this PC shares (SharedFolders), each
// thing with how it stands on the console this PC is connected to, and what of
// it goes there when asked for. One truth for the list and for the answer: what
// the list says is there is what is refused.

#include "orbislink/common/json.h"
#include "orbislink/library/game_parts.h"
#include "orbislink/library/install_rules.h"
#include "orbislink/library/shared_folders.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace orbislink {
namespace library {

InstallPackage packageOf(const SharedItem &item);

// Its functions may be called from any thread. Only order() and refresh() wait
// for a disk, or for a long list being made: they are not for the thread that
// draws the window.
class PhoneLibrary
{
public:
	explicit PhoneLibrary(const SharedFolders &folders);

	struct Console
	{
		std::string id;       // empty: none
		std::string platform; // "ps4", "ps5"; empty when not known
		bool on = false;
	};
	// Another console starts with nothing known of it.
	void setConsole(const Console &console);
	// What that console has, as last read, and its free space (-1: not known);
	// null when it could not be read whole. Left alone when it is no longer the
	// console in use. Of a game with a folder that did not list, what was known stays.
	void setInstalled(const std::string &console, std::shared_ptr<const std::vector<InstalledTitle>> titles,
		int64_t freeBytes = -1);

	// The jobs of the queue that install something, open and ended, as they are now.
	struct Job
	{
		enum class State { Open, Done, Failed };
		std::string id;
		InstallPackage package;
		State state = State::Open;
	};
	// One that is seen to end well counts as on its way until the console is
	// seen to have it, or kArrives goes by with it `readable` (nothing is going
	// there now, and somebody looks): a console goes on installing after the
	// queue is done, and what it has is read later. One that had ended when
	// it was first seen may be another console's, and says nothing.
	void setJobs(const std::vector<Job> &jobs, bool readable = true,
		std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
	static constexpr std::chrono::minutes kArrives { 10 };
	// Whether something got there since the console was last read.
	bool arrivals() const;
	// What was asked for together, or while more of the same game was open: one name for all of it.
	std::string orderOf(const std::string &jobId) const;
	// Whether a failed job may be tried again, with those of its game that failed with it.
	bool again(const std::string &jobId) const;

	// SharedFolders::listing(), each item with "refusal" (refusalCode(), empty when it can go; "arriving"
	// when the queue is done with it and the console was not seen to have it yet)
	// and "game" ("installed", "queued", "unknown" or empty: how its game stands there).
	Json listing() const;
	// SharedFolders::summary(), its "rev" another text whenever listing() is.
	Json summary() const;

	struct Order
	{
		std::string error; // empty when something goes; in English, for the page to translate
		bool unknown = false; // no such console or thing
		std::vector<SharedItem> goes; // in the order that installs
	};
	// Looks again at each file asked for, then at what of it goes. What goes counts as queued from
	// then on, before the queue says it: two phones that ask at once get it there once.
	Order order(const std::string &console, const std::vector<std::string> &ids);
	// The same for things that are not of the list (received from a phone): the
	// places in `packages` of what goes, in the order that installs.
	// Empty when that is the console in use, on or not; else what to say.
	std::string elsewhere(const std::string &console) const;
	// With `all`, everything goes or nothing does; none at all may be asked for, to
	// know only that this is the console and that it is on.
	struct Taken
	{
		std::string error; // empty when something goes
		std::vector<size_t> goes;
	};
	Taken take(const std::string &console, const std::vector<InstallPackage> &packages, bool all = false);
	// The failed jobs of these that may be tried again, in the order that installs.
	std::vector<std::string> retry(const std::string &console, const std::vector<std::string> &jobIds, std::string *error);
	// How a thing stands on the console: refusalCode() and the game's, as in listing().
	std::pair<std::string, std::string> stands(const InstallPackage &package) const;
	// What is left of the free space once all that is queued is there; -1 when not known.
	int64_t room() const;
	bool known() const; // what the console has was read
	// Packages that are not of the list (the window's library), by game, as each stands on the console.
	std::vector<GameParts> games(const std::vector<NamedPackage> &packages) const;
	// Why a thing that is not of the list does not go by itself: refusalCode(); empty when it may.
	std::string refusal(const InstallPackage &package) const;
	// Why a job that ended without going in may not go again as it is now ("" when it may): refusalText().
	std::string whyNotAgain(const std::string &jobId) const;
	// Another number whenever what the console has, or will have, is seen to change.
	uint64_t changes() const;
	// How a game is shown, wherever a job of it is: its name, and the thing of the list whose picture is its own.
	struct Face
	{
		std::string title, id, cover; // each empty when not known
	};
	Face face(const std::string &titleId) const; // as of the last refresh()
	// Makes the list and the faces anew when something changed.
	void refresh() const;

private:
	InstallTarget target() const; // with mutex_ held; it points into installed_
	Taken takeLocked(const std::string &console, const std::vector<InstallPackage> &packages, bool all = false);
	std::shared_ptr<const Json> made() const;
	std::string rev(const std::string &folders) const; // with mutex_ held

	const SharedFolders &folders_;
	mutable std::mutex mutex_;
	Console console_;
	std::shared_ptr<const std::vector<InstalledTitle>> installed_;
	int64_t freeBytes_ = -1;
	std::vector<InstallPackage> queued_;
	struct Coming
	{
		InstallPackage package;
		std::chrono::steady_clock::time_point until;
		bool arrived = false; // the queue is done with it; else it was only just asked for
	};
	std::vector<Coming> coming_;
	std::set<std::string> open_; // the jobs seen open on this console
	std::map<std::string, Job> failed_;
	std::map<std::string, std::string> orders_;
	uint64_t nextOrder_ = 0;
	std::string installedSays_, queuedSays_; // to see a change
	uint64_t changes_ = 0;
	// Made once for each change, not for each device that asks.
	mutable std::string listedAs_;
	mutable std::shared_ptr<const Json> listed_;
	mutable std::shared_ptr<const std::map<std::string, Face>> faces_;
};

// What a refusal says, in English.
const char *refusalText(Refusal refusal);

} // namespace library
} // namespace orbislink
