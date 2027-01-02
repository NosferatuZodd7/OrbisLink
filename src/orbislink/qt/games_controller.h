// SPDX-License-Identifier: AGPL-3.0-or-later
//
// "PS1/PS2 Games": the discs in a folder of the PC, sent to the console as
// they are or turned into PS4 packages and installed.
//
// Conversions run one at a time on a thread of their own and show up in the
// queue panel while they happen; a package meant for installing then goes
// into the ordinary install queue. Like easy-ps2-fpkg, nothing has to be
// provided: the emulator files are downloaded the first time they are needed
// and kept (ORBISLINK_CLASSICS_ASSETS points at a folder that already has
// them).
#pragma once

#include "orbislink/qt/converter_tool.h"
#include "orbislink/qt/lifeline.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QMap>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class QTimer;

namespace orbislink {

struct PkgPartSet;

namespace fpkg {
struct ClassicOptions;
struct GamePatch;
struct DiscInfo;
}

class AppController;

class GamesController : public QObject
{
	Q_OBJECT
	Q_PROPERTY(bool available READ available CONSTANT)
	// The pictures a file dialog offers: "*.png *.jpg".
	Q_PROPERTY(QString pictureTypes READ pictureTypes CONSTANT)
	Q_PROPERTY(QString gamesFolder READ gamesFolder NOTIFY foldersChanged)
	Q_PROPERTY(QString outputFolder READ outputFolder NOTIFY foldersChanged)
	// What makes PS5 packages and images here, as found by lookForConverter():
	// { text, offersOwn }: what to know before converting, and whether
	// ps5upload's can be used instead (useOwnConverter).
	Q_PROPERTY(QVariantMap converter READ converter NOTIFY converterChanged)
	// Where on the console a game goes to be installed ("internal", "usb",
	// "ext"), its folder there, and which drives the console has:
	// { checked, usb, ext } (checked: false until it was asked).
	Q_PROPERTY(QString storage READ storage NOTIFY foldersChanged)
	Q_PROPERTY(QString storageFolder READ storageFolder NOTIFY foldersChanged)
	Q_PROPERTY(QVariantMap drives READ drives NOTIFY drivesChanged)
	// The emulator files: "missing" (downloaded with the first conversion),
	// "downloading", "unpacking", "ready" or "error" (assetsMessage says why).
	Q_PROPERTY(QString assetsState READ assetsState NOTIFY assetsChanged)
	Q_PROPERTY(double assetsPercent READ assetsPercent NOTIFY assetsChanged)
	Q_PROPERTY(QString assetsMessage READ assetsMessage NOTIFY assetsChanged)
	Q_PROPERTY(bool scanning READ scanning NOTIFY scanChanged)
	Q_PROPERTY(QString scanStatus READ scanStatus NOTIFY scanChanged)
	Q_PROPERTY(QVariantList games READ games NOTIFY scanChanged)
	Q_PROPERTY(QVariantList conversions READ conversions NOTIFY conversionsChanged)
	Q_PROPERTY(bool converting READ converting NOTIFY conversionsChanged)
	// Where each game stands, by its "path": { stage, percent, message },
	// stage being "waiting", "converting", "converted", "sending", "sent",
	// "installing", "installed" or "error" ("sent" with "goesOn": see
	// transferOf). Games with nothing going on are not in it.
	Q_PROPERTY(QVariantMap progress READ progress NOTIFY progressChanged)

public:
	// The conversions not finished, and those done whose package the console
	// does not have yet, kept for the next time (conversions.json beside the
	// settings) and shown then, stopped. `forGood`: the app is closing, and
	// what ends after this is not seen to.
	void saveUnfinished(bool forGood = true);
	// A PS2 game's front cover by serial (%1), from the xlenore/ps2-covers
	// collection, as easy-ps2-fpkg gets it.
	static constexpr char kPs2CoverUrl[] =
		"https://raw.githubusercontent.com/xlenore/ps2-covers/main/covers/default/%1.jpg";
	// And a PS1 game's, from its sister collection.
	static constexpr char kPs1CoverUrl[] =
		"https://raw.githubusercontent.com/xlenore/psx-covers/main/covers/default/%1.jpg";
	// What PCSX2's collection has for one PS2 disc, by its serial and checksum. It has no licence, so it is never part
	// of the app: asked of GitHub as a PS2 game's settings are opened, or as it is made with a patch, every three days at most.
	static constexpr char kPs2PatchesUrl[] =
		"https://raw.githubusercontent.com/PCSX2/pcsx2_patches/main/patches/%1";

	explicit GamesController(AppController *app, QObject *parent = nullptr);
	~GamesController() override;

	bool available() const;
	QString gamesFolder() const;
	QString outputFolder() const;
	QString storage() const;
	QString storageFolder() const;
	QVariantMap drives() const { return drives_; }
	// The folder a game goes to on that storage.
	static QString folderOn(const QString &storage);
	QString assetsState() const { return assetsState_; }
	double assetsPercent() const { return assetsPercent_; }
	QString assetsMessage() const { return assetsMessage_; }
	bool scanning() const { return scanning_; }
	QString scanStatus() const { return scanStatus_; }
	QVariantList games() const { return games_; }
	QVariantList conversions() const { return conversions_; }
	bool converting() const;
	// A conversion or packing still to finish whose result goes to that
	// console.
	bool willSendTo(const std::string &console) const;
	QVariantMap progress() const { return progress_; }

	// Folders come as paths or file:// URLs (what FolderDialog gives).
	Q_INVOKABLE void setGamesFolder(const QString &folder);
	Q_INVOKABLE void setOutputFolder(const QString &folder);
	// Where the converter is, ps5upload's or Packwright (a path or file:// URL;
	// "" looks for one).
	Q_INVOKABLE void setPackwrightPath(const QString &program);
	QVariantMap converter() const;
	// Which converter there is, in `converter` once found. Programs are asked what they are, once.
	Q_INVOKABLE void lookForConverter();
	// ps5upload's converter from now on, downloaded by the next conversion.
	Q_INVOKABLE void useOwnConverter();
	// A PS5 game (a dump folder, or an .exfat, .ffpkg, .ffpfs(c) or .zar
	// image) made into a PS5 fake package by the converter, in the output
	// folder; then, with `install`, sent and installed like any package.
	Q_INVOKABLE void packPs5(const QString &source, bool install);
	// A package split into parts (<name>_0.pkg, _1.pkg…): checked against its
	// header, joined into one package in the output folder, and with
	// `install` sent and installed like a converted one.
	Q_INVOKABLE void joinParts(const QString &firstPart, bool install);
	// A game downloaded as an archive (or its volumes): extracted by 7-Zip
	// into the output folder, its parts joined when it holds a package in
	// parts, then installed (`install`) or left there. `password` (empty:
	// none) stays in memory only, for this job.
	Q_INVOKABLE void extractArchive(const QString &firstVolume, const QString &title, bool install,
		const QString &password = QString());
	// A job stopped by its archive's password tried again with this one.
	Q_INVOKABLE void retryWithPassword(const QString &id, const QString &password);
	// The 7-Zip that comes with OrbisLink (else an installed one); empty: none.
	QString sevenZip() const;
	// The same game made by the converter into an image ShadowMountPlus mounts
	// (.ffpkg, UFS2, the kind it recommends), in the output folder; then,
	// with `send`, copied to /data/homebrew on the PS5 (one file, not the
	// thousands of the folder) and ShadowMountPlus asked to look.
	Q_INVOKABLE void imagePs5(const QString &source, bool send);
	Q_INVOKABLE void setStorage(const QString &storage);
	Q_INVOKABLE QString folderFor(const QString &storage) const { return folderOn(storage); }
	// Asks the console in use over FTP which drives it has (drives).
	Q_INVOKABLE void checkDrives();
	Q_INVOKABLE void rescan();
	// Gets the emulator files now instead of with the first conversion.
	Q_INVOKABLE void downloadAssets();

	// `paths` are the games' "path" values. `install` sends each package to
	// the console over FTP once it is built and then installs it; otherwise
	// it stays in the output folder. `titles` (optional, same order)
	// overrides the names.
	// `reuse`: a package already in the output folder is sent as it is.
	Q_INVOKABLE void convert(const QStringList &paths, bool install, const QStringList &titles = {},
		bool reuse = false);
	// The package made earlier for this disc under this name, if it would be
	// made the same now; else empty.
	Q_INVOKABLE QString existingPackage(const QString &path, const QString &title) const;
	// The disc files themselves, over FTP, to the folder the file list is in.
	Q_INVOKABLE void sendToConsole(const QStringList &paths);
	// A disc that is on the console (its path there): fetched to this PC,
	// converted, and its package sent back to the same folder and, unless
	// `install` is false, installed. `platform` ("ps1"/"ps2") is what it was
	// read as there, for the card.
	Q_INVOKABLE void convertFromConsole(const QString &remotePath, const QString &title, const QString &platform,
		bool install = true);
	// A disc anywhere on this PC (not only in the games folder): converted
	// and, when asked, sent and installed.
	Q_INVOKABLE void convertFile(const QString &path, bool install);
	// Looks for PS1/PS2 discs in dropped paths, off the interface thread, and
	// answers with discsFound; a newer drop leaves the older one unanswered.
	// `nothingElse`: with none found, nothing of the drop can be used, and it
	// is said.
	Q_INVOKABLE void findDiscs(const QStringList &paths, bool nothingElse);
	// What the user chose for a PS1/PS2 game, kept by its serial and used by
	// every conversion of it from then on: { emulator, displayMode,
	// widescreen, patches (a name a line), pad, sixtyHertz, skipLogos, script,
	// lines, icon, background }, all empty or false until something is chosen;
	// with `platform`, `video`, `emulators` (the ones there) and `known`
	// (OrbisLink has settings of its own for this game).
	Q_INVOKABLE QVariantMap classicSettings(const QString &path) const;
	// Keeps them. What is wrong with them, or empty.
	Q_INVOKABLE QString setClassicSettings(const QString &path, const QVariantMap &values);
	QString pictureTypes() const;
	// A file:// URL (what FileDialog gives) as a path.
	Q_INVOKABLE QString localPath(const QUrl &url) const { return url.toLocalFile(); }
	// The patches there are for this disc, in the emulator files and in PCSX2's
	// collection: widescreenChecked brings the answer.
	Q_INVOKABLE void checkWidescreen(const QString &path);
	// A PS4 app or game folder on this PC (what a converter leaves before
	// packing): made into a package, following its .gp4 when it has one,
	// and, when asked, sent and installed (library/folder_package.h).
	Q_INVOKABLE void packFolder(const QString &folder, bool install);
	Q_INVOKABLE void cancelConversion(const QString &id);
	// A conversion that failed, was cancelled or was cut short by the app
	// closing, made again on the same card.
	Q_INVOKABLE void retryConversion(const QString &id);
	Q_INVOKABLE void clearFinishedConversions();
	// Takes a finished conversion's card away.
	Q_INVOKABLE void removeConversion(const QString &id);
	Q_INVOKABLE void openOutputFolder() const;
	// A folder as FolderDialog wants it (empty: the user's documents).
	Q_INVOKABLE QUrl folderUrl(const QString &path) const;
	Q_INVOKABLE QString packageNameFor(const QString &path, const QString &title) const;
	// A PS1/PS2 game's name from the emulator's title lists ("SLUS20946"),
	// empty when they are not here yet or do not have it. Any thread.
	QString classicTitle(const QString &platform, const QString &titleId) const;

signals:
	void foldersChanged();
	void scanChanged();
	void conversionsChanged();
	void progressChanged();
	void assetsChanged();
	void drivesChanged();
	void converterChanged();
	// What findDiscs found, never empty: a disc image dropped as it is (with
	// `problem` set when it is not a disc this converts), and the discs in a
	// folder. Each entry: path, fileName, title, titleId, platform, problem.
	void discsFound(const QVariantList &discs);
	// `available`: a 16:9 one; `patches`: the others, each { name, about };
	// `note`: why there may be more, or empty.
	void widescreenChecked(const QString &path, bool available, const QVariantList &patches, const QString &note);

private:
	// The output folder, made in the documents when none was chosen.
	void ensureOutputFolder();
	struct Job;
	// What a job needs of the settings, read on the interface's thread when
	// it is queued: the worker must not read them while they change.
	void takeSettings(Job &job) const;
	void queueJob(const std::shared_ptr<Job> &job);
#ifdef ORBISLINK_HAS_FPKG
	// `console`: the one in use when it was asked for.
	void convertDisc(const fpkg::DiscInfo &disc, const QString &path, bool install, const std::string &console);
	// A job for the game, or one for each of its discs when the user wants them apart.
	std::vector<std::shared_ptr<Job>> queueDiscs(const fpkg::DiscInfo &disc, const QString &title, bool install,
		const std::string &console, bool reuse);
	// Whether the user wants a package for each disc of this game.
	bool discsApart(const fpkg::DiscInfo &disc) const;
#endif
	// The user's choices for a game put into its conversion; why they cannot be, or empty.
	std::string applyClassicSettings(const Job &job, fpkg::ClassicOptions *options) const;
	QString toLocalPath(const QString &folder) const;
	QString assetsFolder() const;
	// Downloads and unpacks the emulator files unless they are there; one
	// at a time, from any thread. `progress` gets "download"/"unpack", a
	// percentage and the bytes done of all; returning false cancels.
	bool ensureAssets(const std::function<bool(const QString &, double, uint64_t, uint64_t)> &progress,
		QString *error);
	void setAssets(const QString &state, double percent, const QString &message = {});
	QVariantMap gameByPath(const QString &path) const;
	void workerLoop();
	void runJob(const std::shared_ptr<Job> &job);
	// The end of a job: its state, then the package on its way.
	static bool sourceHere(const Job &job);
	// That name, or with " (2)" and so on after it: one in the output folder that writes over no other game's package made in this
	// session, nor over one that is still to be sent (it may have been made with other settings).
	QString freeName(const std::shared_ptr<Job> &job, const QString &name) const;
	void finishJob(const std::shared_ptr<Job> &job, bool ok, const std::string &pkgPath, const std::string &error);
	bool runPack(const std::shared_ptr<Job> &job, const std::function<void()> &tick, std::string *pkgPath,
		std::string *error);
	bool runJoin(const std::shared_ptr<Job> &job, const QString &firstPart, const std::function<void()> &tick,
		std::string *pkgPath, std::string *error);
	// An archive extracted (then joined); `extras` gets the other packages
	// it held, moved beside the first.
	bool runExtract(const std::shared_ptr<Job> &job, const std::function<void()> &tick, std::string *pkgPath,
		QStringList *extras, std::string *error);
	// A PS5 package's parts joined by Packwright (`packwright merge`), what it
	// wrote read back.
	bool runPs5Join(const std::shared_ptr<Job> &job, const PkgPartSet &set, const QString &target,
		const std::function<void()> &tick, std::string *error);
	// Runs a converter, following what it says into the job, and stops it on a
	// cancel; `said` gets its last lines, why it failed the last of them.
	ConverterTool::End runConverter(const std::shared_ptr<Job> &job, const ConverterTool::Found &converter,
		const QStringList &arguments, const std::function<void()> &tick, QStringList *said);
	// The same as runPack for a PS5 game, by the converter there is, downloaded
	// first when there is none (or a newer one is known).
	bool runPs5Pack(const std::shared_ptr<Job> &job, const std::function<void()> &tick, std::string *pkgPath,
		std::string *error);
	// On the worker: a job's disc from the console to this PC.
	bool fetchFromConsole(const std::shared_ptr<Job> &job, const std::function<void()> &tick);
	void publish();
	// A progress tick from the worker: published at most every 200 ms, so
	// the interface (and every card's binding) is not woken hundreds of
	// times a second.
	void requestPublish();
	// The conversions with their package's journey (sending, installing),
	// as the queue has it.
	QVariantList withTransfers(QVariantList conversions) const;
	// Where the queue has that file: { stage, percent, message, taskId, send, console }, AppController::transfers' but for an install that a PS5
	// goes on with by itself: "sent", with "goesOn" true, as nobody says when it ends.
	QVariantMap transferOf(const QString &file) const;
	static QVariantMap told(QVariantMap transfer); // what the queue has, as transferOf says it
	bool hasCard(const QString &pkg) const;           // a conversion in the list made that file
	// The packages made here that are on the console now (installed, given to
	// it to install from there, or sent when not installed): deleted from the output folder, unless the
	// settings keep them or another card still has a use for the file. Whether any was.
	// `delivered`: those of cards that have just gone. What the queue still has a use for waits in toDrop_.
	bool dropDeliveredPackages(QStringList delivered = {});
	void dropCards(const std::function<bool(const Job &)> &which); // those not waiting nor at work, with their queue tasks
	void updateProgress();
	void loadUnfinished();

	AppController *app_;
	QString assetsState_;
	double assetsPercent_ = 0;
	QString assetsMessage_;
	std::mutex assetsMutex_;
	bool scanning_ = false;
	QString scanStatus_;
	QVariantList games_;
	quint64 scanRun_ = 0;
	// The discs behind games_ by their path, and those last dropped on the
	// window by the path they are listed under: apart, as a disc dropped alone
	// is not the whole game the library knows. Nothing is read on the
	// interface's thread.
	std::map<QString, std::shared_ptr<const fpkg::DiscInfo>> discs_;
	std::map<QString, std::shared_ptr<const fpkg::DiscInfo>> dropped_;
	QJsonObject classicSettings_;
	// The patches found for a disc (checkWidescreen), by its path.
	std::map<QString, std::shared_ptr<const std::vector<fpkg::GamePatch>>> patches_;
	QByteArray savedUnfinished_;
	quint64 dropRun_ = 0;

	QVariantList conversions_;
	QVariantMap progress_;
	// The package each disc became (kept after the conversion rows go).
	QMap<QString, QString> packageOf_;
	mutable std::mutex mutex_;
	std::deque<std::shared_ptr<Job>> jobs_;
	// Under mutex_ too. By transferKey: the files the queue has a use for, whoever sent them, and whether that is right now (else a
	// send that can be tried again).
	QMap<QString, bool> queued_;
	// When each was made, in seconds since 1970: a send that ended badly before that was of another file of its name.
	// shortcut: until the app closes; after that such a send keeps the file in the folder.
	QMap<QString, qint64> madeAt_;
	// The packages a console has that only wait for the queue to be done with them; their card may have gone.
	// shortcut: until the app closes; one whose card went stays in the folder then.
	QStringList toDrop_;
	std::condition_variable wakeup_;
	std::atomic<bool> stopping_ { false };
	std::atomic<bool> publishPending_ { false };
	QElapsedTimer published_;
	QTimer *publishTimer_ = nullptr;
	std::thread worker_;
	std::thread drivesThread_;
	// downloadAssets(): joined on the way out, as it works on this object.
	std::thread assetsThread_;
	std::atomic<bool> assetsBusy_ { false };
	ConverterTool::Found converter_;
	bool converterLooked_ = false;
	bool converterLooking_ = false;
	bool converterLookAgain_ = false;
	std::thread converterLook_;
	// The last download of the converter, and what it means for who asked before it ended. On the worker.
	std::chrono::steady_clock::time_point converterFetchedAt_;
	std::string converterAnswer_;
	QVariantMap drives_;
	int nextId_ = 1;
	bool savedForGood_ = false;
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
};

} // namespace orbislink
