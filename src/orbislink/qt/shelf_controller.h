// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/ftp/ftp_client.h"
#include "orbislink/library/game_parts.h"
#include "orbislink/library/install_rules.h"
#include "orbislink/library/installed_titles.h"
#include "orbislink/library/pkg_organizer.h"
#include "orbislink/library/shelf.h"
#include "orbislink/settings/settings_store.h"

#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QThreadPool>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace orbislink {

class AppController;
class GamesController;
class LibraryController;
class PayloadsController;
class WebRemoteController;

// The shelf's cards laid out for the view: each row is a section's heading
// or as many cards as fit across. A card that changes (its picture arrived)
// changes only its row, so the view keeps its place while a folder fills in.
class ShelfRows : public QAbstractListModel
{
	Q_OBJECT

public:
	enum Role
	{
		HeaderRole = Qt::UserRole + 1, // the section of a heading row, "" for cards
		CountRole,                     // how many cards the section has
		CardsRole,                     // the row's cards, each with its "index"
		FirstRole,                     // the index of the row's first card
	};

	explicit ShelfRows(QObject *parent = nullptr) : QAbstractListModel(parent) {}
	int rowCount(const QModelIndex &parent = QModelIndex()) const override;
	QVariant data(const QModelIndex &index, int role) const override;
	QHash<int, QByteArray> roleNames() const override;

	// The cards in order; with `sectioned`, a heading before each change of
	// their "section". Lays the rows out again only when their shape
	// changed; otherwise only the rows whose cards changed are told.
	void setCards(const QVariantList &cards, bool sectioned, int columns);
	void updateCard(int index, const QVariantMap &card);
	QVariantMap card(int index) const;
	int indexOf(const QString &key) const; // the card of that key, or -1
	int count() const { return static_cast<int>(cards_.size()); }
	int rowOfCard(int index) const;
	// The card in the same column `step` rows of cards away (clamped).
	int neighbour(int index, int step) const;

private:
	struct Row
	{
		QString header;
		int count = 0;
		int first = 0;
		int length = 0;
	};
	void layout(bool sectioned, int columns, std::vector<Row> *rows, std::vector<int> *rowOf) const;

	QVariantList cards_;
	std::vector<Row> rows_;
	std::vector<int> rowOf_;
	bool sectioned_ = false;
	int columns_ = 1;
};

// The games page's library (`shelf`): every place games can be — the
// console's library, its data/pkg and USB drives, this PC's USB drives,
// Desktop, Downloads, drives and folders added by hand — as cards with the
// covers of what is in them. A card opens: a place shows its folders (each
// with a few covers of its own) and its games, as cards too; the view keeps
// the same look all the way down. What each thing is and its picture come
// from library/shelf.h, read on a thread of its own, a folder at a time.
class ShelfController : public QObject
{
	Q_OBJECT
	Q_PROPERTY(QObject *rows READ rows CONSTANT)
	// Cards shown (after the search and the filter), and before them.
	Q_PROPERTY(int count READ count NOTIFY viewChanged)
	Q_PROPERTY(int total READ total NOTIFY viewChanged)
	// "home" (the places), "folder" (inside one), "search" (the search
	// across places, from home).
	Q_PROPERTY(QString level READ level NOTIFY placeChanged)
	Q_PROPERTY(QString title READ title NOTIFY placeChanged)
	// [{ title }]: the library, the place, then each folder down.
	Q_PROPERTY(QVariantList crumbs READ crumbs NOTIFY placeChanged)
	Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
	// Why there is nothing to show: a folder that cannot be read, a drive
	// taken out ("gone").
	Q_PROPERTY(QString message READ message NOTIFY stateChanged)
	Q_PROPERTY(bool gone READ gone NOTIFY stateChanged)
	// What is left on the console in use once all that is queued is there; -1 when it does not say.
	Q_PROPERTY(double room READ room NOTIFY viewChanged)
	// What the console in use has is being read for the first time: nothing installs until it is known.
	Q_PROPERTY(bool readingConsole READ readingConsole NOTIFY readingConsoleChanged)
	Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY viewChanged)
	// "all", "games", "pkg", "folders", "other".
	Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY viewChanged)
	// "type" (in sections), "name", "date".
	Q_PROPERTY(QString sort READ sort WRITE setSort NOTIFY viewChanged)
	Q_PROPERTY(int columns READ columns WRITE setColumns NOTIFY viewChanged)
	// Only games (and their updates and add-ons) and the folders that lead to
	// them, or everything the library can show. Kept in the settings.
	Q_PROPERTY(bool onlyGames READ onlyGames WRITE setOnlyGames NOTIFY viewChanged)
	// Whether the tab is on screen: drives are watched only then.
	Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
	// The places kept in the settings, for managing them: [{ id, name,
	// shownName, path, where, favorite, inSearch, kind }].
	Q_PROPERTY(QVariantList locations READ locations NOTIFY locationsChanged)
	// This PC's drives, to add one: [{ path, name }].
	Q_PROPERTY(QVariantList volumes READ volumes NOTIFY locationsChanged)
	// Goes up each time a cover arrives: a binding that reads it and calls
	// cover() is evaluated again then.
	Q_PROPERTY(int coverRevision READ coverRevision NOTIFY coversChanged)
	// Where games installed on the console are copied to on this PC.
	Q_PROPERTY(QString copyFolder READ copyFolder NOTIFY copyFolderChanged)
	// Putting the packages of the folder open in order: only a folder of
	// this PC; `organizing` while a plan is made or applied.
	Q_PROPERTY(bool canOrganize READ canOrganize NOTIFY placeChanged)
	Q_PROPERTY(bool organizing READ organizing NOTIFY organizeChanged)
	// [{ id, name, address (only to tell two of one name apart), platform, inUse, reading, can, says }] after readConsoles()
	Q_PROPERTY(QVariantList consoleChoices READ consoleChoices NOTIFY consoleChoicesChanged)

public:
	ShelfController(AppController *app, GamesController *games, LibraryController *consoleLibrary,
		PayloadsController *payloads, QObject *parent = nullptr);
	~ShelfController() override;

	QObject *rows() { return &rows_; }
	int count() const { return rows_.count(); }
	int total() const;
	QString level() const;
	QString title() const;
	QVariantList crumbs() const;
	bool loading() const { return loading_; }
	QString message() const { return message_; }
	bool gone() const { return gone_; }
	QString query() const { return query_; }
	void setQuery(const QString &query);
	QString filter() const { return filter_; }
	void setFilter(const QString &filter);
	QString sort() const { return sort_; }
	void setSort(const QString &sort);
	int columns() const { return columns_; }
	void setColumns(int columns);
	bool onlyGames() const;
	void setOnlyGames(bool on);
	bool active() const { return active_; }
	void setActive(bool active);
	QVariantList locations() const;
	QVariantList volumes() const;
	int coverRevision() const { return coverRevision_; }
	QString copyFolder() const;

	// A game's cover for any page of the app, by its serial or title ID:
	// the file URL of one the app has, or "" — and then, for a PS1/PS2 disc,
	// it is looked for in the cover collection, and coversChanged follows
	// when it arrives.
	Q_INVOKABLE QString cover(const QString &platform, const QString &serial);
	// The same for another thread, which waits for the collection: `file` stays empty when
	// there is none. False when the collection could not be asked now. No `cancel`: only what is kept already.
	bool coverFile(const std::string &platform, const std::string &titleId, const std::atomic<bool> *cancel,
		std::string *file);

	// Reads again where it is (at home: every place's covers).
	Q_INVOKABLE void refresh();
	Q_INVOKABLE QVariantMap card(int index) const;
	// Also by the path of a package that is now in its game's card.
	Q_INVOKABLE int indexOf(const QString &key) const;
	// A place or a folder opens; a game shows its details in the view.
	Q_INVOKABLE void openCard(int index);
	Q_INVOKABLE void back();
	Q_INVOKABLE void home();
	Q_INVOKABLE void goTo(int crumb);
	Q_INVOKABLE int rowOf(int index) const { return rows_.rowOfCard(index); }
	Q_INVOKABLE int neighbour(int index, int step) const { return rows_.neighbour(index, step); }
	// What a card's buttons do (the ids are in its "actions"), by its key:
	// nothing when it is not there any more, or `console`, the one it was
	// asked about, is not the one in use.
	Q_INVOKABLE void act(const QString &key, const QString &action, const QString &console = QString());
	// An archive's card extracted (and installed, `install`) with the
	// password asked for in the interface; kept in memory for that job only.
	Q_INVOKABLE void extractWithPassword(const QString &key, bool install, const QString &password);

	// The record of the console in use, kept with the phones'. Without one nothing is said to be there.
	void setRecord(WebRemoteController *record);
	double room() const;
	QVariantList consoleChoices();
	bool readingConsole() const { return firstReading_; }
	// A job of the queue tried again: not when the console has it by now, or it is on its way.
	Q_INVOKABLE void retryTask(const QString &taskId);
	// A game's packages, by their paths (its card's "pieces"), to the queue: what of them is there, or
	// on its way, by now stays.
	Q_INVOKABLE void installPieces(const QString &key, const QStringList &paths);
	// All that each of those consoles lacks of the game, without changing the one in use: what it has is read first.
	Q_INVOKABLE void installOn(const QString &key, const QStringList &consoles);
	// Reads what each console of the list has, for consoleChoices to say what it would get of that game.
	Q_INVOKABLE void readConsoles(const QString &key);

	// Several cards picked at once, by their keys: what can be done to all
	// of them — { install, converts (of those, made into a package first),
	// convertOnly, copyToPc, console: how many each fits }.
	Q_INVOKABLE QVariantMap batchActions(const QStringList &keys) const;
	// Does it to each that it fits: "install" (convert or pack first where it
	// has to, then install), "convertOnly" (only make the package).
	Q_INVOKABLE void actMany(const QStringList &keys, const QString &action);

	// Games installed on the console, copied to this PC: what would be copied
	// ({ titles, files, size, sizeText, free, freeText, enough, skipped }) and
	// the copy itself, one card per game in the installs panel.
	Q_INVOKABLE QVariantMap copyPlan(const QStringList &keys, bool updates, bool addons) const;
	Q_INVOKABLE void copyToPc(const QStringList &keys, bool updates, bool addons);
	Q_INVOKABLE void setCopyFolder(const QUrl &folder);
	Q_INVOKABLE void openCopyFolder();

	bool canOrganize() const;
	bool organizing() const { return organizing_; }
	Q_INVOKABLE QStringList organizePatterns() const;
	// What would happen to the packages of the folder open (organizePlanned),
	// then doing it (organizeFinished).
	Q_INVOKABLE void planOrganize(const QString &pattern, bool installOrder, bool folderPerGame);
	Q_INVOKABLE void applyOrganize();

	// The places: added, taken off (the folder stays), renamed, marked.
	Q_INVOKABLE void addFolder(const QUrl &folder);
	Q_INVOKABLE void addPlace(const QString &path, const QString &where);
	Q_INVOKABLE void addPreset(const QString &which);
	Q_INVOKABLE void removeLocation(const QString &id);
	Q_INVOKABLE void renameLocation(const QString &id, const QString &name);
	Q_INVOKABLE void setLocationPath(const QString &id, const QString &path);
	Q_INVOKABLE void setFavorite(const QString &id, bool on);
	Q_INVOKABLE void setInSearch(const QString &id, bool on);

signals:
	void consoleChoicesChanged();
	void placeChanged();
	void placeOpened(); // another one, and not the same one told again
	void stateChanged();
	void viewChanged();
	void readingConsoleChanged();
	void activeChanged();
	void locationsChanged();
	void coversChanged();
	void copyFolderChanged();
	void notice(const QString &message, bool error);
	void organizeChanged();
	// [{ from, to, title, duplicate, sameAs, changes, problem }] relative to the
	// folder; how many are renamed, how many are copies of another.
	void organizePlanned(const QVariantList &steps, int changes, int duplicates);
	void organizeProgress(int done, int total);
	void organizeFinished(int moved, const QStringList &failed);

private:
	struct Source
	{
		QString id;
		QString name;
		QString path;
		// "console" (the console's library and folders), "usb" (this PC's
		// USB drives), "pc" (Desktop, Downloads, Documents), "drive" (a
		// drive of this PC), "custom" (a folder chosen by hand).
		QString kind;
		QString where; // "pc" or "console"
		bool available = true;
		bool favorite = false;
		bool inSearch = true;
		bool location = false; // kept in the settings
	};
	struct Place
	{
		QString sourceId;
		QString root;
		QString path;
	};

	// The work thread: the folder open first, the places' covers after.
	void post(bool urgent, std::function<void()> job);
	void workLoop();
	// Back on the interface's thread.
	void onUi(std::function<void()> fn);

	void seedLocations();
	void rebuildSources();
	const Source *source(const QString &id) const;
	QVariantMap sourceCard(const Source &source) const;
	void refreshSourcePreview(const Source &source);
	void scanConsoleDrives();
	void checkVolumes();

	void openPlace(const QString &sourceId, const QString &path);
	void loadPlace();
	void loadConsoleLibrary();
	// The place of what the console has installed: read over FTP, shown as
	// it is read; at home, its covers.
	void loadInstalled(bool forPlace);
	// Another console in use: nothing of the last one stays listed.
	void forgetConsole();
	// The read of what is installed is over: the one asked for meanwhile next.
	void installedReadEnded();
	void setFirstReading(bool on);
	bool stillReading(); // and says so
	// An installed title's card with what this PC has for it that the
	// console does not (a newer update, add-ons): pendingPaths, pendingText,
	// and the action to install them.
	QVariantMap withPending(QVariantMap card, const library::InstalledTitle &title,
		const std::vector<library::PcPackage> &packages) const;
	// `others`: the other consoles of the list (address → type), read on the
	// interface's thread, for "Copy to <console>".
	QVariantMap installedCard(const library::InstalledTitle &title, const Source &from, bool ps5,
		const QList<QPair<QString, QString>> &others = {}) const;
	// A card by its key, among those of the place open or of the search.
	QVariantMap cardByKey(const QString &key) const;
	void actOn(const QVariantMap &card, const QString &action);
	void watchPlace();
	void setGone(bool gone, const QString &message);
	void setLoading(bool loading);

	// Everything of the current folder, filtered and sorted into the rows.
	void showCards();
	QVariantList viewCards() const;
	// A game's packages in one card, with what of it the console has: see library::gamesOf.
	QVariantList byGame(const QVariantList &cards) const;
	// What stands by itself: without the actions that install it, and with why, when the console has it or will.
	QVariantMap asItStands(QVariantMap card) const;
	bool consoleOpen() const; // something of the console in use answers, and its record is here
	// Asks for these to be installed: the places of those that go, in the order that installs; what is said is said here.
	std::vector<size_t> take(const std::vector<library::InstallPackage> &packages);
	bool changedMeanwhile(const QStringList &paths); // one of these is gone: says so, and reads the list again
	bool matches(const QVariantMap &card) const;
	void updateCards(const QVariantList &cards);

	library::DiscProbe probe() const;
	QVariantMap cardFor(const library::ShelfItem &item, const Source &source, const QSet<QString> &installed,
		bool ps5) const;
	QSet<QString> installedOnConsole(FtpClient *ftp);
	// Step 1 and 4: a picture the app has for it, or a cover collection's.
	// False when the collection did not answer.
	bool findCover(library::ShelfItem *item, const std::atomic<bool> *cancel);
	bool download(library::ShelfItem *item, const std::atomic<bool> *cancel);
	FtpClient::Config ftpConfig() const;
	bool consoleUsable() const;

	AppController *app_;
	GamesController *games_;
	LibraryController *consoleLibrary_;
	PayloadsController *payloads_;
	QPointer<WebRemoteController> record_;
	ShelfRows rows_;
	std::unique_ptr<library::ShelfCache> cache_;

	std::vector<Source> sources_;
	QHash<QString, QVariantMap> sourceLooks_;  // id → { count, previews }
	QStringList consoleDrives_;                // /mnt/usb0… that the console has
	QStringList pcDrives_;                     // this PC's removable drives' roots
	QHash<QString, QVariantList> searchIndex_; // place id → the cards seen there

	Place place_;
	bool ps5_ = false; // the console in use, for what the cards offer
	std::string listedFor_; // its address
	bool consoleAnswered_ = false; // when its status last changed: sources_ may know sooner
	bool readWithoutConsole_ = false; // the folder of this PC that is open: its cards do not say what is installed
	bool organizing_ = false;
	QString organizeFolder_;
	std::vector<library::OrganizeStep> organizePlan_;
	QVariantList all_;
	QString query_;
	QString filter_ = QStringLiteral("all");
	QString sort_ = QStringLiteral("type");
	int columns_ = 5;
	bool active_ = false;
	bool loading_ = false;
	bool gone_ = false;
	QString message_;

	QFileSystemWatcher watcher_;
	QTimer reloadTimer_;
	QTimer firstReadingLimit_;
	QTimer volumesTimer_;
	QTimer sourcesTimer_;
	QSet<QString> staleSources_;

	std::thread worker_;
	QThreadPool elsewhere_; // reads another console before something goes there
	std::mutex elsewhereMutex_;
	std::set<FtpClient *> elsewhereFtp_; // those reading now
	// A game of this PC, every piece that has a file.
	struct WholeGame
	{
		QStringList paths;
		std::vector<library::InstallPackage> packages;
	};
	WholeGame wholeGame(const QString &key);
	struct WhatItHas
	{
		bool answers = false; // its FTP, or only who installs there
		std::shared_ptr<const std::vector<library::InstalledTitle>> titles; // null: not known
		int64_t freeBytes = -1;
		QStringList over; // the jobs that had ended as it began to be read
	};
	void readConsole(const ConsoleEntry &console, std::function<void(const WhatItHas &)> then);
	library::InstallPlan planFor(const ConsoleEntry &console, const WhatItHas &has, const std::vector<library::InstallPackage> &packages) const;
	struct Choice
	{
		ConsoleEntry console;
		WhatItHas has;
		bool read = false;
	};
	std::vector<Choice> choices_;
	QString choicesKey_;
	uint64_t choicesAsked_ = 0;
	std::mutex jobsMutex_;
	std::condition_variable jobsWake_;
	std::deque<std::function<void()>> urgent_;
	std::deque<std::function<void()>> later_;
	bool stopping_ = false;
	std::shared_ptr<std::atomic<bool>> placeCancel_;
	std::shared_ptr<std::atomic<bool>> sourcesCancel_;
	std::atomic<uint64_t> placeGeneration_ { 0 };

	std::mutex consoleMutex_;
	QSet<QString> installed_;
	std::string installedOn_; // the console installed_ is of
	QElapsedTimer installedAge_;
	QSet<QString> noCover_;
	// What the console has installed, as last read (interface thread only).
	QVariantList installedCards_;
	bool installedReading_ = false;
	bool firstReading_ = false;
	// Its titles are shown; this PC's places are still looked through for
	// the updates and add-ons they lack (part of the reading).
	bool installedScanning_ = false;
	// The cancel flag of the read under way, and whether another read was
	// asked for while it was cancelled (refresh): made once it has stopped.
	std::shared_ptr<std::atomic<bool>> installedCancel_;
	bool installedAgain_ = false;
	// Covers asked for by the pages, on their way (interface thread only).
	QSet<QString> coverPending_;
	int coverRevision_ = 0;
	std::shared_ptr<std::atomic<bool>> coversCancel_;
};

} // namespace orbislink
