// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/ftp/ftp_client.h"
#include "orbislink/payloads/payload_catalog.h"
#include "orbislink/payloads/payload_layout.h"

#include <QDeadlineTimer>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

namespace orbislink {

class AppController;

// The payload manager for QML (`payloads`): what a jailbroken PS4 (GoldHEN)
// or PS5 (its enabler, the autoloader) keeps in its payload and plugin folders,
// over FTP — adding, renaming, deleting, downloading, choosing what starts
// by itself, editing the settings files — and sending a payload to the
// console's loader to run now, from the console or from this PC. One action
// at a time, on a thread of its own.
class PayloadsController : public QObject
{
	Q_OBJECT
	// The saved consoles: [{ address, name, type, active, ftp, target }].
	Q_PROPERTY(QVariantList consoles READ consoles NOTIFY consolesChanged)
	// The console shown (the one in use unless another was picked), what it
	// is ("ps4"/"ps5") and whether its FTP answers.
	Q_PROPERTY(QString target READ target NOTIFY consolesChanged)
	Q_PROPERTY(QString targetName READ targetName NOTIFY consolesChanged)
	// Its firmware (0x1442 is 14.42) when it is a PS5 that reported it; else 0.
	Q_PROPERTY(int ps5Firmware READ ps5Firmware NOTIFY consolesChanged)
	// "ps4" or "ps5"; "" when only a jailbreak that runs on both is known:
	// no folder is read then.
	Q_PROPERTY(QString kind READ kind NOTIFY consolesChanged)
	Q_PROPERTY(bool online READ online NOTIFY consolesChanged)
	// The enabler it runs ("etaHEN", "nexHEN", "OnionHEN"…); "" when that is
	// not known.
	Q_PROPERTY(QString enabler READ enabler NOTIFY consolesChanged)
	// Those of that enabler first, and another's only with something in it
	// (payloads::shownFor):
	// [{ id, path, exists, autoStart ("none"/"marker"/"list"/"ini"),
	//    configPath, extensions, enabler ("" for no enabler's), leftover (of
	//    one that is not running), readOnly (Payload Manager's slots),
	//    files: [{ name, path, size, autoStart, sendable, critical, port,
	//    detailsName, version, picture }] }] — detailsName and version from
	//    PLDMGR's own file on the payload, when there is one; picture (an
	//    address on this PC, "" for none) of one the library knows by its name.
	Q_PROPERTY(QVariantList folders READ folders NOTIFY foldersChanged)
	// [{ path, name, exists }]
	Q_PROPERTY(QVariantList configs READ configs NOTIFY foldersChanged)
	Q_PROPERTY(bool scanned READ scanned NOTIFY foldersChanged)
	Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
	Q_PROPERTY(QString status READ status NOTIFY busyChanged)
	// What the last payloads sent printed back (the PS5 ELF loader passes
	// it on), and what happened while sending.
	Q_PROPERTY(QStringList output READ output NOTIFY outputChanged)
	// Why the ELF loader may not answer though the jailbreak is there, after
	// a payload did not go: "manager" (Payload Manager answers on the
	// console), "nexhen" (nexHEN runs), "" for nothing to say.
	Q_PROPERTY(QString loaderAdvice READ loaderAdvice NOTIFY outputChanged)
	// The community payload library (PS5): [{ name, version, category,
	// description, lastUpdate, source, filename, port, sendable, installed,
	// installedVersion, update (a copy is older), copies: [{ folder, path,
	// name, version, autoStart }], picture (an address on this PC, "" for
	// none), from (where its file is taken from, in words) }]. A tool taken from its author's own
	// release (ORBISLINK_WITH_PAYLOAD_FETCH) also has origin, licence,
	// askFirst (not agreed to this version yet), agreed, autoUpdate,
	// newestFirmware and oldestFirmware (of the PS5 firmwares it is for, 0
	// when not known).
	Q_PROPERTY(QVariantList catalog READ catalog NOTIFY catalogChanged)
	// Why a tool taken from its author's release is not offered ("" for none).
	Q_PROPERTY(QString catalogNote READ catalogNote NOTIFY catalogChanged)
	Q_PROPERTY(bool catalogLoading READ catalogLoading NOTIFY catalogChanged)
	Q_PROPERTY(QString catalogError READ catalogError NOTIFY catalogChanged)
	// The list shown is the last one kept: the site did not answer.
	Q_PROPERTY(bool catalogOffline READ catalogOffline NOTIFY catalogChanged)
	// When the list shown was made ("" when that is not known).
	Q_PROPERTY(QString catalogDate READ catalogDate NOTIFY catalogChanged)
	// Asked before nexHEN goes to a PS5 whose installs wait for it: { address, name, text }, empty for nothing to ask.
	Q_PROPERTY(QVariantMap nexHenQuestion READ nexHenQuestion NOTIFY nexHenQuestionChanged)

public:
	explicit PayloadsController(AppController *app, QObject *parent = nullptr);
	~PayloadsController() override;

	QVariantList consoles() const;
	QString target() const;
	QString targetName() const;
	QString kind() const { return kindOf(target()); }
	int ps5Firmware() const;
	bool online() const;
	QString enabler() const;
	QVariantList folders() const;
	QVariantList configs() const;
	bool scanned() const { return scanned_; }
	bool busy() const { return busy_; }
	QString status() const { return status_; }
	QStringList output() const { return output_; }
	QString loaderAdvice() const { return loaderAdvice_; }
	QVariantList catalog() const { return catalog_; }
	bool catalogLoading() const { return catalogLoading_; }
	QString catalogError() const { return catalogError_; }
	bool catalogOffline() const { return catalogOffline_; }
	QString catalogDate() const;
	QVariantMap nexHenQuestion() const;
	Q_INVOKABLE void answerNexHen(const QString &address, bool send);
	QString catalogNote() const { return catalogNote_; }

	// The turn to send something to a console's loader, for what does not go through here (NOVA, whose output is read by
	// whoever sends it). False while a payload is on its way; while it is held, none of these goes.
	bool hold(bool take);

	Q_INVOKABLE void refresh();
	Q_INVOKABLE void setTarget(const QString &address);
	// Files from this PC (paths or file:// URLs) into a folder (its id).
	Q_INVOKABLE void upload(const QString &folderId, const QStringList &files);
	// Deletes a file, with its auto-start mark and its line in the lists.
	Q_INVOKABLE void remove(const QString &path);
	// Renames a file in its folder; its auto-start goes with it.
	Q_INVOKABLE void rename(const QString &path, const QString &newName);
	// Turning on a kstuff made for other firmware than this PS5's, or beside another one, asks first (autoStartAsked),
	// unless `anyway`.
	Q_INVOKABLE void setAutoStart(const QString &path, bool on, bool anyway = false);
	// Copies a file to this PC's downloads folder and shows it.
	Q_INVOKABLE void download(const QString &path);
	// A settings file's text, through textLoaded; and back.
	Q_INVOKABLE void loadText(const QString &path);
	Q_INVOKABLE void saveText(const QString &path, const QString &text);
	// Runs a payload now: from the console (its path) or from this PC (a path
	// or file:// URL), to the loader port given (0: the usual one for it).
	Q_INVOKABLE void sendFromConsole(const QString &path, int port);
	Q_INVOKABLE void sendFromPc(const QString &file, int port);
	// From another page, of the console in use: this one goes back to it. `onConsole`: the file is there, not on this PC.
	void sendToTheOneInUse(const QString &path, bool onConsole);
	// The payload firmwareAsked() was about, all the same.
	Q_INVOKABLE void sendAnyway();
	// The loader port a file usually goes to on the console shown.
	Q_INVOKABLE int portFor(const QString &fileName) const;
	// What to say before a PS5 is sent the account activator a file is by its
	// name; "" for any other name.
	Q_INVOKABLE QString activatorNote(const QString &fileName) const;
	// What to say before a PS5 starts this file by itself beside `starting`: that two of them load a kstuff; else "".
	Q_INVOKABLE QString kstuffBeside(const QString &fileName, const QStringList &starting) const;
	// `kind` for any console: the pages that use the active one ask by its address.
	Q_INVOKABLE QString kindOf(const QString &address) const;
	Q_INVOKABLE void clearOutput();

	// The library is looked at: what was known shows at once, and it is read again when that was over an hour ago.
	Q_INVOKABLE void openCatalog();
	// The library: read again; run one now; put one in a folder (its id) on
	// the console, replacing an older one there (its auto-start follows). A
	// copy there that may be newer is asked about first (replaceAsked), and
	// replaced once both versions come back as seen. Before that, a kstuff
	// where another starts by itself is asked about (autoStartAsked, the
	// folder's id for its path), unless `anyway`.
	Q_INVOKABLE void refreshCatalog();
	Q_INVOKABLE void runFromCatalog(const QString &name);
	Q_INVOKABLE void installFromCatalog(const QString &name, const QString &folderId, const QString &seenThere = QString(),
		const QString &seenVersion = QString(), bool anyway = false);
	// A tool from its author's release: the user agrees to download this
	// version (asked first, origin, version and licence shown); and whether
	// newer ones may come without asking again. Run and install refuse it
	// until agreed.
	Q_INVOKABLE void agreeToFetch(const QString &name, const QString &tag);
	Q_INVOKABLE void setAutoUpdate(const QString &name, bool on);
	// An autoload list as steps [{ name, delayMs }] and back to text (the
	// comment lines of `previous` kept).
	Q_INVOKABLE QVariantList autoloadSteps(const QString &text) const;
	Q_INVOKABLE QString autoloadText(const QVariantList &steps, const QString &previous) const;

	// The library's payload of that name, whatever the case: from this PC's
	// copy, else downloaded and checked; the list itself from the site, else
	// the copy kept. `pinned`: only an entry with a SHA-256 to check against.
	// On any thread.
	static bool fetchFromLibrary(const QString &name, const std::atomic<bool> *cancel, std::vector<uint8_t> *bytes,
		QString *fileName, QString *error, bool pinned = false);

signals:
	void consolesChanged();
	void foldersChanged();
	void busyChanged();
	void outputChanged();
	void catalogChanged();
	void nexHenQuestionChanged();
	// Installing `version` would delete `there` (what is in that folder now),
	// which is not known to be older.
	void replaceAsked(const QString &name, const QString &folderId, const QString &there, const QString &version);
	// Nothing was sent: the payload says itself which firmwares it starts on,
	// and the console's is newer; or it is an account activator by its name;
	// or both, in one question.
	void firmwareAsked(const QString &name, const QString &question);
	// Nothing was changed: a kstuff for other firmware, or beside another one, was to start by itself.
	void autoStartAsked(const QString &name, const QString &path, const QString &question);
	void textLoaded(const QString &path, const QString &text, const QString &error);
	// The outcome of an action, for a notice.
	void finished(const QString &message, bool error);

private:
	void followTarget();
	using Job = std::function<QString(FtpClient &ftp, bool *error)>;
	// Runs a job on the worker, then (when asked) reads the folders again.
	// `changes`: the path the job writes to, for a job that does. It is not
	// run when Payload Manager keeps that path itself.
	void run(const QString &what, Job job, bool rescan, const std::string &changes = std::string());
	void appendOutput(const QStringList &lines);
	// Where a payload goes, read on this thread for the worker.
	struct Loader
	{
		int port = 0;
		bool ps5 = false;
		bool ps4 = false; // neither when that is not known
		uint16_t firmware = 0; // a PS5's, 0 when not known
		bool anyway = false;   // asked already
		bool over = false;     // and said that it goes over another enabler
	};
	Loader loaderAt(int port) const;
	// One payload at a time, so that an answer is always about the one that was asked about. False when another is on its way.
	bool takesOne(const QString &file, const QString &address);
	// What takesOne() took goes: now, or once the page has read the folders, if its console is still the same by then.
	void sendWhenFree(const QString &file, const QString &address, std::function<void()> send);
	// What to ask before a kstuff made for other firmware than that console's; "" for any other file.
	static QString kstuffNote(const QString &name, const std::vector<uint8_t> &file, const Loader &loader);
	// On the worker: the payload to the loader, its words into the output.
	QString deliver(const std::vector<uint8_t> &payload, const QString &name, const Loader &loader,
		const FtpClient &console, const std::atomic<bool> *cancel, bool *error);
	payloads::Kind consoleKind() const;
	FtpClient::Config ftpConfig() const;
	// The folder a console path belongs to, if it is one of the known ones.
	const payloads::Folder *folderOf(const std::string &path, std::vector<payloads::Folder> &all) const;

	AppController *app_;
	QString target_;
	QString listedFor_; // the console folders_ is of
	QString listedKind_; // what it was taken for: its folders depend on it
	QString listedRunning_; // and the enabler they were last shown for
	QVariantList folders_;
	QVariantList configs_;
	bool scanned_ = false;
	bool busy_ = false;
	QString status_;
	QStringList output_;
	QString loaderAdvice_;
	// What firmwareAsked() was about.
	struct Unsent
	{
		std::vector<uint8_t> payload;
		QString name;
		int port = 0;
		QString address;
		bool over = false; // the question said that another enabler runs
	};
	Unsent unsent_;
	std::pair<QString, QString> sending_; // the file and its console, from when it is asked for until it ends or asks
	std::shared_ptr<std::atomic<bool>> cancel_ = std::make_shared<std::atomic<bool>>(false);
	std::thread worker_;

	// nexHEN, for the installs that wait for it: one console at a time is looked at and asked about, the first of these.
	struct NexHenLook
	{
		std::string another;  // what to say when another console answers at its address: nothing was asked of it
		bool loader = false;  // the console's ELF loader answers
		bool runs = false;    // nexHEN does, or something of another enabler
		QString onConsole;    // a copy there
	};
	void offerNexHen(const QString &address);
	bool nexHenWaits(const QString &address) const;
	QString consoleName(const QString &address) const;
	void lookForNexHen();
	void nexHenSeen(const QString &address, const NexHenLook &seen, int waited = 0);
	void nextNexHen();
	QStringList nexHenFor_;
	bool nexHenLooking_ = false;
	QVariantMap nexHenQuestion_;
	QString nexHenSource_; // "console:<path>", "pc:<path>" or "author:<tag>"
	QHash<QString, std::pair<QString, QDeadlineTimer>> enablerSent_; // by address: that file may be starting until then
	std::thread nexHenThread_;

	// The library.
	void publishCatalog();
	// Each file of the folders says what it is: the payload list's words for
	// it, else what is known of it, else what kind of file it is.
	void describeFiles();
	QString knownDescription(const QString &fileName) const;
	QString typeDescription(const QString &fileName, const QString &folderId) const;
	// The files of a folder that start by themselves, as last read, but for those at `except`.
	QStringList startingIn(const QString &folderId, const QStringList &except) const;
	// Where this PC keeps the list, its pictures, what the authors' releases said and the payloads it downloaded.
	static QString cacheRoot();
	// The file beside a payload kept there that has its checksum when the list's mirror gave it for want of its author.
	static QString mirrorMark(const payloads::CatalogPayload &payload);
	// The list as it was last known, from there: what it had and what its authors' releases said.
	static std::vector<payloads::CatalogPayload> keptCatalog(const payloads::AuthorAsker &asker);
	// On the worker: the pictures of these that this PC does not have yet; those of none of them are deleted.
	static void fetchPictures(const std::vector<payloads::CatalogPayload> &list, const std::atomic<bool> *cancel);
	// The pictures this PC has: key → its address.
	static QHash<QString, QString> keptPictures();
	// The same by the name (payloadKey) each payload goes by on a console, which is a PS5.
	QHash<QString, QString> picturesByName() const;
	static QString descriptionOf(const payloads::CatalogPayload &payload);
	// On the worker: the payload's file, from this PC's copy when its
	// checksum still matches, else downloaded and checked.
	static bool fetchPayload(const payloads::CatalogPayload &payload, const std::atomic<bool> *cancel,
		std::vector<uint8_t> *bytes, QString *error);
	const payloads::CatalogPayload *catalogEntry(const QString &name) const;
	// The copies of a payload in the folders read: [{ folder, path, name,
	// version, autoStart }].
	QVariantList copiesOf(const payloads::CatalogPayload &payload) const;
	// Whether a tool from its author's release may be downloaded now (agreed
	// to, and its release's file unchanged since first downloaded); else says
	// why, for a notice.
	bool mayFetch(const payloads::CatalogPayload &payload);
	// After a verified download, from any thread: keeps its SHA-256 for its
	// release, the first time.
	void keepPin(const payloads::CatalogPayload &payload);
	std::vector<payloads::CatalogPayload> catalogList_;
	QVariantList catalog_;
	bool catalogLoading_ = false;
	bool catalogOffline_ = false;
	qint64 catalogMadeAt_ = -1;
	QString catalogError_;
	QString catalogNote_;
	qint64 catalogReadAt_ = 0; // when the list last came from its site (ms since 1970)
	std::thread catalogThread_;
};

} // namespace orbislink
