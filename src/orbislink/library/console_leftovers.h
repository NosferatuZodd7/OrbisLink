// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What OrbisLink left on a console's drives and nothing removes by itself: the
// staging folders of jobs that stopped, copies handed to an installer that does
// not say when it ends, and the earlier or removed copies of apps, which hold
// the user's files. Of this installation, of another one, or of an earlier
// version. Listed for the user to delete one by one.

#include "orbislink/ftp/ftp_client.h"
#include "orbislink/queue/install_queue.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbislink::library {

struct ConsoleLeftover
{
	enum class Kind
	{
		Mine,     // of a job of this app that ended
		Handed,   // given to the console to install, which does not say when it is done
		Forgotten, // of this installation, by a job that is no longer in its list: any of the two above, or the store's
		Other,    // of another installation
		OldNames, // of a published version, whose names do not say whose it is
		Previous, // the copy of an app an update replaced
		Only,     // the same, of an app that is not in its place: an update cut halfway leaves it so
		Removed,  // an app taken out of its place
	};
	Kind kind = Kind::Other;
	std::string path;
	std::string name;     // the app's title ID, or the file it holds
	bool folder = true;
	int64_t size = 0;     // of all that is in it
	std::string modified; // as listed
};

// What this app says of its own work now.
struct LeftoverWork
{
	enum class Job { Unknown, Active, Handed, Ended };
	std::function<Job(const std::string &folder)> job; // by the name of its staging folder
	std::function<bool()> store; // the store is putting an app in, or taking one out
	// Where files may have been sent beside their place, as a folder with another drive mounted on it takes no rename from staging.
	std::vector<std::string> besides;
	std::function<bool()> stopped; // the page is gone: a big folder is not measured to its end
};

// What the queue's tasks, waiting and past, say of a staging folder.
LeftoverWork::Job leftoverJob(const std::vector<QueueTask> &tasks, const std::string &folder);

// `found` is called for each, measured, and stops the search by returning
// false. What this app is at work on is left out. Fails when a folder that is
// there could not be read; what was found before stands.
FtpResult findLeftovers(FtpClient &ftp, const LeftoverWork &work, const std::function<bool(const ConsoleLeftover &)> &found);

// Deletes one that findLeftovers() gave, never through a link in the place of
// one of the folders it is in: the servers list one as a folder. `busy`: nothing was deleted, as this
// app is at work on it, or it is not what was listed any more (another device's).
enum class LeftoverBusy { No, ThisApp, Changed };
FtpResult removeLeftover(FtpClient &ftp, const LeftoverWork &work, const ConsoleLeftover &one, LeftoverBusy *busy);

} // namespace orbislink::library
