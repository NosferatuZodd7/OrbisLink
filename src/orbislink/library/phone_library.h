// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The library as a phone sees it: what this PC shares (SharedFolders), each
// thing with how it stands on the console this PC is connected to, and what of
// it goes there when asked for. One truth for the list and for the answer: what
// the list says is there is what is refused.

#include "orbislink/common/json.h"
#include "orbislink/library/install_rules.h"
#include "orbislink/library/shared_folders.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace orbislink {
namespace library {

InstallPackage packageOf(const SharedItem &item);

// Its functions may be called from any thread, and none waits for a disk but order().
class PhoneLibrary
{
public:
	explicit PhoneLibrary(const SharedFolders &folders);

	struct Console
	{
		std::string id;       // empty: none
		std::string platform; // "ps4", "ps5"; empty when not known
		bool on = false;
		int64_t freeBytes = -1; // -1: not known
	};
	// Another console starts with nothing known of it.
	void setConsole(const Console &console);
	// What that console has, as last read; null when it could not be. Left
	// alone when it is no longer the console in use.
	void setInstalled(const std::string &console, std::shared_ptr<const std::vector<InstalledTitle>> titles);
	// What waits for it or is going there.
	void setQueue(std::vector<InstallPackage> queued);

	// SharedFolders::listing(), each item with "refusal" (refusalCode(), empty when it can go)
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
	// Whether something that was refused, cancelled or failed may be tried again.
	Refusal refusal(const InstallPackage &package, const std::vector<InstallPackage> &along = {}) const;
	// How a game is shown, wherever a job of it is: its name, and the thing of the list whose picture is its own.
	struct Face
	{
		std::string title, id, cover; // each empty when not known
	};
	Face face(const std::string &titleId) const;

private:
	InstallTarget target() const; // with mutex_ held; it points into installed_
	std::string rev(const std::string &folders) const; // with mutex_ held

	const SharedFolders &folders_;
	mutable std::mutex mutex_;
	Console console_;
	std::shared_ptr<const std::vector<InstalledTitle>> installed_;
	std::vector<InstallPackage> queued_;
	struct Promised
	{
		InstallPackage package;
		std::chrono::steady_clock::time_point until; // the queue did not take it, if it says nothing by then
	};
	std::vector<Promised> promised_;
	std::string installedSays_, queuedSays_; // to see a change
	uint64_t changes_ = 0;
	// Made once for each change, not for each device that asks.
	mutable std::string listedAs_;
	mutable std::shared_ptr<const Json> listed_;
	mutable std::string facesOf_;
	mutable std::shared_ptr<const std::map<std::string, Face>> faces_;
};

// What a refusal says, in English.
const char *refusalText(Refusal refusal);

} // namespace library
} // namespace orbislink
