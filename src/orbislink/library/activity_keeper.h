// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// This app's activity file on one console, kept up to date, and what the files of the other devices there say
// (library/activity.h). On a connection of its own, never the one that sends. What fails here stops no work.

#include "orbislink/ftp/ftp_client.h"
#include "orbislink/library/activity.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace orbislink::library {

class ActivityKeeper
{
public:
	// Work that is not in the queue (begin, end): handed to the keeper that takes this one's place, as it goes on meanwhile.
	struct Besides
	{
		std::mutex mutex;
		std::vector<ActivityJob> jobs, ended;
	};
	struct Setup
	{
		FtpClient::Config ftp;
		std::string me;  // installationId()
		std::string draft; // a file on this computer, this console's own: written there before it goes
		std::function<Activity()> mine; // the jobs and the history; asked on any thread, from start() on (setMine)
		std::shared_ptr<Besides> besides; // of the one before, if any
		std::function<void()> changed;  // what the others say is another thing by now; told on the keeper's thread
		int tickMs = 500;
		int writeMs = 10 * 1000;       // news of a job under way
		int readMs = 30 * 1000;        // the folder, while nobody else has a file there
		int readOthersMs = 5 * 1000;   // and once somebody has
		int beginMs = 5 * 1000;        // for a job told it may begin to say so itself
		int silentMs = 40 * 1000;      // without news of a device at work there: it is gone
		int giveUpMs = 30 * 60 * 1000; // telling a console that nobody uses here, and does not answer, how the last job ended
	};
	explicit ActivityKeeper(Setup setup);
	~ActivityKeeper();
	ActivityKeeper(const ActivityKeeper &) = delete;
	ActivityKeeper &operator=(const ActivityKeeper &) = delete;

	void start();
	void setPort(uint16_t port); // where its FTP answers now
	void setMine(std::function<Activity()> mine);
	// Whether what the others say there is read all the time; if not, only while this app has something to do there.
	void watch(bool on);
	// Whether its FTP answers, as whoever checks the console knows: while it does not, it is not asked.
	void setReachable(bool on);
	// Ends the thread, without waiting for a console that does not answer. From any thread, more than once.
	void stop();

	struct Other
	{
		Activity activity;
		bool silent = false; // no news of what it had under way
	};
	std::vector<Other> others() const;
	// Something there cannot be read: what the others do is not all known.
	bool unsure() const;
	// What became of that job of another device, if it was to install `titleId` and is over (or the console was given it, and
	// nobody is told of its end): it, "done" or "unconfirmed"; or the one
	// that goes on with it (a package sent is installed by a job of its own), over or not. `before`: those ended() said then.
	std::optional<ActivityJob> installed(const std::string &job, const std::string &titleId, const std::set<std::string> &before) const;
	std::set<std::string> ended() const; // the jobs that are over, of all the others

	// Right before job `id` begins: says on the console that it does, then reads what the others say. False when another
	// device that still gives news is at work on the same game or place, which is `whose`: the job waits, and nothing of it was begun.
	// Two that ask in the same second both wait; the caller asks again after askAgainMs().
	bool mayBegin(const std::string &id, const std::string &titleId, const std::vector<std::string> &paths, ActivityJob *whose);
	// Work that is not in the queue (an app of the Store, something deleted): said from now until end(), which says how it
	// ended. False as mayBegin(); nothing is said then.
	bool begin(const ActivityJob &job, ActivityJob *whose);
	void end(const std::string &id, const std::string &state);
	std::shared_ptr<Besides> besides() const { return besides_; }
	void lookNow() { lookNow_ = true; } // at what the others have there, at the next turn
	// Another each time, so that of two devices one goes first.
	static int askAgainMs();

private:
	struct File
	{
		int64_t size = -1;
		std::string date; // as the listing says it: only compared with itself
		Activity activity;
		bool good = false;
		int bad = 0;    // readings in a row that were no use
		int absent = 0; // listings in a row without it: its writer may be changing it
		uint64_t readAt = 0; // the turn
	};
	// On the connection, one at a time. It is not kept open after: a console may take only one, and the queue needs it.
	struct Turn
	{
		explicit Turn(ActivityKeeper *whose) : lock(whose->work_), keeper(whose) {}
		~Turn() { keeper->ftp_.dropIdleHandles(); }
		std::lock_guard<std::mutex> lock;
		ActivityKeeper *keeper;
	};
	void loop();
	Activity mine() const; // and the work besides the queue, without what names somebody
	// With work_ held.
	bool write(bool evenIfSame);
	void read(bool all); // or only those that may say something new
	bool inTheWay(const std::string &titleId, const std::vector<std::string> &paths, ActivityJob *whose) const;
	std::string picture() const; // what the others say, to see whether it changed; with mutex_ held

	std::atomic<bool> lookNow_ { true }, watched_ { true }, reachable_ { true };
	std::atomic<bool> forget_ { false }; // it was not watched for a moment: what was known is old
	const Setup setup_;
	const std::string run_; // new each time: the count begins again
	FtpClient ftp_;

	std::mutex work_; // Turn
	std::string said_;       // what was written last, but for the numbers that only grow
	bool mineThere_ = false; // a file of this installation is on the console
	bool looked_ = false;    // the folder was read once
	bool readAgain_ = false; // since Setup::changed was told
	std::string shown_;      // the picture() it was told of
	int64_t count_ = 0;
	int64_t wroteMs_ = INT64_MIN / 2, readMs_ = 0;
	bool failed_ = false;  // the last time it was written
	bool answers_ = false; // its FTP did, at the last reading
	int64_t quietSinceMs_ = 0; // since when it did not; 0: it does
	uint64_t turn_ = 0;
	std::string beginning_; // the job that mayBegin() was asked about last: said to be under way until then
	int64_t beginningUntilMs_ = 0;

	mutable std::mutex mutex_; // what is below, for whoever asks
	std::function<Activity()> mine_;
	std::map<std::string, File> files_;
	ActivityNews news_;
	bool tooMany_ = false;
	const std::shared_ptr<Besides> besides_;

	std::condition_variable wake_;
	std::mutex wakeMutex_;
	bool stopping_ = false;
	std::mutex ending_;
	std::thread thread_;
};

} // namespace orbislink::library
