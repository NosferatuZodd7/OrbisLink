// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A queue as the other devices see it (library/activity.h).

#include "orbislink/library/activity.h"
#include "orbislink/queue/install_queue.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace orbislink::library {
class ActivityKeeper;
}

namespace orbislink {

// What a task says of itself. `paused`: its queue is. `installsAfter`: the setting to install what is copied.
library::ActivityJob activityJobOf(const QueueTask &task, bool paused, bool installsAfter = false);
// `tasks` are those not over yet, in their order, and `history` the newest first. A folder sent file by file is one job.
library::Activity activityOfQueue(const std::vector<QueueTask> &tasks, const std::vector<QueueTask> &history, bool paused,
	bool installsAfter = false);

// InstallQueue::Dependencies::mayBegin, asked of the other devices through what they say on that console.
std::function<HeldByOther(const QueueTask &)> askOthers(std::shared_ptr<library::ActivityKeeper> keeper);

} // namespace orbislink
