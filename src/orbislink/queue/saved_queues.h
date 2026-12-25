// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/settings/settings_store.h"

#include <string>
#include <vector>

namespace orbislink {

// One console's jobs, as they are kept while the app is closed.
struct SavedQueue
{
	// Whose they are: its identifier, name, host-id, MAC and address.
	ConsoleEntry console;
	// It is not in the settings any more: what had not ended says so and waits for it to be back, and nothing of it runs.
	bool gone = false;
	std::string jobs; // InstallQueue::toJson()
};

// Every console's jobs: one for each in the settings, and one for each other that left some. A console is known by its
// identifier, or else by the first of host-id, MAC and address that both sides have (the versions before this one drop the
// identifiers when they save the settings).
//
// `oldPath` is the only file those versions know, with one queue for whatever console is in use. What it has is of the one in use
// now, and is taken once: `takeOldQueue` says so there, after `saveQueues`.
//
// `open`: the queues of now, to go on with instead of what the files have, which may be older (the disk may be full).
std::vector<SavedQueue> loadQueues(const std::string &path, const std::string &oldPath, const Settings &settings,
	const std::vector<SavedQueue> &open = {});
bool saveQueues(const std::string &path, const std::vector<SavedQueue> &queues);
bool takeOldQueue(const std::string &oldPath);

} // namespace orbislink
