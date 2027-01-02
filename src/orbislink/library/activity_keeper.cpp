// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/library/activity_keeper.h"
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/net/net_utils.h"

#include <algorithm>
#include <utility>

namespace orbislink::library {

namespace {

constexpr size_t kFiles = 32;    // more than that in the folder are not all read
constexpr size_t kEachTurn = 8;  // of them, in one reading, unless all are asked for

bool anyRunning(const Activity &activity)
{
	return std::any_of(activity.jobs.begin(), activity.jobs.end(), [](const ActivityJob &job) { return job.running(); });
}

// What it says, without what only grows: the same text, nothing new to tell.
std::string gist(Activity activity)
{
	activity.count = 0;
	for(ActivityJob &job : activity.jobs)
		job.percent = -1;
	return writeActivity(std::move(activity));
}

} // namespace

ActivityKeeper::ActivityKeeper(Setup setup)
	: setup_(std::move(setup))
	, run_(randomToken(4))
	, ftp_([this]() {
		FtpClient::Config config = setup_.ftp;
		config.maxConnections = 1;
		config.maxRetries = 0;
		config.connectTimeoutSeconds = std::min(config.connectTimeoutSeconds, 5);
		config.idleTimeoutSeconds = std::min(config.idleTimeoutSeconds, 10);
		return config;
	}())
	, mine_(setup_.mine)
	, news_(setup_.silentMs)
	, besides_(setup_.besides ? setup_.besides : std::make_shared<Besides>())
{
}

void ActivityKeeper::setMine(std::function<Activity()> mine)
{
	std::lock_guard<std::mutex> lock(mutex_);
	mine_ = std::move(mine);
}

void ActivityKeeper::watch(bool on)
{
	if(!on)
		forget_ = true;
	watched_ = on;
}

void ActivityKeeper::setReachable(bool on)
{
	if(!reachable_.exchange(on) && on)
		lookNow_ = true;
}

Activity ActivityKeeper::mine() const
{
	std::unique_lock<std::mutex> lock(mutex_);
	const std::function<Activity()> queue = mine_;
	lock.unlock();
	Activity all = queue(); // it may wait for the queue's own lock
	{
		std::lock_guard<std::mutex> held(besides_->mutex);
		all.jobs.insert(all.jobs.begin(), besides_->jobs.begin(), besides_->jobs.end());
		all.history.insert(all.history.begin(), besides_->ended.begin(), besides_->ended.end());
	}
	std::for_each(all.jobs.begin(), all.jobs.end(), [](ActivityJob &job) { forgetNames(&job); });
	std::for_each(all.history.begin(), all.history.end(), [](ActivityJob &job) { forgetNames(&job); });
	all.by = setup_.me;
	all.run = run_;
	return all;
}

void ActivityKeeper::setPort(uint16_t port)
{
	FtpClient::Config config = ftp_.config();
	config.port = port;
	ftp_.setConfig(config);
}

void ActivityKeeper::start()
{
	if(!thread_.joinable())
		thread_ = std::thread([this]() { loop(); });
}

ActivityKeeper::~ActivityKeeper() { stop(); }

void ActivityKeeper::stop()
{
	{
		std::lock_guard<std::mutex> lock(wakeMutex_);
		stopping_ = true;
	}
	wake_.notify_all();
	ftp_.stop();
	std::lock_guard<std::mutex> lock(ending_); // it may be told twice at once, and each waits for the end
	if(thread_.joinable())
		thread_.join();
}

void ActivityKeeper::loop()
{
	for(;;)
	{
		{
			std::unique_lock<std::mutex> lock(wakeMutex_);
			if(wake_.wait_for(lock, std::chrono::milliseconds(setup_.tickMs), [this]() { return stopping_; }))
				return;
		}
		bool news = false;
		{
			const Turn turn(this);
			const int64_t now = monotonicMillis();
			const Activity mine = this->mine();
			// Until the last thing was said there, too: else the others go on waiting for a job that is over.
			const bool gone = quietSinceMs_ != 0 && now - quietSinceMs_ >= setup_.giveUpMs;
			const bool looks = watched_ || !mine.jobs.empty() || (mineThere_ && !gone && gist(mine) != said_);
			if(looks && !watched_ && mine.jobs.empty())
				reachable_ = true; // its checks ended with its last job, whatever the last one said: this finds out by itself
			const bool forget = forget_.exchange(false) && mine.jobs.empty();
			bool somebody;
			{
				std::lock_guard<std::mutex> state(mutex_);
				if((!looks || forget) && looked_) // a console that nobody uses here is left alone, and what was there is not known any more
				{
					files_.clear();
					looked_ = false;
					readAgain_ = true;
				}
				somebody = !files_.empty();
			}
			// One known to be there is asked about also with its FTP silent: it may be busy with that very device.
			if(looks && (reachable_ || somebody)
				&& (lookNow_.exchange(false) || !looked_ || now - readMs_ >= (somebody ? setup_.readOthersMs : setup_.readMs)))
				read(false);
			write(false);
			if(std::exchange(readAgain_, false)) // here, or for a job about to begin
			{
				std::lock_guard<std::mutex> state(mutex_);
				std::string shows = picture();
				news = shows != shown_;
				shown_ = std::move(shows);
			}
		}
		if(news && setup_.changed)
			setup_.changed();
	}
}

bool ActivityKeeper::write(bool evenIfSame)
{
	const int64_t now = monotonicMillis();
	Activity mine = this->mine();
	for(ActivityJob &job : mine.jobs)
		if(job.id == beginning_ && !job.running() && now < beginningUntilMs_)
			job.state = "sending";
	const std::string says = gist(mine);
	// Viewing writes nothing: the file is there from the first job on, or from an earlier run, and has to be put right.
	if(mine.jobs.empty() && !mineThere_)
		return true;
	const bool due = says != said_ ? now - wroteMs_ >= (failed_ ? setup_.writeMs : 1000) : anyRunning(mine) && now - wroteMs_ >= setup_.writeMs;
	if(!evenIfSame && !due)
		return true;
	if(!answers_ || (!evenIfSame && !reachable_))
		return false; // asked again at the next reading
	wroteMs_ = now;
	failed_ = true;
	if(!evenIfSame && setup_.ftp.mayChange && !setup_.ftp.mayChange(nullptr))
		return false; // another console is at that address; for a job about to begin it was asked already
	mine.count = ++count_;
	if(!writeFileReplacing(setup_.draft, writeActivity(mine)))
		return false;
	const std::string folder = kActivityFolder, path = folder + "/" + setup_.me + ".json";
	FtpResult put = ftp_.replaceFile(setup_.draft, path);
	if(!put.ok && !mineThere_)
	{
		ftp_.makeDirectory(folder.substr(0, folder.rfind('/')));
		ftp_.makeDirectory(folder);
		put = ftp_.replaceFile(setup_.draft, path);
	}
	if(!put.ok)
	{
		logDebug("Activity: not written on the console: " + put.message);
		return false;
	}
	failed_ = false;
	mineThere_ = true;
	said_ = says;
	return true;
}

std::string ActivityKeeper::picture() const
{
	std::string all = tooMany_ ? "many" : "";
	for(const auto &[by, file] : files_)
		all += by + (file.bad >= 2 ? "?" : "") + (news_.silent(by) ? "-" : "+") + writeActivity(file.activity);
	return all;
}

void ActivityKeeper::read(bool all)
{
	readMs_ = monotonicMillis();
	readAgain_ = true;
	std::vector<FtpEntry> entries;
	const FtpResult listed = ftp_.list(kActivityFolder, &entries);
	looked_ = true;
	answers_ = listed.ok || listed.refused;
	quietSinceMs_ = answers_ ? 0 : quietSinceMs_ != 0 ? quietSinceMs_ : readMs_;
	if(!listed.ok)
	{
		// One that is there and takes no more connections may be busy with that very device: this says nothing of it.
		if(!listed.refused && tcpProbe(setup_.ftp.host, ftp_.config().port, 1000))
			return;
		// No folder, or no FTP: nobody has said anything new, and what was known goes silent by itself.
		std::lock_guard<std::mutex> lock(mutex_);
		for(const auto &[by, file] : files_)
			if(file.good)
				news_.read(file.activity, readMs_);
		return;
	}
	++turn_;
	std::vector<std::string> names; // those to read, the more pressing first
	std::map<std::string, File> files;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		files = files_;
	}
	std::map<std::string, File> kept;
	bool tooMany = false;
	for(const FtpEntry &entry : entries)
	{
		const std::string by = entry.isDirectory || entry.isSymlink ? std::string() : activityOf(entry.name);
		if(by.empty())
			continue;
		if(by == setup_.me)
		{
			mineThere_ = true;
			continue;
		}
		if(kept.size() >= kFiles)
		{
			tooMany = true;
			break;
		}
		File file = files.count(by) ? files[by] : File();
		file.absent = 0;
		// "waiting" and "sending" are as long, and a listing may say only the minute.
		if(all || !file.good || file.size != entry.size || file.date != entry.modified || !file.activity.jobs.empty())
			names.push_back(by);
		file.size = entry.size;
		file.date = entry.modified;
		kept[by] = std::move(file);
	}
	for(auto &[by, file] : files)
		if(!kept.count(by) && file.absent < 1)
		{
			++file.absent;
			kept[by] = file;
		}
	// In turn: files that are always new cannot keep the places of the others.
	std::stable_sort(names.begin(), names.end(), [&kept](const std::string &one, const std::string &other) { return kept[one].readAt < kept[other].readAt; });
	if(!all && names.size() > kEachTurn)
		names.resize(kEachTurn);
	for(const std::string &by : names)
	{
		File &file = kept[by];
		file.readAt = turn_;
		std::vector<uint8_t> bytes;
		Activity activity;
		if(ftp_.read(std::string(kActivityFolder) + "/" + by + ".json", 0, kActivityReadBytes + 1, &bytes).ok
			&& readActivity(std::string(bytes.begin(), bytes.end()), by, &activity) == ActivityRead::Good)
		{
			file.activity = std::move(activity);
			file.good = true;
			file.bad = 0;
		}
		else
			++file.bad; // it may have been caught halfway: what it said before stands for now
	}
	std::lock_guard<std::mutex> lock(mutex_);
	tooMany_ = tooMany;
	files_ = std::move(kept);
	for(const auto &[by, file] : files_)
		if(file.good)
			news_.read(file.activity, readMs_);
}

std::vector<ActivityKeeper::Other> ActivityKeeper::others() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	std::vector<Other> others;
	for(const auto &[by, file] : files_)
		if(file.good && file.bad < 2)
			others.push_back({ file.activity, anyRunning(file.activity) && news_.silent(by) });
	return others;
}

bool ActivityKeeper::unsure() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return tooMany_ || std::any_of(files_.begin(), files_.end(), [](const auto &one) { return one.second.bad >= 2 || one.second.activity.more > 0; });
}

std::optional<ActivityJob> ActivityKeeper::installed(const std::string &job, const std::string &titleId, const std::set<std::string> &before) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	// The Store's too: it is the one the TV hands to the console.
	const auto installs = [](const ActivityJob &one) {
		return one.op == "install_pkg" || one.op == "install_on_console" || one.op == "store_pkg" || one.op == "store_app";
	};
	for(const auto &[by, file] : files_)
	{
		const std::vector<ActivityJob> &over = file.activity.history, &left = file.activity.jobs;
		auto its = std::find_if(over.begin(), over.end(), [&](const ActivityJob &one) { return one.id == job && installs(one); });
		const bool given = its == over.end();
		if(given)
			its = std::find_if(left.begin(), left.end(), [&](const ActivityJob &one) { return one.id == job && installs(one) && one.state == "handed"; });
		if(its == (given ? left.end() : over.end()))
			continue;
		if(!given && its->state != "unconfirmed")
			return its->state == "done" ? std::make_optional(*its) : std::nullopt;
		ActivityJob sent = *its;
		sent.state = "unconfirmed";
		const auto goesOn = [&](const ActivityJob &one) { return installs(one) && one.titleId == titleId && one.id != job; };
		if(const auto then = std::find_if(over.begin(), over.end(), [&](const ActivityJob &one) { return goesOn(one) && one.state == "done" && !before.count(one.id); });
			then != over.end())
			return *then;
		const auto then = std::find_if(left.begin(), left.end(), goesOn);
		// Nobody waits for what one switched off has left, nor for what was handed to the console.
		return then != left.end() && then->state != "handed" && !news_.silent(by) ? *then : sent;
	}
	return std::nullopt;
}

std::set<std::string> ActivityKeeper::ended() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	std::set<std::string> ids;
	for(const auto &[by, file] : files_)
		for(const ActivityJob &one : file.activity.history)
			ids.insert(one.id);
	return ids;
}

bool ActivityKeeper::inTheWay(const std::string &titleId, const std::vector<std::string> &paths, ActivityJob *whose) const
{
	for(const Other &other : others())
		if(!other.silent)
			for(const ActivityJob &job : other.activity.jobs)
				if(job.running() && activityTouches(job, titleId, paths))
				{
					*whose = job;
					return true;
				}
	return false;
}

bool ActivityKeeper::mayBegin(const std::string &id, const std::string &titleId, const std::vector<std::string> &paths, ActivityJob *whose)
{
	const Turn turn(this);
	if(!looked_ || !answers_ || inTheWay(titleId, paths, whose))
		read(true);
	if(inTheWay(titleId, paths, whose))
		return false;
	if(!answers_)
		return true; // without its FTP nobody can be asked
	// Said first and read after: of two that begin together, at least one sees the other.
	beginning_ = id;
	beginningUntilMs_ = INT64_MAX;
	write(true);
	read(true);
	const bool waits = inTheWay(titleId, paths, whose);
	beginningUntilMs_ = waits ? 0 : monotonicMillis() + setup_.beginMs; // until its own state says it
	if(waits)
		write(true); // it did not begin after all
	return !waits;
}

bool ActivityKeeper::begin(const ActivityJob &job, ActivityJob *whose)
{
	{
		std::lock_guard<std::mutex> lock(besides_->mutex);
		besides_->jobs.push_back(job);
	}
	if(mayBegin(job.id, job.titleId, job.paths, whose))
		return true;
	std::lock_guard<std::mutex> lock(besides_->mutex);
	std::vector<ActivityJob> &jobs = besides_->jobs;
	jobs.erase(std::find_if(jobs.begin(), jobs.end(), [&job](const ActivityJob &one) { return one.id == job.id; }));
	return false;
}

void ActivityKeeper::end(const std::string &id, const std::string &state)
{
	std::lock_guard<std::mutex> lock(besides_->mutex);
	std::vector<ActivityJob> &jobs = besides_->jobs, &ended = besides_->ended;
	const auto its = std::find_if(jobs.begin(), jobs.end(), [&id](const ActivityJob &one) { return one.id == id; });
	if(its == jobs.end())
		return;
	its->state = state;
	ended.insert(ended.begin(), *its);
	ended.resize(std::min<size_t>(ended.size(), 5));
	jobs.erase(its);
}

int ActivityKeeper::askAgainMs()
{
	return 3000 + static_cast<int>(std::stoul(randomToken(2), nullptr, 16) % 12000);
}

} // namespace orbislink::library
