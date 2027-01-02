// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/console/console_manager.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/http/local_http_server.h"
#include "orbislink/installer/installer_backend.h"
#include "orbislink/pkg/pkg_inspector.h"
#include "orbislink/settings/settings_store.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace orbislink {

// Pending → Validating → Uploading/Installing → Done | Error | Cancelled (§5.6).
enum class TaskState { Pending, Validating, Sending, Installing, Completed, Error, Cancelled };

const char *taskStateName(TaskState state);      // stable identifier (persistence)
const char *taskStateLabel(TaskState state);   // text for the UI (translated there)

// What to do when the title already exists on the console.
enum class ExistingPolicy { Reinstall, Skip };

// What is said of an install that a PS5 goes on with by itself.
extern const char *const kGoesOnByItself;

struct QueueTask
{
	std::string id;
	std::string localPath;
	TransferMode mode = TransferMode::DirectInstall;
	TaskState state = TaskState::Pending;

	// pkg metadata (filled in by PkgInspector).
	std::string title;
	std::string titleId;
	std::string contentId;
	std::string appVersion;
	PkgCategory category = PkgCategory::Unknown;

	int64_t totalBytes = 0;
	int64_t doneBytes = 0;
	double bytesPerSecond = 0.0;
	int64_t etaSeconds = -1;

	int consoleTaskId = -1;
	// The last number a console gave this job, with that console's address
	// ("<address> <number>"): kept through a retry and a restart, it says
	// which of the console's tasks is this app's own.
	std::string consoleTask;
	// The install was refused for a task this app did not start: its number.
	// It is only cleared by a retry() that says so. Not kept in the file.
	int foreignTaskId = -1;
	// The number that retry() was told to clear.
	int clearTaskId = -1;
	std::string httpToken;
	std::string remotePath; // where it goes on the console (FTP upload)
	// The file name to give it on the console; empty keeps the local name.
	// Set when the name was already taken there and the person chose another.
	std::string remoteName;
	// The person was asked about the file of that name there, and said to
	// replace it. Without it none is written over, whoever put it there since.
	bool replaces = false;
	// The PC's file as it was when it began to go up (size and date): another
	// try goes on from what is there only while it is the same.
	std::string sending;
	// All of it is on the console, in this place, and about to be renamed into its
	// own: when the answer never came, what is there and no longer here is ours.
	std::string placing;
	// File to delete from the console when this task succeeds. Only set
	// by "upload and install" with "delete afterwards" enabled.
	std::string cleanupRemotePath;
	// FTP upload only. The folder to put it in instead of the upload folder
	// (made if missing), and whether to install it once it is there — and
	// then delete it — whatever the settings say.
	std::string remoteDirectory;
	// FTP upload of a game folder into a folder ShadowMountPlus scans: its
	// files go under `stagedFolder` (outside those folders), and once all
	// `folderFiles` of them (`folderBytes` in all) are there it is renamed
	// to `finalFolder`. ShadowMountPlus never sees half a game, and a folder
	// already there is never written over.
	std::string stagedFolder;
	std::string finalFolder;
	int64_t folderFiles = 0;
	int64_t folderBytes = 0;
	bool installAfter = false;
	bool deleteAfterInstall = false;
	// FTP upload only: copied and left there, never installed, whatever the
	// settings say (a package sent back to the console's library).
	bool copyOnly = false;
	// An update or a DLC that did not go because its game did not: that job, which takes it along when it is tried again.
	std::string gameTask;
	// The upload this install was made of.
	std::string sentBy;
	// Given to the console to install from where it is there (a PS5); cleared once it does not read it any more, or the person
	// tries again.
	bool installedFromConsole = false;
	// Queued ahead of the tasks still waiting, not after them: the install
	// of a package just sent goes on at once, before the next upload. Not
	// kept (only where it is queued counts).
	bool next = false;
	// It waits for what another device is doing with the same thing on that console (Dependencies::mayBegin), and the person
	// said to go on all the same. Not kept: what the others do is asked about again.
	bool heldByOther = false;
	bool putThereByOther = false; // and that one installed this very game: what goes with it need not wait
	// That device is done, and it only goes if the person says so (goOverOther): kept, as the others may not tell of it again.
	bool untilSaid = false;
	bool overOther = false;
	std::string message;    // error or information for the UI
	uint32_t errorCode = 0;
	int attempts = 0;

	int64_t createdAtUnix = 0;
	int64_t startedAtUnix = 0;
	int64_t finishedAtUnix = 0;

	double percent() const
	{
		if(totalBytes <= 0)
			return 0.0;
		const double value = 100.0 * static_cast<double>(doneBytes) / static_cast<double>(totalBytes);
		return value < 0.0 ? 0.0 : (value > 100.0 ? 100.0 : value);
	}
	bool isTerminal() const
	{
		return state == TaskState::Completed || state == TaskState::Error
			|| state == TaskState::Cancelled;
	}
	// The installer said it is installed: a task can also complete with the
	// console still installing what it was sent.
	bool installed() const;
};

// At most so many send at the same time, of the queues that share it, in the order they asked.
class SendTurns
{
public:
	explicit SendTurns(int most) : left_(most) {}
	// Asked again and again until it is `who`'s turn: one that stopped asking loses its place.
	bool take(const void *who);
	void give();
	// It asks no more: its place in the line goes to the next, and a wait() of its own ends.
	void leave(const void *who);
	// Until there may be room for `who`, or that long.
	void wait(const void *who, std::chrono::milliseconds most);

private:
	struct Place
	{
		const void *who;
		int64_t askedMs;
	};
	std::mutex mutex_;
	std::condition_variable room_;
	int left_;
	std::vector<Place> line_;
};

// What another device is doing holds a task back (Dependencies::mayBegin).
struct HeldByOther
{
	int againMs = 0; // until it is asked about again; 0: it goes
	std::string why;
	bool putThere = false;
	bool untilSaid = false; // and not asked about again
};

// Sequential queue of installs/uploads (§5.6).
class InstallQueue
{
public:
	struct Dependencies
	{
		LocalHttpServer *httpServer = nullptr;
		IInstallerBackend *installer = nullptr;
		FtpClient *ftp = nullptr;
		// Asked before each task starts (net/who_answers.h); false, with why: it waits, and is asked about again.
		std::function<bool(std::string *why)> mayChange;
		// Asked as each task that installs, or carries a game, is about to start. Those after it go on meanwhile, but for what
		// is no use without it. It may take some seconds.
		std::function<HeldByOther(const QueueTask &task)> mayBegin;
		// Shared with the other consoles' queues. None: it never waits for them.
		std::shared_ptr<SendTurns> turns;
	};

	struct Tuning
	{
		int progressPollMs = 1000;  // §5.4: polling de 1 s
		int stallTimeoutMs = 20000; // §7: what each wait for the console is counted in
		size_t historyLimit = 100;  // §5.7: history of the last 100 tasks
		// Folders whose files that did not arrive stay past that limit, and games
		// with what ended with them, for Retry to send them all; older ones are let go.
		size_t recoverableFolders = 5;
		int64_t forgottenMs = 30 * 60 * 1000; // a package the console asks nothing of for so long is not waited for
	};

	InstallQueue(Dependencies dependencies, Settings settings);
	InstallQueue(Dependencies dependencies, Settings settings, Tuning tuning);
	~InstallQueue();

	void setSettings(const Settings &settings);
	Settings settings() const;

	// Validates and appends. Orders the batch as game → patch → DLC within the
	// same TITLE_ID. `rejected` receives "file: reason" for each refusal.
	// remoteNames, when given, has one entry per path (empty: the local name).
	std::vector<std::string> enqueue(const std::vector<std::string> &paths, TransferMode mode,
		std::vector<std::string> *rejected = nullptr,
		const std::vector<std::string> *remoteNames = nullptr);
	// An FTP upload to `directory` that installs the package once it lands
	// and then deletes the copy on the console; with `install` false, one
	// that leaves it there, not installed.
	std::string enqueueUploadTo(const std::string &path, const std::string &directory, bool install,
		std::string *error = nullptr);
	// As above; `adjust` sets each task up before anything can pick it.
	std::vector<std::string> enqueue(const std::vector<std::string> &paths, TransferMode mode,
		std::vector<std::string> *rejected, const std::vector<std::string> *remoteNames,
		const std::function<void(QueueTask &)> &adjust);
	std::string enqueueOne(const std::string &path, TransferMode mode, std::string *error = nullptr);
	// A package already on the console, installed from where it is (a PS5):
	// what it is comes from reading it there.
	std::string enqueueConsoleInstall(const std::string &remotePath, const PkgInfo &info);

	void start();
	void stop();
	void pause(const std::string &reason = std::string());
	void resume(bool ftpAnswers = false); // by itself, as FTP was seen to answer again
	bool paused() const { return paused_.load(); }
	// Paused because the console's installer stopped answering: it goes on
	// by itself once the installer is back.
	bool waitingForService() const { return waitingForService_.load(); }
	// And then what stopped answering is its FTP: only what is sent waits, and what installs goes on.
	bool waitingForFtp() const { return waitingForFtp_.load(); }
	std::string pauseReason() const;
	// One of its tasks is under way, and not just waiting for its turn.
	bool working() const;
	// Those that stop without this PC: the one being sent or downloaded from here, and those given up on that the console may
	// still ask for. One the console left alone for long (paused there, say) is not among them any more.
	std::vector<QueueTask> needThisPc() const;
	bool running() const { return running_.load(); }
	// The same, and what is left to do on the console once one ended: taking off it what a cancelled one sent.
	bool atWork() const { return atWork_.load(); }
	// Whether an install is under way; with `hold`, none begins after it until this is called without.
	bool holdInstalls(bool hold);

	bool cancel(const std::string &id);
	// A game takes back the update and the DLC that ended with it.
	// `clearForeignTask`: the person said the console's task that refused it
	// (foreignTaskId) may go.
	bool retry(const std::string &id, bool clearForeignTask = false);
	// A file of a staged folder that did not arrive takes the others with it:
	// without all of them the folder cannot be put in place.
	bool remove(const std::string &id);
	// One that waits for another device (heldByOther) goes all the same, with what else of that game waits for it.
	bool goOverOther(const std::string &id);
	bool moveUp(const std::string &id);
	bool moveDown(const std::string &id);

	std::vector<QueueTask> tasks() const;
	// The `newest` last ones (all: with a big folder to recover, thousands).
	std::vector<QueueTask> history(size_t newest = SIZE_MAX) const;
	bool task(const std::string &id, QueueTask *out) const;
	// How consoleTask names one of the console's tasks.
	std::string consoleTaskName(int number) const;

	// Notified on every state/progress change (the UI hooks in here).
	void setListener(std::function<void(const QueueTask &)> listener);
	// Decision when the title already exists on the console; reinstall by default.
	void setExistingPolicyResolver(std::function<ExistingPolicy(const QueueTask &)> resolver);

	// As kept while the app is closed (saved_queues.h). `served`: for another queue, in place of this one, that goes on giving the
	// console the files it was told of.
	std::string toJson(bool served = false) const;
	bool fromJson(const std::string &text);

private:
	void workerLoop();
	bool dropConsoleTask(int id); // stopped and forgotten by the console's installer; false: it was not told to
	bool takeNextTask(QueueTask *task);
	bool takeNextTask(QueueTask *task, std::vector<QueueTask> *held); // held: those that were told now why they wait
	bool mayGoOn(); // Dependencies::mayChange, for the next task; it says why it waits
	bool mayBegin(QueueTask *task); // Dependencies::mayBegin; when not, it is back among those that wait, and says why
	void giveTurn(); // this PC sends nothing more for the task at hand; on the worker's thread
	void runDirectInstall(QueueTask task);
	// Asks the console to install `uri` (an http:// address, or on a PS5 a
	// path there); a task left by an earlier try of this app is cleared first.
	InstallerResult startInstall(QueueTask &task, const std::string &uri, InstallTaskHandle *handle);
	// An install the installer cannot report on (etaHEN's DPI v2): followed
	// by what the console takes from the PC.
	void followServedInstall(QueueTask task);
	void runConsoleInstall(QueueTask task);
	void runFtpUpload(QueueTask task);
	void finishTask(QueueTask task);
	// What waits for `game`, which ended without going in, ends with it. With mutex_ held; what ended, for notify().
	std::vector<QueueTask> endWithGame(const QueueTask &game);
	// Whether `extra` waits in the queue to be installed on top of `game`; with mutex_ held, as the next.
	bool waitsForGame(const QueueTask &extra, const QueueTask &game) const;
	void putExtrasAfter(const QueueTask &game);
	// Down to the limit, but for what Retry still needs. With mutex_ held.
	void trimHistory();
	void updateTask(const QueueTask &task);
	void notify(const QueueTask &task);
	// Nothing answered the install: the installer is not running.
	static bool installerAway(const InstallerResult &result);
	// What the card says while the queue waits for it.
	std::string waitingReason(const InstallerResult &result) const;
	// False: it was cancelled meanwhile, and is finished.
	bool requeue(QueueTask *again, const std::string &reason);
	void requeueForServiceLoss(QueueTask task, const std::string &reason, bool ftp = false);
	void withdrawAddress(QueueTask &task);
	static void sortBatch(std::vector<QueueTask> &batch);

	Dependencies deps_;
	Tuning tuning_;

	mutable std::mutex mutex_;
	Settings settings_;
	std::deque<QueueTask> tasks_;
	std::deque<QueueTask> history_;
	std::string currentId_;
	std::map<std::string, int64_t> askAgainAtMs_; // those held by another device (monotonicMillis())
	std::string folderLetGo_; // the folder whose files go one by one was asked about once
	bool hasTurn_ = false; // of Dependencies::turns; the worker's own
	bool inLine_ = false;  // and it waits for one
	std::string pauseReason_;
	std::function<void(const QueueTask &)> listener_;
	std::function<ExistingPolicy(const QueueTask &)> existingPolicy_;

	std::atomic<bool> running_ { false };
	std::atomic<bool> stopping_ { false };
	std::atomic<bool> atWork_ { false };
	bool installing_ = false, holdInstalls_ = false; // under mutex_
	std::atomic<bool> paused_ { false };
	std::atomic<bool> waitingForService_ { false };
	std::atomic<bool> waitingForFtp_ { false };
	std::atomic<bool> ftpAnswers_ { false };
	std::string waited_; // the last upload that did (only the worker looks), how far it got, and how many times it went no further
	int64_t waitedAt_ = 0;
	int waitedTimes_ = 0;
	std::atomic<bool> cancelCurrent_ { false };
	std::condition_variable wakeup_;
	std::mutex wakeupMutex_;
	std::mutex startStopMutex_; // whoever stops it as another is doing so waits for the end too
	std::thread worker_;
	// Folders of the console no rename reaches from the staging one (another
	// disk mounted there): what goes to them waits beside its place instead.
	std::set<std::string> onOtherDisks_; // the worker's alone
};

} // namespace orbislink
