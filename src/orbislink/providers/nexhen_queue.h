// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// nexHEN's package server queue (docs/NEXHEN_STUDY.md §3): GET /state lists
// it; POST /pause, /resume, /cancel, /retry and /remove with ?id=<id>, and
// POST /clear, act on it and answer with the queue as it is then. Its other
// routes refuse a GET with 405. Every field but an item's id and state is
// optional; a state it adds later is kept as it says it.

#include "orbislink/installer/installer_backend.h"
#include "orbislink/providers/console_provider.h"

#include <cstdint>
#include <string>
#include <vector>

namespace orbislink::provider {

struct NexHenItem
{
	int id = -1;
	std::string label;
	std::string target; // an http(s) address or a path on the console
	std::string state;  // "waiting", "paused", "uploading", "installing", "done", "error", or another, verbatim
	int64_t sent = 0;   // bytes of an upload to it; 0 for an install by address or path
	int64_t size = 0;
	double pct = 0;     // 0..100
	std::string msg;
};

struct NexHenQueue
{
	bool deleteAfter = false;
	std::vector<NexHenItem> items;
};

// False when `body` is not a queue in its shape: an "items" array whose
// entries each have a numeric id and a state.
bool parseNexHenQueue(const std::string &body, NexHenQueue *queue);

// GET /state on the installer port.
InstallerResult readNexHenQueue(const ProviderTarget &target, NexHenQueue *queue);

// One of "pause", "resume", "cancel", "retry", "remove" for the item `id`,
// or "clear" (the finished items; `id` unused). `queue`, when given, gets
// the queue as it answers.
InstallerResult nexHenQueueAction(const ProviderTarget &target, const std::string &action, int id,
	NexHenQueue *queue = nullptr);

// A PS5's console that took it while nexHEN no longer knows how it goes: "done" with words ("Handed to console - …"), or an
// error of its watching, not of the install.
bool leftToTheConsole(const NexHenItem &item);

// A path of the console's disk as nexHEN is given it on a PS5. That console's install service refused "/data/…" (0x80B2150F);
// other PS5 tools give it /user/data, the same folder, and so does nexHEN itself on a PS4. This app says /data everywhere else.
std::string asThePs5NamesIt(const std::string &path);

// "v1.10 build 75" from nexHEN's log text (its "[Boot] nexHEN PS4 v1.10 build
// 75 starting" or "[Daemon] v1.10 build 75 starting" lines, the last one),
// or "".
std::string nexHenVersionInLog(const std::string &text);

// The console's code for the last install of `target` that did not start, as its log has it (its queue only says "Install
// failed to start"); 0 when there is none.
uint32_t nexHenRefusalInLog(const std::string &text, const std::string &target);

} // namespace orbislink::provider
