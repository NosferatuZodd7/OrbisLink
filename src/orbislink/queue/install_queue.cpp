// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/queue/install_queue.h"

#include "orbislink/common/json.h"
#include "orbislink/common/installation.h"
#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/installer/error_codes.h"
#include "orbislink/library/console_library.h"
#include "orbislink/net/curl_global.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <utility>
#include <set>

namespace orbislink {

const char *taskStateName(TaskState state)
{
	switch(state)
	{
		case TaskState::Pending: return "pending";
		case TaskState::Validating: return "validating";
		case TaskState::Sending: return "sending";
		case TaskState::Installing: return "installing";
		case TaskState::Completed: return "completed";
		case TaskState::Error: return "error";
		case TaskState::Cancelled: return "cancelled";
	}
	return "pending";
}

const char *const kGoesOnByItself = QT_TRANSLATE_NOOP("Messages", "The console is installing it: follow it in its notifications.");

namespace {

// Whether the PS5 at `address` refused to install from its own disk, from now on with `now`. It says so on its screen each time,
// so it is not asked again while the app runs; each console's queue is made anew as another is chosen.
bool refusesPaths(const std::string &address, bool now = false)
{
	static std::mutex mutex;
	static std::set<std::string> refused;
	const std::lock_guard<std::mutex> lock(mutex);
	return now ? refused.insert(address).second : refused.count(address) > 0;
}

const char *const kStoppedAnswering = QT_TRANSLATE_NOOP("Messages",
	"The console stopped answering while it installed this. See on it whether it ended.");
const char *const kStoppedTaking = QT_TRANSLATE_NOOP("Messages", "The console stopped downloading the package. See its Downloads "
	"list: it may be paused there. It can go on for as long as this app is open; if this PC's address changed, cancel it and try again.");
const char *const kNotTold = QT_TRANSLATE_NOOP("Messages",
	"Cancelled here. The console could not be told: see its Downloads list for what it has of it.");
const char *const kNotListed = QT_TRANSLATE_NOOP("Messages",
	"The console's installer does not list this install. See on the console whether it ended: if not, try again.");

} // namespace

bool QueueTask::installed() const
{
	return state == TaskState::Completed && startsWith(message, "Installation complete.");
}

const char *taskStateLabel(TaskState state)
{
	switch(state)
	{
		case TaskState::Pending: return QT_TRANSLATE_NOOP("Messages", "Pending");
		case TaskState::Validating: return QT_TRANSLATE_NOOP("Messages", "Validating");
		case TaskState::Sending: return QT_TRANSLATE_NOOP("Messages", "Sending");
		case TaskState::Installing: return QT_TRANSLATE_NOOP("Messages", "Installing");
		case TaskState::Completed: return QT_TRANSLATE_NOOP("Messages", "Done");
		case TaskState::Error: return QT_TRANSLATE_NOOP("Messages", "Error");
		case TaskState::Cancelled: return QT_TRANSLATE_NOOP("Messages", "Cancelled");
	}
	return QT_TRANSLATE_NOOP("Messages", "Pending");
}

namespace {

constexpr const char *kSkipped = QT_TRANSLATE_NOOP("Messages", "Already on the console — skipped.");
constexpr const char *kAlreadyInstalled = QT_TRANSLATE_NOOP("Messages", "This package is already "
	"installed on the console, and the console will not install it over itself (BGFT "
	"TASK_DUPLICATED). To reinstall it, delete it on the console first, then install again.");
constexpr const char *kHeldWords = QT_TRANSLATE_NOOP("Messages", "It waits for an install under way: the settings changed, and "
	"are used once that one ends.");
constexpr const char *kTurnWords = QT_TRANSLATE_NOOP("Messages", "It waits its turn: two other consoles are being sent to.");
constexpr int64_t kRestMs = 3000; // with nothing to do, its FTP connections are let go of

// How fast it goes, measured at most twice a second from the bytes done.
void samplePace(QueueTask &task, int64_t nowMs, int64_t *lastBytes, int64_t *lastSampleMs)
{
	const double elapsedSeconds = static_cast<double>(nowMs - *lastSampleMs) / 1000.0;
	if(elapsedSeconds < 0.5)
		return;
	const double delta = static_cast<double>(task.doneBytes - *lastBytes);
	task.bytesPerSecond = delta > 0 ? delta / elapsedSeconds : 0.0;
	*lastBytes = task.doneBytes;
	*lastSampleMs = nowMs;
}

// The seconds left at that pace (-1: not known).
int64_t etaFromPace(const QueueTask &task)
{
	return task.bytesPerSecond > 1.0 && task.totalBytes > task.doneBytes
		? static_cast<int64_t>(static_cast<double>(task.totalBytes - task.doneBytes) / task.bytesPerSecond)
		: -1;
}

// The folders of the job that sent `path` (library::jobStagingFolder), once
// nothing is in them. No other folder is ever touched.
void dropJobFolder(FtpClient &ftp, const std::string &path)
{
	const auto parentOf = [](const std::string &p) { return p.substr(0, std::min(p.size(), p.find_last_of('/'))); };
	const std::string job = parentOf(path), own = parentOf(job);
	const bool mine = endsWith(own, "/orbislink/staging/" + installationId());
	if(mine || endsWith(own, "/orbislink/staging")) // up to 1.4.5 a job's folder was in there
		ftp.removeDirectory(job);
	if(mine)
		ftp.removeDirectory(own); // refused while another job is in it
}

// The copy a job left on the console to be installed, and its folder.
FtpResult removeCopy(FtpClient &ftp, const std::string &path)
{
	const FtpResult removed = ftp.removeFile(path);
	if(removed.ok)
		dropJobFolder(ftp, path);
	return removed;
}

// A PS5's copy whose install ended just as the app closes: nobody would delete it later.
constexpr int kLastDeleteMs = 3000;

// Installed from the PC: the copy left on the console is no longer useful
// and takes up space.
void removeCopyAfterInstall(QueueTask &task, FtpClient *ftp, const std::atomic<bool> *closing, bool ps5 = false)
{
	if(task.cleanupRemotePath.empty() || !ftp)
		return;
	endThisThreadsWorkWhen(closing, nullptr, ps5 ? kLastDeleteMs : 0); // cancelled just now, it is installed all the same
	const FtpResult removed = removeCopy(*ftp, task.cleanupRemotePath);
	if(removed.ok)
		task.message += " Copy deleted from the console.";
	else
		task.message += " (could not delete " + task.cleanupRemotePath + ": " + removed.message + ")";
}


TaskState taskStateFromName(const std::string &name)
{
	if(name == "validating") return TaskState::Validating;
	if(name == "sending") return TaskState::Sending;
	if(name == "installing") return TaskState::Installing;
	if(name == "completed") return TaskState::Completed;
	if(name == "error") return TaskState::Error;
	if(name == "cancelled") return TaskState::Cancelled;
	return TaskState::Pending;
}

PkgCategory categoryFromCode(const std::string &code)
{
	if(code == "gd") return PkgCategory::Game;
	if(code == "gp") return PkgCategory::Patch;
	if(code == "gpd") return PkgCategory::DeltaPatch;
	if(code == "ac") return PkgCategory::Dlc;
	if(code == "gdt") return PkgCategory::Theme;
	return PkgCategory::Unknown;
}

Json taskToJson(const QueueTask &task)
{
	Json json = Json::makeObject();
	json.set("id", Json::fromString(task.id));
	json.set("local_path", Json::fromString(task.localPath));
	json.set("mode", Json::fromString(transferModeName(task.mode)));
	json.set("state", Json::fromString(taskStateName(task.state)));
	json.set("title", Json::fromString(task.title));
	json.set("title_id", Json::fromString(task.titleId));
	json.set("content_id", Json::fromString(task.contentId));
	json.set("app_version", Json::fromString(task.appVersion));
	json.set("category", Json::fromString(pkgCategoryCode(task.category)));
	json.set("console_task", Json::fromString(task.consoleTask));
	json.set("total_bytes", Json::fromInt(task.totalBytes));
	json.set("done_bytes", Json::fromInt(task.doneBytes));
	json.set("remote_path", Json::fromString(task.remotePath));
	json.set("remote_name", Json::fromString(task.remoteName));
	json.set("replaces", Json::fromBool(task.replaces));
	json.set("sending", Json::fromString(task.sending));
	json.set("placing", Json::fromString(task.placing));
	json.set("cleanup_remote_path", Json::fromString(task.cleanupRemotePath));
	json.set("remote_directory", Json::fromString(task.remoteDirectory));
	json.set("staged_folder", Json::fromString(task.stagedFolder));
	json.set("final_folder", Json::fromString(task.finalFolder));
	json.set("folder_files", Json::fromInt(task.folderFiles));
	json.set("folder_bytes", Json::fromInt(task.folderBytes));
	json.set("install_after", Json::fromBool(task.installAfter));
	json.set("delete_after_install", Json::fromBool(task.deleteAfterInstall));
	json.set("copy_only", Json::fromBool(task.copyOnly));
	json.set("game_task", Json::fromString(task.gameTask));
	json.set("sent_by", Json::fromString(task.sentBy));
	json.set("installed_from_console", Json::fromBool(task.installedFromConsole));
	json.set("put_there_by_other", Json::fromBool(task.putThereByOther && (task.untilSaid || task.isTerminal()))); // else asked again
	json.set("until_said", Json::fromBool(task.untilSaid && !task.isTerminal()));
	json.set("message", Json::fromString(task.message));
	json.set("error_code", Json::fromInt(static_cast<int64_t>(task.errorCode)));
	json.set("attempts", Json::fromInt(task.attempts));
	json.set("created_at", Json::fromInt(task.createdAtUnix));
	json.set("started_at", Json::fromInt(task.startedAtUnix));
	json.set("finished_at", Json::fromInt(task.finishedAtUnix));
	return json;
}

QueueTask taskFromJson(const Json &json)
{
	QueueTask task;
	task.id = json["id"].toString();
	task.localPath = json["local_path"].toString();
	task.mode = transferModeFromName(json["mode"].toString(), TransferMode::DirectInstall);
	task.state = taskStateFromName(json["state"].toString());
	task.title = json["title"].toString();
	task.titleId = json["title_id"].toString();
	task.contentId = json["content_id"].toString();
	task.appVersion = json["app_version"].toString();
	task.category = categoryFromCode(json["category"].toString());
	task.consoleTask = json["console_task"].toString();
	task.totalBytes = json["total_bytes"].toInt();
	task.doneBytes = json["done_bytes"].toInt();
	task.remotePath = json["remote_path"].toString();
	task.remoteName = json["remote_name"].toString();
	task.replaces = json["replaces"].toLooseBool(false);
	task.sending = json["sending"].toString();
	task.placing = json["placing"].toString();
	task.cleanupRemotePath = json["cleanup_remote_path"].toString();
	task.remoteDirectory = json["remote_directory"].toString();
	task.stagedFolder = json["staged_folder"].toString();
	task.finalFolder = json["final_folder"].toString();
	task.folderFiles = json["folder_files"].toInt();
	task.folderBytes = json["folder_bytes"].toInt();
	task.installAfter = json["install_after"].toLooseBool(false);
	task.deleteAfterInstall = json["delete_after_install"].toLooseBool(false);
	task.copyOnly = json["copy_only"].toLooseBool(false);
	task.gameTask = json["game_task"].toString();
	task.sentBy = json["sent_by"].toString();
	task.installedFromConsole = json["installed_from_console"].toLooseBool(false);
	task.putThereByOther = json["put_there_by_other"].toLooseBool(false);
	task.heldByOther = task.untilSaid = json["until_said"].toLooseBool(false);
	task.message = json["message"].toString();
	if(task.message == kHeldWords || task.message == kTurnWords)
		task.message.clear(); // true only until the app closes
	task.errorCode = static_cast<uint32_t>(json["error_code"].toInt());
	task.attempts = static_cast<int>(json["attempts"].toInt());
	task.createdAtUnix = json["created_at"].toInt();
	task.startedAtUnix = json["started_at"].toInt();
	task.finishedAtUnix = json["finished_at"].toInt();
	task.httpToken = json["http_token"].toString(); // only from another queue of this run
	return task;
}

// What the console's download list calls a package of this kind.
TaskSubType taskSubTypeOf(PkgCategory category)
{
	switch(category)
	{
		case PkgCategory::Patch:
		case PkgCategory::DeltaPatch: return TaskSubType::Patch;
		case PkgCategory::Dlc: return TaskSubType::AdditionalContent;
		default: break;
	}
	return TaskSubType::Game;
}

std::string parentFolder(const std::string &path)
{
	return path.substr(0, std::max<size_t>(path.find_last_of('/'), 1));
}

// Whether `path` is taken on the console. SIZE answers for a file; its
// folder's listing settles the rest (a server without SIZE, a folder of
// that name, a SIZE that says "no such file" for a file it cannot size).
// Nothing when it cannot be known: nothing is ever written over then.
std::optional<bool> nameTaken(FtpClient &ftp, const std::string &path)
{
	int64_t size = -1;
	if(ftp.remoteSize(path, &size).ok && size >= 0)
		return true;
	const size_t slash = path.find_last_of('/');
	std::vector<FtpEntry> entries;
	if(slash == std::string::npos || !ftp.list(slash == 0 ? "/" : path.substr(0, slash), &entries).ok)
		return std::nullopt;
	const std::string name = path.substr(slash + 1);
	return std::any_of(entries.begin(), entries.end(), [&](const FtpEntry &entry) { return entry.name == name; });
}

// The bytes of a file there, from the listing on a server without SIZE; -1 when nothing tells.
int64_t sizeThere(FtpClient &ftp, const std::string &path)
{
	int64_t size = -1;
	if(ftp.remoteSize(path, &size).ok && size >= 0)
		return size;
	std::vector<FtpEntry> entries;
	ftp.list(parentFolder(path), &entries);
	for(const FtpEntry &entry : entries)
		if(entry.path == path && !entry.isDirectory)
			return entry.size;
	return -1;
}

// The PC's file as it is now: another try goes on from what is on the console
// only while this stays the same.
std::string stampOf(const std::string &path)
{
	std::error_code error;
	const auto when = std::filesystem::last_write_time(std::filesystem::u8path(path), error);
	return error ? std::string() : std::to_string(fileSize(path)) + "@" + std::to_string(when.time_since_epoch().count());
}

// The files under `folder`, every level down, and their bytes; false when
// a listing fails.
bool countFiles(FtpClient &ftp, const std::string &folder, int64_t *files, int64_t *bytes, int depth = 0)
{
	std::vector<FtpEntry> entries;
	if(depth > 32 || !ftp.list(folder, &entries).ok)
		return false;
	for(const FtpEntry &entry : entries)
	{
		if(entry.name == "." || entry.name == "..")
			continue;
		if(entry.isDirectory && !countFiles(ftp, folder + "/" + entry.name, files, bytes, depth + 1))
			return false;
		if(!entry.isDirectory)
		{
			*files += 1;
			*bytes += entry.size;
		}
	}
	return true;
}

// A file of a folder sent through staging that is not there: Retry needs
// every one of them to put the folder in place.
bool missingFromFolder(const QueueTask &task)
{
	return !task.stagedFolder.empty() && (task.state == TaskState::Error || task.state == TaskState::Cancelled);
}

bool installs(const QueueTask &task, const Settings &settings)
{
	return task.mode != TransferMode::FtpUpload
		|| (!task.copyOnly && (task.installAfter || settings.installAfterUpload) && fileExtensionLower(task.localPath) == ".pkg");
}

// An update or a DLC: no use without its game.
bool isExtra(const QueueTask &task)
{
	return task.category == PkgCategory::Patch || task.category == PkgCategory::DeltaPatch || task.category == PkgCategory::Dlc;
}

// It ended, and the game is on the console all the same.
bool alreadyThere(const QueueTask &task) { return task.message == kSkipped || startsWith(task.message, kAlreadyInstalled); }

} // namespace

bool SendTurns::take(const void *who)
{
	std::lock_guard<std::mutex> lock(mutex_);
	const int64_t now = monotonicMillis();
	line_.erase(std::remove_if(line_.begin(), line_.end(), [&](const Place &one) { return one.who != who && now - one.askedMs > 5000; }), line_.end());
	auto its = std::find_if(line_.begin(), line_.end(), [who](const Place &one) { return one.who == who; });
	if(its == line_.end())
		its = line_.insert(its, { who, now });
	its->askedMs = now;
	if(its - line_.begin() >= left_)
		return false;
	line_.erase(its);
	--left_;
	return true;
}

void SendTurns::give()
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		++left_;
	}
	room_.notify_all();
}

void SendTurns::leave(const void *who)
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		line_.erase(std::remove_if(line_.begin(), line_.end(), [who](const Place &one) { return one.who == who; }), line_.end());
	}
	room_.notify_all();
}

void SendTurns::wait(const void *who, std::chrono::milliseconds most)
{
	std::unique_lock<std::mutex> lock(mutex_);
	room_.wait_for(lock, most, [&]() {
		const auto its = std::find_if(line_.begin(), line_.end(), [who](const Place &one) { return one.who == who; });
		return its == line_.end() || its - line_.begin() < left_;
	});
}

InstallQueue::InstallQueue(Dependencies dependencies, Settings settings)
	: InstallQueue(dependencies, std::move(settings), Tuning())
{
}

InstallQueue::InstallQueue(Dependencies dependencies, Settings settings, Tuning tuning)
	: deps_(dependencies), tuning_(tuning), settings_(std::move(settings))
{
}

InstallQueue::~InstallQueue() { stop(); }

void InstallQueue::setSettings(const Settings &settings)
{
	std::lock_guard<std::mutex> lock(mutex_);
	settings_ = settings;
}

Settings InstallQueue::settings() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return settings_;
}

void InstallQueue::setListener(std::function<void(const QueueTask &)> listener)
{
	std::lock_guard<std::mutex> lock(mutex_);
	listener_ = std::move(listener);
}

void InstallQueue::setExistingPolicyResolver(std::function<ExistingPolicy(const QueueTask &)> resolver)
{
	std::lock_guard<std::mutex> lock(mutex_);
	existingPolicy_ = std::move(resolver);
}

std::string InstallQueue::pauseReason() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return pauseReason_;
}

bool InstallQueue::working() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return !currentId_.empty();
}

std::vector<QueueTask> InstallQueue::needThisPc() const
{
	std::vector<QueueTask> need;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(const QueueTask &task : tasks_)
			if(task.id == currentId_ && task.mode != TransferMode::ConsoleInstall)
				need.push_back(task);
		for(const QueueTask &task : history_) // given up on here, and the console may still ask for it
			if(!task.httpToken.empty())
				need.push_back(task);
	}
	need.erase(std::remove_if(need.begin(), need.end(), [this](const QueueTask &task) {
		if(task.httpToken.empty())
			return false; // being sent, or about to be served
		ServedFileStats served;
		return !deps_.httpServer || !deps_.httpServer->statsForToken(task.httpToken, &served) || served.bytesCovered >= served.size
			|| monotonicMillis() - served.lastAskedMs > tuning_.forgottenMs;
	}), need.end());
	return need;
}

bool InstallQueue::holdInstalls(bool hold)
{
	std::vector<QueueTask> told;
	bool installing = false;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(QueueTask &queued : tasks_)
			if(holdInstalls_ && !hold && queued.message == kHeldWords)
			{
				queued.message.clear(); // it waits its turn, and no longer for that
				told.push_back(queued);
			}
		holdInstalls_ = hold;
		installing = installing_;
	}
	for(const QueueTask &task : told)
		notify(task);
	return installing;
}

void InstallQueue::sortBatch(std::vector<QueueTask> &batch)
{
	// Base game (gd) → patch (gp) → DLC (ac) within the same TITLE_ID,
	// keeping the relative order of the titles as they were dropped.
	std::vector<std::string> titleOrder;
	for(const QueueTask &task : batch)
	{
		if(std::find(titleOrder.begin(), titleOrder.end(), task.titleId) == titleOrder.end())
			titleOrder.push_back(task.titleId);
	}
	std::stable_sort(batch.begin(), batch.end(), [&](const QueueTask &a, const QueueTask &b) {
		const auto indexA = std::find(titleOrder.begin(), titleOrder.end(), a.titleId) - titleOrder.begin();
		const auto indexB = std::find(titleOrder.begin(), titleOrder.end(), b.titleId) - titleOrder.begin();
		if(indexA != indexB)
			return indexA < indexB;
		return pkgCategoryInstallOrder(a.category) < pkgCategoryInstallOrder(b.category);
	});
}

std::string InstallQueue::enqueueConsoleInstall(const std::string &remotePath, const PkgInfo &info)
{
	QueueTask task;
	task.id = randomToken(8);
	// The path on the console stands for the file: one card per package.
	task.localPath = remotePath;
	task.remotePath = remotePath;
	task.mode = TransferMode::ConsoleInstall;
	task.state = TaskState::Pending;
	task.title = info.displayTitle();
	task.titleId = info.titleId;
	task.contentId = info.contentId;
	task.appVersion = info.appVersion;
	task.category = info.kind;
	task.totalBytes = info.fileSize;
	task.createdAtUnix = nowUnixSeconds();
	{
		std::lock_guard<std::mutex> lock(mutex_);
		tasks_.push_back(task);
	}
	logInfo("Queued: " + task.title + " (installed from " + remotePath + ")");
	notify(task);
	wakeup_.notify_all();
	return task.id;
}

std::string InstallQueue::enqueueOne(const std::string &path, TransferMode mode, std::string *error)
{
	std::vector<std::string> rejected;
	const std::vector<std::string> ids = enqueue({ path }, mode, &rejected);
	if(ids.empty())
	{
		if(error)
			*error = rejected.empty() ? QT_TRANSLATE_NOOP("Messages", "File rejected.") : rejected.front();
		return std::string();
	}
	return ids.front();
}

std::string InstallQueue::enqueueUploadTo(const std::string &path,
	const std::string &directory, bool install, std::string *error)
{
	std::vector<std::string> rejected;
	const std::vector<std::string> ids = enqueue({ path }, TransferMode::FtpUpload, &rejected,
		nullptr, [&](QueueTask &task) {
			task.remoteDirectory = directory;
			task.installAfter = install;
			task.deleteAfterInstall = install;
			task.copyOnly = !install;
		});
	if(ids.empty())
	{
		if(error)
			*error = rejected.empty() ? std::string("rejected") : rejected.front();
		return std::string();
	}
	return ids.front();
}

std::vector<std::string> InstallQueue::enqueue(const std::vector<std::string> &paths,
	TransferMode mode, std::vector<std::string> *rejected,
	const std::vector<std::string> *remoteNames)
{
	return enqueue(paths, mode, rejected, remoteNames, nullptr);
}

std::vector<std::string> InstallQueue::enqueue(const std::vector<std::string> &paths,
	TransferMode mode, std::vector<std::string> *rejected,
	const std::vector<std::string> *remoteNames, const std::function<void(QueueTask &)> &adjust)
{
	PkgInspector inspector;
	std::vector<QueueTask> batch;
	std::vector<std::string> ids;

	for(size_t index = 0; index < paths.size(); ++index)
	{
		const std::string &path = paths[index];
		const PkgInfo info = inspector.inspect(path);
		// Any other file is still copied over FTP as it is (an ISO for the
		// USB drive, a payload, a PS3 package for RPCS3) — never installed.
		const bool plainCopy = !info.valid && mode == TransferMode::FtpUpload && fileSize(path) >= 0;
		if(plainCopy && fileExtensionLower(path) == ".pkg")
			logInfo("Not a PS4 package (" + info.error + "): " + path + " is copied over FTP as it is, not installed.");
		if(!info.valid && !plainCopy)
		{
			const std::string reason = info.error.empty() ? QT_TRANSLATE_NOOP("Messages", "This file is not a valid PS4 pkg.")
													  : info.error;
			logWarning("File rejected: " + path + " — " + reason);
			if(rejected)
				rejected->push_back(baseName(path) + ": " + reason);
			continue;
		}
		// A PS5 package installs only on a PS5; to a PS4 it can only be
		// copied (over FTP), never installed.
		if(info.valid && info.ps5 && mode == TransferMode::DirectInstall && deps_.installer
			&& !deps_.installer->installsFromConsole())
		{
			const std::string reason = QT_TRANSLATE_NOOP("Messages", "A PS5 package: only a PS5 installs it, and the "
				"console in use is a PS4.");
			logWarning("File rejected: " + path + " — " + reason);
			if(rejected)
				rejected->push_back(baseName(path) + ": " + reason);
			continue;
		}

		QueueTask task;
		task.id = randomToken(8);
		task.localPath = path;
		task.mode = mode;
		if(remoteNames && index < remoteNames->size())
			task.remoteName = (*remoteNames)[index];
		task.state = TaskState::Pending;
		task.title = plainCopy ? baseName(path) : info.displayTitle();
		task.titleId = info.titleId;
		task.contentId = info.contentId;
		task.appVersion = info.appVersion;
		task.category = plainCopy ? PkgCategory::Unknown : info.kind;
		task.totalBytes = plainCopy ? fileSize(path) : info.fileSize;
		task.createdAtUnix = nowUnixSeconds();
		if(adjust)
			adjust(task);
		// Firmware library overrides are never sent, wherever they come from.
		if(mode == TransferMode::FtpUpload
			&& library::firmwareLibraryPath((task.remoteDirectory.empty() ? settings().ftpUploadDirectory : task.remoteDirectory)
				+ "/" + (task.remoteName.empty() ? baseName(path) : task.remoteName)))
		{
			const std::string reason = QT_TRANSLATE_NOOP("Messages", "Firmware library overrides are not sent by this app.");
			logWarning("File rejected: " + path + " — " + reason);
			if(rejected)
				rejected->push_back(baseName(path) + ": " + reason);
			continue;
		}
		batch.push_back(task);
	}

	sortBatch(batch);

	{
		std::lock_guard<std::mutex> lock(mutex_);
		// Where the tasks to go next are put: before the first one waiting.
		size_t ahead = static_cast<size_t>(std::find_if(tasks_.begin(), tasks_.end(),
			[](const QueueTask &queued) { return queued.state == TaskState::Pending; }) - tasks_.begin());
		for(const QueueTask &task : batch)
		{
			if(task.next)
				tasks_.insert(tasks_.begin() + static_cast<std::ptrdiff_t>(ahead++), task);
			else
				tasks_.push_back(task);
			ids.push_back(task.id);
		}
		// Asked for from two places at once, an update may come in before its game.
		for(const QueueTask &task : batch)
			putExtrasAfter(task);
	}
	for(const QueueTask &task : batch)
	{
		logInfo("Queued: " + task.title + (task.titleId.empty() ? std::string() : " [" + task.titleId + "]") + " ("
			+ pkgCategoryLabel(task.category) + ", " + humanBytes(task.totalBytes) + ")");
		notify(task);
	}
	wakeup_.notify_all();
	return ids;
}

void InstallQueue::start()
{
	std::lock_guard<std::mutex> lock(startStopMutex_);
	if(running_.exchange(true))
		return;
	stopping_.store(false);
	worker_ = std::thread(&InstallQueue::workerLoop, this);
}

void InstallQueue::stop()
{
	std::lock_guard<std::mutex> lock(startStopMutex_);
	if(!running_.exchange(false))
		return;
	stopping_.store(true);
	if(deps_.ftp)
		deps_.ftp->cancel();
	wakeup_.notify_all();
	if(deps_.turns)
		deps_.turns->leave(this);
	if(worker_.joinable())
		worker_.join();
	if(deps_.turns)
		deps_.turns->leave(this); // it may have asked once more
	if(deps_.ftp)
		deps_.ftp->dropIdleHandles(); // a console that takes one connection would say no to everybody else
}

void InstallQueue::pause(const std::string &reason)
{
	waitingForService_.store(false); // whoever pauses it says when it goes on
	waitingForFtp_.store(false);
	paused_.store(true);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		pauseReason_ = reason;
	}
	if(!reason.empty())
		logWarning("Queue paused: " + reason);
}

void InstallQueue::resume(bool ftpAnswers)
{
	ftpAnswers_.store(ftpAnswers);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		pauseReason_.clear();
	}
	waitingForService_.store(false);
	waitingForFtp_.store(false);
	paused_.store(false);
	wakeup_.notify_all();
}

namespace {

// Cut as it replaced a file, and never seen whole since: that one may still be aside.
const char *cancelledWords(bool replacing)
{
	return replacing
		? QT_TRANSLATE_NOOP("Messages", "Cancelled by the user. An earlier try was cut as it replaced the file on the console: "
			"if that one is not in its place, it is beside it, with a name that ends in -old.")
		: QT_TRANSLATE_NOOP("Messages", "Cancelled by the user.");
}

// Given to the console before, it was not told to stop.
const char *cancelledWords(const QueueTask &task)
{
	return task.installedFromConsole ? kGoesOnByItself : cancelledWords(task.replaces && !task.placing.empty());
}

} // namespace

bool InstallQueue::cancel(const std::string &id)
{
	QueueTask cancelled;
	std::vector<QueueTask> along;
	bool found = false, late = false;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(currentId_ == id)
		{
			// The transfer's own progress callback sees this and stops it.
			// Not ftp->cancel(): the file browser shares that client, and a
			// download of its own going on at the same time would stop too.
			cancelCurrent_.store(true);
			const auto current = std::find_if(tasks_.begin(), tasks_.end(), [&id](const QueueTask &task) { return task.id == id; });
			late = current != tasks_.end() && !current->placing.empty();
			if(!late)
				return true;
			current->message = QT_TRANSLATE_NOOP("Messages", "It was already being put in its place when it was cancelled: "
				"it ends once the console answers.");
			cancelled = *current;
		}
		for(auto it = tasks_.begin(); !late && it != tasks_.end(); ++it)
		{
			if(it->id != id)
				continue;
			it->state = TaskState::Cancelled;
			it->message = cancelledWords(*it);
			withdrawAddress(*it);
			it->finishedAtUnix = nowUnixSeconds();
			cancelled = *it;
			tasks_.erase(it);
			history_.push_front(cancelled);
			along = endWithGame(cancelled);
			trimHistory();
			found = true;
			break;
		}
	}
	if(found || late)
		notify(cancelled);
	for(const QueueTask &ended : along)
		notify(ended);
	return found || late;
}

bool InstallQueue::retry(const std::string &id, bool clearForeignTask)
{
	QueueTask task;
	bool found = false;
	// A folder sent through staging goes back as one: its files that did not
	// arrive (or were not sent once one failed) are retried with it.
	std::vector<QueueTask> folder;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(auto it = history_.begin(); it != history_.end(); ++it)
		{
			if(it->id != id)
				continue;
			task = *it;
			history_.erase(it);
			found = true;
			break;
		}
		if(!found)
		{
			for(auto &queued : tasks_)
			{
				if(queued.id != id || !queued.isTerminal())
					continue;
				task = queued;
				found = true;
				break;
			}
			if(found)
				tasks_.erase(std::remove_if(tasks_.begin(), tasks_.end(),
								 [&](const QueueTask &t) { return t.id == id; }),
					tasks_.end());
		}
		if(found)
		{
			task.state = TaskState::Pending;
			task.message.clear();
			task.errorCode = 0;
			task.doneBytes = 0;
			task.consoleTaskId = -1;
			task.clearTaskId = clearForeignTask ? task.foreignTaskId : -1;
			task.foreignTaskId = -1;
			task.installedFromConsole = false; // the person says to ask for it again
			task.gameTask.clear();
			task.heldByOther = task.putThereByOther = task.untilSaid = false; // asked about again, and at once
			askAgainAtMs_.erase(task.id);
			withdrawAddress(task); // still kept for a console that had not asked: never two at once
			task.finishedAtUnix = 0;
			task.createdAtUnix = nowUnixSeconds(); // asked for now: its game may be there since (fromJson)
			tasks_.push_back(task);
			// Put in the queue again by hand while its game was out of it: after the game.
			const auto waits = [&](const QueueTask &other) { return waitsForGame(other, task); };
			putExtrasAfter(task);
			const auto goesToo = [&task](const QueueTask &other) {
				return (missingFromFolder(other) && other.stagedFolder == task.stagedFolder) || other.gameTask == task.id;
			};
			for(auto it = history_.rbegin(); it != history_.rend(); ++it)
				if(goesToo(*it))
				{
					// The one that waits stands for it.
					if(it->gameTask == task.id && std::any_of(tasks_.begin(), tasks_.end(), [&](const QueueTask &other) {
						   return waits(other) && (other.localPath == it->localPath || (!it->contentId.empty() && other.contentId == it->contentId
							   && other.category == it->category));
					   }))
						continue;
					QueueTask again = *it;
					again.state = TaskState::Pending;
					again.message.clear();
					again.errorCode = 0;
					again.doneBytes = 0;
					again.finishedAtUnix = 0;
					again.createdAtUnix = task.createdAtUnix;
					again.gameTask.clear();
					again.heldByOther = again.putThereByOther = again.untilSaid = false;
					askAgainAtMs_.erase(again.id);
					folder.push_back(again);
				}
			history_.erase(std::remove_if(history_.begin(), history_.end(), goesToo), history_.end());
			tasks_.insert(tasks_.end(), folder.begin(), folder.end());
		}
	}
	if(found)
	{
		notify(task);
		for(const QueueTask &again : folder)
			notify(again);
		wakeup_.notify_all();
	}
	return found;
}

bool InstallQueue::remove(const std::string &id)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if(currentId_ == id)
		return false;
	const auto waiting = std::find_if(tasks_.begin(), tasks_.end(), [&](const QueueTask &task) { return task.id == id; });
	if(waiting != tasks_.end())
	{
		withdrawAddress(*waiting);
		tasks_.erase(waiting);
		return true;
	}
	const auto finished =
		std::find_if(history_.begin(), history_.end(), [&](const QueueTask &task) { return task.id == id; });
	if(finished == history_.end())
		return false;
	withdrawAddress(*finished);
	const std::string folder = missingFromFolder(*finished) ? finished->stagedFolder : std::string();
	history_.erase(finished);
	if(!folder.empty())
		history_.erase(std::remove_if(history_.begin(), history_.end(),
						   [&folder](const QueueTask &task) { return missingFromFolder(task) && task.stagedFolder == folder; }),
			history_.end());
	return true;
}

bool InstallQueue::moveUp(const std::string &id)
{
	std::lock_guard<std::mutex> lock(mutex_);
	for(size_t i = 1; i < tasks_.size(); ++i)
	{
		if(tasks_[i].id != id)
			continue;
		if(tasks_[i - 1].id == currentId_)
			return false;
		std::swap(tasks_[i], tasks_[i - 1]);
		return true;
	}
	return false;
}

bool InstallQueue::moveDown(const std::string &id)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if(tasks_.size() < 2)
		return false;
	for(size_t i = 0; i + 1 < tasks_.size(); ++i)
	{
		if(tasks_[i].id != id)
			continue;
		if(tasks_[i].id == currentId_)
			return false;
		std::swap(tasks_[i], tasks_[i + 1]);
		return true;
	}
	return false;
}

std::vector<QueueTask> InstallQueue::tasks() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return std::vector<QueueTask>(tasks_.begin(), tasks_.end());
}

std::vector<QueueTask> InstallQueue::history(size_t newest) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return std::vector<QueueTask>(history_.begin(),
		history_.begin() + static_cast<std::ptrdiff_t>(std::min(newest, history_.size())));
}

bool InstallQueue::task(const std::string &id, QueueTask *out) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	for(const QueueTask &task : tasks_)
	{
		if(task.id != id)
			continue;
		if(out)
			*out = task;
		return true;
	}
	for(const QueueTask &task : history_)
	{
		if(task.id != id)
			continue;
		if(out)
			*out = task;
		return true;
	}
	return false;
}

void InstallQueue::notify(const QueueTask &task)
{
	std::function<void(const QueueTask &)> listener;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		listener = listener_;
	}
	if(listener)
		listener(task);
}

void InstallQueue::updateTask(const QueueTask &task)
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(QueueTask &queued : tasks_)
		{
			if(queued.id == task.id)
			{
				queued = task;
				break;
			}
		}
	}
	notify(task);
}

void InstallQueue::finishTask(QueueTask task)
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(!running_.load() && task.state != TaskState::Completed)
		{
			// Cut by the queue stopping (the app closes, its console moved): not over, and saved as it was.
			if(!cancelCurrent_.load())
			{
				currentId_.clear();
				return;
			}
			// Unless the person had cancelled it: cut as it was put in its place, it says where things are.
			if(task.state != TaskState::Cancelled && task.placing.empty())
				task.message = cancelledWords(task);
			task.state = TaskState::Cancelled;
		}
	}
	// It failed as another console answers there by now: it waits for its own (mayGoOn), and goes on from what that one has.
	if(std::string why; task.state == TaskState::Error && deps_.mayChange && !deps_.mayChange(&why))
	{
		if(requeue(&task, why))
			notify(task);
		return;
	}
	task.finishedAtUnix = nowUnixSeconds();
	std::vector<QueueTask> along;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		tasks_.erase(std::remove_if(tasks_.begin(), tasks_.end(),
						 [&](const QueueTask &queued) { return queued.id == task.id; }),
			tasks_.end());
		history_.push_front(task);
		along = endWithGame(task);
		trimHistory();
		currentId_.clear();
		if(std::none_of(tasks_.begin(), tasks_.end(), [this](const QueueTask &one) { return one.stagedFolder == folderLetGo_; }))
			folderLetGo_.clear(); // over, and asked about again if it is sent again
	}
	notify(task);
	for(const QueueTask &ended : along)
		notify(ended);
}

bool InstallQueue::waitsForGame(const QueueTask &extra, const QueueTask &game) const
{
	return isExtra(extra) && extra.titleId == game.titleId && extra.state == TaskState::Pending && extra.id != currentId_
		&& installs(extra, settings_);
}

void InstallQueue::putExtrasAfter(const QueueTask &game)
{
	if(game.category != PkgCategory::Game || game.titleId.empty() || !installs(game, settings_))
		return;
	const auto its = std::find_if(tasks_.begin(), tasks_.end(), [&](const QueueTask &task) { return task.id == game.id; });
	const auto after = std::stable_partition(tasks_.begin(), its, [&](const QueueTask &task) { return !waitsForGame(task, game); });
	if(its != tasks_.end())
		std::rotate(after, its, std::next(its));
}

std::vector<QueueTask> InstallQueue::endWithGame(const QueueTask &game)
{
	std::vector<QueueTask> ended;
	const auto itsGame = [&](const QueueTask &task) {
		return task.category == PkgCategory::Game && task.titleId == game.titleId && installs(task, settings_);
	};
	if(game.state == TaskState::Completed || game.titleId.empty() || !itsGame(game) || alreadyThere(game) || game.putThereByOther
		|| std::any_of(tasks_.begin(), tasks_.end(), itsGame)) // sent again from another file: that one takes them
		return ended;
	for(auto it = tasks_.begin(); it != tasks_.end();)
	{
		// One asked for after that was asked for without it (a saved queue: fromJson).
		if(!waitsForGame(*it, game) || (game.finishedAtUnix > 0 && it->createdAtUnix > game.finishedAtUnix))
		{
			++it;
			continue;
		}
		it->state = TaskState::Cancelled;
		it->message = QT_TRANSLATE_NOOP("Messages", "Not sent: its game did not install.");
		it->gameTask = game.id;
		withdrawAddress(*it);
		it->finishedAtUnix = nowUnixSeconds();
		ended.push_back(*it);
		history_.push_front(*it);
		it = tasks_.erase(it);
	}
	return ended;
}

void InstallQueue::trimHistory()
{
	if(history_.size() <= tuning_.historyLimit)
		return;
	// What goes back as one: a folder's files, and a game with what ended with it.
	std::set<std::string> games;
	for(const QueueTask &task : history_)
		games.insert(task.gameTask);
	games.erase(std::string());
	std::vector<std::string> groups; // the newest ones to recover
	size_t seen = 0;
	history_.erase(std::remove_if(history_.begin(), history_.end(),
					   [&](const QueueTask &task) {
						   const std::string group = missingFromFolder(task) ? task.stagedFolder
							   : !task.gameTask.empty() ? task.gameTask : games.count(task.id) ? task.id : std::string();
						   bool needed = !group.empty();
						   if(needed && std::find(groups.begin(), groups.end(), group) == groups.end())
						   {
							   needed = groups.size() < tuning_.recoverableFolders;
							   if(needed)
								   groups.push_back(group);
						   }
						   return ++seen > tuning_.historyLimit && !needed;
					   }),
		history_.end());
}

bool InstallQueue::installerAway(const InstallerResult &result)
{
	return result.errorCode == 0 && result.unavailable();
}

std::string InstallQueue::waitingReason(const InstallerResult &result) const
{
	// On a PS5 it depends on the jailbreak, which only the pages know: they say how.
	if(deps_.installer && deps_.installer->installsFromConsole())
		return QT_TRANSLATE_NOOP("Messages", "Waiting for an installer on the console. The install goes on by "
			"itself once one answers.");
	return result.message;
}

void InstallQueue::withdrawAddress(QueueTask &task)
{
	if(deps_.httpServer && !task.httpToken.empty())
		deps_.httpServer->unregisterFile(task.httpToken);
	task.httpToken.clear();
}

void InstallQueue::requeueForServiceLoss(QueueTask task, const std::string &reason, bool ftp)
{
	if(!requeue(&task, reason))
		return;
	pause(reason);
	waitingForFtp_.store(ftp);
	waitingForService_.store(true);
	notify(task);
}

bool InstallQueue::requeue(QueueTask *again, const std::string &reason)
{
	QueueTask &task = *again;
	task.state = TaskState::Pending;
	task.message = reason;
	task.doneBytes = 0;
	task.consoleTaskId = -1;
	withdrawAddress(task);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(!cancelCurrent_.load())
		{
			for(QueueTask &queued : tasks_)
			{
				if(queued.id == task.id)
				{
					queued = task;
					break;
				}
			}
			currentId_.clear();
			return true;
		}
	}
	task.state = TaskState::Cancelled;
	task.message = cancelledWords(task);
	finishTask(task);
	return false;
}

bool InstallQueue::mayGoOn()
{
	const auto next = [this]() {
		return std::find_if(tasks_.begin(), tasks_.end(), [](const QueueTask &task) { return task.state == TaskState::Pending; });
	};
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(!deps_.mayChange || next() == tasks_.end())
			return true;
	}
	std::string why;
	if(deps_.mayChange(&why))
		return true;
	QueueTask told;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const auto waiting = next();
		if(waiting == tasks_.end() || waiting->message == why)
			return false;
		waiting->message = why;
		told = *waiting;
	}
	notify(told);
	return false;
}

bool InstallQueue::dropConsoleTask(int id)
{
	if(deps_.mayChange && !deps_.mayChange(nullptr))
		return false; // the number is another one's there
	const InstallerResult stopped = deps_.installer->stopTask(id);
	if(!installerAway(stopped))
		deps_.installer->unregisterTask(id);
	return stopped.ok;
}

bool InstallQueue::takeNextTask(QueueTask *task)
{
	std::vector<QueueTask> held;
	const bool taken = takeNextTask(task, &held);
	for(const QueueTask &one : held)
		notify(one);
	return taken;
}

bool InstallQueue::takeNextTask(QueueTask *task, std::vector<QueueTask> *held)
{
	std::lock_guard<std::mutex> lock(mutex_);
	bool waits = false; // an install that is held back
	const bool noFtp = waitingForFtp_.load();
	bool behind = false; // a package that installs once FTP is back and it is sent
	std::map<std::string, std::string> heldGames; // those another device holds back, and why: what goes with them waits too
	for(QueueTask &queued : tasks_)
	{
		if(queued.state != TaskState::Pending)
			continue;
		const bool install = queued.mode != TransferMode::FtpUpload;
		// What is only copied goes on. What installs once sent keeps its place: it may be the update of the one that waits.
		const bool goesIn = installs(queued, settings_);
		waits = waits || (holdInstalls_ && install);
		behind = behind || (noFtp && goesIn && !install);
		if(behind || (noFtp && !install))
			continue; // why is on the queue's notice
		if(const auto again = askAgainAtMs_.find(queued.id);
			queued.untilSaid || (again != askAgainAtMs_.end() && monotonicMillis() < again->second))
		{
			if(queued.category == PkgCategory::Game && goesIn && !queued.titleId.empty() && !queued.putThereByOther)
				heldGames[queued.titleId] = queued.message;
			continue;
		}
		if(const auto game = heldGames.find(queued.titleId); game != heldGames.end() && goesIn && isExtra(queued))
		{
			if(queued.message != game->second || !queued.heldByOther) // read back from disk, it has the words alone
			{
				queued.message = game->second;
				queued.heldByOther = true;
				held->push_back(queued);
			}
			continue;
		}
		if(waits && goesIn)
		{
			if(queued.message != kHeldWords)
			{
				queued.message = kHeldWords;
				held->push_back(queued);
			}
			continue;
		}
		if(deps_.turns && queued.mode != TransferMode::ConsoleInstall && !(hasTurn_ = deps_.turns->take(this)))
		{
			if(queued.message != kTurnWords)
			{
				queued.message = kTurnWords;
				held->push_back(queued);
			}
			inLine_ = true;
			return false;
		}
		currentId_ = queued.id;
		cancelCurrent_.store(false); // from here on, cancelling is about this one
		askAgainAtMs_.erase(queued.id);
		queued.startedAtUnix = nowUnixSeconds();
		queued.attempts += 1;
		*task = queued;
		task->heldByOther = task->putThereByOther = false;
		task->message.clear(); // why it waited
		if(!queued.heldByOther)
			queued.message.clear(); // what another device holds says so, and can be sent all the same, until mayBegin() answers
		atWork_.store(true);
		installing_ = queued.mode != TransferMode::FtpUpload;
		return true;
	}
	return false;
}

bool InstallQueue::mayBegin(QueueTask *taken)
{
	QueueTask &task = *taken;
	// A loose file is nobody else's: it goes up under a name of this app's own.
	if(!deps_.mayBegin || task.overOther || (task.titleId.empty() && task.finalFolder.empty() && !installs(task, settings()))
		|| (!task.stagedFolder.empty() && task.stagedFolder == folderLetGo_))
		return true;
	QueueTask asked = task;
	asked.installAfter = installs(task, settings()); // the settings may say so for it
	if(deps_.ftp)
		deps_.ftp->dropIdleHandles(); // the others are asked on another connection, and the server may take only one
	const HeldByOther held = deps_.mayBegin(asked);
	if(held.againMs <= 0)
	{
		folderLetGo_ = task.stagedFolder;
		std::vector<QueueTask> free; // what waited with it
		{
			std::lock_guard<std::mutex> lock(mutex_);
			for(QueueTask &one : tasks_)
			{
				if(one.id == task.id)
					task.overOther = one.overOther; // said meanwhile: kept to its end, also when it is cut and goes on later
				if(one.heldByOther && !one.putThereByOther && !one.untilSaid && !task.titleId.empty() && one.titleId == task.titleId)
				{
					one.heldByOther = false;
					one.message.clear();
					askAgainAtMs_.erase(one.id);
					free.push_back(one);
				}
			}
		}
		for(const QueueTask &one : free)
			notify(one);
		return true;
	}
	QueueTask told;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const auto its = std::find_if(tasks_.begin(), tasks_.end(), [&task](const QueueTask &one) { return one.id == task.id; });
		if(its == tasks_.end() || cancelCurrent_.load() || its->overOther)
		{
			task.overOther = its != tasks_.end() && its->overOther;
			task.putThereByOther = !task.overOther && held.putThere; // what goes with it need not end with it
			return true; // cancelled meanwhile: it ends as one under way does
		}
		its->attempts -= 1;
		its->startedAtUnix = 0;
		for(QueueTask &one : tasks_)
			if(one.id == task.id || (!task.finalFolder.empty() && one.finalFolder == task.finalFolder)) // a folder waits whole
			{
				one.message = held.why;
				one.heldByOther = true;
				one.putThereByOther = held.putThere;
				one.untilSaid = held.untilSaid;
				askAgainAtMs_[one.id] = monotonicMillis() + held.againMs;
			}
		currentId_.clear();
		told = *its;
	}
	notify(told);
	return false;
}

bool InstallQueue::goOverOther(const std::string &id)
{
	std::vector<QueueTask> told;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		const auto its = std::find_if(tasks_.begin(), tasks_.end(), [&id](const QueueTask &one) { return one.id == id; });
		if(its == tasks_.end() || !its->heldByOther)
			return false;
		const std::string titleId = its->titleId, folder = its->finalFolder;
		for(QueueTask &one : tasks_)
			if(one.heldByOther && (one.id == id || (!titleId.empty() && one.titleId == titleId) || (!folder.empty() && one.finalFolder == folder)))
			{
				one.heldByOther = one.putThereByOther = one.untilSaid = false;
				one.overOther = true;
				one.message.clear();
				askAgainAtMs_.erase(one.id);
				told.push_back(one);
			}
	}
	for(const QueueTask &one : told)
		notify(one);
	wakeup_.notify_all();
	return true;
}

void InstallQueue::giveTurn()
{
	if(std::exchange(hasTurn_, false))
		deps_.turns->give();
}

void InstallQueue::workerLoop()
{
	while(running_.load())
	{
		endThisThreadsWorkWhen(&stopping_); // a console that no longer answers is not waited for
		atWork_.store(false);
		{
			std::lock_guard<std::mutex> lock(mutex_);
			installing_ = false;
		}
		QueueTask task;
		// Asking takes its time: paused or stopped meanwhile counts.
		const auto stands = [this]() { return paused_.load() && !waitingForFtp_.load(); };
		inLine_ = false;
		if(stands() || !mayGoOn() || stands() || !running_.load() || !takeNextTask(&task))
		{
			if(inLine_) // the moment another is over: a folder's files each take a turn
			{
				deps_.turns->wait(this, std::chrono::milliseconds(500));
				continue;
			}
			if(deps_.turns)
				deps_.turns->leave(this);
			if(deps_.ftp)
				deps_.ftp->dropIdleHandles(kRestMs);
			std::unique_lock<std::mutex> lock(wakeupMutex_);
			wakeup_.wait_for(lock, std::chrono::milliseconds(500),
				[this]() { return !running_.load(); });
			continue;
		}

		struct Turn
		{
			~Turn() { queue->giveTurn(); }
			InstallQueue *queue;
		} const turn { this };
		const std::string letGo = folderLetGo_;
		if(!mayBegin(&task))
			continue;
		if(stands())
		{
			folderLetGo_ = letGo; // nothing of it went: asked about again, as another device may begin on it meanwhile
			task.attempts -= 1;
			task.startedAtUnix = 0;
			if(requeue(&task, std::string()))
				notify(task);
			continue;
		}

		if(task.mode == TransferMode::DirectInstall)
			runDirectInstall(task);
		else if(task.mode == TransferMode::ConsoleInstall)
			runConsoleInstall(task);
		else
			runFtpUpload(task);
	}
	atWork_.store(false);
	std::lock_guard<std::mutex> lock(mutex_);
	installing_ = false; // stopped in the middle of one: the other consoles' do not wait for it
}

void InstallQueue::runDirectInstall(QueueTask task)
{
	endThisThreadsWorkWhen(&stopping_, &cancelCurrent_);
	withdrawAddress(task); // where the queue before this one offered it
	const Settings cfg = settings();

	task.state = TaskState::Validating;
	task.message.clear();
	updateTask(task);

	if(!deps_.installer || !deps_.httpServer)
	{
		task.state = TaskState::Error;
		task.message = QT_TRANSLATE_NOOP("Messages", "Direct install unavailable (HTTP server or "
			"installer missing).");
		finishTask(task);
		return;
	}

	PkgInspector inspector(PkgInspector::Options { false, 4u * 1024 * 1024, 0 });
	const PkgInfo info = inspector.inspect(task.localPath);
	if(!info.valid)
	{
		task.state = TaskState::Error;
		task.message = info.error.empty() ? QT_TRANSLATE_NOOP("Messages", "This file is not a valid PS4 pkg.") : info.error;
		finishTask(task);
		return;
	}
	if(info.ps5 && !deps_.installer->installsFromConsole())
	{
		task.state = TaskState::Error;
		task.message = QT_TRANSLATE_NOOP("Messages", "A PS5 package: only a PS5 installs it, and the console in use "
			"is a PS4.");
		finishTask(task);
		return;
	}
	task.totalBytes = info.fileSize;

	// Already on the console? (§5.6, optional step)
	if(cfg.checkAlreadyInstalled && !task.titleId.empty())
	{
		bool exists = false;
		int64_t installedSize = -1;
		const InstallerResult result = deps_.installer->isExists(task.titleId, &exists, &installedSize);
		if(result.ok && exists)
		{
			std::function<ExistingPolicy(const QueueTask &)> resolver;
			{
				std::lock_guard<std::mutex> lock(mutex_);
				resolver = existingPolicy_;
			}
			const ExistingPolicy policy = resolver ? resolver(task) : ExistingPolicy::Reinstall;
			if(policy == ExistingPolicy::Skip)
			{
				task.state = TaskState::Cancelled;
				task.message = kSkipped;
				finishTask(task);
				return;
			}
			logInfo(task.titleId + " is already on the console; reinstalling.");
		}
	}

	if(!running_.load() || cancelCurrent_.load())
	{
		task.state = TaskState::Cancelled;
		task.message = QT_TRANSLATE_NOOP("Messages", "Cancelled by the user.");
		finishTask(task);
		return;
	}

	// Who installs there takes only what is on the console's own disk: it is sent first, and that copy goes once it is installed.
	if(deps_.ftp && deps_.installer->onlyFromConsole())
	{
		task.mode = TransferMode::FtpUpload;
		task.installAfter = task.deleteAfterInstall = true;
		requeue(&task, std::string());
		return;
	}

	const Settings now = settings();
	task.httpToken = deps_.httpServer->registerFile(task.localPath, baseName(task.localPath),
		now.restrictToConsoleIp ? now.consoleAddress : std::string());
	if(task.httpToken.empty())
	{
		task.state = TaskState::Error;
		task.message = QT_TRANSLATE_NOOP("Messages", "Could not expose the file to the local HTTP "
			"server.");
		finishTask(task);
		return;
	}
	const std::string url = deps_.httpServer->urlForToken(task.httpToken);

	task.state = TaskState::Installing;
	updateTask(task);

	InstallTaskHandle handle;
	const InstallerResult install = startInstall(task, url, &handle);
	if(!install.ok && !running_.load() && !cancelCurrent_.load())
		return finishTask(task); // asked again the next time, for the same address: the console may have taken it
	if(!install.ok)
	{
		deps_.httpServer->unregisterFile(task.httpToken);
		task.httpToken.clear();
		task.errorCode = install.errorCode;
		if(install.errorCode != 0 && isOutOfSpaceError(install.errorCode))
			task.message = describeConsoleError(install.errorCode);
		else
			task.message = install.message;
		// Service down: pause the queue instead of burning the task (§6.3).
		if(installerAway(install))
		{
			requeueForServiceLoss(task, waitingReason(install));
			return;
		}
		task.state = TaskState::Error;
		finishTask(task);
		return;
	}

	task.consoleTaskId = handle.taskId;
	if(!handle.title.empty())
		task.title = handle.title;
	updateTask(task);

	if(handle.taskId < 0 || !deps_.installer->followsTasks())
	{
		followServedInstall(task);
		return;
	}

	// Poll progress every second, with stall detection.
	int64_t startedMs = monotonicMillis();
	int64_t lastBytes = 0;
	int64_t lastSampleMs = startedMs;
	int64_t moved = 0, lastMoveMs = startedMs; // what the console took from here, and what it says it has or prepares
	int64_t waitingSinceMs = startedMs; // for its turn there
	int preparing = 0;
	// The console may count more than the file has, or never ask for its last part.
	const auto allTaken = [&task](const ServedFileStats &sent) {
		return sent.size > 0 && sent.bytesCovered >= (task.totalBytes > 0 ? std::min(sent.size, task.totalBytes) : sent.size);
	};
	int consecutiveProgressFailures = 0;
	bool away = false; // it did not answer the last time
	const bool ps5 = deps_.installer->installsFromConsole();

	for(;;)
	{
		if(!running_.load() || cancelCurrent_.load())
		{
			// A PS5 that has all of it needs nothing more of this PC: closing the app does not stop it.
			if(ServedFileStats sent; ps5 && !cancelCurrent_.load() && deps_.httpServer->statsForToken(task.httpToken, &sent)
				&& allTaken(sent))
			{
				deps_.httpServer->unregisterFile(task.httpToken);
				task.httpToken.clear();
				task.state = TaskState::Completed;
				task.message = kGoesOnByItself;
				finishTask(task);
				return;
			}
			const bool told = !away && dropConsoleTask(task.consoleTaskId);
			deps_.httpServer->unregisterFile(task.httpToken);
			task.httpToken.clear();
			task.state = TaskState::Cancelled;
			task.message = told ? QT_TRANSLATE_NOOP("Messages", "Cancelled by the user.") : kNotTold;
			finishTask(task);
			return;
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(tuning_.progressPollMs));

		TaskProgress progress;
		const InstallerResult result = deps_.installer->taskProgress(task.consoleTaskId, &progress);
		away = !result.ok && installerAway(result);
		if(away && (!running_.load() || cancelCurrent_.load()))
			continue;

		ServedFileStats stats;
		const bool haveStats = deps_.httpServer->statsForToken(task.httpToken, &stats);
		const auto look = [&]() {
			if(const int64_t bytes = stats.bytesSent + task.doneBytes + preparing; bytes != moved)
			{
				moved = bytes;
				lastMoveMs = monotonicMillis();
			}
		};
		look();
		if(haveStats && allTaken(stats))
			giveTurn(); // it installs by itself from here

		if(!result.ok)
		{
			// The task may have disappeared because it already finished. When nothing answers (the console was turned off,
			// say) that is not known: the copy it may still need stays.
			const bool whole = haveStats && allTaken(stats);
			const bool over = whole && !installerAway(result) && !ps5; // nexHEN keeps those that ended in its list
			// While the console takes the package, only the installer's answers are missing (put aside on a PS4, it gives none).
			if(over || (++consecutiveProgressFailures >= 3 && (whole || monotonicMillis() - lastMoveMs > tuning_.stallTimeoutMs)))
			{
				if(whole && ps5)
					return followServedInstall(task);
				if(whole)
				{
					task.doneBytes = task.totalBytes;
					task.state = TaskState::Completed;
					task.message = over ? QT_TRANSLATE_NOOP("Messages", "Installation complete.")
						: QT_TRANSLATE_NOOP("Messages", "Sent: the console finishes installing it (see its notifications).");
					deps_.httpServer->unregisterFile(task.httpToken);
					task.httpToken.clear();
					if(over)
						removeCopyAfterInstall(task, deps_.ftp, &stopping_);
					finishTask(task);
					return;
				}
				deps_.httpServer->unregisterFile(task.httpToken);
				task.httpToken.clear();
				task.errorCode = result.errorCode;
				task.message = result.message;
				if(installerAway(result))
				{
					requeueForServiceLoss(task, waitingReason(result));
					return;
				}
				task.state = TaskState::Error;
				finishTask(task);
				return;
			}
			continue;
		}
		consecutiveProgressFailures = 0;
		if(progress.handedOver)
			return followServedInstall(task); // it may not have taken all of it yet

		if(progress.errorResult != 0 || !progress.errorText.empty())
		{
			const uint32_t code = static_cast<uint32_t>(progress.errorResult);
			deps_.httpServer->unregisterFile(task.httpToken);
			task.httpToken.clear();
			task.errorCode = code;
			task.message = progress.errorText.empty() ? describeConsoleError(code) : progress.errorText;
			task.state = TaskState::Error;
			finishTask(task);
			return;
		}

		const int64_t nowMs = monotonicMillis();
		task.doneBytes = progress.transferredTotal > 0 ? progress.transferredTotal
													   : (haveStats ? stats.bytesCovered : 0);
		if(progress.lengthTotal > 0)
			task.totalBytes = progress.lengthTotal;

		samplePace(task, nowMs, &lastBytes, &lastSampleMs);
		task.etaSeconds = progress.restSecTotal > 0 ? static_cast<int64_t>(progress.restSecTotal) : etaFromPace(task);
		preparing = progress.preparingPercent + progress.localCopyPercent;
		look();
		// Its turn has not come: the times below are counted from when it does.
		if(progress.waiting)
		{
			startedMs = lastMoveMs = nowMs;
			// That may take as long as the console wants: another may be sent to. Not when it is only about to begin.
			if(nowMs - waitingSinceMs >= tuning_.stallTimeoutMs / 2)
				giveTurn();
		}
		else
			waitingSinceMs = nowMs;
		const bool nothingServed = (!haveStats || stats.bytesSent == 0) && task.doneBytes == 0;
		const bool toTake = !nothingServed && !allTaken(stats) && (task.totalBytes <= 0 || task.doneBytes < task.totalBytes);
		const int64_t stillMs = toTake ? nowMs - lastMoveMs : 0;
		task.message = stillMs > 3 * static_cast<int64_t>(tuning_.stallTimeoutMs) ? kStoppedTaking : "";
		updateTask(task);

		// Paused there, or lost: after ten minutes the queue goes on with the next, and the package stays there for it.
		if(stillMs > 30 * static_cast<int64_t>(tuning_.stallTimeoutMs))
		{
			task.state = TaskState::Error;
			return finishTask(task);
		}

		// §7: task created but 0 bytes after two minutes (a console can be that slow to ask) = it cannot reach the PC.
		if(nothingServed && nowMs - startedMs > 6 * static_cast<int64_t>(tuning_.stallTimeoutMs))
		{
			dropConsoleTask(task.consoleTaskId);
			deps_.httpServer->unregisterFile(task.httpToken);
			task.httpToken.clear();
			task.state = TaskState::Error;
			task.message = QT_TRANSLATE_NOOP("Messages", "The console could not download from the PC. "
				"Check the Windows firewall and that both are "
				"on the same network.");
			finishTask(task);
			return;
		}

		if(progress.finished())
		{
			task.doneBytes = task.totalBytes;
			task.state = TaskState::Completed;
			task.message = QT_TRANSLATE_NOOP("Messages", "Installation complete.");
			deps_.httpServer->unregisterFile(task.httpToken);
			task.httpToken.clear();
			removeCopyAfterInstall(task, deps_.ftp, &stopping_, deps_.installer->installsFromConsole());
			finishTask(task);
			return;
		}
	}
}

std::string InstallQueue::consoleTaskName(int number) const
{
	// By its identifier: the address may change while the console still has the task.
	const Settings now = settings();
	for(const ConsoleEntry &console : now.consoles)
		if(console.address == now.consoleAddress && !console.id.empty())
			return console.id + " " + std::to_string(number);
	return now.consoleAddress + " " + std::to_string(number);
}

InstallerResult InstallQueue::startInstall(QueueTask &task, const std::string &uri, InstallTaskHandle *handle)
{
	std::string at = uri;
	handle->contentId = task.contentId;
	handle->name = task.title;
	if(startsWith(uri, "/") && deps_.ftp && deps_.installer->onlyFromConsole())
		handle->size = sizeThere(*deps_.ftp, uri);
	const auto ask = [&]() {
		for(;;)
		{
			handle->moved = [server = deps_.httpServer, token = task.httpToken, at]() {
				return !token.empty() && server->urlForToken(token) != at;
			};
			InstallerResult result;
			if(!deps_.mayChange || deps_.mayChange(&result.message))
				result = deps_.installer->installDirect({ at }, handle);
			if(result.ok || !handle->moved() || thisThreadsWorkIsOver())
				return result;
			at = deps_.httpServer->urlForToken(task.httpToken); // this PC's address changed while the console was asked
		}
	};
	InstallerResult install = ask();
	// The console has a task for it in its downloads already (BGFT "task
	// duplicated"). One that an earlier try of this app left goes, and the
	// install is asked for once more; another may be another device's install,
	// and goes only when the person says so.
	if(!install.ok && install.errorCode == kBgftTaskDuplicated && !task.contentId.empty())
	{
		int stale = -1;
		if(deps_.installer->findTask(task.contentId, taskSubTypeOf(task.category), &stale).ok && stale >= 0)
		{
			// By the address too, as versions before this one named them.
			const std::string name = consoleTaskName(stale), old = settings().consoleAddress + " " + std::to_string(stale);
			bool own = task.consoleTask == name || task.consoleTask == old;
			{
				std::lock_guard<std::mutex> lock(mutex_);
				for(const auto *jobs : { &tasks_, &history_ })
					for(const QueueTask &job : *jobs)
						own = own || ((job.consoleTask == name || job.consoleTask == old) && job.contentId == task.contentId);
			}
			if(!own && task.clearTaskId != stale)
			{
				logWarning("The console has a task for " + task.contentId + " (" + std::to_string(stale)
					+ ") that this app did not start: left as it is.");
				task.foreignTaskId = stale;
				install.message = QT_TRANSLATE_NOOP("Messages", "The console already has a task for this that this "
					"app did not start, so nothing was changed. Try again to choose whether to remove it.");
				return install;
			}
			logInfo("The console still had a task for " + task.contentId + " (" + std::to_string(stale)
				+ "); removing it and asking again.");
			dropConsoleTask(stale);
			install = ask();
		}
		else
		{
			// No task in the downloads: the console refuses because the
			// package is already installed. It does not install an
			// application over itself, so a reinstall needs it deleted first.
			bool exists = false;
			if(!task.titleId.empty() && deps_.installer->isExists(task.titleId, &exists, nullptr).ok && exists)
			{
				logWarning(task.titleId + " is already installed and the console will not install it over itself.");
				install.message = std::string(kAlreadyInstalled) + " (" + formatErrorCode(kBgftTaskDuplicated) + ")";
			}
			else
				logWarning("The console has a task for " + task.contentId + " that could not be found to remove.");
		}
	}
	if(install.ok && handle->taskId >= 0)
		task.consoleTask = consoleTaskName(handle->taskId);
	return install;
}

void InstallQueue::runConsoleInstall(QueueTask task)
{
	endThisThreadsWorkWhen(&stopping_, &cancelCurrent_);
	task.state = TaskState::Installing;
	task.message.clear();
	task.doneBytes = 0;
	task.consoleTaskId = -1;
	updateTask(task);
	if(!deps_.installer)
	{
		task.state = TaskState::Error;
		task.message = QT_TRANSLATE_NOOP("Messages", "Direct install unavailable (HTTP server or installer missing).");
		finishTask(task);
		return;
	}

	// A PS5's installer may refuse every path of its own disk (0x80B2150F, seen with nexHEN v1.50) and take the same package
	// over HTTP: one that this PC still has is installed from here.
	const auto fromThisPc = [&]() {
		if(deps_.installer->onlyFromConsole())
			return false;
		if(task.errorCode == kPs5PathRefused && startsWith(task.remotePath, "/data/")) // not of another drive
			refusesPaths(settings().consoleAddress, true);
		if(task.localPath == task.remotePath || fileSize(task.localPath) < 0 || isOutOfSpaceError(task.errorCode))
			return false;
		logWarning("The console did not install " + task.remotePath + " by its path (" + task.message
			+ "); installing it from the PC.");
		if(task.consoleTaskId >= 0)
			dropConsoleTask(task.consoleTaskId);
		task.mode = TransferMode::DirectInstall;
		task.installedFromConsole = false;
		task.consoleTaskId = -1;
		task.errorCode = 0;
		task.doneBytes = 0;
		runDirectInstall(task);
		return true;
	};

	// The copy the console makes of it as it installs (/user/app/<ID>/app.pkg, /user/patch/<ID>/patch.pkg), for an installer
	// that reports no task of its own. One already there is of an earlier install.
	std::string copy;
	if(!task.titleId.empty() && task.category == PkgCategory::Game)
		copy = "/user/app/" + task.titleId + "/app.pkg";
	else if(!task.titleId.empty() && task.category == PkgCategory::Patch)
		copy = "/user/patch/" + task.titleId + "/patch.pkg";
	if(int64_t size = -1; !copy.empty() && deps_.ftp && !deps_.installer->followsTasks() && deps_.ftp->remoteSize(copy, &size).ok
		&& size >= 0)
		copy.clear();

	// The app was closed while the console went on with it: followed again, not asked for twice.
	InstallTaskHandle handle;
	const int before = std::atoi(task.consoleTask.substr(task.consoleTask.find_last_of(' ') + 1).c_str());
	InstallerResult started = InstallerResult::failure(kNotListed);
	if(!task.consoleTask.empty() && task.consoleTask == consoleTaskName(before))
		started = deps_.installer->followAgain(before, task.remotePath);
	if(TaskProgress was; started.ok && !task.installedFromConsole && deps_.installer->installsFromConsole()
		&& deps_.installer->taskProgress(before, &was).ok && !was.errorText.empty())
		started = InstallerResult::failure(kNotListed); // it failed, and the person says to ask for it again
	const bool again = started.ok;
	// A copy sent there that is not all of it: an upload is believed when the server says no sizes, and what is there may have
	// changed since. This PC gives the package instead, while it has it.
	const int64_t whole = task.localPath == task.remotePath ? -1 : fileSize(task.localPath) >= 0 ? fileSize(task.localPath)
		: task.consoleTask.empty() ? task.totalBytes : -1;
	const bool cut = !again && !task.installedFromConsole && deps_.installer->installsFromConsole() && deps_.ftp && whole > 0
		&& sizeThere(*deps_.ftp, task.remotePath) != whole;
	if(again)
		handle.taskId = before;
	else if(cut)
		started = InstallerResult::failure(QT_TRANSLATE_NOOP("Messages", "The copy on the console is not all there, or its size "
			"could not be read, so it was not installed. Send it again."));
	else if(!task.installedFromConsole)
		started = startInstall(task, task.remotePath, &handle);
	else if(!installerAway(started)) // it may have ended, and the list been emptied since (nexHEN's is, as the console restarts)
		started = InstallerResult::failure(kNotListed);
	if(!started.ok && (!running_.load() || cancelCurrent_.load()))
	{
		task.state = TaskState::Cancelled;
		task.message = cancelledWords(task);
		finishTask(task);
		return;
	}
	if(!started.ok)
	{
		task.errorCode = started.errorCode;
		task.message = started.errorCode != 0 && isOutOfSpaceError(started.errorCode)
			? describeConsoleError(started.errorCode) : started.message;
		if(installerAway(started))
		{
			requeueForServiceLoss(task, waitingReason(started));
			return;
		}
		if(!task.installedFromConsole && fromThisPc())
			return;
		task.state = TaskState::Error;
		finishTask(task);
		return;
	}
	task.consoleTaskId = handle.taskId;
	if(!handle.title.empty())
		task.title = handle.title;
	task.installedFromConsole = true;
	updateTask(task); // its number is what finds it again if the app closes now
	giveTurn();
	logInfo((again ? "Following again the install of " : "Installing ") + task.remotePath + " on the console, from where it is.");

	const bool byTask = deps_.installer->followsTasks() && (handle.taskId >= 0 || deps_.installer->installsFromConsole());

	const int64_t startedMs = monotonicMillis();
	int64_t lastBytes = 0;
	int64_t lastSampleMs = startedMs;
	int64_t lastMoveMs = startedMs;
	int failures = 0;
	bool away = false; // it did not answer the last time
	for(;;)
	{
		if(!running_.load() || cancelCurrent_.load())
		{
			const bool cancelled = cancelCurrent_.load();
			if(!cancelled && byTask)
				return finishTask(task); // it needs nothing of this PC: it goes on, and is followed again the next time
			const bool stopped = cancelled && byTask && !away && dropConsoleTask(task.consoleTaskId);
			if(stopped)
				task.installedFromConsole = false; // nothing reads the copy any more
			task.state = cancelled ? TaskState::Cancelled : TaskState::Completed;
			task.message = stopped ? QT_TRANSLATE_NOOP("Messages", "Cancelled by the user.") : away ? kStoppedAnswering : kGoesOnByItself;
			finishTask(task);
			return;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(tuning_.progressPollMs));

		int64_t done = task.doneBytes;
		bool finished = false;
		if(byTask)
		{
			TaskProgress progress;
			const InstallerResult polled = deps_.installer->taskProgress(task.consoleTaskId, &progress);
			away = !polled.ok && installerAway(polled);
			if(polled.ok)
			{
				failures = 0;
				if(progress.handedOver)
				{
					task.state = TaskState::Completed;
					task.message = kGoesOnByItself;
					finishTask(task);
					return;
				}
				if(progress.errorResult != 0 || !progress.errorText.empty())
				{
					task.errorCode = static_cast<uint32_t>(progress.errorResult);
					task.message = progress.errorText.empty() ? describeConsoleError(task.errorCode) : progress.errorText;
					if(progress.notStarted && fromThisPc())
						return;
					task.state = TaskState::Error;
					task.installedFromConsole = false;
					finishTask(task);
					return;
				}
				// nexHEN ends every install itself, in one way or the other, and each waits for its turn.
				if(progress.waiting || deps_.installer->installsFromConsole())
					lastMoveMs = monotonicMillis();
				if(progress.lengthTotal > 0)
					task.totalBytes = progress.lengthTotal;
				done = progress.transferredTotal;
				// Only a percentage (nexHEN): of the package's size.
				if(progress.lengthTotal <= 0 && progress.reportedPercent > 0 && task.totalBytes > 0)
					done = static_cast<int64_t>(static_cast<double>(task.totalBytes) * progress.reportedPercent / 100.0);
				finished = progress.finished();
			}
			// The task is gone: on a PS4 it finished; nexHEN keeps those, so someone took it off its list. Nothing answering
			// says nothing of it.
			else if(!away && ++failures >= 3)
			{
				if(deps_.installer->installsFromConsole())
				{
					task.message = polled.message;
					task.state = TaskState::Error;
					finishTask(task);
					return;
				}
				finished = true;
			}
		}
		else if(!copy.empty() && deps_.ftp)
		{
			int64_t size = -1;
			if(deps_.ftp->remoteSize(copy, &size).ok && size >= 0)
				done = size;
		}

		const int64_t nowMs = monotonicMillis();
		if(done > task.doneBytes)
			lastMoveMs = nowMs;
		task.doneBytes = task.totalBytes > 0 ? std::min(done, task.totalBytes) : done;
		samplePace(task, nowMs, &lastBytes, &lastSampleMs);
		task.etaSeconds = etaFromPace(task);
		updateTask(task);

		if(finished)
		{
			task.doneBytes = task.totalBytes;
			task.state = TaskState::Completed;
			task.message = QT_TRANSLATE_NOOP("Messages", "Installation complete.");
			removeCopyAfterInstall(task, deps_.ftp, &stopping_, deps_.installer->installsFromConsole());
			finishTask(task);
			return;
		}
		// Nothing to follow it by, its copy is whole (that does not say that it ended), or it stopped moving: the console goes
		// on by itself, and says so in its notifications.
		if((!byTask && task.totalBytes > 0 && task.doneBytes >= task.totalBytes)
			|| nowMs - lastMoveMs > 3 * static_cast<int64_t>(tuning_.stallTimeoutMs))
		{
			task.state = away ? TaskState::Error : TaskState::Completed;
			task.message = away ? kStoppedAnswering : kGoesOnByItself;
			finishTask(task);
			return;
		}
	}
}

void InstallQueue::followServedInstall(QueueTask task)
{
	const int64_t startedMs = monotonicMillis();
	int64_t lastBytes = 0;
	int64_t lastSampleMs = startedMs;
	int64_t lastMoveMs = startedMs;

	const auto stop = [&](TaskState state, const std::string &message) {
		deps_.httpServer->unregisterFile(task.httpToken);
		task.httpToken.clear();
		task.state = state;
		task.message = message;
		finishTask(task);
	};

	for(;;)
	{
		if(!running_.load() || cancelCurrent_.load())
			return stop(TaskState::Cancelled, QT_TRANSLATE_NOOP("Messages", "Cancelled by the user."));

		std::this_thread::sleep_for(std::chrono::milliseconds(tuning_.progressPollMs));

		ServedFileStats stats;
		const int64_t sent = deps_.httpServer->statsForToken(task.httpToken, &stats) ? stats.bytesCovered : 0;
		const int64_t nowMs = monotonicMillis();
		if(sent > task.doneBytes)
			lastMoveMs = nowMs;
		task.doneBytes = task.totalBytes > 0 ? std::min(sent, task.totalBytes) : sent;

		samplePace(task, nowMs, &lastBytes, &lastSampleMs);
		task.etaSeconds = etaFromPace(task);
		updateTask(task);

		if(task.totalBytes > 0 && sent >= task.totalBytes)
		{
			task.doneBytes = task.totalBytes;
			const bool ps5 = deps_.installer->installsFromConsole();
			std::string message = ps5 ? kGoesOnByItself : QT_TRANSLATE_NOOP("Messages",
				"Sent: the console finishes installing it (see its notifications).");
			// Installed from this PC: nothing reads the copy.
			endThisThreadsWorkWhen(&stopping_, nullptr, ps5 ? kLastDeleteMs : 0);
			if(!task.cleanupRemotePath.empty() && deps_.ftp && removeCopy(*deps_.ftp, task.cleanupRemotePath).ok && !ps5)
				message += " Copy deleted from the console.";
			return stop(TaskState::Completed, message);
		}
		// §7: nothing taken after the stall time.
		if(sent == 0 && nowMs - startedMs > tuning_.stallTimeoutMs)
		{
			// It took the install: it may do one at a time, and ask for this package
			// after another. The address stays for it, until it is sent again or removed.
			task.state = TaskState::Error;
			task.message = QT_TRANSLATE_NOOP("Messages", "The console's installer took the "
				"package but has not asked this PC for it yet: it may be busy with another. Keep the app open and "
				"see the console. If it never starts, check the Windows firewall.");
			return finishTask(task);
		}
		if(sent > 0 && nowMs - lastMoveMs > 3 * static_cast<int64_t>(tuning_.stallTimeoutMs))
		{
			// The address stays here too.
			task.state = TaskState::Error;
			task.message = kStoppedTaking;
			return finishTask(task);
		}
	}
}

void InstallQueue::runFtpUpload(QueueTask task)
{
	const Settings cfg = settings();

	task.state = TaskState::Validating;
	updateTask(task);

	if(!deps_.ftp)
	{
		task.state = TaskState::Error;
		task.message = QT_TRANSLATE_NOOP("Messages", "FTP client unavailable.");
		finishTask(task);
		return;
	}

	PkgInspector inspector(PkgInspector::Options { false, 4u * 1024 * 1024, 0 });
	const PkgInfo info = inspector.inspect(task.localPath);
	// A .pkg that is not a PS4 one (a PS3 package for RPCS3) goes over as it
	// is, like any other file; the card says it was only copied.
	const bool foreignPackage = !info.valid && fileExtensionLower(task.localPath) == ".pkg";
	if(info.valid)
		task.totalBytes = info.fileSize;

	const auto makeFolders = [this](const std::string &path) {
		for(size_t slash = path.find('/', 1); slash != std::string::npos; slash = path.find('/', slash + 1))
			deps_.ftp->makeDirectory(path.substr(0, slash));
	};
	const bool inFolder = !task.stagedFolder.empty() && !task.finalFolder.empty();
	// Who asks a PS5 for sizes where a program is among them: its server may say the decrypted one, and a program that arrived
	// whole would be taken for one that did not (FtpClient::Config::asStored).
	std::unique_ptr<FtpClient> exact;
	const auto sizes = [&]() -> FtpClient & {
		if(!deps_.installer || !deps_.installer->installsFromConsole())
			return *deps_.ftp;
		if(!exact)
		{
			FtpClient::Config config = deps_.ftp->config();
			config.asStored = true;
			exact = std::make_unique<FtpClient>(config);
		}
		return exact->ready().ok ? *exact : *deps_.ftp;
	};
	const bool program = isProgramFile(task.localPath);
	// The folder's last file to arrive puts it in place, and the app may have closed, or the answer been lost, right after:
	// it was whole on the console, it is no longer where it was staged, and one of its name is there.
	bool placed = false;
	const char *const unseen = QT_TRANSLATE_NOOP("Messages", "Could not see what is in that folder of the console, so "
		"nothing was put there. Try again.");
	std::string staging;
	bool wasReplacing = false; // cut there by an earlier try: the old one may be left aside
	// Cancelling waits for no answer, except to what puts the file in its place: where it is would not be known. From there on
	// the job says where things are, cancelled or not.
	bool canCancel = true;
	const auto cancellable = [this, &canCancel](bool can) {
		canCancel = can;
		endThisThreadsWorkWhen(&stopping_, can ? &cancelCurrent_ : nullptr);
	};
	cancellable(true);
	const auto cancelAsked = [this]() { return running_.load() && cancelCurrent_.load(); };
	// Said at once, and only then what was sent is deleted: the console may not be answering. While the queue stops (the app
	// closes, its console moved) it stays, and the job goes on from there the next time.
	const auto cancelled = [&]() {
		cancellable(false);
		const bool drop = running_.load() && !staging.empty();
		if(drop)
			task.placing.clear();
		if(running_.load() && task.placing.empty())
			task.sending.clear();
		task.state = TaskState::Cancelled;
		task.message = cancelledWords(wasReplacing);
		finishTask(task);
		// Its name is this job's alone: once put in its place there is nothing left there to delete.
		if(drop && !removeCopy(*deps_.ftp, staging).ok)
			dropJobFolder(*deps_.ftp, staging);
	};
	int64_t reached = 0; // the furthest it got: a connection that is lost begins again from nothing
	const auto fail = [&](const std::string &why) {
		if(canCancel && cancelAsked())
			return cancelled();
		// The console is gone (at rest, off), or its FTP: the others would fail one after the other. What installs goes on.
		if(const FtpResult there = deps_.ftp->command("NOOP"); running_.load() && !there.ok && !there.final && !there.refused
			&& deps_.installer)
		{
			// FTP came back three times and it got no further (this file ends it, say): a failure, and the others have their turn.
			const bool further = task.id != waited_ || reached > waitedAt_;
			waitedTimes_ = ftpAnswers_.exchange(false) && !further ? waitedTimes_ + 1 : 0;
			waitedAt_ = further ? reached : waitedAt_;
			waited_ = task.id;
			if(waitedTimes_ < 3)
				return requeueForServiceLoss(task, QT_TRANSLATE_NOOP("Messages", "The console's FTP does not answer. What is left "
					"goes on by itself once it does."), true);
			waitedTimes_ = 0;
		}
		task.state = TaskState::Error;
		task.message = why;
		finishTask(task);
	};
	if(inFolder && task.placing == task.stagedFolder)
	{
		makeFolders(task.stagedFolder); // the one it was in, to be able to tell
		const std::optional<bool> waits = nameTaken(*deps_.ftp, task.stagedFolder), there = nameTaken(*deps_.ftp, task.finalFolder);
		int64_t files = 0, bytes = 0;
		if(!waits || !there || (!*waits && *there && !countFiles(sizes(), task.finalFolder, &files, &bytes)))
			return fail(unseen);
		// Someone else's of that name does not add up to this one.
		placed = !*waits && *there && files == task.folderFiles && bytes == task.folderBytes;
		if(placed)
			dropJobFolder(*deps_.ftp, task.stagedFolder);
	}
	std::string directory = cfg.ftpUploadDirectory.empty() ? "/data/pkg/" : cfg.ftpUploadDirectory;
	if(!task.remoteDirectory.empty())
	{
		directory = task.remoteDirectory;
		// Already there is fine; anything else shows up in the upload.
		if(!placed)
			deps_.ftp->makeDirectory(directory);
	}
	task.remotePath = normalizeRemotePath(directory + "/"
		+ sanitizeFileName(task.remoteName.empty() ? task.localPath : task.remoteName));

	// Every file goes up under a name of this job alone, outside the folders
	// ShadowMountPlus scans, and is renamed into place once whole and its size
	// checked: nobody sees half of one, and two devices that send the same name
	// never write one file. The file is not read back (a console's FTP server can
	// change what it sends back), so the size is the check. A game folder
	// goes the same way as a whole (stagedFolder).
	const bool image = library::imageOnADrive(task.remotePath);
	// A PS5 package sent to a PS4 is only a copy: a PS4 cannot install it.
	const bool ps5OnPs4 = info.valid && info.ps5 && deps_.installer && !deps_.installer->installsFromConsole();
	// Only a package installs; any other file was just a copy.
	bool installAfter = info.valid && !ps5OnPs4 && !task.copyOnly && (cfg.installAfterUpload || task.installAfter);
	const bool deleteAfter = task.installAfter ? task.deleteAfterInstall : cfg.deleteFromConsoleAfterInstall;
	// Only there to be installed: it stays in the job's own folder, so that
	// deleting it afterwards never takes a file of the same name of someone else.
	const std::string own = library::jobStagingFolder(task.remotePath, task.id);
	const bool passing = !inFolder && installAfter && deleteAfter && !own.empty();
	if(passing)
		task.remotePath = own + "/" + baseName(task.remotePath);
	// A PS5 that refused a path gets it from this PC in any case: the copy there would only be deleted.
	if(passing && deps_.installer && deps_.installer->installsFromConsole() && refusesPaths(cfg.consoleAddress)
		&& !deps_.installer->onlyFromConsole())
	{
		if(!task.sending.empty()) // what an earlier try left there
		{
			for(const std::string &left : { library::stagingPath(task.remotePath, task.id), task.remotePath })
				if(const FtpResult gone = deps_.ftp->removeFile(left); !gone.ok && !deps_.ftp->command("NOOP").ok)
					return fail(gone.message); // FTP is away: what is there is deleted once it is back
			dropJobFolder(*deps_.ftp, task.remotePath);
			task.sending.clear();
			task.placing.clear();
		}
		logInfo("This PS5 refuses packages of its own disk: " + task.title + " is installed from the PC.");
		task.mode = TransferMode::DirectInstall;
		task.remotePath.clear();
		requeue(&task, std::string()); // an install waits its turn among the consoles', an upload does not
		return;
	}
	const std::string folder = parentFolder(task.remotePath);
	const bool replaces = task.replaces && !image && !passing;
	bool beside = false;
	bool sent = placed; // by an earlier try of this job
	wasReplacing = replaces && !task.placing.empty();
	const std::string stamp = stampOf(task.localPath);
	const auto stageBeside = [&]() {
		beside = true;
		const std::string suffix = ".orbislink-" + installationId() + "-" + task.id + "-new", name = baseName(task.remotePath);
		staging = folder + "/" + (name.size() + suffix.size() > 255 ? std::string("file") : name) + suffix;
	};
	if(!inFolder)
	{
		if(baseName(task.remotePath).size() > 255)
			return fail(QT_TRANSLATE_NOOP("Messages", "The name is too long for the console's drive."));
		// Both folders (one already there is fine): the rename needs the one
		// it lands in, and this check its listing.
		makeFolders(task.remotePath);
		staging = library::stagingPath(task.remotePath, task.id);
		if(staging.empty() || onOtherDisks_.count(folder)) // on none of the drives, or no rename gets there
			stageBeside();
		const std::optional<bool> taken = replaces ? false : nameTaken(*deps_.ftp, task.remotePath);
		if(!taken && !passing)
			return fail(unseen);
		makeFolders(staging);
		if(taken && *taken)
		{
			// The same for a file: what is there has its size too.
			sent = !stamp.empty() && task.sending == stamp && !task.placing.empty()
				&& sizeThere(program ? sizes() : *deps_.ftp, task.remotePath) == fileSize(task.localPath)
				&& nameTaken(*deps_.ftp, task.placing) == false;
			if(!passing && !beside)
				dropJobFolder(*deps_.ftp, staging);
			if(!sent && !passing)
				return fail(QT_TRANSLATE_NOOP("Messages", "A file of that name is already there: nothing "
					"was overwritten. Delete or rename the one on the console first."));
		}
	}
	if(inFolder && !placed)
	{
		// Once one file of the folder did not arrive, the rest (its eboot and
		// param among them) are not sent: Retry sends them all again.
		bool failed = false;
		bool started = false;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			for(const QueueTask &other : history_)
				if(other.stagedFolder == task.stagedFolder)
				{
					started = true;
					failed = failed || other.state == TaskState::Error || other.state == TaskState::Cancelled;
				}
		}
		if(failed)
			return fail(std::string(QT_TRANSLATE_NOOP("Messages", "Not sent: another file of its folder did not "
				"arrive, so the folder is not put in place. Try again sends what is missing; what arrived is in")) + ": "
				+ task.stagedFolder);
		if(!started)
		{
			makeFolders(task.finalFolder);
			if(nameTaken(*deps_.ftp, task.finalFolder) != false)
				return fail(std::string(QT_TRANSLATE_NOOP("Messages", "A folder of that name is already there: "
					"nothing was sent over it. Delete or rename the one on the console first")) + ": " + task.finalFolder);
		}
	}
	// Best effort: a staging file left by a cancel is of no use. An error
	// keeps it, for Retry to go on from.
	const auto dropStaging = [this, &staging, &task]() {
		if(!staging.empty())
			removeCopy(*deps_.ftp, staging);
		task.sending.clear();
		task.placing.clear();
	};

	task.state = TaskState::Sending;
	updateTask(task);

	const int64_t startMs = monotonicMillis();
	int64_t lastBytes = 0;
	int64_t lastSampleMs = startMs;

	// A retry goes on from what this task left in its own staging place, while
	// the PC's file is still the one it is of; anything else starts over.
	const auto send = [&]() {
		const bool resume = !stamp.empty() && task.sending == stamp;
		if(!resume)
			task.sending.clear(); // until its first byte is there, what is there is another file's
		task.placing.clear();
		updateTask(task);
		FtpClient &to = program ? sizes() : *deps_.ftp;
		return to.upload(task.localPath, staging.empty() ? task.remotePath : staging, [&](int64_t done, int64_t total) {
			if(!running_.load() || cancelCurrent_.load())
				return false;
			task.doneBytes = done;
			reached = std::max(reached, done);
			if(total > 0)
				task.totalBytes = total;
			if(done > 0 && task.sending != stamp)
			{
				task.sending = stamp;
				updateTask(task); // what is saved says so from the first byte
			}
			const int64_t nowMs = monotonicMillis();
			const double elapsed = static_cast<double>(nowMs - lastSampleMs) / 1000.0;
			if(elapsed >= 0.5)
			{
				const double delta = static_cast<double>(done - lastBytes);
				task.bytesPerSecond = delta > 0 ? delta / elapsed : 0.0;
				lastBytes = done;
				lastSampleMs = nowMs;
				task.etaSeconds = task.bytesPerSecond > 1.0 && task.totalBytes > done
					? static_cast<int64_t>((task.totalBytes - done) / task.bytesPerSecond)
					: -1;
				updateTask(task);
			}
			return true;
		}, resume);
	};

	while(!sent)
	{
		cancellable(true);
		const FtpResult result = send();
		if(result.cancelled)
			return cancelled();
		if(!result.ok)
			return fail(result.message);
		if(staging.empty())
			break;
		if(!replaces && !passing)
		{
			const std::optional<bool> taken = nameTaken(*deps_.ftp, task.remotePath);
			if(!taken)
				return fail(unseen);
			if(*taken)
			{
				dropStaging();
				return fail(QT_TRANSLATE_NOOP("Messages", "A file of that name appeared there meanwhile: nothing was overwritten."));
			}
		}
		cancellable(false);
		if(cancelAsked())
			return cancelled();
		task.placing = staging;
		updateTask(task);
		const FtpResult renamed = replaces ? deps_.ftp->renameOver(staging, task.remotePath)
										   : deps_.ftp->moveThere(staging, task.remotePath);
		if(renamed.ok)
		{
			if(beside && !library::stagingPath(task.remotePath, task.id).empty())
				onOtherDisks_.insert(folder);
			if(!passing && !beside)
				dropJobFolder(*deps_.ftp, staging);
			break;
		}
		if(renamed.final)
			task.placing.clear(); // it is still where it was staged: what has its name there is another's
		if(!renamed.final || beside || passing)
			return fail(renamed.message);
		// Perhaps another disk is mounted on that folder, and no rename goes
		// from one to the other: once more, beside its place.
		logWarning("FTP: the console did not move the file into its folder; sent again, beside its place.");
		dropStaging();
		stageBeside();
	}
	cancellable(false);
	// Once what is there adds up to what was sent: as many files, as many bytes.
	if(inFolder && !placed)
	{
		if(cancelAsked())
			return cancelled();
		bool waiting = false;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			for(const QueueTask &other : tasks_)
				waiting = waiting || (other.id != task.id && other.stagedFolder == task.stagedFolder && !other.isTerminal());
		}
		if(!waiting)
		{
			int64_t files = 0;
			int64_t bytes = 0;
			if(!countFiles(sizes(), task.stagedFolder, &files, &bytes) || files != task.folderFiles
				|| bytes != task.folderBytes)
				return fail(std::string(QT_TRANSLATE_NOOP("Messages", "The folder was not put in place: what is on the "
					"console does not add up to what was sent. Try again sends what is missing; what arrived is in")) + ": "
					+ task.stagedFolder);
			if(nameTaken(*deps_.ftp, task.finalFolder) != false)
				return fail(std::string(QT_TRANSLATE_NOOP("Messages", "A folder of that name appeared there meanwhile: "
					"nothing was written over. What was sent is in")) + ": " + task.stagedFolder);
			if(cancelAsked())
				return cancelled();
			task.placing = task.stagedFolder;
			updateTask(task);
			const FtpResult moved = deps_.ftp->moveThere(task.stagedFolder, task.finalFolder);
			if(moved.final)
				task.placing.clear();
			if(!moved.ok)
				return fail(moved.message);
			dropJobFolder(*deps_.ftp, task.stagedFolder);
			placed = true;
		}
	}

	task.placing.clear();
	// Cancelled while it was put in its place: it is there, and nothing installs it.
	if(installAfter && cancelAsked())
	{
		if(passing) // only there to be installed
		{
			staging = task.remotePath;
			return cancelled();
		}
		installAfter = false;
	}
	task.doneBytes = task.totalBytes;
	task.state = TaskState::Completed;
	const std::string aside = replaces ? deps_.ftp->keptAside(task.remotePath) : std::string();
	task.message = !aside.empty()
		? std::string(QT_TRANSLATE_NOOP("Messages", "Sent to the console. An older file of that name, set aside as one took its "
			"place, is still beside it; delete it when you no longer want it. It is in")) + ": " + aside
		: foreignPackage
		? std::string(QT_TRANSLATE_NOOP("Messages", "Copied to the console (not a PS4 package, so not installed)"))
			+ ": " + task.remotePath
		: ps5OnPs4 && !task.copyOnly && (cfg.installAfterUpload || task.installAfter)
		? std::string(QT_TRANSLATE_NOOP("Messages", "Copied to the console (a PS5 package: a PS4 does not install it)"))
			+ ": " + task.remotePath
		: placed
		? std::string(QT_TRANSLATE_NOOP("Messages", "Sent, and its folder put in place. The size of each file was "
			"checked; their contents were not read back")) + ": " + task.finalFolder
		: inFolder
		? std::string(QT_TRANSLATE_NOOP("Messages", "Sent. It waits outside where ShadowMountPlus looks until its "
			"folder is whole")) + ": " + task.remotePath
		: image
		? std::string(QT_TRANSLATE_NOOP("Messages", "Sent. Its size was checked; its contents were not read back"))
			+ ": " + task.remotePath
		: std::string(QT_TRANSLATE_NOOP("Messages", "Sent to the console")) + ": " + task.remotePath;

	// "Install after upload". The remote installer only accepts HTTP URLs
	// (see docs/validation.md), so it cannot be pointed at the file that
	// was just placed on the console. Instead, a direct install of the same
	// file is queued, served by the local HTTP server — the pkg stays
	// stored on the console and gets installed, which is what the option promises.
	// The install is queued before the upload is marked done, so nothing
	// sees the package as only "sent" in between.
	if(installAfter)
	{
		const std::string remotePath = task.remotePath;
		// A PS5 installs the copy just put there, by its path: nothing is sent twice, but to one that refused a path before.
		const bool byPath = deps_.installer && deps_.installer->installsFromConsole()
			&& (!refusesPaths(cfg.consoleAddress) || deps_.installer->onlyFromConsole());
		// Right after this upload, before the next one: the package just
		// sent installs now, not once every other upload is done.
		const std::vector<std::string> ids = enqueue({ task.localPath },
			byPath ? TransferMode::ConsoleInstall : TransferMode::DirectInstall, nullptr, nullptr, [&](QueueTask &install) {
				install.next = true;
				install.sentBy = task.id;
				install.overOther = task.overOther; // said for this package, not for its copy alone
				if(byPath)
					install.remotePath = remotePath;
				if(deleteAfter)
					install.cleanupRemotePath = remotePath;
			});
		if(ids.empty())
			logWarning("Could not install " + baseName(task.localPath) + " after the upload.");
		else
			logInfo("Uploaded; installing " + task.title + (byPath ? " from " + remotePath + "." : " from the PC."));
	}
	finishTask(task);
}

std::string InstallQueue::toJson(bool served) const
{
	const auto saved = [served](const QueueTask &task) {
		Json json = taskToJson(task);
		if(served)
			json.set("http_token", Json::fromString(task.httpToken));
		return json;
	};
	std::lock_guard<std::mutex> lock(mutex_);
	Json root = Json::makeObject();
	root.set("version", Json::fromInt(1));
	Json pending = Json::makeArray();
	for(const QueueTask &task : tasks_)
		pending.push(saved(task));
	root.set("tasks", pending);
	Json past = Json::makeArray();
	for(const QueueTask &task : history_)
		past.push(saved(task));
	root.set("history", past);
	return root.dump();
}

bool InstallQueue::fromJson(const std::string &text)
{
	std::string error;
	const Json root = Json::parse(text, &error);
	if(!root.isObject())
	{
		logWarning("Unreadable saved queue: " + error);
		return false;
	}

	std::deque<QueueTask> tasks;
	for(const Json &item : root["tasks"].items())
	{
		QueueTask task = taskFromJson(item);
		if(task.id.empty() || task.localPath.empty())
			continue;
		// Interrupted tasks come back as QT_TRANSLATE_NOOP("Messages", "Pending") (§5.6).
		if(!task.isTerminal())
		{
			task.state = TaskState::Pending;
			task.doneBytes = 0;
			task.consoleTaskId = -1;
		}
		tasks.push_back(task);
	}

	std::deque<QueueTask> history;
	for(const Json &item : root["history"].items())
	{
		QueueTask task = taskFromJson(item);
		if(!task.id.empty())
			history.push_back(task);
	}

	{
		std::lock_guard<std::mutex> lock(mutex_);
		tasks_ = std::move(tasks);
		history_ = std::move(history);
		// Saved by a version that let an update go on without the game that had just failed, or cut between the two.
		// The last try of each game says how it ended.
		std::set<std::string> seen;
		std::vector<QueueTask> games;
		for(const QueueTask &task : history_)
			if(task.category == PkgCategory::Game && installs(task, settings_) && seen.insert(task.titleId).second)
				games.push_back(task);
		for(const QueueTask &game : games)
			endWithGame(game);
		trimHistory();
	}
	wakeup_.notify_all();
	return true;
}

} // namespace orbislink
