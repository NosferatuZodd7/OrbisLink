// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The disk a file is on, asked of the system without administrator rights:
// which one it is, and whether its head has to move (a hard disk).

#include <string>

namespace orbislink {

struct Disk
{
	enum class Kind { Unknown, Mechanical, Fast };
	// The same for everything on one disk. Empty: not known (a network
	// folder, a volume over several disks, a system that does not say).
	std::string id;
	Kind kind = Kind::Unknown;
};

// `path` must exist. `sys` is where Linux describes its disks.
Disk diskOf(const std::string &path, const std::string &sys = "/sys");

// Both on one mechanical disk: its head goes back and forth between them.
bool sameMechanicalDisk(const Disk &from, const Disk &to);

// For the log: "same disk: yes (mechanical)", "same disk: no (mechanical to
// fast)", "same disk: unknown (unknown to fast)".
std::string disksInWords(const Disk &from, const Disk &to);

} // namespace orbislink
