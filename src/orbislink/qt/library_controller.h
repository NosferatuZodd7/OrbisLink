// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/ftp/at_once.h"
#include "orbislink/ftp/ftp_client.h"

#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVector>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace orbislink {

class AppController;
class GamesController;

// The console library for QML (`consoleLibrary`): what is in the
// OrbisLinkFPKG folders of the console in use — its memory, its USB drives,
// its extended storage — read over FTP and told apart (see
// library/console_library.h), each with the one thing that makes it
// playable: install a package, convert a PS1/PS2 disc, hand a PS5 image or
// app folder to ShadowMountPlus, run a payload.
class LibraryController : public QObject
{
	Q_OBJECT
	// [{ path, name, folder, drive ("internal"/"usb"/"ext"), size, sizeText,
	//    kind ("package"/"disc"/"image"/"folder"/"payload"/"archive"),
	//    group ("games": games and apps, "extras": patches, add-ons and
	//    themes, "payloads", "other": what cannot be used as it is),
	//    title, titleId, version, platform ("ps4"/"ps5"/"ps1"/"ps2"/""),
	//    category, icon (a data: URL or ""), installed,
	//    action ("install"/"convert"/"mount"/"run"/""), note }]
	Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)
	// What the library's buttons set going that the installs panel shows
	// (installs and conversions have their own cards there):
	// [{ id, kind ("mount"/"run"/"copy"), name, icon, console, state
	//    ("working"/"done"/"error"/"cancelled"), stageText, message; a copy
	//    also percent, speedText, etaText, amountText, folder and, with
	//    several on their way, files: [{ name, percent }] }]
	Q_PROPERTY(QVariantList jobs READ jobs NOTIFY jobsChanged)
	Q_PROPERTY(bool scanning READ scanning NOTIFY itemsChanged)
	Q_PROPERTY(bool scanned READ scanned NOTIFY itemsChanged)
	Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
	LibraryController(AppController *app, GamesController *games, QObject *parent = nullptr);
	~LibraryController() override;

	QVariantList items() const { return items_; }
	QVariantList jobs() const { return jobs_; }
	bool scanning() const { return scanning_; }
	bool scanned() const { return scanned_; }
	bool busy() const { return busy_; }

	// Whether names that differ only in case are one file on this PC. Tests turn it.
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
	static inline bool foldsCase = true;
#else
	static inline bool foldsCase = false;
#endif

	// The copies not finished when the app closes, kept for the next time
	// (copies.json beside the settings) and shown then, stopped, to go on.
	void saveUnfinishedCopies(bool forGood = true);

	// Reads the folders again.
	Q_INVOKABLE void refresh();
	// Deletes files of the console, one after the other, as one job.
	void removeMany(const QStringList &paths);
	Q_INVOKABLE void removeJob(const QString &id);
	// Does `action` ("install", "convert", "convertOnly", "mount", "run",
	// "delete") to a thing on the console, in this library or anywhere
	// else there: `item` has its path, name, title, platform and, to run
	// it, size and port.
	void perform(const QVariantMap &item, const QString &action);
	Q_INVOKABLE void clearFinishedJobs();

	// One file of the console to copy to this PC.
	struct CopyItem
	{
		QString remote;
		QString local;
		qint64 size = 0;
		// "game", "update", "addon"; "file" of the Files page
		QString what;
		// The one here already of its name, of another size than the one listed: the same after all if the console, asked
		// again (FtpClient::Config::asStored), says that size.
		QString there;
		// Another of the same folder has its name and ".part": what is there is not the beginning of this one.
		bool fresh = false;
	};
	// Copies a title's files from the console into `folder`, as they are:
	// one card in the installs panel. Of each console as many files at the
	// same time as FtpClient::Config::atOnce says, in the order asked for.
	// With `thenInstallOn` (another console's address), once the copy is
	// whole that console becomes the one in use and the files go to its
	// queue: the game, its update and add-ons installed there.
	void copyToPc(const QString &title, const QString &icon, const QString &folder, const QVector<CopyItem> &files,
		const QString &thenInstallOn = QString());
	// The copy made for another console goes on to it: that console made the
	// one in use and the files queued there — once nothing runs here (the
	// queue, a conversion that sends here, a Remote Play session), checked
	// again every 15 s. A paused queue is not waited for: its card (`id`)
	// says where the copy is, to install from there.
	// That console is `console`, wherever it is by then; the one at `asked` when that is not known.
	void goOnTo(const QString &id, const QString &title, const QString &asked, const std::string &console,
		const QStringList &paths, int waited);
	// Files and folders of the console (from the file list) to `folder` on
	// this PC (empty: the desktop), each one card in the installs panel, on
	// the same way as the copies above: [{ path, name, isDirectory, size }].
	// A folder comes with everything in it, into a folder of its name; what
	// has a name already taken there gets another ("name (2)").
	Q_INVOKABLE void download(const QVariantList &items, const QString &folder);
	// Stops a copy (waiting or under way); what was copied of the file
	// under way is kept and the next copy of it goes on from there.
	Q_INVOKABLE void cancelJob(const QString &id);
	// A copy that failed, was stopped or was cut short by the app closing,
	// on its way again on the same card (from where it was); any other job
	// that failed (put on the home screen, run, uninstall), done again.
	Q_INVOKABLE void retryJob(const QString &id);
	// Opens the folder a copy went to.
	Q_INVOKABLE void openJobFolder(const QString &id);
	// A title the console has installed, taken off it through the installer
	// (Remote Package Installer, PS4): its add-ons, its update and the game,
	// or only the update. `item` has its titleId, title, picture and parts
	// ([{ what: "game"/"update"/"addon", path }]).
	void uninstall(const QVariantMap &item, bool updateOnly);

signals:
	void itemsChanged();
	void jobsChanged();
	void busyChanged();
	void finished(const QString &message, bool error);
	// "run" sent nothing yet: the payload does not know this PS5's firmware (`item` without "firmware" goes all the same).
	void runAsked(const QVariantMap &item, const QString &question);

private:
	// A job on the action thread; refreshes after when asked. With a `kind`,
	// it has a card in the installs panel.
	void runAction(const QString &what, std::function<QString(FtpClient &ftp, bool *error)> job, bool rescan,
		const QVariantMap &item = QVariantMap(), const QString &kind = QString());
	// The name of the console in use, for the cards.
	QString consoleName() const;
	void updateJob(const QString &id, const QVariantMap &fields);
	// The queue tasks that had finished (sent or installed) when the
	// library was last read: one finishing after that changes what it shows.
	QSet<QString> finishedTasks() const;
	struct CopyJob
	{
		QString id;
		QString title;
		QString icon;
		QString folder;
		QVector<CopyItem> files;
		// A folder of the console whose files are listed when the copy
		// starts, each to its place under `folder`.
		QString remoteFolder;
		// The console the copy is then installed on (empty: none).
		QString thenInstallOn;
		std::string thenConsole; // which one that is, whatever address it has by then
		// The console copied from (its address), kept so a copy tried again
		// or carried on after a restart reads the same one, whichever is in
		// use by then.
		QString source;
		std::string sourceConsole;
		bool sourceGone = false; // that one is no longer in the list: another may have its address
		FtpClient::Config config;
		std::shared_ptr<std::atomic<bool>> cancel;
	};
	void enqueueCopy(CopyJob job);
	// The card of a copy, waiting.
	QVariantMap copyCard(const CopyJob &job, const QString &itemKind, qint64 total) const;
	// A copy on its way, and the copies of one console with their thread: one console does not wait for another.
	struct Copying;
	struct Line
	{
		std::deque<std::shared_ptr<Copying>> copies; // not all begun; under copyMutex_
		int most = 1; // how many files at the same time, as it was last seen
		std::thread thread;
	};
	void copyLoop(Line &line);
	AtOnce::Work nextFile(Line &line);
	bool prepareCopy(const std::shared_ptr<Copying> &copying); // false: it is over, and said
	void copyFile(Copying &copy, size_t index);
	QVariantMap howFar(Copying &copy) const; // for its card; with copy.mutex held
	void endCopy(Copying &copy);
	void sayEnded(Copying &copy, const QString &state, const QString &message);
	void post(const Copying &copy, const QVariantMap &fields);
	// Which console is at `address`, the first time; after that, where that one is now. False: it is no longer in the list.
	bool locate(QString *address, std::string *console) const;
	void loadUnfinishedCopies();

	AppController *app_;
	GamesController *games_;
	QVariantList items_;
	QVariantList jobs_;
	int nextJob_ = 1;
	QSet<QString> finishedSeen_;
	std::string listedFor_; // the console items_ is of
	bool scanning_ = false;
	bool scanned_ = false;
	bool busy_ = false;
	std::atomic<bool> cancel_ { false };
	std::thread scanner_;
	std::thread worker_;

	// The copies to this PC, by the console they come from.
	std::mutex copyMutex_;
	std::condition_variable copyWake_;
	std::map<std::string, Line> lines_;
	std::vector<std::weak_ptr<Copying>> copying_; // each may still need room on its disk
	QSet<QString> writing_;       // the local files being written, by keysOf(): no two copies write the same one
	std::map<QString, std::shared_ptr<std::atomic<bool>>> copyCancels_;
	// Every copy's recipe, by its card (interface thread only): to go again.
	QMap<QString, CopyJob> copyRecipes_;
	// The same for the other jobs with a card (put on the home screen, run,
	// uninstall): what runAction() was given, to give it again.
	struct ActionRecipe
	{
		QString what;
		std::function<QString(FtpClient &ftp, bool *error)> job;
		bool rescan = false;
		QVariantMap item;
		QString kind;
		std::string address; // the console it was asked for, and which one that was
		std::string console;
	};
	QMap<QString, ActionRecipe> actionRecipes_;
	bool savedForGood_ = false;
};

} // namespace orbislink
