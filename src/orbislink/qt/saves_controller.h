// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/ftp/ftp_client.h"
#include "orbislink/qt/lifeline.h"
#include "orbislink/saves/save_vault.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <map>
#include <set>
#include <mutex>
#include <thread>
#include <vector>

namespace orbislink {

class AppController;

// The save vault for QML (`saves`): a console's saves next to the ones kept
// on this PC; backing them up to the PC, sending them to a console (the
// one they came from or another of the same PSN account) and deleting
// backups. One action at a time, on a thread of its own, with its own FTP
// connection.
class SavesController : public QObject
{
	Q_OBJECT
	Q_PROPERTY(QVariantList saves READ saves NOTIFY savesChanged)
	Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
	Q_PROPERTY(QString status READ status NOTIFY busyChanged)
	Q_PROPERTY(double progress READ progress NOTIFY busyChanged)
	// The console was read at least once in this session.
	Q_PROPERTY(bool scanned READ scanned NOTIFY savesChanged)
	// Its folders of saves that could not be read the last time.
	Q_PROPERTY(int unread READ unread NOTIFY savesChanged)
	Q_PROPERTY(QString vaultFolder READ vaultFolder NOTIFY vaultFolderChanged)
	Q_PROPERTY(QUrl vaultUrl READ vaultUrl NOTIFY vaultFolderChanged)
	// The saved consoles: [{ address, name, type, active, ftp, source }];
	// `ftp` when its FTP answered, `source` for the one whose saves are shown.
	Q_PROPERTY(QVariantList consoles READ consoles NOTIFY consolesChanged)
	// The console whose saves are shown (the one in use unless another was
	// picked), and whether its FTP answers.
	Q_PROPERTY(QString source READ source NOTIFY consolesChanged)
	Q_PROPERTY(QString sourceName READ sourceName NOTIFY consolesChanged)
	Q_PROPERTY(bool online READ online NOTIFY consolesChanged)
	// That console's users: [{ user, name, psidFolder, linked, accountLabel }].
	Q_PROPERTY(QVariantList users READ users NOTIFY savesChanged)
	// A file of a save missing on that console, which another device left aside,
	// and whether to put it back is still to be asked: { path, name, size, date }.
	Q_PROPERTY(QVariantMap aside READ aside NOTIFY savesChanged)
	// The console saves are about to be sent to, as read for it:
	// { address, name, type, ready, ok, error, users: [as above] }.
	Q_PROPERTY(QVariantMap target READ target NOTIFY targetChanged)
	// Re-signing a save for another PSN account, on a jailbroken PS5 running
	// GarlicTransfer's save helper. The PS5s in the app's list, where it can
	// run: [{ address, name, active, ftp }], the one in use first.
	Q_PROPERTY(QVariantList resignConsoles READ resignConsoles NOTIFY consolesChanged)
	// What the helper is, for the user to agree to its download: { name,
	// license, source, commit, url, sha256, size, ready }; `ready` when a
	// checked copy is kept on this PC.
	Q_PROPERTY(QVariantMap resignHelper READ resignHelper NOTIFY resignHelperChanged)
	// What the helper said during the last re-signing, line by line.
	Q_PROPERTY(QStringList resignLog READ resignLog NOTIFY resignLogChanged)
	// A re-signing is under way (busy is too).
	Q_PROPERTY(bool resigning READ resigning NOTIFY busyChanged)
	// What "Details" shows for one save: { key, ready, ... } (see showDetails).
	Q_PROPERTY(QVariantMap details READ details NOTIFY detailsChanged)
	// Decrypted saves (the game's files and sce_sys/param.sfo, as Apollo
	// exports them on a console), kept in a folder of the vault: one entry
	// per folder, as inspectDecryptedSave reads it.
	Q_PROPERTY(QVariantList decryptedSaves READ decryptedSaves NOTIFY decryptedChanged)
	Q_PROPERTY(QString decryptedFolder READ decryptedFolder NOTIFY vaultFolderChanged)
	// Something is being done to the decrypted saves (copied, re-signed…).
	Q_PROPERTY(bool decryptedBusy READ decryptedBusy NOTIFY decryptedBusyChanged)
	Q_PROPERTY(QString decryptedStatus READ decryptedStatus NOTIFY decryptedBusyChanged)
	// "Prepare for use" of a decrypted save is under way (busy is too), and
	// its step: 0 preparing the copy, 1 encrypting on the PS5, 2 keeping it
	// in the vault, 3 sending it to a console.
	Q_PROPERTY(bool preparing READ preparing NOTIFY busyChanged)
	Q_PROPERTY(int prepareStep READ prepareStep NOTIFY prepareStepChanged)

public:
	explicit SavesController(AppController *app, QObject *parent = nullptr);
	~SavesController() override;

	QVariantList saves() const { return saves_; }
	bool busy() const { return busy_; }
	// Busy with more than reading what is there.
	bool working() const { return busy_ && working_; }
	QString status() const { return status_; }
	double progress() const { return progress_; }
	bool scanned() const { return scanned_; }
	int unread() const { return unread_; }
	QString vaultFolder() const;
	QUrl vaultUrl() const;
	QVariantList consoles() const;
	QString source() const;
	QString sourceName() const;
	bool online() const;
	QVariantList users() const { return users_; }
	QVariantMap aside() const;
	QVariantMap target() const { return target_; }
	QVariantList resignConsoles() const;
	QVariantMap resignHelper();
	QStringList resignLog() const { return resignLog_; }
	bool resigning() const { return resigning_; }
	QVariantMap details() const { return details_; }
	QVariantList decryptedSaves() const { return decrypted_; }
	QString decryptedFolder() const;
	bool decryptedBusy() const { return decryptedBusy_; }
	QString decryptedStatus() const { return decryptedStatus_; }
	bool preparing() const { return preparing_; }
	int prepareStep() const { return prepareStep_; }

	// Reads the console (when its FTP answers) and the vault.
	Q_INVOKABLE void refresh();
	// A read when the page shows again: only when the last one is older
	// than a minute, or was of another console (the refresh button reads
	// at once).
	Q_INVOKABLE void refreshIfStale();
	// Shows another console's saves (its address).
	Q_INVOKABLE void setSource(const QString &address);
	// Backs up the given saves (keys) to the PC; with none, every save on
	// the console whose backup is missing or out of date.
	Q_INVOKABLE void backup(const QStringList &keys);
	// Sends the latest backup of each to the console at `address` (the one
	// shown when empty): to its user with the save's PSID, so a PS4 game's
	// save goes from a PS4 to a PS5 of the same account and back. One the
	// console does not list also gets its row in the console's list of
	// saves (a copy of which is kept on this PC first). With `copy` (the
	// `name` of one of the save's `copies`), that earlier backup of the only
	// save given goes instead.
	Q_INVOKABLE void send(const QStringList &keys, const QString &address, const QString &copy = QString());
	// Reads the users of the console at `address` into `target`.
	Q_INVOKABLE void inspectTarget(const QString &address);
	// `aside` was asked about: not again while the app runs.
	Q_INVOKABLE void asideAsked(const QString &path);
	Q_INVOKABLE void putBack(const QString &path);
	Q_INVOKABLE void removeFromVault(const QStringList &keys);
	// Console user folder → Account ID (base64) kept in the app.
	Q_INVOKABLE void linkAccount(const QString &user, const QString &accountId);
	// Console user folder → the PSID (16 hex digits) the vault keeps its
	// saves under, for a user of another console.
	Q_INVOKABLE void linkPsid(const QString &user, const QString &psidFolder);
	// Makes a copy of each save's latest backup, re-signed for the PSN
	// account `accountId` (base64, the form the app keeps Account IDs in), as
	// a new save of the vault under that account's PSID: the PS5 at
	// `address` does it with GarlicTransfer's save helper, sent to its ELF
	// loader when it is not running yet. `download`: the user agreed to the
	// helper being downloaded, when no checked copy is kept yet.
	Q_INVOKABLE void resign(const QStringList &keys, const QString &accountId, const QString &address, bool download);
	// Stops the re-signing under way (the helper cleans up after itself).
	Q_INVOKABLE void cancelResign();
	Q_INVOKABLE void setVaultFolder(const QString &folder);
	Q_INVOKABLE void openVaultFolder() const;

	// Reads what the files of the save `key` say about it (platform signs,
	// sealed key, sizes, where it is) into `details`, on a thread: it reads
	// the start of the image and its key from the vault or a USB drive.
	Q_INVOKABLE void showDetails(const QString &key);

	// Decrypted saves. Folders are full local paths; `name`s are a new
	// folder's name inside the Decrypted folder. Each action works on a
	// thread of its own, reports with finished() and reads the list again.
	Q_INVOKABLE void refreshDecrypted();
	// Copies a decrypted save folder (a path or file URL) into the vault's
	// Decrypted folder; the original is only read.
	Q_INVOKABLE void addDecrypted(const QString &source);
	Q_INVOKABLE void duplicateDecrypted(const QString &folder, const QString &name);
	// A new copy, `name`, whose param.sfo names the PSN account `accountId`
	// (base64, as the app keeps it). `options`: { userId: "1a2b3c4d" (the
	// console user, hex) or "", psid: 32 hex digits (OpenPSID) or "",
	// copyTitleId: bool } — PS4 saves with a PARAMS block only. The result
	// comes with decryptedResigned().
	Q_INVOKABLE void resignDecrypted(const QString &folder, const QString &accountId, const QString &name,
		const QVariantMap &options);
	// "Prepare for use": the decrypted save `folder` made into a save a
	// console can load, for the PSN account `accountId` (base64). Its copy's
	// param.sfo is re-signed for that account here, the PS5 at `ps5Address`
	// encrypts it with GarlicTransfer's save helper (sent to its ELF loader
	// when not running; `download` as for resign), and what it sends back
	// is kept in the vault as the latest backup of that save of the account.
	// With `sendTo` (a console's address), it then goes there as send()
	// sends saves. The outcome comes with prepared().
	Q_INVOKABLE void prepareDecrypted(const QString &folder, const QString &accountId, const QString &ps5Address,
		bool download, const QString &sendTo);
	Q_INVOKABLE void renameDecrypted(const QString &folder, const QString &name);
	Q_INVOKABLE void deleteDecrypted(const QString &folder);
	Q_INVOKABLE void openDecrypted(const QString &folder) const;
	// Copies it into `destination` (a folder path or URL), under its own name.
	Q_INVOKABLE void exportDecrypted(const QString &folder, const QString &destination);
	// A folder name not yet taken in the Decrypted folder, from `base`.
	Q_INVOKABLE QString freeDecryptedName(const QString &base) const;
	// Why `name` cannot be a new folder's name there; "" when it can.
	Q_INVOKABLE QString decryptedNameProblem(const QString &name) const;
	// With the setting on: once the FTP of the console shown answers, what
	// is new or changed there is backed up, at most every six hours a
	// console, or half an hour when something was left undone. Quiet unless
	// something was copied.
	void maybeAutoBackup();

signals:
	void savesChanged();
	void busyChanged();
	void vaultFolderChanged();
	void consolesChanged();
	// saves is empty, its console changed: the page showing it reads it.
	void readWanted();
	void targetChanged();
	void resignHelperChanged();
	void resignLogChanged();
	void detailsChanged();
	void decryptedChanged();
	void decryptedBusyChanged();
	// The outcome of an offline re-sign of a decrypted save: { ok, folder,
	// name, message, fullResign, needsConsoleEncryption, accountBefore,
	// accountAfter, changed, error }.
	void decryptedResigned(const QVariantMap &result);
	void prepareStepChanged();
	// The outcome of "Prepare for use": { ok, title, message, encryptedBy,
	// sent, sendError, error }.
	void prepared(const QVariantMap &result);
	// The outcome of an action, for a notice.
	void finished(const QString &message, bool error);

private:
	struct Console
	{
		QString address;
		QString name;
		QString type; // "ps4", "ps5" or ""
		FtpClient::Config config;
		uint16_t ps5Firmware = 0; // 0: not known, or not a PS5
	};
	using Job = std::function<QString(SaveRemote &, SaveVault &, std::vector<SaveInfo> &, bool *error)>;
	// Each console's last automatic backup (its address → when, ms since the
	// epoch), kept in a file beside the settings so a restart does not redo it.
	QHash<QString, qint64> lastAutoBackup_;
	bool lastAutoBackupRead_ = false;
	// The application closing: a backup or a sending stops between saves,
	// and the console is not read again.
	std::atomic<bool> autoStop_ { false };
	void saveLastAutoBackup() const;
	void noteAutoBackup(const QString &address, bool whole);
	// What the last one could not copy, told once and not at every try.
	QString autoFailed_;
	// Keeps the title ID of the game open on the console shown, as the saves page knows it, for the worker.
	void noteOpenGame();
	std::string openGame_;
	// `quiet`: a console that cannot be read says nothing (the automatic backup).
	void followSource();
	void run(const QString &what, Job job, bool quiet = false);
	void publish(const std::vector<SaveInfo> &list, SaveVault &vault, SaveRemote *remote, const QString &of);
	QString listOf() const { return source() + QLatin1Char('\n') + vaultFolder(); }
	std::vector<SaveInfo> pick(const QStringList &keys) const;
	Console consoleAt(const QString &address) const;
	// Console user folder → PSID folder, from the links to Account IDs.
	std::map<std::string, std::string> links() const;
	// For console users no link names: the PSID their console's own list of
	// saves gives, kept as their link from then on.
	std::map<std::string, std::string> learnOwners(SaveRemote &remote, std::vector<ConsoleUser> &users,
		const QString &type, const QString &scratch);
	QVariantList userItems(const std::vector<ConsoleUser> &users) const;
	// Adds rows to the console user's list of saves; how many changed, or -1
	// with the reason.
	int addToConsoleList(SaveRemote &remote, SaveVault &vault, const std::string &user,
		const std::vector<SaveDbEntry> &entries, QString *problem);
	void setProgress(const QString &status, double progress);
	// Sends `chosen` (saves of the vault) to the console `to`: what send()
	// does on the worker thread, and "Prepare for use" afterwards.
	QString sendSaves(SaveRemote &here, SaveVault &vault, const std::vector<SaveInfo> &chosen, const Console &to,
		bool elsewhere, const QString &scratch, bool *error);
	// The save helper on this PC (downloaded first when `ready` is false)
	// and running on the PS5 `ps5`; "" when it is, else why not. `say` gets
	// what is worth telling along the way.
	QString startHelperOn(const Console &ps5, const QString &helper, bool ready, const std::function<bool()> &stop,
		const std::function<void(const QString &)> &say);
	void appendResignLog(const QString &line);
	// Where the helper is kept on this PC.
	static QString helperPath();
	// Runs `job` on the decrypted saves' thread, then lists them again and
	// reports what it returned.
	using DecryptedJob = std::function<QString(bool *error)>;
	void runDecrypted(const QString &what, DecryptedJob job);

	AppController *app_;
	QVariantList saves_;
	QVariantList users_;
	QVariantMap target_;
	std::vector<SaveAside> asides_;
	QStringList asidesAsked_;
	std::vector<SaveInfo> current_;
	mutable std::mutex mutex_;
	bool busy_ = false;
	bool working_ = false;
	bool scanned_ = false;
	int unread_ = 0;
	QString status_;
	double progress_ = 0.0;
	// The console picked to be shown; empty: the one in use.
	QString source_;
	QString listedFor_; // the console and the folder saves_ is of (listOf)
	bool backupWaits_ = false; // the automatic one, for what runs to end
	bool readWaits_ = false; // an account chosen meanwhile: read again, with its saves under it
	QTimer windowWait_;        // the same, for the open window to close
	// When the last read of a console ended, and which console it was.
	QElapsedTimer lastScan_;
	QString lastScanned_;
	// What each console was asked for and does not have (see
	// SaveVault::missingMeta), by its address: asked once while the app runs.
	std::map<QString, std::set<std::string>> missingMeta_;
	std::thread worker_;
	// Reading the users of the console saves are to be sent to.
	std::thread inspector_;
	bool inspecting_ = false;
	QString nextInspection_;
	// Re-signing: what the helper said, whether one runs, and its cancel.
	QStringList resignLog_;
	bool resigning_ = false;
	std::atomic<bool> resignCancel_ { false };
	// "Prepare for use" under way, and its step.
	bool preparing_ = false;
	int prepareStep_ = 0;
	// Whether the helper kept on this PC was checked, and was the file.
	bool helperChecked_ = false;
	bool helperReady_ = false;

	// Details and decrypted saves: threads of their own, so neither waits
	// for the console.
	QVariantMap details_;
	std::thread detailsWorker_;
	QVariantList decrypted_;
	bool decryptedBusy_ = false;
	QString decryptedStatus_;
	std::thread decryptedWorker_;
	// The way back from those threads; cut when the controller goes.
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
};

} // namespace orbislink
