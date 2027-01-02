// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/shelf_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/net/http_client.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/payloads/payload_layout.h"
#include "orbislink/pkg/pkg_inspector.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/archive_tool.h"
#include "orbislink/qt/games_controller.h"
#include "orbislink/qt/install_jobs.h"
#include "orbislink/qt/library_controller.h"
#include "orbislink/qt/payloads_controller.h"
#include "orbislink/qt/queue_model.h"
#include "orbislink/qt/translate_message.h"
#include "orbislink/qt/web_remote_controller.h"
#ifdef ORBISLINK_HAS_FPKG
#include "orbislink/fpkg/cue_sheet.h"
#endif

#include <QCollator>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QMetaObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStorageInfo>

#include <algorithm>
#include <deque>
#include <filesystem>
#include <map>
#include <set>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace orbislink {

using library::Kind;
using library::ShelfItem;

namespace {

const char *const kPs1Covers = "https://raw.githubusercontent.com/xlenore/psx-covers/main/covers/default/%1.jpg";
const QString kConsoleLibrary = QStringLiteral("console-library");
const QString kConsoleInstalled = QStringLiteral("console-installed");

QString fileUrl(const std::string &file)
{
	return file.empty() ? QString() : QUrl::fromLocalFile(QString::fromStdString(file)).toString();
}

int groupRank(const QString &group)
{
	static const QStringList order { QStringLiteral("folders"), QStringLiteral("games"), QStringLiteral("extras"),
		QStringLiteral("payloads"), QStringLiteral("other") };
	const int rank = static_cast<int>(order.indexOf(group));
	return rank < 0 ? 9 : rank;
}

int sectionRank(const QString &section)
{
	static const QStringList order { QStringLiteral("favorites"), QStringLiteral("console"), QStringLiteral("usb"),
		QStringLiteral("pc"), QStringLiteral("custom") };
	const int rank = static_cast<int>(order.indexOf(section));
	return rank < 0 ? 9 : rank;
}

// The disc drawn where there is no picture: a CD for a PS1 game, a DVD for
// a PS2 one, a Blu-ray for the rest; folders and files have their own.
QString placeholderFor(const QString &kind, const QString &platform, bool appFolder)
{
	if(platform == QLatin1String("ps1"))
		return QStringLiteral("cd");
	if(platform == QLatin1String("ps2"))
		return QStringLiteral("dvd");
	if(kind == QLatin1String("folder") && !appFolder)
		return QStringLiteral("folder");
	if(kind == QLatin1String("payload"))
		return QStringLiteral("payload");
	if(kind == QLatin1String("archive"))
		return QStringLiteral("archive");
	return QStringLiteral("bd");
}

// The path with "/" between its names and none at the end ("/" stays).
QString trimmedPath(const QString &path)
{
	QString clean = QDir::fromNativeSeparators(path);
	while(clean.endsWith(QLatin1Char('/')) && clean.size() > 1)
		clean.chop(1);
	return clean;
}

// Its last name: "Games" for "D:\Games\".
QString lastName(const QString &path)
{
	const QString clean = trimmedPath(path);
	return clean.mid(clean.lastIndexOf(QLatin1Char('/')) + 1);
}

// A title card's files to copy into `folder`, its update and add-ons only
// when asked.
QVector<LibraryController::CopyItem> copyItemsOf(const QVariantMap &card, const QString &folder, bool updates,
	bool addons)
{
	QVector<LibraryController::CopyItem> files;
	for(const QVariant &entry : card.value(QStringLiteral("parts")).toList())
	{
		const QVariantMap part = entry.toMap();
		LibraryController::CopyItem file;
		file.what = part.value(QStringLiteral("what")).toString();
		if((file.what == QLatin1String("update") && !updates) || (file.what == QLatin1String("addon") && !addons))
			continue;
		file.remote = part.value(QStringLiteral("path")).toString();
		file.local = QDir(folder).filePath(part.value(QStringLiteral("fileName")).toString());
		file.size = static_cast<qint64>(part.value(QStringLiteral("size")).toDouble());
		files << file;
	}
	return files;
}

QString samePathKey(QString path)
{
	path = QDir::fromNativeSeparators(path);
	while(path.size() > 1 && path.endsWith(QLatin1Char('/')) && !path.endsWith(QLatin1String(":/")))
		path.chop(1);
#ifdef _WIN32
	path = path.toLower();
#endif
	return path;
}

bool removableVolume(const QStorageInfo &volume)
{
	if(!volume.isValid() || !volume.isReady() || volume.isRoot())
		return false;
#ifdef _WIN32
	const std::wstring root = QDir::toNativeSeparators(volume.rootPath()).toStdWString();
	return GetDriveTypeW(root.c_str()) == DRIVE_REMOVABLE;
#else
	// Where the desktop mounts a drive plugged in; /mnt is for mounts made
	// by hand (those are added as a drive, from the list of drives).
	const QString root = volume.rootPath();
	return root.startsWith(QLatin1String("/media/")) || root.startsWith(QLatin1String("/run/media/"))
		|| root.startsWith(QLatin1String("/Volumes/"));
#endif
}

// A drive of this PC worth offering: not the system's own mounts.
bool usefulVolume(const QStorageInfo &volume)
{
	if(!volume.isValid() || !volume.isReady() || volume.bytesTotal() < 64ll * 1024 * 1024)
		return false;
#ifndef _WIN32
	const QString root = volume.rootPath();
	for(const char *system : { "/proc", "/sys", "/dev", "/snap", "/boot", "/var", "/tmp", "/etc", "/usr", "/opt" })
		if(root.startsWith(QLatin1String(system)))
			return false;
	if(root.startsWith(QLatin1String("/run/")) && !root.startsWith(QLatin1String("/run/media/")))
		return false;
#endif
	return true;
}

QString volumeName(const QStorageInfo &volume)
{
	const QString root = QDir::toNativeSeparators(volume.rootPath());
	const QString label = volume.displayName();
	return label.isEmpty() || label == volume.rootPath() || label == root ? root
		: QStringLiteral("%1 (%2)").arg(label, root);
}

bool isDriveRoot(const QString &path)
{
	const QString clean = QDir::fromNativeSeparators(path);
	static const QRegularExpression letter(QStringLiteral("^[A-Za-z]:/?$"));
	return clean == QLatin1String("/") || letter.match(clean).hasMatch();
}

} // namespace

// ── the rows ─────────────────────────────────────────────────────────────

int ShelfRows::rowCount(const QModelIndex &parent) const
{
	return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

QVariant ShelfRows::data(const QModelIndex &index, int role) const
{
	if(!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(rows_.size()))
		return QVariant();
	const Row &row = rows_[static_cast<size_t>(index.row())];
	switch(role)
	{
		case HeaderRole: return row.header;
		case CountRole: return row.count;
		case FirstRole: return row.first;
		case CardsRole:
		{
			QVariantList cards;
			for(int i = row.first; i < row.first + row.length; ++i)
			{
				QVariantMap card = cards_[i].toMap();
				card[QStringLiteral("index")] = i;
				cards << card;
			}
			return cards;
		}
	}
	return QVariant();
}

QHash<int, QByteArray> ShelfRows::roleNames() const
{
	return { { HeaderRole, "header" }, { CountRole, "count" }, { CardsRole, "cards" }, { FirstRole, "first" } };
}

void ShelfRows::layout(bool sectioned, int columns, std::vector<Row> *rows, std::vector<int> *rowOf) const
{
	rows->clear();
	rowOf->assign(static_cast<size_t>(cards_.size()), 0);
	const int n = static_cast<int>(cards_.size());
	int i = 0;
	while(i < n)
	{
		const QString section = cards_[i].toMap().value(QStringLiteral("section")).toString();
		int end = i;
		while(end < n && (!sectioned || cards_[end].toMap().value(QStringLiteral("section")).toString() == section))
			++end;
		if(sectioned)
		{
			Row header;
			header.header = section;
			header.count = end - i;
			header.first = i;
			rows->push_back(header);
		}
		for(int start = i; start < end; start += columns)
		{
			Row row;
			row.first = start;
			row.length = std::min(columns, end - start);
			for(int k = start; k < start + row.length; ++k)
				(*rowOf)[static_cast<size_t>(k)] = static_cast<int>(rows->size());
			rows->push_back(row);
		}
		i = end;
	}
}

void ShelfRows::setCards(const QVariantList &cards, bool sectioned, int columns)
{
	columns = std::max(1, columns);
	// The same cards in the same order and shape: only what changed is told.
	bool sameShape = cards.size() == cards_.size() && sectioned == sectioned_ && columns == columns_;
	if(sameShape)
		for(int i = 0; i < cards.size(); ++i)
		{
			const QVariantMap a = cards[i].toMap();
			const QVariantMap b = cards_[i].toMap();
			if(a.value(QStringLiteral("key")) != b.value(QStringLiteral("key"))
				|| a.value(QStringLiteral("section")) != b.value(QStringLiteral("section")))
			{
				sameShape = false;
				break;
			}
		}
	if(sameShape)
	{
		for(int i = 0; i < cards.size(); ++i)
			if(cards[i] != cards_[i])
				updateCard(i, cards[i].toMap());
		return;
	}
	beginResetModel();
	cards_ = cards;
	sectioned_ = sectioned;
	columns_ = columns;
	layout(sectioned_, columns_, &rows_, &rowOf_);
	endResetModel();
}

void ShelfRows::updateCard(int index, const QVariantMap &card)
{
	if(index < 0 || index >= cards_.size())
		return;
	cards_[index] = card;
	const int row = rowOf_[static_cast<size_t>(index)];
	emit dataChanged(this->index(row), this->index(row), { CardsRole });
}

QVariantMap ShelfRows::card(int index) const
{
	return index >= 0 && index < cards_.size() ? cards_[index].toMap() : QVariantMap();
}

int ShelfRows::indexOf(const QString &key) const
{
	for(int i = 0; i < cards_.size(); ++i)
		if(cards_[i].toMap().value(QStringLiteral("key")).toString() == key)
			return i;
	return -1;
}

int ShelfRows::rowOfCard(int index) const
{
	return index >= 0 && index < static_cast<int>(rowOf_.size()) ? rowOf_[static_cast<size_t>(index)] : -1;
}

int ShelfRows::neighbour(int index, int step) const
{
	if(cards_.isEmpty())
		return -1;
	index = std::clamp(index, 0, static_cast<int>(cards_.size()) - 1);
	int row = rowOf_[static_cast<size_t>(index)];
	const int column = index - rows_[static_cast<size_t>(row)].first;
	const int direction = step < 0 ? -1 : 1;
	int remaining = std::abs(step);
	while(remaining > 0)
	{
		int next = row + direction;
		while(next >= 0 && next < static_cast<int>(rows_.size()) && rows_[static_cast<size_t>(next)].length == 0)
			next += direction;
		if(next < 0 || next >= static_cast<int>(rows_.size()))
			break;
		row = next;
		--remaining;
	}
	const Row &target = rows_[static_cast<size_t>(row)];
	return target.first + std::min(column, target.length - 1);
}

// ── the controller ───────────────────────────────────────────────────────

ShelfController::ShelfController(AppController *app, GamesController *games, LibraryController *consoleLibrary,
	PayloadsController *payloads, QObject *parent)
	: QObject(parent), app_(app), games_(games), consoleLibrary_(consoleLibrary), payloads_(payloads),
	  placeCancel_(std::make_shared<std::atomic<bool>>(false)),
	  sourcesCancel_(std::make_shared<std::atomic<bool>>(false)),
	  coversCancel_(std::make_shared<std::atomic<bool>>(false))
{
	// Owned here, never by the interface that reads it.
	rows_.setParent(this);
	const QString cacheFolder = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
		.filePath(QStringLiteral("shelf"));
	cache_ = std::make_unique<library::ShelfCache>(QDir::toNativeSeparators(cacheFolder).toStdString());

	reloadTimer_.setSingleShot(true);
	reloadTimer_.setInterval(700);
	// A console that takes the connection and says no more holds nothing up: as after a reading that failed.
	firstReadingLimit_.setSingleShot(true);
	firstReadingLimit_.setInterval(30 * 1000);
	connect(&firstReadingLimit_, &QTimer::timeout, this, [this]() { setFirstReading(false); });
	connect(&reloadTimer_, &QTimer::timeout, this, [this]() {
		if(!place_.sourceId.isEmpty() && !loading_)
			loadPlace();
	});
	volumesTimer_.setInterval(3000);
	connect(&volumesTimer_, &QTimer::timeout, this, &ShelfController::checkVolumes);
	sourcesTimer_.setSingleShot(true);
	sourcesTimer_.setInterval(800);
	connect(&sourcesTimer_, &QTimer::timeout, this, [this]() {
		const QSet<QString> stale = staleSources_;
		staleSources_.clear();
		for(const QString &id : stale)
			if(const Source *found = source(id))
				refreshSourcePreview(*found);
	});
	connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString &dir) {
		const QString changed = samePathKey(dir);
		const Source *current = source(place_.sourceId);
		if(current && current->where == QLatin1String("pc") && samePathKey(place_.path) == changed)
			reloadTimer_.start();
		for(const Source &item : sources_)
			if(item.where == QLatin1String("pc") && samePathKey(item.path) == changed)
			{
				staleSources_.insert(item.id);
				sourcesTimer_.start();
			}
	});

	// The console coming and going changes what can be opened.
	connect(app_, &AppController::statusChanged, this, [this]() {
		if(consoleAnswered_ == consoleUsable())
			return;
		consoleAnswered_ = !consoleAnswered_;
		// None read may be a read that was cut short.
		if(!consoleAnswered_ && installedCards_.isEmpty())
			sourceLooks_.remove(kConsoleInstalled);
		rebuildSources();
		if(!consoleAnswered_)
			return;
		scanConsoleDrives();
		if(const Source *current = source(place_.sourceId); current && readWithoutConsole_)
			loadPlace();
	});
	ps5_ = app_->installsFromConsole();
	listedFor_ = app_->settings().consoleAddress;
	consoleAnswered_ = consoleUsable();
	connect(app_, &AppController::settingsChanged, this, [this]() {
		const bool other = app_->settings().consoleAddress != listedFor_;
		if(other)
			forgetConsole();
		rebuildSources();
		// What a card of this PC offers (install, mount, make a PS5 package)
		// depends on the console in use: the folder open is read again.
		const bool ps5 = app_->installsFromConsole();
		if(ps5 == ps5_ && !other)
			return;
		ps5_ = ps5;
		const Source *current = source(place_.sourceId);
		if(current && (current->where == QLatin1String("pc") || (other && current->available)))
			loadPlace();
	});
	connect(consoleLibrary_, &LibraryController::itemsChanged, this, [this]() {
		if(const Source *library = source(kConsoleLibrary))
			refreshSourcePreview(*library);
		if(place_.sourceId == kConsoleLibrary)
			loadConsoleLibrary();
	});
	// After a move or a delete on the console, the folder open is read again.
	connect(consoleLibrary_, &LibraryController::busyChanged, this, [this]() {
		const Source *current = source(place_.sourceId);
		if(!consoleLibrary_->busy() && current && current->where == QLatin1String("console")
			&& current->id != kConsoleLibrary)
			loadPlace();
	});
	connect(consoleLibrary_, &LibraryController::finished, this, &ShelfController::notice);

	elsewhere_.setMaxThreadCount(4);
	worker_ = std::thread([this]() { workLoop(); });
	seedLocations();
	checkVolumes();
	rebuildSources();
}

ShelfController::~ShelfController()
{
	placeCancel_->store(true);
	sourcesCancel_->store(true);
	coversCancel_->store(true);
	{
		std::lock_guard<std::mutex> lock(jobsMutex_);
		stopping_ = true;
		urgent_.clear();
		later_.clear();
	}
	jobsWake_.notify_all();
	{
		std::lock_guard<std::mutex> lock(elsewhereMutex_);
		for(FtpClient *const ftp : elsewhereFtp_)
			ftp->stop();
	}
	elsewhere_.waitForDone();
	if(worker_.joinable())
		worker_.join();
	cache_->save();
}

void ShelfController::post(bool urgent, std::function<void()> job)
{
	{
		std::lock_guard<std::mutex> lock(jobsMutex_);
		(urgent ? urgent_ : later_).push_back(std::move(job));
	}
	jobsWake_.notify_one();
}

void ShelfController::workLoop()
{
	for(;;)
	{
		std::function<void()> job;
		{
			std::unique_lock<std::mutex> lock(jobsMutex_);
			jobsWake_.wait(lock, [this]() { return stopping_ || !urgent_.empty() || !later_.empty(); });
			if(stopping_)
				return;
			std::deque<std::function<void()>> &queue = urgent_.empty() ? later_ : urgent_;
			job = std::move(queue.front());
			queue.pop_front();
		}
		job();
	}
}

void ShelfController::onUi(std::function<void()> fn)
{
	QMetaObject::invokeMethod(this, std::move(fn), Qt::QueuedConnection);
}

FtpClient::Config ShelfController::ftpConfig() const
{
	return app_->ftpClientConfigFor(app_->settings().consoleAddress);
}

bool ShelfController::consoleUsable() const
{
	return !app_->settings().consoleAddress.empty() && app_->canUseFtp();
}

library::DiscProbe ShelfController::probe() const
{
	library::DiscProbe probe;
#ifdef ORBISLINK_HAS_FPKG
	probe.cueTracks = [](const std::string &text) { return fpkg::cueFileNames(text); };
	probe.inspect = [](const std::string &name, int64_t size,
						const std::function<bool(uint64_t, uint8_t *, size_t)> &read) {
		const fpkg::DiscInfo disc = fpkg::inspectDisc(name, static_cast<uint64_t>(std::max<int64_t>(size, 0)), read);
		library::DiscId id;
		id.platform = disc.platform;
		id.serial = disc.serial;
		id.titleId = disc.titleId;
		id.title = disc.title;
		return id;
	};
	GamesController *games = games_;
	probe.knownTitle = [games](const std::string &platform, const std::string &titleId) {
		return games->classicTitle(QString::fromStdString(platform), QString::fromStdString(titleId)).toStdString();
	};
#endif
	// What an archive holds, from 7-Zip, when there is one: the package in
	// it and its first bytes. No password is tried (none is known yet).
	const QString sevenZip = ArchiveTool::find();
	if(!sevenZip.isEmpty())
		probe.archive = [sevenZip](const std::string &path) {
			library::DiscProbe::ArchiveLook look;
			const QString archive = QString::fromStdString(path);
			const library::ArchiveListing listing = ArchiveTool::list(sevenZip, archive, QString());
			look.listed = !listing.entries.empty();
			look.locked = listing.needsPassword || (listing.wrongPassword && listing.entries.empty())
				|| library::contentsEncrypted(listing);
			if(listing.entries.empty() && !look.locked)
				look.problem = listing.error;
			int64_t wholeSize = 0;
			const library::ArchiveEntry *package = ArchiveTool::packageIn(listing, &wholeSize);
			if(!package)
				return look;
			look.package = package->path;
			look.packageSize = wholeSize;
			if(!package->encrypted)
			{
				const QByteArray head = ArchiveTool::peek(sevenZip, archive, QString::fromStdString(package->path),
					QString(), std::min<qint64>(package->size, 4 * 1024 * 1024));
				look.head.assign(head.begin(), head.end());
			}
			return look;
		};
	return probe;
}

// ── places ───────────────────────────────────────────────────────────────

void ShelfController::seedLocations()
{
	if(app_->settings().libraryLocationsSeeded)
		return;
	app_->updateSettings([](Settings &s) {
		auto add = [&s](const std::string &id, const QString &path, const std::string &where) {
			if(path.isEmpty())
				return;
			LibraryLocation place;
			place.id = id;
			place.path = where == "pc" ? QDir::toNativeSeparators(path).toStdString() : path.toStdString();
			place.where = where;
			s.libraryLocations.push_back(place);
		};
		add("preset-desktop", QStandardPaths::writableLocation(QStandardPaths::DesktopLocation), "pc");
		add("preset-downloads", QStandardPaths::writableLocation(QStandardPaths::DownloadLocation), "pc");
		add("preset-documents", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation), "pc");
		add("preset-console-pkg", QString::fromStdString(s.ftpUploadDirectory.empty() ? "/data/pkg/" : s.ftpUploadDirectory),
			"console");
		s.libraryLocationsSeeded = true;
	});
}

void ShelfController::rebuildSources()
{
	const Settings &settings = app_->settings();
	const bool consoleSet = !settings.consoleAddress.empty();
	const bool usable = consoleUsable();
	std::vector<Source> sources;
	if(consoleSet)
	{
		Source library;
		library.id = kConsoleLibrary;
		library.name = tr("Console library");
		library.path = QString::fromLatin1(library::kFolderName);
		library.kind = QStringLiteral("console");
		library.where = QStringLiteral("console");
		library.available = usable;
		sources.push_back(library);
		Source installed;
		installed.id = kConsoleInstalled;
		installed.name = tr("Installed on the console");
		installed.path = QStringLiteral("/user/app");
		installed.kind = QStringLiteral("console");
		installed.where = QStringLiteral("console");
		installed.available = usable;
		sources.push_back(installed);
		for(const QString &drive : consoleDrives_)
		{
			Source item;
			const QString name = drive.mid(drive.lastIndexOf(QLatin1Char('/')) + 1);
			item.id = QStringLiteral("console-") + name;
			item.name = name.startsWith(QLatin1String("usb")) ? tr("Console USB (%1)").arg(name)
															   : tr("Console extended storage (%1)").arg(name);
			item.path = drive;
			item.kind = QStringLiteral("console");
			item.where = QStringLiteral("console");
			item.available = usable;
			sources.push_back(item);
		}
	}
	for(const QString &root : pcDrives_)
	{
		bool kept = false;
		for(const LibraryLocation &place : settings.libraryLocations)
			kept = kept || samePathKey(QString::fromStdString(place.path)) == samePathKey(root);
		if(kept)
			continue;
		Source item;
		item.id = QStringLiteral("usb:") + root;
		const QStorageInfo volume(root);
		item.name = QStringLiteral("USB — ") + volumeName(volume);
		item.path = QDir::toNativeSeparators(root);
		item.kind = QStringLiteral("usb");
		item.where = QStringLiteral("pc");
		sources.push_back(item);
	}
	for(const LibraryLocation &place : settings.libraryLocations)
	{
		Source item;
		item.id = QString::fromStdString(place.id);
		item.path = QString::fromStdString(place.path);
		item.where = QString::fromStdString(place.where);
		item.favorite = place.favorite;
		item.inSearch = place.inSearch;
		item.location = true;
		const bool console = item.where == QLatin1String("console");
		if(console && !consoleSet)
			continue;
		item.available = console ? usable : QFileInfo(item.path).isDir();
		if(console)
			item.kind = QStringLiteral("console");
		else if(item.id.startsWith(QLatin1String("preset-")))
			item.kind = QStringLiteral("pc");
		else if(isDriveRoot(item.path))
			item.kind = QStringLiteral("drive");
		else if(pcDrives_.contains(QDir::fromNativeSeparators(QStorageInfo(item.path).rootPath())))
			item.kind = QStringLiteral("usb");
		else
			item.kind = QStringLiteral("custom");
		item.name = QString::fromStdString(place.name);
		if(item.name.isEmpty())
		{
			if(item.id == QLatin1String("preset-desktop"))
				item.name = tr("Desktop");
			else if(item.id == QLatin1String("preset-downloads"))
				item.name = tr("Downloads");
			else if(item.id == QLatin1String("preset-documents"))
				item.name = tr("Documents");
			else if(item.id == QLatin1String("preset-console-pkg"))
				item.name = QStringLiteral("data/pkg");
			else if(isDriveRoot(item.path))
				item.name = tr("This PC — %1").arg(QDir::toNativeSeparators(item.path));
			else
				item.name = lastName(item.path);
		}
		sources.push_back(item);
	}

	// What was there and is no longer.
	const Source *before = source(place_.sourceId);
	const bool wasAvailable = before && before->available;
	const QString beforeName = before ? before->name : QString();
	sources_ = sources;
	emit locationsChanged();
	for(const Source &item : sources_)
		if(item.available && !sourceLooks_.contains(item.id) && active_)
			refreshSourcePreview(item);
	if(!place_.sourceId.isEmpty())
	{
		const Source *now = source(place_.sourceId);
		if(!now || !now->available)
			setGone(true, now ? tr("%1 is not there any more: a drive taken out, or the console gone.").arg(now->name)
				: place_.sourceId.startsWith(QLatin1String("usb:"))
				? tr("%1 was taken out. Plug it in again and it opens here.").arg(beforeName)
				: tr("This place was taken off the library."));
		else if(!wasAvailable && gone_)
			loadPlace();
		emit placeChanged();
	}
	else
		showCards();
}

const ShelfController::Source *ShelfController::source(const QString &id) const
{
	for(const Source &item : sources_)
		if(item.id == id)
			return &item;
	return nullptr;
}

QVariantMap ShelfController::sourceCard(const Source &item) const
{
	const QVariantMap look = sourceLooks_.value(item.id);
	QVariantMap card;
	card[QStringLiteral("card")] = QStringLiteral("source");
	card[QStringLiteral("key")] = QStringLiteral("src:") + item.id;
	card[QStringLiteral("id")] = item.id;
	card[QStringLiteral("title")] = item.name;
	card[QStringLiteral("name")] = item.name;
	card[QStringLiteral("path")] = item.where == QLatin1String("pc") ? QDir::toNativeSeparators(item.path) : item.path;
	card[QStringLiteral("kind")] = item.kind;
	card[QStringLiteral("where")] = item.where;
	card[QStringLiteral("section")] = item.favorite ? QStringLiteral("favorites")
		: item.kind == QLatin1String("drive") ? QStringLiteral("pc") : item.kind;
	card[QStringLiteral("available")] = item.available;
	card[QStringLiteral("favorite")] = item.favorite;
	card[QStringLiteral("inSearch")] = item.inSearch;
	card[QStringLiteral("location")] = item.location;
	card[QStringLiteral("count")] = look.value(QStringLiteral("count"), -1);
	card[QStringLiteral("previews")] = look.value(QStringLiteral("previews"));
	return card;
}

QVariantList ShelfController::locations() const
{
	QVariantList out;
	for(const Source &item : sources_)
	{
		if(!item.location)
			continue;
		QVariantMap entry;
		entry[QStringLiteral("id")] = item.id;
		entry[QStringLiteral("shownName")] = item.name;
		entry[QStringLiteral("path")] = item.where == QLatin1String("pc") ? QDir::toNativeSeparators(item.path) : item.path;
		entry[QStringLiteral("where")] = item.where;
		entry[QStringLiteral("kind")] = item.kind;
		entry[QStringLiteral("favorite")] = item.favorite;
		entry[QStringLiteral("inSearch")] = item.inSearch;
		entry[QStringLiteral("available")] = item.available;
		for(const LibraryLocation &place : app_->settings().libraryLocations)
			if(QString::fromStdString(place.id) == item.id)
				entry[QStringLiteral("name")] = QString::fromStdString(place.name);
		out << entry;
	}
	return out;
}

QVariantList ShelfController::volumes() const
{
	QVariantList out;
	for(const QStorageInfo &volume : QStorageInfo::mountedVolumes())
	{
		if(!usefulVolume(volume))
			continue;
		out << QVariantMap { { QStringLiteral("path"), QDir::toNativeSeparators(volume.rootPath()) },
			{ QStringLiteral("name"), volumeName(volume) },
			{ QStringLiteral("removable"), removableVolume(volume) } };
	}
	return out;
}

void ShelfController::checkVolumes()
{
	QStringList roots;
	for(const QStorageInfo &volume : QStorageInfo::mountedVolumes())
		if(removableVolume(volume))
			roots << QDir::fromNativeSeparators(volume.rootPath());
	roots.sort();
	if(roots == pcDrives_)
		return;
	pcDrives_ = roots;
	rebuildSources();
}

void ShelfController::forgetConsole()
{
	listedFor_ = app_->settings().consoleAddress;
	sourcesCancel_->store(true);
	sourcesCancel_ = std::make_shared<std::atomic<bool>>(false);
	installedCards_.clear();
	installedScanning_ = false;
	consoleDrives_.clear();
	consoleAnswered_ = consoleUsable();
	// This PC's too: their cards say what that console has installed, and a read of theirs was cancelled with the others.
	sourceLooks_.clear();
	searchIndex_.clear();
	const Source *current = source(place_.sourceId);
	const bool its = current && current->where == QLatin1String("console");
	if(its)
	{
		placeCancel_->store(true);
		++placeGeneration_;
		all_.clear();
	}
	if(its || level() == QLatin1String("search"))
		emit placeOpened(); // the other console's: the same key is another thing there
	showCards();
	if(consoleUsable())
		scanConsoleDrives();
}

void ShelfController::scanConsoleDrives()
{
	const FtpClient::Config config = ftpConfig();
	post(false, [this, config]() {
		FtpClient ftp(config);
		std::vector<FtpEntry> mounts;
		QStringList drives;
		if(ftp.list("/mnt", &mounts).ok)
			for(const FtpEntry &mount : mounts)
			{
				static const QRegularExpression drive(QStringLiteral("^(usb[0-7]|ext[01])$"));
				const QString name = QString::fromStdString(mount.name);
				if(!mount.isDirectory || !drive.match(name).hasMatch())
					continue;
				// A drive point with nothing in it has no drive behind it.
				std::vector<FtpEntry> inside;
				if(ftp.list("/mnt/" + mount.name, &inside).ok && !inside.empty())
					drives << QStringLiteral("/mnt/") + name;
			}
		drives.sort();
		onUi([this, drives, config]() {
			if(drives == consoleDrives_ || config.host != listedFor_)
				return;
			consoleDrives_ = drives;
			rebuildSources();
		});
	});
}

void ShelfController::refreshSourcePreview(const Source &item)
{
	if(item.id == kConsoleInstalled)
	{
		if(item.available && active_)
			loadInstalled(false);
		return;
	}
	if(item.id == kConsoleLibrary)
	{
		if(!consoleLibrary_->scanned() && !consoleLibrary_->scanning() && consoleUsable() && active_)
			consoleLibrary_->refresh();
		QVariantList previews;
		const QVariantList items = consoleLibrary_->items();
		for(const QVariant &entry : items)
		{
			const QVariantMap thing = entry.toMap();
			QString picture = thing.value(QStringLiteral("icon")).toString();
			if(picture.isEmpty())
				picture = fileUrl(cache_->pictureFor(thing.value(QStringLiteral("titleId")).toString().toStdString()));
			if(picture.isEmpty() || previews.size() >= 4)
				continue;
			previews << QVariantMap { { QStringLiteral("picture"), picture },
				{ QStringLiteral("title"), thing.value(QStringLiteral("title")) } };
		}
		// Not read, nor being read: it is when the console answers (rebuildSources).
		if(consoleLibrary_->scanned() || consoleLibrary_->scanning())
			sourceLooks_[item.id] = QVariantMap { { QStringLiteral("count"),
				consoleLibrary_->scanned() ? items.size() : -1 }, { QStringLiteral("previews"), previews } };
		else
			sourceLooks_.remove(item.id);
		if(place_.sourceId.isEmpty())
			showCards();
		return;
	}
	if(!item.available)
		return;
	const Source copy = item;
	const FtpClient::Config config = ftpConfig();
	const library::DiscProbe discProbe = probe();
	const std::string place = copy.where == QLatin1String("console")
		? "console:" + app_->settings().consoleAddress : std::string("pc");
	const bool ps5 = app_->installsFromConsole();
	std::shared_ptr<std::atomic<bool>> cancel = sourcesCancel_;
	post(false, [this, copy, config, discProbe, place, ps5, cancel]() {
		std::unique_ptr<FtpClient> ftp;
		std::unique_ptr<library::FileSource> files;
		if(copy.where == QLatin1String("console"))
		{
			ftp = std::make_unique<FtpClient>(config);
			files = std::make_unique<library::FtpSource>(*ftp);
		}
		else
			files = std::make_unique<library::LocalSource>();
		std::vector<library::ShelfEntry> entries;
		if(!files->list(copy.path.toStdString(), &entries, nullptr))
		{
			onUi([this, copy, cancel]() {
				if(cancel->load())
					return;
				sourceLooks_[copy.id] = QVariantMap { { QStringLiteral("count"), 0 } };
				if(place_.sourceId.isEmpty())
					showCards();
			});
			return;
		}
		std::map<std::string, std::vector<std::string>> tracksOf;
		const std::set<std::string> tracks = library::cueTracks(*files, entries, discProbe, &tracksOf);
		const library::FolderIndex folder(entries);
		auto look = [](const ShelfItem &thing) {
			return QVariantMap { { QStringLiteral("picture"), fileUrl(thing.pictureFile) },
				{ QStringLiteral("title"), QString::fromStdString(thing.title) },
				{ QStringLiteral("placeholder"), placeholderFor(QString::fromLatin1(library::kindName(thing.kind)),
					QString::fromStdString(thing.platform), thing.appFolder) } };
		};
		auto isGame = [](const ShelfItem &thing) {
			return !thing.pictureFile.empty() || (thing.group == "games" && !thing.titleId.empty());
		};
		QVariantList cards;
		QVariantList previews;
		const library::ShelfEntry *firstFolder = nullptr;
		ShelfItem folderTile;
		int count = 0;
		for(const library::ShelfEntry &entry : entries)
		{
			if(cancel->load())
				return;
			if(!library::shownOnShelf(entry) || (!entry.directory && tracks.count(toLower(entry.name)))
				|| library::isLaterPkgPart(entry, folder) || library::isLaterArchiveVolume(entry, folder))
				continue;
			++count;
			ShelfItem thing = library::quickItem(entry);
			const std::string key = library::ShelfCache::keyOf(place, thing);
			// What was not read before is read now, but only so much of it:
			// the rest waits until the place is opened.
			if(!cache_->find(key, &thing) && count <= 48)
			{
				thing = library::identify(*files, entry, folder, discProbe, tracksOf[entry.name]);
				findCover(&thing, cancel.get());
				cache_->store(key, &thing);
			}
			else if(thing.pictureFile.empty())
				findCover(&thing, nullptr);
			cards << cardFor(thing, copy, QSet<QString>(), ps5);
			if(thing.directory && !thing.appFolder)
			{
				if(!firstFolder)
				{
					firstFolder = &entry;
					folderTile = thing;
				}
			}
			else if(isGame(thing) && previews.size() < 3)
				previews << look(thing);
		}
		// Its folders show as a tile of their own, the last of the three; too
		// few games at the top (a drive with its games in folders) and the
		// folders' own games fill in, as on the console's folders.
		const int room = firstFolder ? 2 : 3;
		while(previews.size() > room)
			previews.removeLast();
		for(const library::ShelfEntry &entry : entries)
		{
			if(previews.size() >= room || cancel->load())
				break;
			if(!entry.directory || !library::shownOnShelf(entry))
				continue;
			const std::string key = "preview|" + place + "|" + entry.path + "|" + std::to_string(entry.modified);
			library::FolderPreview preview;
			if(!cache_->findPreview(key, &preview))
			{
				preview = library::previewFolder(*files, entry.path, discProbe, 3, 12, cancel.get());
				if(cancel->load())
					return;
				for(ShelfItem &picture : preview.pictures)
					findCover(&picture, cancel.get());
				cache_->storePreview(key, &preview);
			}
			for(ShelfItem &picture : preview.pictures)
			{
				findCover(&picture, nullptr);
				if(previews.size() < room && !(picture.directory && !picture.appFolder) && isGame(picture))
					previews << look(picture);
			}
		}
		if(firstFolder)
			previews << look(folderTile);

		// For the search: what is in the folders below, by name (and in full
		// where it was read before) — two levels down, one on the console,
		// none under a whole drive, and only so much of it.
		const int depth = copy.kind == QLatin1String("drive") ? 0 : copy.where == QLatin1String("console") ? 1 : 2;
		std::deque<std::pair<std::string, int>> below;
		for(const library::ShelfEntry &entry : entries)
			if(entry.directory && library::shownOnShelf(entry) && depth > 0)
				below.emplace_back(entry.path, 1);
		int budget = 1500;
		while(!below.empty() && budget > 0 && !cancel->load())
		{
			const auto [dir, level] = below.front();
			below.pop_front();
			std::vector<library::ShelfEntry> inside;
			if(!files->list(dir, &inside, nullptr))
				continue;
			for(const library::ShelfEntry &entry : inside)
			{
				if(!library::shownOnShelf(entry) || --budget <= 0)
					continue;
				ShelfItem thing = library::quickItem(entry);
				cache_->find(library::ShelfCache::keyOf(place, thing), &thing);
				findCover(&thing, nullptr);
				cards << cardFor(thing, copy, QSet<QString>(), ps5);
				if(entry.directory && level < depth)
					below.emplace_back(entry.path, level + 1);
			}
		}
		cache_->save();
		onUi([this, copy, cards, previews, count, cancel]() {
			if(cancel->load())
				return;
			sourceLooks_[copy.id] = QVariantMap { { QStringLiteral("count"), count },
				{ QStringLiteral("previews"), previews } };
			searchIndex_[copy.id] = cards;
			if(place_.sourceId.isEmpty())
				showCards();
		});
	});
}

// ── reading a folder ─────────────────────────────────────────────────────

QSet<QString> ShelfController::installedOnConsole(FtpClient *ftp)
{
	{
		std::lock_guard<std::mutex> lock(consoleMutex_);
		if(installedOn_ == ftp->config().host && installedAge_.isValid() && installedAge_.elapsed() < 60000)
			return installed_;
	}
	QSet<QString> ids;
	std::vector<FtpEntry> apps;
	if(ftp->list("/user/app", &apps).ok)
		for(const FtpEntry &app : apps)
			ids.insert(QString::fromStdString(app.name).toUpper());
	std::lock_guard<std::mutex> lock(consoleMutex_);
	installed_ = ids;
	installedOn_ = ftp->config().host;
	installedAge_.start();
	return ids;
}

// What the collection gave for a serial, also when the shelf shows another picture for it.
const std::string kFromCollection = "collection ";

bool ShelfController::findCover(ShelfItem *item, const std::atomic<bool> *cancel)
{
	if(!item->pictureFile.empty() || !item->picture.empty())
		return true;
	// 1. One the app already has for this game.
	for(const std::string &id : { item->titleId, item->serial })
	{
		const std::string file = cache_->pictureFor(id);
		if(!file.empty())
		{
			item->pictureFile = file;
			item->pictureFrom = "app";
			return true;
		}
	}
	// 4. The cover collection, by the disc's serial (the same one the
	// converter takes a PS2 game's cover from).
	return !cancel || download(item, cancel);
}

bool ShelfController::download(ShelfItem *item, const std::atomic<bool> *cancel)
{
	if(item->serial.empty() || (item->platform != "ps1" && item->platform != "ps2"))
		return true;
	const QString serial = QString::fromStdString(item->serial);
	{
		std::lock_guard<std::mutex> lock(consoleMutex_);
		if(noCover_.contains(serial))
			return true;
	}
	// The documentation screenshots fetch no cover art (covers carry logos).
	if(qEnvironmentVariableIsSet("ORBISLINK_NO_COVER_DOWNLOADS"))
		return true;
	HttpClient http(15000);
	HttpClient::FetchOptions options;
	options.headers = { "User-Agent: OrbisLink" };
	options.cancel = cancel;
	const QString url = QString::fromLatin1(item->platform == "ps2" ? GamesController::kPs2CoverUrl : kPs1Covers).arg(serial);
	const HttpResponse reply = http.fetch(url.toStdString(), options);
	const std::string &body = reply.body;
	const bool picture = body.size() > 4
		&& ((static_cast<uint8_t>(body[0]) == 0xFF && static_cast<uint8_t>(body[1]) == 0xD8)
			|| (static_cast<uint8_t>(body[0]) == 0x89 && body[1] == 'P'));
	if(!reply.transportOk || reply.status != 200 || !picture)
	{
		if(reply.transportOk && !(cancel && cancel->load()))
		{
			std::lock_guard<std::mutex> lock(consoleMutex_);
			noCover_.insert(serial);
		}
		return reply.transportOk;
	}
	const std::string file = cache_->keep(std::vector<uint8_t>(body.begin(), body.end()),
		static_cast<uint8_t>(body[0]) == 0x89 ? ".png" : ".jpg");
	if(file.empty())
		return true;
	for(const std::string &id : { item->serial, item->titleId })
		if(cache_->pictureFor(id).empty())
			cache_->remember(id, file);
	cache_->remember(kFromCollection + item->serial, file);
	item->pictureFile = file;
	item->pictureFrom = "collection";
	return true;
}

bool ShelfController::coverFile(const std::string &platform, const std::string &titleId, const std::atomic<bool> *cancel,
	std::string *file)
{
	ShelfItem item;
	item.platform = platform;
	item.titleId = titleId;
	if((platform == "ps1" || platform == "ps2") && titleId.size() > 4)
		item.serial = titleId.substr(0, 4) + "-" + titleId.substr(4); // as the collection names it
	// Only what the app keeps: one known where it is, beside a game, may be in a folder that phones were not given.
	for(const std::string &id : { item.titleId, item.serial, kFromCollection + item.serial })
		if(const std::string known = cache_->pictureFor(id); cache_->keeps(known))
		{
			*file = known;
			return true;
		}
	if(!cancel)
		return true;
	const bool asked = download(&item, cancel);
	*file = item.pictureFile;
	if(!file->empty())
		cache_->save();
	return asked;
}

QVariantMap ShelfController::cardFor(const ShelfItem &item, const Source &from, const QSet<QString> &installed,
	bool ps5) const
{
	const bool console = from.where == QLatin1String("console");
	const QString kind = QString::fromLatin1(library::kindName(item.kind));
	const QString group = QString::fromStdString(item.group);
	const QString platform = QString::fromStdString(item.platform);
	const QString titleId = QString::fromStdString(item.titleId);
	const bool plainFolder = item.directory && !item.appFolder;
	QVariantMap card;
	card[QStringLiteral("card")] = plainFolder ? QStringLiteral("folder") : QStringLiteral("title");
	card[QStringLiteral("key")] = QString::fromStdString(item.path);
	card[QStringLiteral("path")] = QString::fromStdString(item.path);
	card[QStringLiteral("name")] = QString::fromStdString(item.name);
	card[QStringLiteral("title")] = QString::fromStdString(item.title);
	card[QStringLiteral("ext")] = QString::fromStdString(item.ext);
	card[QStringLiteral("kind")] = kind;
	card[QStringLiteral("group")] = group;
	card[QStringLiteral("section")] = group;
	card[QStringLiteral("app")] = item.appFolder;
	card[QStringLiteral("picture")] = fileUrl(item.pictureFile);
	card[QStringLiteral("pictureFrom")] = QString::fromStdString(item.pictureFrom);
	card[QStringLiteral("placeholder")] = placeholderFor(kind, platform, item.appFolder);
	card[QStringLiteral("platform")] = platform;
	card[QStringLiteral("titleId")] = titleId;
	card[QStringLiteral("serial")] = QString::fromStdString(item.serial);
	card[QStringLiteral("version")] = QString::fromStdString(item.version);
	card[QStringLiteral("category")] = QString::fromStdString(item.category);
	card[QStringLiteral("label")] = QString::fromStdString(library::contentLabel(item.contentId));
	card[QStringLiteral("size")] = static_cast<double>(item.size);
	card[QStringLiteral("sizeText")] = item.directory ? QString() : QString::fromStdString(humanBytes(item.size));
	card[QStringLiteral("modified")] = static_cast<double>(item.modified);
	card[QStringLiteral("dateText")] = item.modified > 0
		? QLocale().toString(QDateTime::fromSecsSinceEpoch(item.modified), QLocale::ShortFormat) : QString();
	card[QStringLiteral("installed")] = group == QLatin1String("games") && !titleId.isEmpty()
		&& installed.contains(titleId.toUpper());
	card[QStringLiteral("readable")] = item.readable;
	card[QStringLiteral("official")] = item.official;
	card[QStringLiteral("firmware")] = QString::fromStdString(firmwareText(static_cast<uint16_t>(item.requiredFirmware)));
	card[QStringLiteral("firmwareValue")] = item.requiredFirmware;
	card[QStringLiteral("sourceId")] = from.id;
	card[QStringLiteral("sourceName")] = from.name;
	card[QStringLiteral("where")] = from.where;
	card[QStringLiteral("track")] = QString::fromStdString(item.trackPath);
	card[QStringLiteral("count")] = -1;
	// The first part of a split package: the parts and the whole size.
	card[QStringLiteral("parts")] = item.parts;
	card[QStringLiteral("partsProblem")] = item.partsProblem.empty() ? QString() : translateMessage(item.partsProblem);
	if(item.parts > 0 && item.partsSize > 0)
		card[QStringLiteral("sizeText")] = QString::fromStdString(humanBytes(item.partsSize));
	// An archive: its volumes, the one missing, its password, its package.
	card[QStringLiteral("volumes")] = item.volumes;
	card[QStringLiteral("volumeMissing")] = QString::fromStdString(item.volumeMissing);
	card[QStringLiteral("archiveLocked")] = item.archiveLocked;
	card[QStringLiteral("archivePackage")] = QString::fromStdString(item.archivePackage);

	QStringList actions;
	QString note;
	const bool canConvert =
#ifdef ORBISLINK_HAS_FPKG
		true;
#else
		false;
#endif
	if(plainFolder)
		actions << QStringLiteral("open");
	else if(console)
	{
		switch(item.kind)
		{
			case Kind::Package:
				if(!item.readable)
					note = tr("Not a package this can read.");
				else if(ps5)
					actions << QStringLiteral("install");
				else
					note = tr("On a PS4 a package on the console installs from Debug Settings → Package Installer.");
				break;
			case Kind::Disc:
				if(item.readable && canConvert && !platform.isEmpty())
					actions << QStringLiteral("convert") << QStringLiteral("convertOnly");
				else
					note = tr("Not a PS1/PS2 disc this can read.");
				break;
			case Kind::Image:
			case Kind::Folder:
				if(ps5)
					actions << QStringLiteral("mount");
				else if(platform == QLatin1String("ps4"))
					note = tr("A PS4 app or game folder, not a package: a PS4 installs it once it is made into a .pkg.");
				else
					note = tr("A PS5 game: for a PS5 with ShadowMountPlus.");
				break;
			case Kind::Payload:
				actions << QStringLiteral("run");
				break;
			case Kind::Archive:
				note = tr("An archive: unpack it on the PC first; the console does not open them.");
				break;
			case Kind::Other:
				break;
		}
		if(!item.directory)
			actions << QStringLiteral("delete");
	}
	else
	{
		switch(item.kind)
		{
			case Kind::Package:
				if(!item.readable)
					note = tr("Not a package this can read.");
				else if(item.parts > 0)
				{
					// Only the first part of a package: installing it alone
					// fails on the console, so it is joined with the rest first.
					if(item.partsProblem.empty() && canConvert)
					{
						if(platform != QLatin1String("ps5") || ps5)
							actions << QStringLiteral("joinParts");
						actions << QStringLiteral("joinPartsOnly");
						note = platform == QLatin1String("ps5")
							? tr("A PS5 package split into %n part(s): joined into one package on this PC by Packwright "
								 "first (which checks its digests), then installed.", "", item.parts)
							: tr("A package split into %n part(s): joined into one package on this PC first, then "
								 "installed.", "", item.parts);
					}
					else
						note = tr("A package split into parts that cannot be joined yet: %1")
							.arg(translateMessage(item.partsProblem));
				}
				else if(platform == QLatin1String("ps5") && !ps5)
				{
					// A PS4 cannot install a PS5 package; it can hold a copy
					// (the package's warning says why).
					actions << QStringLiteral("send");
				}
				else
					actions << QStringLiteral("install") << QStringLiteral("send");
				break;
			case Kind::Disc:
				if(item.readable && canConvert && !platform.isEmpty())
					actions << QStringLiteral("convert") << QStringLiteral("convertOnly");
				else if(!item.readable)
					note = tr("Not a PS1/PS2 disc this can read.");
				actions << QStringLiteral("sendFile");
				break;
			case Kind::Image:
			case Kind::Folder:
				if(item.appFolder && platform == QLatin1String("ps4") && canConvert)
				{
					// Made into a package here, as its .gp4 says when it has one.
					actions << QStringLiteral("pack") << QStringLiteral("packOnly");
					note = tr("A PS4 app or game folder, not yet a package: it is made into one here (as the .gp4 in "
							  "it says, when it has one), then installed.");
				}
				else if(platform == QLatin1String("ps4"))
					note = tr("A PS4 app or game folder, not a package: it installs once it is made into a .pkg (a .gp4 "
							  "beside it is the recipe for that, from the tool that made it).");
				else if(platform == QLatin1String("ps5") && (item.kind == Kind::Image || item.appFolder)
					&& (canConvert || (item.kind == Kind::Image && ps5)))
				{
					// An image goes as it is: one file that ShadowMountPlus
					// mounts. A folder is made into one by Packwright first, or
					// into a PS5 fake package the console installs. What goes to
					// the console only with a PS5 in use; the rest is made here.
					const bool image = item.kind == Kind::Image;
					if(image && ps5)
						actions << QStringLiteral("sendImage");
					if(canConvert)
					{
						if(!image && ps5)
							actions << QStringLiteral("imagePs5");
						if(ps5)
							actions << QStringLiteral("packPs5");
						if(!image)
							actions << QStringLiteral("imagePs5Only");
						actions << QStringLiteral("packPs5Only");
					}
					note = image
						? tr("A PS5 game image: copied to /data/homebrew on the PS5, where ShadowMountPlus mounts it and "
							 "puts it on the home screen — or made into a PS5 fake package here (by Packwright) and "
							 "installed.")
						: tr("A PS5 game: made here (by Packwright) into one image that ShadowMountPlus mounts — much "
							 "faster to send than the folder's files — or into a PS5 fake package the console "
							 "installs.");
				}
				else
					note = tr("A PS5 game: copy it to /data/homebrew on the PS5 (Files tab), where ShadowMountPlus finds it.");
				break;
			case Kind::Payload:
				actions << QStringLiteral("runPayload");
				break;
			case Kind::Archive:
			{
				// Extracted here by 7-Zip (and its parts joined), then installed.
				const bool sevenZip = !games_->sevenZip().isEmpty();
				const int volumes = std::max(1, item.volumes);
				if(!item.volumeMissing.empty())
					note = tr("An archive in %n volume(s), one of them missing (still downloading?): %1", "", volumes)
						.arg(QString::fromStdString(item.volumeMissing));
				else if(!sevenZip)
					note = tr("An archive: 7-Zip, which comes with OrbisLink, extracts it, and it is missing here. "
							  "Install OrbisLink again, or 7-Zip from 7-zip.org (free).");
				else if(!canConvert)
					note = tr("An archive: unpack it on the PC first; the console does not open them.");
				else if(!item.archivePackage.empty() || item.archiveLocked || item.archiveProblem.empty())
				{
					if((!item.archivePackage.empty() || item.archiveLocked) && (platform != QLatin1String("ps5") || ps5))
						actions << QStringLiteral("extract");
					actions << QStringLiteral("extractOnly");
					note = item.archiveLocked
						? tr("An archive with a password (%n volume(s)): extracted here by 7-Zip once you give it, "
							 "then installed.", "", volumes)
						: item.archivePackage.empty()
						? tr("An archive (%n volume(s)) with no package seen in it: extracted here by 7-Zip.", "",
							volumes)
						: tr("An archive (%n volume(s)) holding %1: extracted here by 7-Zip (its parts joined, when "
							 "it is in parts), then installed.", "", volumes)
							  .arg(QFileInfo(QString::fromStdString(item.archivePackage)).fileName());
				}
				else
					note = tr("An archive 7-Zip cannot open yet: %1").arg(translateMessage(item.archiveProblem));
				break;
			}
			case Kind::Other:
				break;
		}
		actions << QStringLiteral("reveal");
	}
	card[QStringLiteral("actions")] = actions;
	card[QStringLiteral("note")] = note;
	return card;
}

void ShelfController::openPlace(const QString &sourceId, const QString &path)
{
	const Source *item = source(sourceId);
	if(!item)
		return;
	if(!item->available)
	{
		emit notice(item->where == QLatin1String("console")
				? tr("%1 is on the console, whose FTP is not answering.").arg(item->name)
				: tr("%1 is not there now.").arg(item->name), true);
		return;
	}
	place_.sourceId = sourceId;
	place_.root = item->path;
	place_.path = path.isEmpty() ? item->path : path;
	// "New on this PC" is about the installed titles: elsewhere it would show nothing.
	if(filter_ == QLatin1String("pending") && sourceId != kConsoleInstalled)
	{
		filter_ = QStringLiteral("all");
		emit viewChanged();
	}
	all_.clear();
	if(!query_.isEmpty())
		query_.clear();
	emit placeOpened(); // before the page is laid out for it, which looks for the card left
	emit placeChanged();
	watchPlace();
	loadPlace();
}

void ShelfController::watchPlace()
{
	const QStringList watched = watcher_.directories();
	if(!watched.isEmpty())
		watcher_.removePaths(watched);
	QStringList wanted;
	const Source *current = source(place_.sourceId);
	if(current && current->where == QLatin1String("pc") && QFileInfo(place_.path).isDir())
		wanted << place_.path;
	for(const Source &item : sources_)
		if(item.where == QLatin1String("pc") && item.available && QFileInfo(item.path).isDir())
			wanted << item.path;
	wanted.removeDuplicates();
	if(!wanted.isEmpty())
		watcher_.addPaths(wanted);
}

void ShelfController::setGone(bool gone, const QString &message)
{
	if(gone == gone_ && message == message_)
		return;
	gone_ = gone;
	message_ = message;
	if(gone)
	{
		all_.clear();
		showCards();
		setLoading(false);
	}
	emit stateChanged();
}

void ShelfController::setLoading(bool loading)
{
	if(loading_ == loading)
		return;
	loading_ = loading;
	emit stateChanged();
	// Done: what moved while it filled in takes its place.
	if(!loading)
		showCards();
}

void ShelfController::loadPlace()
{
	const Source *item = source(place_.sourceId);
	if(!item)
	{
		home();
		return;
	}
	placeCancel_->store(true);
	placeCancel_ = std::make_shared<std::atomic<bool>>(false);
	const uint64_t generation = ++placeGeneration_;
	readWithoutConsole_ = item->where == QLatin1String("pc") && !consoleUsable();
	gone_ = false;
	message_.clear();
	emit stateChanged();
	if(item->id == kConsoleLibrary)
	{
		loadConsoleLibrary();
		return;
	}
	if(item->id == kConsoleInstalled)
	{
		loadInstalled(true);
		return;
	}
	if(!item->available)
	{
		setGone(true, tr("%1 is not there any more: a drive taken out, or the console gone.").arg(item->name));
		return;
	}
	setLoading(true);
	const Source copy = *item;
	const std::string path = place_.path.toStdString();
	const FtpClient::Config config = ftpConfig();
	const bool usable = consoleUsable();
	const bool ps5 = app_->installsFromConsole();
	const library::DiscProbe discProbe = probe();
	const std::string place = copy.where == QLatin1String("console")
		? "console:" + app_->settings().consoleAddress : std::string("pc");
	std::shared_ptr<std::atomic<bool>> cancel = placeCancel_;
	post(true, [this, copy, path, config, usable, ps5, discProbe, place, cancel, generation]() {
		auto current = [this, generation]() { return generation == placeGeneration_.load(); };
		std::unique_ptr<FtpClient> ftp;
		std::unique_ptr<library::FileSource> files;
		if(copy.where == QLatin1String("console"))
		{
			ftp = std::make_unique<FtpClient>(config);
			files = std::make_unique<library::FtpSource>(*ftp);
		}
		else
			files = std::make_unique<library::LocalSource>();
		std::vector<library::ShelfEntry> entries;
		std::string error;
		if(!files->list(path, &entries, &error))
		{
			const QString why = translateMessage(error);
			onUi([this, why, current]() {
				if(!current())
					return;
				all_.clear();
				message_ = tr("This folder cannot be read: %1").arg(why);
				showCards();
				setLoading(false);
				emit stateChanged();
			});
			return;
		}
		std::map<std::string, std::vector<std::string>> tracksOf;
		const std::set<std::string> tracks = library::cueTracks(*files, entries, discProbe, &tracksOf);
		const library::FolderIndex folder(entries);
		std::vector<const library::ShelfEntry *> shown;
		for(const library::ShelfEntry &entry : entries)
			if(library::shownOnShelf(entry) && !(!entry.directory && tracks.count(toLower(entry.name)))
				&& !library::isLaterPkgPart(entry, folder) && !library::isLaterArchiveVolume(entry, folder))
				shown.push_back(&entry);

		// What it is from its name (or from what was found before), at once.
		std::vector<ShelfItem> items;
		std::vector<bool> known;
		QVariantList quick;
		auto leadsKey = [&place](const ShelfItem &thing) {
			return "leads|" + place + "|" + thing.path + "|" + std::to_string(thing.modified);
		};
		for(const library::ShelfEntry *entry : shown)
		{
			ShelfItem thing = library::quickItem(*entry);
			const bool found = cache_->find(library::ShelfCache::keyOf(place, thing), &thing);
			known.push_back(found);
			QVariantMap card = cardFor(thing, copy, QSet<QString>(), ps5);
			bool leads = false;
			if(thing.directory && cache_->findLeadsToGames(leadsKey(thing), &leads))
				card[QStringLiteral("hasGames")] = leads;
			quick << card;
			items.push_back(std::move(thing));
		}
		onUi([this, quick, current]() {
			if(!current())
				return;
			all_ = quick;
			showCards();
		});

		// Then the rest, a few at a time as it is read.
		QSet<QString> installed;
		if(usable)
		{
			if(ftp)
				installed = installedOnConsole(ftp.get());
			else
			{
				FtpClient other(config);
				installed = installedOnConsole(&other);
			}
		}
		QVariantList batch;
		QElapsedTimer flushed;
		flushed.start();
		auto flush = [&]() {
			if(batch.isEmpty())
				return;
			onUi([this, batch, current]() {
				if(current())
					updateCards(batch);
			});
			batch.clear();
			flushed.restart();
		};
		for(size_t i = 0; i < shown.size(); ++i)
		{
			if(cancel->load())
				return;
			ShelfItem &thing = items[i];
			if(!known[i])
			{
				thing = library::identify(*files, *shown[i], folder, discProbe, tracksOf[shown[i]->name]);
				findCover(&thing, cancel.get());
				cache_->store(library::ShelfCache::keyOf(place, thing), &thing);
			}
			else if(thing.pictureFile.empty() && thing.group == "games")
			{
				findCover(&thing, cancel.get());
				if(!thing.pictureFile.empty())
					cache_->store(library::ShelfCache::keyOf(place, thing), &thing);
			}
			// A split package kept from before: its parts may have changed.
			if(known[i] && thing.parts > 0)
				library::checkPkgParts(&thing);
			// So may an archive's volumes (one downloaded since).
			if(known[i] && thing.volumes > 0)
				library::checkArchiveVolumes(&thing);
			batch << cardFor(thing, copy, installed, ps5);
			if(flushed.elapsed() > 200)
				flush();
		}
		flush();

		// Each folder's look: a few covers of what is in it.
		for(size_t i = 0; i < shown.size(); ++i)
		{
			if(cancel->load())
				return;
			const ShelfItem &thing = items[i];
			if(!thing.directory || thing.appFolder)
				continue;
			const std::string key = "preview|" + place + "|" + thing.path + "|" + std::to_string(thing.modified);
			library::FolderPreview preview;
			if(!cache_->findPreview(key, &preview))
			{
				preview = library::previewFolder(*files, thing.path, discProbe, 3, 12, cancel.get());
				if(cancel->load())
					return;
				for(ShelfItem &picture : preview.pictures)
					findCover(&picture, cancel.get());
				cache_->storePreview(key, &preview);
			}
			// Covers found since (a disc's, from the collection) take their place.
			for(ShelfItem &picture : preview.pictures)
				findCover(&picture, nullptr);
			QVariantMap card = cardFor(thing, copy, installed, ps5);
			QVariantList previews;
			for(const ShelfItem &picture : preview.pictures)
				previews << QVariantMap { { QStringLiteral("picture"), fileUrl(picture.pictureFile) },
					{ QStringLiteral("title"), QString::fromStdString(picture.title) },
					{ QStringLiteral("placeholder"), placeholderFor(QString::fromLatin1(library::kindName(picture.kind)),
						QString::fromStdString(picture.platform), picture.appFolder) } };
			card[QStringLiteral("previews")] = previews;
			card[QStringLiteral("count")] = preview.count;
			// Whether it leads to games: a game among its first things says
			// so at once; else it is looked for below, a few levels down. A
			// "no" is looked for again each time: a game put deeper down
			// leaves the folder's own date as it was.
			bool leads = false;
			for(const ShelfItem &picture : preview.pictures)
				leads = leads || (!picture.directory && picture.group == "games");
			if(!leads && !(cache_->findLeadsToGames(leadsKey(thing), &leads) && leads))
			{
				leads = library::folderHasGames(*files, thing.path, 3, 120, cancel.get());
				if(cancel->load())
					return;
				cache_->storeLeadsToGames(leadsKey(thing), leads);
			}
			card[QStringLiteral("hasGames")] = leads;
			batch << card;
			if(flushed.elapsed() > 200)
				flush();
		}
		flush();
		cache_->save();
		onUi([this, current, copy]() {
			if(!current())
				return;
			// What was seen here can be found from the library's search.
			QVariantList &seen = searchIndex_[copy.id];
			QSet<QString> keys;
			for(const QVariant &card : seen)
				keys.insert(card.toMap().value(QStringLiteral("key")).toString());
			for(const QVariant &card : all_)
				if(!keys.contains(card.toMap().value(QStringLiteral("key")).toString()) && seen.size() < 5000)
					seen << card;
			setLoading(false);
		});
	});
}

void ShelfController::loadConsoleLibrary()
{
	if(!consoleUsable())
	{
		setGone(true, tr("The console's FTP is not answering: the library is read over it."));
		return;
	}
	if(!consoleLibrary_->scanned() && !consoleLibrary_->scanning())
		consoleLibrary_->refresh();
	const Source *library = source(kConsoleLibrary);
	if(!library)
		return;
	const bool ps5 = app_->installsFromConsole();
	QVariantList cards;
	std::vector<ShelfItem> discs;
	for(const QVariant &entry : consoleLibrary_->items())
	{
		const QVariantMap thing = entry.toMap();
		ShelfItem item;
		item.path = thing.value(QStringLiteral("path")).toString().toStdString();
		item.name = thing.value(QStringLiteral("name")).toString().toStdString();
		item.directory = thing.value(QStringLiteral("folder")).toBool();
		item.kind = library::kindOf(item.name, item.directory, static_cast<int64_t>(thing.value(QStringLiteral("size")).toDouble()));
		item.appFolder = item.directory;
		item.size = static_cast<int64_t>(thing.value(QStringLiteral("size")).toDouble());
		item.ext = item.directory ? std::string() : fileExtensionLower(item.name);
		item.title = thing.value(QStringLiteral("title")).toString().toStdString();
		item.titleId = thing.value(QStringLiteral("titleId")).toString().toStdString();
		item.version = thing.value(QStringLiteral("version")).toString().toStdString();
		item.platform = thing.value(QStringLiteral("platform")).toString().toStdString();
		item.serial = thing.value(QStringLiteral("serial")).toString().toStdString();
		item.category = thing.value(QStringLiteral("category")).toString().toStdString();
		item.group = thing.value(QStringLiteral("group")).toString().toStdString();
		item.readable = thing.value(QStringLiteral("note")).toString().isEmpty()
			|| !thing.value(QStringLiteral("action")).toString().isEmpty();
		findCover(&item, nullptr);
		QVariantMap card = cardFor(item, *library, QSet<QString>(), ps5);
		const QString icon = thing.value(QStringLiteral("icon")).toString();
		if(!icon.isEmpty())
			card[QStringLiteral("picture")] = icon;
		card[QStringLiteral("installed")] = thing.value(QStringLiteral("installed"));
		if(!thing.value(QStringLiteral("note")).toString().isEmpty())
			card[QStringLiteral("note")] = thing.value(QStringLiteral("note"));
		cards << card;
		if(icon.isEmpty() && item.pictureFile.empty() && !item.serial.empty())
			discs.push_back(item);
	}
	all_ = cards;
	searchIndex_[kConsoleLibrary] = cards;
	setLoading(consoleLibrary_->scanning()); // first: what is missing from the cards may still come
	showCards();
	// The discs' covers come from the collection, as they arrive.
	if(discs.empty())
		return;
	const Source copy = *library;
	const uint64_t generation = placeGeneration_.load();
	std::shared_ptr<std::atomic<bool>> cancel = placeCancel_;
	post(true, [this, discs, copy, ps5, cancel, generation]() {
		QVariantList found;
		for(ShelfItem item : discs)
		{
			if(cancel->load())
				return;
			findCover(&item, cancel.get());
			if(item.pictureFile.empty())
				continue;
			QVariantMap card;
			card[QStringLiteral("key")] = QString::fromStdString(item.path);
			card[QStringLiteral("picture")] = fileUrl(item.pictureFile);
			found << card;
		}
		cache_->save();
		onUi([this, found, generation]() {
			if(generation != placeGeneration_.load())
				return;
			QVariantList merged;
			for(const QVariant &entry : found)
			{
				const QVariantMap patch = entry.toMap();
				for(const QVariant &card : all_)
					if(card.toMap().value(QStringLiteral("key")) == patch.value(QStringLiteral("key")))
					{
						QVariantMap full = card.toMap();
						full[QStringLiteral("picture")] = patch.value(QStringLiteral("picture"));
						merged << full;
					}
			}
			updateCards(merged);
		});
	});
}

// ── what is shown ────────────────────────────────────────────────────────

namespace {

// "game", "update", "addon" or "disc"; empty for what stands by itself, or does not say.
QString installKind(const QVariantMap &card)
{
	const QString kind = card.value(QStringLiteral("kind")).toString(), category = card.value(QStringLiteral("category")).toString();
	if(kind == QLatin1String("disc"))
		return kind;
	if(category == QLatin1String("gp") || category == QLatin1String("gpd"))
		return QStringLiteral("update");
	if(category == QLatin1String("ac"))
		return QStringLiteral("addon");
	return category == QLatin1String("gd") || (kind == QLatin1String("folder") && card.value(QStringLiteral("app")).toBool())
		? QStringLiteral("game") : QString();
}

library::InstallPackage packageOf(const QVariantMap &card)
{
	const auto text = [&card](const char *key) { return card.value(QLatin1String(key)).toString().toStdString(); };
	library::InstallPackage package;
	package.kind = installKind(card).toStdString();
	package.titleId = text("titleId");
	package.title = text("title");
	package.version = text("version");
	package.label = text("label");
	package.platform = text("platform");
	package.size = static_cast<int64_t>(card.value(QStringLiteral("size")).toDouble());
	return package;
}

// A package of this PC that says which game it is of: shown with the rest of it, in one card.
bool ofGame(const QVariantMap &card)
{
	return card.value(QStringLiteral("kind")).toString() == QLatin1String("package")
		&& card.value(QStringLiteral("where")).toString() == QLatin1String("pc") && card.value(QStringLiteral("readable")).toBool()
		&& card.value(QStringLiteral("parts")).toInt() == 0 && !card.value(QStringLiteral("titleId")).toString().isEmpty()
		&& !installKind(card).isEmpty();
}

QString titleKey(const QVariantMap &card) { return card.value(QStringLiteral("titleId")).toString().toUpper(); }

// The actions that end with it installed.
const QStringList kInstalling { QStringLiteral("install"), QStringLiteral("installPending"), QStringLiteral("convert"),
	QStringLiteral("pack"), QStringLiteral("joinParts"), QStringLiteral("packPs5") };

// A game's packages as the panel lists them, how the game stands on the console,
// and the action that installs what is chosen.
void putPieces(QVariantMap *card, const library::GameParts &game, const QHash<QString, QVariantMap> &files)
{
	QVariantList pieces;
	QStringList paths, words;
	bool may = false;
	for(const library::GamePart &part : game.parts)
	{
		QStringList ids;
		for(const std::string &id : part.ids)
			ids << QString::fromStdString(id);
		for(const QString &path : ids)
			words << files.value(path).value(QStringLiteral("name")).toString();
		words << QString::fromStdString(part.title);
		paths << ids;
		may = may || part.why.empty();
		pieces << QVariantMap { { QStringLiteral("ids"), ids }, { QStringLiteral("kind"), QString::fromStdString(part.kind) },
			{ QStringLiteral("title"), QString::fromStdString(part.kind == "addon" && !part.title.empty() ? part.title : part.label) },
			{ QStringLiteral("version"), QString::fromStdString(part.version) },
			{ QStringLiteral("size"), static_cast<double>(part.size) },
			{ QStringLiteral("sizeText"), part.size > 0 ? QString::fromStdString(humanBytes(part.size)) : QString() },
			{ QStringLiteral("why"), QString::fromStdString(part.why) }, { QStringLiteral("there"), QString::fromStdString(part.there) },
			{ QStringLiteral("chosen"), part.chosen } };
	}
	(*card)[QStringLiteral("pieces")] = pieces;
	(*card)[QStringLiteral("paths")] = paths;
	(*card)[QStringLiteral("words")] = words.join(QLatin1Char('\n'));
	(*card)[QStringLiteral("state")] = QString::fromLatin1(library::stateCode(game.state));
	(*card)[QStringLiteral("reach")] = game.reach;
	(*card)[QStringLiteral("lacks")] = game.lacks;
	const QString action = card->value(QStringLiteral("kind")).toString() == QLatin1String("installed")
		? QStringLiteral("installPending") : QStringLiteral("install");
	QStringList actions = card->value(QStringLiteral("actions")).toStringList();
	actions.removeAll(action);
	if(may)
		actions.prepend(action);
	(*card)[QStringLiteral("actions")] = actions;
}

// The game's own card, made of its packages'.
QVariantMap gameCard(const library::GameParts &game, const QHash<QString, QVariantMap> &files)
{
	QVariantMap card; // the first of them with a picture: the game's own, else its update's
	QStringList places;
	double size = 0, modified = 0;
	int firmware = 0;
	bool official = false;
	for(const library::GamePart &part : game.parts)
	{
		size += part.ids.empty() ? 0 : static_cast<double>(part.size);
		for(const std::string &id : part.ids)
		{
			const QVariantMap file = files.value(QString::fromStdString(id));
			if(card.isEmpty() || (card.value(QStringLiteral("picture")).toString().isEmpty()
					&& !file.value(QStringLiteral("picture")).toString().isEmpty()))
				card = file;
			if(const QString place = file.value(QStringLiteral("sourceName")).toString(); !places.contains(place))
				places << place;
			modified = std::max(modified, file.value(QStringLiteral("modified")).toDouble());
			firmware = std::max(firmware, file.value(QStringLiteral("firmwareValue")).toInt());
			official = official || file.value(QStringLiteral("official")).toBool();
		}
	}
	card[QStringLiteral("key")] = QStringLiteral("game:") + QString::fromStdString(game.titleId).toUpper();
	card[QStringLiteral("kind")] = QStringLiteral("game");
	card[QStringLiteral("group")] = card[QStringLiteral("section")] = QStringLiteral("games");
	card[QStringLiteral("title")] = QString::fromStdString(game.title);
	card[QStringLiteral("category")] = QStringLiteral("gd");
	card[QStringLiteral("installed")] = false; // its state says it
	for(const char *none : { "name", "version", "label", "note" })
		card[QLatin1String(none)] = QString();
	card[QStringLiteral("sourceName")] = places.join(QStringLiteral(", "));
	card[QStringLiteral("size")] = size;
	card[QStringLiteral("sizeText")] = QString::fromStdString(humanBytes(static_cast<int64_t>(size)));
	card[QStringLiteral("modified")] = modified;
	card[QStringLiteral("firmwareValue")] = firmware;
	card[QStringLiteral("official")] = official;
	card[QStringLiteral("actions")] = QStringList { QStringLiteral("send"), QStringLiteral("reveal") };
	putPieces(&card, game, files);
	return card;
}

} // namespace

QVariantList ShelfController::byGame(const QVariantList &cards) const
{
	std::vector<library::NamedPackage> packages;
	QHash<QString, QVariantMap> files; // the packages' cards, by their paths
	QSet<QString> installed;           // the titles with a card of what the console has
	const auto add = [&](const QVariantMap &card) {
		const QString path = card.value(QStringLiteral("path")).toString();
		if(files.contains(path))
			return;
		files.insert(path, card);
		packages.push_back({ path.toStdString(), packageOf(card) });
	};
	for(const QVariant &entry : cards)
	{
		const QVariantMap card = entry.toMap();
		if(ofGame(card))
			add(card);
		else if(card.value(QStringLiteral("kind")).toString() == QLatin1String("installed"))
		{
			installed.insert(titleKey(card));
			for(const QVariant &extra : card.value(QStringLiteral("extras")).toList())
				add(extra.toMap());
		}
	}
	QHash<QString, library::GameParts> games;
	// With nothing of the console answering, what it has is no longer known.
	for(const library::GameParts &game : consoleOpen() ? record_->gamesOf(packages) : library::gamesOf(packages, {}))
		games.insert(QString::fromStdString(game.titleId).toUpper(), game);

	QVariantList shown;
	for(const QVariant &entry : cards)
	{
		QVariantMap card = entry.toMap();
		const QString title = titleKey(card), kind = card.value(QStringLiteral("kind")).toString();
		if(ofGame(card))
		{
			// Once, where its first package was; in the installed one's card when there is one.
			if(!installed.contains(title) && games.contains(title))
				shown << gameCard(games.take(title), files);
			continue;
		}
		if(kind == QLatin1String("installed"))
		{
			if(games.contains(title))
				putPieces(&card, games.value(title), files);
		}
		else
			card = asItStands(card);
		shown << card;
	}
	return shown;
}

QVariantMap ShelfController::asItStands(QVariantMap card) const
{
	const std::string why = !consoleOpen() || titleKey(card).isEmpty() || installKind(card).isEmpty()
		? std::string() : record_->refusalOf(packageOf(card));
	if(why.empty())
		return card;
	QStringList actions = card.value(QStringLiteral("actions")).toStringList();
	for(const QString &action : kInstalling)
		actions.removeAll(action);
	card[QStringLiteral("actions")] = actions;
	card[QStringLiteral("why")] = QString::fromStdString(why);
	return card;
}

bool ShelfController::matches(const QVariantMap &card) const
{
	if(card.value(QStringLiteral("card")).toString() == QLatin1String("source"))
		return query_.isEmpty() || card.value(QStringLiteral("name")).toString().contains(query_, Qt::CaseInsensitive)
			|| card.value(QStringLiteral("path")).toString().contains(query_, Qt::CaseInsensitive);
	const QString group = card.value(QStringLiteral("group")).toString();
	const bool folder = card.value(QStringLiteral("card")).toString() == QLatin1String("folder");
	if(onlyGames())
	{
		// A folder stays until it is known to lead to no game.
		if(folder ? card.value(QStringLiteral("hasGames")) == QVariant(false)
				  : group != QLatin1String("games") && group != QLatin1String("extras"))
			return false;
	}
	if(filter_ == QLatin1String("games") && group != QLatin1String("games"))
		return false;
	if(filter_ == QLatin1String("pkg") && card.value(QStringLiteral("ext")).toString() != QLatin1String(".pkg")
		&& card.value(QStringLiteral("paths")).toStringList().isEmpty())
		return false;
	if(filter_ == QLatin1String("folders") && card.value(QStringLiteral("card")).toString() != QLatin1String("folder"))
		return false;
	if(filter_ == QLatin1String("pending") && (card.value(QStringLiteral("lacks")).toInt() == 0
			|| (card.value(QStringLiteral("kind")) != QLatin1String("installed") && card.value(QStringLiteral("state")) != QLatin1String("missing"))))
		return false;
	if(filter_ == QLatin1String("other")
		&& (group == QLatin1String("games") || card.value(QStringLiteral("card")).toString() == QLatin1String("folder")))
		return false;
	if(query_.isEmpty())
		return true;
	for(const char *field : { "title", "name", "ext", "titleId", "serial", "sourceName", "words" })
		if(card.value(QLatin1String(field)).toString().contains(query_, Qt::CaseInsensitive))
			return true;
	return false;
}

QVariantList ShelfController::viewCards() const
{
	QVariantList cards;
	const QString where = level();
	if(where == QLatin1String("home"))
	{
		for(const Source &item : sources_)
			cards << sourceCard(item);
		std::stable_sort(cards.begin(), cards.end(), [](const QVariant &a, const QVariant &b) {
			return sectionRank(a.toMap().value(QStringLiteral("section")).toString())
				< sectionRank(b.toMap().value(QStringLiteral("section")).toString());
		});
		return cards;
	}
	if(where == QLatin1String("search"))
	{
		QSet<QString> seen;
		QVariantList found;
		for(const Source &item : sources_)
		{
			if(!item.inSearch || !item.available)
				continue;
			QVariantMap card = sourceCard(item);
			if(matches(card) && filter_ == QLatin1String("all"))
			{
				card[QStringLiteral("section")] = QStringLiteral("places");
				cards << card;
			}
			for(const QVariant &entry : searchIndex_.value(item.id))
			{
				const QString key = entry.toMap().value(QStringLiteral("key")).toString();
				if(!seen.contains(key))
				{
					seen.insert(key);
					found << entry;
				}
			}
		}
		for(const QVariant &entry : byGame(found))
			if(matches(entry.toMap()))
				cards << entry;
	}
	else
	{
		for(const QVariant &entry : byGame(all_))
			if(matches(entry.toMap()))
				cards << entry;
	}
	QCollator collator;
	collator.setNumericMode(true);
	collator.setCaseSensitivity(Qt::CaseInsensitive);
	const QString order = sort_;
	std::stable_sort(cards.begin(), cards.end(), [&collator, order](const QVariant &left, const QVariant &right) {
		const QVariantMap a = left.toMap();
		const QVariantMap b = right.toMap();
		const bool aPlace = a.value(QStringLiteral("card")).toString() == QLatin1String("source");
		const bool bPlace = b.value(QStringLiteral("card")).toString() == QLatin1String("source");
		if(aPlace != bPlace)
			return aPlace;
		if(order == QLatin1String("type"))
		{
			const int ra = groupRank(a.value(QStringLiteral("group")).toString());
			const int rb = groupRank(b.value(QStringLiteral("group")).toString());
			if(ra != rb)
				return ra < rb;
		}
		if(order == QLatin1String("date"))
		{
			const double da = a.value(QStringLiteral("modified")).toDouble();
			const double db = b.value(QStringLiteral("modified")).toDouble();
			if(da != db)
				return da > db;
		}
		return collator.compare(a.value(QStringLiteral("title")).toString(), b.value(QStringLiteral("title")).toString()) < 0;
	});
	return cards;
}

void ShelfController::showCards()
{
	const QVariantList cards = viewCards();
	const QString where = level();
	rows_.setCards(cards, where == QLatin1String("home") || sort_ == QLatin1String("type"), columns_);
	emit viewChanged();
}

void ShelfController::updateCards(const QVariantList &cards)
{
	bool moved = false, grouped = false;
	for(const QVariant &entry : cards)
	{
		const QVariantMap card = entry.toMap();
		const QString key = card.value(QStringLiteral("key")).toString();
		grouped = grouped || ofGame(card) || card.contains(QStringLiteral("extras"));
		for(QVariant &kept : all_)
		{
			QVariantMap old = kept.toMap();
			if(old.value(QStringLiteral("key")).toString() != key)
				continue;
			moved = moved || old.value(QStringLiteral("group")) != card.value(QStringLiteral("group"))
				|| old.value(QStringLiteral("title")) != card.value(QStringLiteral("title"))
				|| old.value(QStringLiteral("card")) != card.value(QStringLiteral("card"))
				|| old.value(QStringLiteral("hasGames")) != card.value(QStringLiteral("hasGames"));
			kept = card;
			break;
		}
	}
	// In place while it fills in; laid out again once it is done.
	if(grouped || (moved && !loading_))
	{
		showCards();
		return;
	}
	for(int i = 0; i < rows_.count(); ++i)
	{
		const QString key = rows_.card(i).value(QStringLiteral("key")).toString();
		for(const QVariant &entry : cards)
			if(entry.toMap().value(QStringLiteral("key")).toString() == key)
			{
				QVariantMap card = asItStands(entry.toMap());
				if(level() == QLatin1String("search"))
					card[QStringLiteral("section")] = rows_.card(i).value(QStringLiteral("section"));
				rows_.updateCard(i, card);
			}
	}
}

int ShelfController::total() const
{
	const QString where = level();
	if(where == QLatin1String("home"))
		return static_cast<int>(sources_.size());
	if(where == QLatin1String("search"))
	{
		int n = 0;
		for(const QVariantList &cards : searchIndex_)
			n += static_cast<int>(cards.size());
		return n;
	}
	return static_cast<int>(all_.size());
}

QString ShelfController::level() const
{
	if(!place_.sourceId.isEmpty())
		return QStringLiteral("folder");
	return query_.trimmed().isEmpty() ? QStringLiteral("home") : QStringLiteral("search");
}

QString ShelfController::title() const
{
	const QString where = level();
	if(where == QLatin1String("home"))
		return tr("Library");
	if(where == QLatin1String("search"))
		return tr("Search");
	const Source *item = source(place_.sourceId);
	if(!item)
		return tr("Library");
	if(samePathKey(place_.path) == samePathKey(place_.root))
		return item->name;
	return lastName(place_.path);
}

QVariantList ShelfController::crumbs() const
{
	QVariantList out { QVariantMap { { QStringLiteral("title"), tr("Library") } } };
	const QString where = level();
	if(where == QLatin1String("search"))
		out << QVariantMap { { QStringLiteral("title"), tr("Search") } };
	const Source *item = source(place_.sourceId);
	if(where != QLatin1String("folder") || !item)
		return out;
	out << QVariantMap { { QStringLiteral("title"), item->name } };
	const QString root = samePathKey(place_.root);
	const QString path = samePathKey(place_.path);
	if(path.startsWith(root) && path.size() > root.size())
	{
		QString rest = path.mid(root.size());
		if(rest.startsWith(QLatin1Char('/')))
			rest.remove(0, 1);
		for(const QString &part : rest.split(QLatin1Char('/'), Qt::SkipEmptyParts))
			out << QVariantMap { { QStringLiteral("title"), part } };
	}
	return out;
}

void ShelfController::setQuery(const QString &query)
{
	if(query == query_)
		return;
	const QString before = level();
	query_ = query;
	if(level() != before)
	{
		emit placeOpened();
		emit placeChanged();
	}
	showCards();
}

void ShelfController::setFilter(const QString &filter)
{
	if(filter == filter_)
		return;
	filter_ = filter;
	showCards();
}

void ShelfController::setSort(const QString &sort)
{
	if(sort == sort_)
		return;
	sort_ = sort;
	showCards();
}

bool ShelfController::onlyGames() const
{
	return app_->settings().libraryOnlyGames;
}

void ShelfController::setOnlyGames(bool on)
{
	if(on == onlyGames())
		return;
	app_->updateSettings([on](Settings &s) { s.libraryOnlyGames = on; });
	showCards();
}

void ShelfController::setColumns(int columns)
{
	columns = std::max(1, columns);
	if(columns == columns_)
		return;
	columns_ = columns;
	showCards();
}

void ShelfController::setActive(bool active)
{
	if(active == active_)
		return;
	active_ = active;
	if(record_)
		record_->setWindowLooks(active);
	emit activeChanged();
	if(!active_)
	{
		volumesTimer_.stop();
		return;
	}
	volumesTimer_.start();
	checkVolumes();
	if(consoleUsable())
		scanConsoleDrives();
	for(const Source &item : sources_)
		if(item.available && !sourceLooks_.contains(item.id))
			refreshSourcePreview(item);
	watchPlace();
	showCards();
}

// ── moving around ────────────────────────────────────────────────────────

bool ShelfController::canOrganize() const
{
	if(level() != QLatin1String("folder") || place_.sourceId == kConsoleLibrary)
		return false;
	const Source *item = source(place_.sourceId);
	return item && item->where == QLatin1String("pc") && item->available;
}

QStringList ShelfController::organizePatterns() const
{
	QStringList patterns;
	for(const std::string &pattern : library::organizePatterns())
		patterns << QString::fromStdString(pattern);
	return patterns;
}

void ShelfController::planOrganize(const QString &pattern, bool installOrder, bool folderPerGame)
{
	if(!canOrganize())
		return;
	library::OrganizeOptions options;
	options.pattern = pattern.trimmed().isEmpty() ? library::organizePatterns().front() : pattern.toStdString();
	options.installOrder = installOrder;
	options.folderPerGame = folderPerGame;
	const QString folder = place_.path;
	organizing_ = true;
	emit organizeChanged();
	post(true, [this, folder, options]() {
		std::vector<library::OrganizeStep> plan = library::planOrganize(folder.toStdString(), options);
		onUi([this, folder, plan]() {
			organizePlan_ = plan;
			organizeFolder_ = folder;
			organizing_ = false;
			emit organizeChanged();
			const QDir base(folder);
			QVariantList steps;
			int changes = 0;
			int duplicates = 0;
			for(const library::OrganizeStep &step : plan)
			{
				QVariantMap row;
				row[QStringLiteral("from")] = base.relativeFilePath(QString::fromStdString(step.from))
					+ (step.parts.empty() ? QString() : QStringLiteral("  ·  ") + tr("%n parts", "", static_cast<int>(step.parts.size())));
				row[QStringLiteral("to")] = base.relativeFilePath(QString::fromStdString(step.to));
				row[QStringLiteral("title")] = QString::fromStdString(step.title);
				row[QStringLiteral("duplicate")] = step.duplicate;
				row[QStringLiteral("sameAs")] = step.sameAs.empty() ? QString()
					: base.relativeFilePath(QString::fromStdString(step.sameAs));
				row[QStringLiteral("changes")] = step.changes();
				row[QStringLiteral("problem")] = step.problem.empty() ? QString()
					: tr("Left as it is: %1").arg(translateMessage(step.problem));
				steps << row;
				changes += step.changes() ? 1 : 0;
				duplicates += step.duplicate ? 1 : 0;
			}
			emit organizePlanned(steps, changes, duplicates);
		});
	});
}

void ShelfController::applyOrganize()
{
	if(organizing_ || organizePlan_.empty())
		return;
	const QString folder = organizeFolder_;
	const std::vector<library::OrganizeStep> plan = organizePlan_;
	organizePlan_.clear();
	organizing_ = true;
	emit organizeChanged();
	post(true, [this, folder, plan]() {
		const library::OrganizeResult result = library::applyOrganize(folder.toStdString(), plan,
			[this](int done, int total) { onUi([this, done, total]() { emit organizeProgress(done, total); }); });
		QStringList failed;
		for(const std::string &why : result.failed)
			failed << translateMessage(why);
		const int moved = result.moved;
		onUi([this, moved, failed]() {
			organizing_ = false;
			emit organizeChanged();
			logInfo("Library: organised " + std::to_string(moved) + " package(s), "
				+ std::to_string(failed.size()) + " failed");
			emit organizeFinished(moved, failed);
			if(failed.isEmpty())
				emit notice(tr("%n package(s) renamed.", "", moved), false);
			else
				emit notice(tr("%1 could not be renamed: %2").arg(failed.size()).arg(failed.front()), true);
			refresh();
		});
	});
}

void ShelfController::refresh()
{
	if(!place_.sourceId.isEmpty())
	{
		if(place_.sourceId == kConsoleLibrary)
			consoleLibrary_->refresh();
		else
		{
			loadPlace();
			if(record_)
				record_->readAgain(); // or a game taken off on the console stays "Installed"
		}
		return;
	}
	sourcesCancel_->store(true);
	sourcesCancel_ = std::make_shared<std::atomic<bool>>(false);
	{
		std::lock_guard<std::mutex> lock(consoleMutex_);
		installedAge_.invalidate();
		noCover_.clear();
	}
	checkVolumes();
	if(consoleUsable())
	{
		scanConsoleDrives();
		consoleLibrary_->refresh();
	}
	for(const Source &item : sources_)
		refreshSourcePreview(item);
}

QString ShelfController::cover(const QString &platform, const QString &serial)
{
	if(serial.isEmpty())
		return QString();
	// "SLES-54449" and "SLES54449" are the same game.
	QString compact = serial;
	compact.remove(QLatin1Char('-')).remove(QLatin1Char('_')).remove(QLatin1Char('.'));
	for(const QString &id : { serial, compact })
	{
		const std::string file = cache_->pictureFor(id.toStdString());
		if(!file.empty())
			return fileUrl(file);
	}
	if((platform != QLatin1String("ps1") && platform != QLatin1String("ps2")) || coverPending_.contains(serial))
		return QString();
	{
		std::lock_guard<std::mutex> lock(consoleMutex_);
		if(noCover_.contains(serial))
			return QString();
	}
	coverPending_.insert(serial);
	std::shared_ptr<std::atomic<bool>> cancel = coversCancel_;
	post(false, [this, platform, serial, compact, cancel]() {
		ShelfItem item;
		item.platform = platform.toStdString();
		item.serial = serial.toStdString();
		item.titleId = compact.toStdString();
		item.group = "games";
		findCover(&item, cancel.get());
		const bool found = !item.pictureFile.empty();
		if(found)
			cache_->save();
		onUi([this, serial, found]() {
			coverPending_.remove(serial);
			if(!found)
				return;
			++coverRevision_;
			emit coversChanged();
		});
	});
	return QString();
}

void ShelfController::setRecord(WebRemoteController *record)
{
	record_ = record;
	record_->setWindowLooks(active_);
	connect(record_, &WebRemoteController::recordChanged, this, [this]() {
		if(active_ && level() != QLatin1String("home"))
			showCards();
	});
	connect(app_, &AppController::statusChanged, this, [this, open = false]() mutable {
		if(open == consoleOpen())
			return;
		open = !open;
		if(active_ && level() != QLatin1String("home"))
			showCards();
	});
}

bool ShelfController::consoleOpen() const { return record_ && (app_->canUseFtp() || app_->canInstallDirectly()); }

double ShelfController::room() const { return record_ ? static_cast<double>(record_->room()) : -1; }

int ShelfController::indexOf(const QString &key) const
{
	const int at = rows_.indexOf(key);
	if(at >= 0 || key.isEmpty())
		return at;
	for(int i = 0; i < rows_.count(); ++i)
		if(rows_.card(i).value(QStringLiteral("paths")).toStringList().contains(key))
			return i;
	return -1;
}

QVariantMap ShelfController::card(int index) const
{
	return rows_.card(index);
}

void ShelfController::openCard(int index)
{
	const QVariantMap card = rows_.card(index);
	const QString kind = card.value(QStringLiteral("card")).toString();
	if(kind == QLatin1String("source"))
		openPlace(card.value(QStringLiteral("id")).toString(), QString());
	else if(kind == QLatin1String("folder"))
		openPlace(card.value(QStringLiteral("sourceId")).toString(), card.value(QStringLiteral("path")).toString());
}

void ShelfController::back()
{
	if(level() == QLatin1String("search"))
	{
		setQuery(QString());
		return;
	}
	if(place_.sourceId.isEmpty())
		return;
	if(samePathKey(place_.path) == samePathKey(place_.root) || gone_)
	{
		home();
		return;
	}
	const QString clean = trimmedPath(place_.path);
	QString parent = clean.left(clean.lastIndexOf(QLatin1Char('/')));
	if(parent.isEmpty() || parent.endsWith(QLatin1Char(':')))
		parent += QLatin1Char('/');
	const Source *item = source(place_.sourceId);
	if(item && item->where == QLatin1String("pc"))
		parent = QDir::toNativeSeparators(parent);
	if(!samePathKey(parent).startsWith(samePathKey(place_.root)))
	{
		home();
		return;
	}
	openPlace(place_.sourceId, parent);
}

void ShelfController::home()
{
	placeCancel_->store(true);
	++placeGeneration_;
	place_ = Place();
	all_.clear();
	gone_ = false;
	message_.clear();
	loading_ = false;
	emit stateChanged();
	emit placeOpened(); // before the page is laid out for it, which looks for the card left
	emit placeChanged();
	watchPlace();
	showCards();
	for(const Source &item : sources_)
		if(item.available && !sourceLooks_.contains(item.id))
			refreshSourcePreview(item);
}

void ShelfController::goTo(int crumb)
{
	if(crumb <= 0)
	{
		if(!query_.isEmpty())
			setQuery(QString());
		home();
		return;
	}
	if(place_.sourceId.isEmpty())
		return;
	if(crumb == 1)
	{
		openPlace(place_.sourceId, QString());
		return;
	}
	const QVariantList parts = crumbs();
	QString path = QDir::fromNativeSeparators(place_.root);
	for(int i = 2; i <= crumb && i < parts.size(); ++i)
	{
		if(!path.endsWith(QLatin1Char('/')))
			path += QLatin1Char('/');
		path += parts[i].toMap().value(QStringLiteral("title")).toString();
	}
	const Source *item = source(place_.sourceId);
	openPlace(place_.sourceId, item && item->where == QLatin1String("pc") ? QDir::toNativeSeparators(path) : path);
}

void ShelfController::act(const QString &key, const QString &action, const QString &console)
{
	const QVariantMap card = cardByKey(key);
	if((console.isEmpty() || console == app_->consoleAddress()) && card.value(QStringLiteral("actions")).toStringList().contains(action))
		actOn(card, action);
	else
		emit notice(tr("The list changed meanwhile, and nothing was done. Look at it again."), true);
}

namespace {

// The title an archive's job starts with: its package's, when it was read
// (not the archive's own name).
QString archiveTitle(const QVariantMap &card)
{
	return card.value(QStringLiteral("archivePackage")).toString().isEmpty()
		? QString() : card.value(QStringLiteral("title")).toString();
}

} // namespace

void ShelfController::extractWithPassword(const QString &key, bool install, const QString &password)
{
	const QVariantMap card = cardByKey(key);
	if(card.value(QStringLiteral("kind")).toString() != QLatin1String("archive"))
	{
		emit notice(tr("The list changed meanwhile, and nothing was done. Look at it again."), true);
		return;
	}
	games_->extractArchive(card.value(QStringLiteral("path")).toString(), archiveTitle(card), install, password);
}

namespace {

// A piece of a game's card, as the rules see it.
library::InstallPackage pieceOf(const QVariantMap &card, const QVariantMap &piece)
{
	const auto text = [&piece](const char *key) { return piece.value(QLatin1String(key)).toString().toStdString(); };
	library::InstallPackage package;
	package.kind = text("kind");
	package.titleId = card.value(QStringLiteral("titleId")).toString().toStdString();
	package.title = text("title");
	package.version = text("version");
	package.label = text("label");
	package.platform = card.value(QStringLiteral("platform")).toString().toStdString();
	package.size = static_cast<int64_t>(piece.value(QStringLiteral("size")).toDouble());
	return package;
}

// The first file of each piece that the console lacks.
QStringList chosenOf(const QVariantMap &card)
{
	QStringList paths;
	for(const QVariant &entry : card.value(QStringLiteral("pieces")).toList())
		if(const QVariantMap piece = entry.toMap(); piece.value(QStringLiteral("chosen")).toBool())
			paths << piece.value(QStringLiteral("ids")).toStringList().value(0);
	return paths;
}

// Else the update of a game whose file went away meanwhile would go without it.
bool stillThere(const QStringList &paths)
{
	return std::all_of(paths.begin(), paths.end(), [](const QString &path) { return QFile(path).open(QIODevice::ReadOnly); });
}

} // namespace

bool ShelfController::changedMeanwhile(const QStringList &paths)
{
	if(stillThere(paths))
		return false;
	emit notice(tr("The list changed meanwhile, and nothing was done. Look at it again."), true);
	refresh();
	return true;
}

void ShelfController::setFirstReading(bool on)
{
	if(on)
		firstReadingLimit_.start(); // again with each title
	else
		firstReadingLimit_.stop();
	if(on == firstReading_)
		return;
	firstReading_ = on;
	emit readingConsoleChanged();
}

bool ShelfController::stillReading()
{
	if(firstReading_)
		emit notice(tr("What the console has is still being read. Try again in a moment."), true);
	return firstReading_;
}

std::vector<size_t> ShelfController::take(const std::vector<library::InstallPackage> &packages)
{
	if(!record_ || stillReading())
		return {};
	const library::PhoneLibrary::Taken taken = record_->take(packages);
	if(!taken.error.empty())
		emit notice(tr("Nothing was sent: %1").arg(translateMessage(taken.error)), true);
	else if(taken.goes.size() < packages.size())
		emit notice(tr("%n of them stayed: the console has it by now, or it is on its way.", "",
			static_cast<int>(packages.size() - taken.goes.size())), false);
	return taken.goes;
}

void ShelfController::retryTask(const QString &taskId)
{
	const std::string why = record_ ? record_->whyNotAgain(taskId) : std::string();
	if(why.empty())
	{
		app_->retryTask(taskId);
		return;
	}
	emit notice(tr("Nothing was sent: %1").arg(translateMessage(why)), true);
	record_->readAgain(); // it may be out of date: right at the next try
}

void ShelfController::installPieces(const QString &key, const QStringList &paths)
{
	const QVariantMap card = cardByKey(key);
	QStringList asked;
	std::vector<library::InstallPackage> packages;
	for(const QVariant &entry : card.value(QStringLiteral("pieces")).toList())
	{
		const QVariantMap piece = entry.toMap();
		const QString path = piece.value(QStringLiteral("ids")).toStringList().value(0);
		if(path.isEmpty() || !paths.contains(path))
			continue;
		asked << path;
		packages.push_back(pieceOf(card, piece));
	}
	if(asked.isEmpty() || asked.size() < paths.size())
	{
		emit notice(tr("The list changed meanwhile, and nothing was done. Look at it again."), true);
		return;
	}
	if(changedMeanwhile(asked))
		return;
	QStringList goes;
	for(const size_t place : take(packages))
		goes << asked[static_cast<int>(place)];
	if(goes.isEmpty())
		return;
	app_->addPaths(goes, 0);
	showCards();
}

ShelfController::WholeGame ShelfController::wholeGame(const QString &key)
{
	const QVariantMap card = cardByKey(key);
	WholeGame game;
	for(const QVariant &entry : card.value(QStringLiteral("pieces")).toList())
	{
		const QVariantMap piece = entry.toMap();
		if(const QString path = piece.value(QStringLiteral("ids")).toStringList().value(0); !path.isEmpty())
		{
			game.paths << path;
			game.packages.push_back(pieceOf(card, piece));
		}
	}
	return game;
}

void ShelfController::readConsole(const ConsoleEntry &console, std::function<void(const WhatItHas &)> then)
{
	FtpClient::Config config = app_->ftpClientConfigFor(console.address);
	config.maxRetries = 1;
	// What is over by now is in what will be read. What ends while it is read may not be.
	QStringList over;
	for(const QVariant &entry : app_->queue()->rows())
		if(const QVariantMap row = entry.toMap(); jobEnded(row.value(QStringLiteral("state")).toString()))
			over << row.value(QStringLiteral("taskId")).toString();
	// Not on the shelf's worker: a console that says nothing would hold up what is opened meanwhile.
	elsewhere_.start([this, config, then, over, port = console.installerPort != 0 ? console.installerPort : Settings().installerPort, cancel = coversCancel_]() {
		FtpClient ftp(config);
		{
			std::lock_guard<std::mutex> lock(elsewhereMutex_);
			if(cancel->load())
				return;
			elsewhereFtp_.insert(&ftp);
		}
		WhatItHas has;
		has.over = over;
		has.titles = library::readWholeConsole(ftp, cancel.get(), &has.freeBytes);
		{
			std::lock_guard<std::mutex> lock(elsewhereMutex_);
			elsewhereFtp_.erase(&ftp);
		}
		// A PS4 with only its installer on takes packages too.
		has.answers = has.titles || (!cancel->load() && tcpProbe(config.host, port, 1500));
		onUi([then, has]() { then(has); });
	});
}

library::InstallPlan ShelfController::planFor(const ConsoleEntry &console, const WhatItHas &has,
	const std::vector<library::InstallPackage> &packages) const
{
	library::InstallTarget target;
	target.platform = console.type;
	target.installed = has.titles.get();
	target.freeBytes = has.freeBytes;
	for(const QVariant &entry : app_->queue()->rows())
	{
		const QVariantMap row = entry.toMap();
		const QString state = row.value(QStringLiteral("state")).toString();
		const QString task = row.value(QStringLiteral("taskId")).toString();
		// A copy installs nothing; one with an install after it has that as a job of its own by the time it is over.
		const bool counts = jobEnded(state)
			? state == QLatin1String("completed") && !has.over.contains(task) && row.value(QStringLiteral("install")).toBool()
			: !onlyCopied(row, app_->settings().installAfterUpload);
		if(counts && app_->consoleOf(task) == console.id)
			target.queued.push_back(packageOfJob(row));
	}
	return library::whatGoes(packages, target);
}

void ShelfController::readConsoles(const QString &key)
{
	choicesKey_ = key;
	choices_.clear();
	const uint64_t asked = ++choicesAsked_;
	for(const ConsoleEntry &console : app_->settings().consoles)
		choices_.push_back({ console, {}, false });
	for(size_t i = 0; i < choices_.size(); ++i)
		readConsole(choices_[i].console, [this, i, asked](const WhatItHas &has) {
			if(asked != choicesAsked_)
				return;
			choices_[i].has = has;
			choices_[i].read = true;
			emit consoleChoicesChanged();
		});
	emit consoleChoicesChanged();
}

QVariantList ShelfController::consoleChoices()
{
	const std::vector<library::InstallPackage> packages = wholeGame(choicesKey_).packages;
	QVariantList list;
	for(const Choice &choice : choices_)
	{
		const ConsoleEntry &console = choice.console;
		const auto sameName = [&console](const Choice &one) { return one.console.name == console.name; };
		QStringList says;
		bool can = false;
		if(!choice.read)
			says << tr("Reading what it has…");
		else if(!choice.has.answers)
			says << tr("It does not answer: turn it on, with its FTP or its installer running");
		else
		{
			const library::InstallPlan plan = planFor(console, choice.has, packages);
			can = !plan.goes.empty();
			if(!can)
				says << translateMessage(library::refusalText(plan.nothing));
			else
			{
				int64_t bytes = 0;
				for(const size_t place : plan.goes)
					bytes += packages[place].size;
				says << tr("%n package(s) to send, %1", "", static_cast<int>(plan.goes.size())).arg(QString::fromStdString(humanBytes(bytes)));
				if(!choice.has.titles)
					says << tr("what it has could not be read");
				says << (choice.has.freeBytes >= 0 ? tr("%1 free").arg(QString::fromStdString(humanBytes(choice.has.freeBytes)))
												   : tr("free space not known"));
			}
		}
		list << QVariantMap { { QStringLiteral("id"), QString::fromStdString(console.id) },
			{ QStringLiteral("name"), QString::fromStdString(console.name.empty() ? console.address : console.name) },
			{ QStringLiteral("address"), !console.name.empty() && std::count_if(choices_.begin(), choices_.end(), sameName) > 1
					? QString::fromStdString(console.address) : QString() },
			{ QStringLiteral("platform"), QString::fromStdString(console.type).toUpper() },
			{ QStringLiteral("inUse"), console.id == app_->consoleInUse() },
			{ QStringLiteral("reading"), !choice.read }, { QStringLiteral("can"), can },
			{ QStringLiteral("says"), says.join(QStringLiteral(" · ")) } };
	}
	return list;
}

void ShelfController::installOn(const QString &key, const QStringList &consoles)
{
	const WholeGame game = wholeGame(key);
	std::vector<ConsoleEntry> chosen;
	for(const ConsoleEntry &console : app_->settings().consoles)
		if(consoles.contains(QString::fromStdString(console.id)))
			chosen.push_back(console);
	if(game.paths.isEmpty() || chosen.empty() || chosen.size() < static_cast<size_t>(consoles.size()))
	{
		emit notice(tr("The list changed meanwhile, and nothing was done. Look at it again."), true);
		return;
	}
	// One word at the end for all of them: one after the other would hide the one before.
	struct Round
	{
		size_t left;
		QStringList said;
		bool error = false;
	};
	const auto round = std::make_shared<Round>(Round { chosen.size(), {}, false });
	emit notice(tr("Reading what each console has…"), false);
	for(const ConsoleEntry &console : chosen)
		// Read again: a while may have gone by since they were shown.
		readConsole(console, [this, game, console, round](const WhatItHas &has) {
			const QString name = QString::fromStdString(console.name.empty() ? console.address : console.name);
			QString failed;
			int sent = 0;
			const library::InstallPlan plan = planFor(console, has, game.packages);
			QStringList goes;
			for(const size_t place : plan.goes)
				goes << game.paths[static_cast<int>(place)];
			const bool wasRead = std::any_of(choices_.begin(), choices_.end(),
				[&console](const Choice &one) { return one.console.id == console.id && one.has.titles; });
			if(!has.answers)
				failed = tr("it does not answer.");
			else if(!has.titles && wasRead) // what it has was shown, and it is not sent again for a reading that failed
				failed = tr("what it has could not be read this time. Try again.");
			else if(goes.isEmpty())
				failed = translateMessage(library::refusalText(plan.nothing));
			else if(!stillThere(goes))
				failed = tr("its files on this PC changed meanwhile.");
			else if(record_ && console.id == app_->consoleInUse())
			{
				std::vector<library::InstallPackage> asked;
				for(const size_t place : plan.goes)
					asked.push_back(game.packages[place]);
				const library::PhoneLibrary::Taken taken = record_->take(asked);
				failed = translateMessage(taken.error);
				QStringList here;
				for(const size_t place : taken.goes)
					here << goes[static_cast<int>(place)];
				goes = here;
			}
			if(failed.isEmpty())
				for(const QString &path : std::as_const(goes))
					sent += app_->installOn(console.id, { path }) ? 1 : 0;
			if(!failed.isEmpty())
			{
				round->said << tr("Nothing was sent to %1: %2").arg(name, failed);
				round->error = true;
			}
			else if(sent > 0)
				round->said << tr("%n package(s) in the queue of %1.", "", sent).arg(name);
			if(--round->left == 0 && !round->said.isEmpty())
				emit notice(round->said.join(QLatin1Char('\n')), round->error);
			if(console.id == app_->consoleInUse())
				showCards();
		});
}

void ShelfController::actOn(const QVariantMap &card, const QString &action)
{
	const QString path = card.value(QStringLiteral("path")).toString();
	const QString name = card.value(QStringLiteral("name")).toString();
	if(action == QLatin1String("copyToPc"))
	{
		copyToPc({ card.value(QStringLiteral("key")).toString() }, true, true);
		return;
	}
	if(action == QLatin1String("uninstall") || action == QLatin1String("uninstallUpdate"))
	{
		consoleLibrary_->uninstall(card, action == QLatin1String("uninstallUpdate"));
		return;
	}
	if(action.startsWith(QLatin1String("copyTo:")))
	{
		// Copied to this PC, then installed on that console.
		const QString target = action.mid(7);
		const QString folder = QDir(copyFolder()).filePath(card.value(QStringLiteral("copyFolderName")).toString());
		const QVector<LibraryController::CopyItem> files = copyItemsOf(card, folder, true, true);
		if(!files.isEmpty())
			consoleLibrary_->copyToPc(card.value(QStringLiteral("title")).toString(),
				card.value(QStringLiteral("picture")).toString(), folder, files, target);
		return;
	}
	const QVariantList pieces = card.value(QStringLiteral("pieces")).toList();
	if(action == QLatin1String("installPending") || (action == QLatin1String("install") && !pieces.isEmpty()))
	{
		// What the console lacks of the game.
		installPieces(card.value(QStringLiteral("key")).toString(), chosenOf(card));
		return;
	}
	if(!pieces.isEmpty() && (action == QLatin1String("send") || action == QLatin1String("reveal")))
	{
		QStringList paths;
		std::vector<library::InstallPackage> packages;
		for(const QVariant &entry : pieces)
			if(const QStringList ids = entry.toMap().value(QStringLiteral("ids")).toStringList(); !ids.isEmpty())
			{
				paths << ids.first();
				packages.push_back(pieceOf(card, entry.toMap()));
			}
		if(action == QLatin1String("reveal"))
			QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(paths.value(0)).absolutePath()));
		else if(changedMeanwhile(paths))
			return;
		else if(!app_->settings().installAfterUpload) // else it is one more way to install
			app_->addPaths(paths, 1);
		else
		{
			QStringList goes;
			for(const size_t place : take(packages))
				goes << paths[static_cast<int>(place)];
			if(!goes.isEmpty())
				app_->addPaths(goes, 1);
		}
		return;
	}
	if(kInstalling.contains(action) && record_ && !installKind(card).isEmpty())
	{
		// Shown a moment ago, or picked with others: as it stands now.
		const library::InstallPackage package = packageOf(card);
		if(!package.titleId.empty())
		{
			if(stillReading())
				return;
			if(!record_->refusalOf(package).empty())
			{
				take({ package }); // says why
				return;
			}
			record_->take({ package }); // so that a phone that asks for it now is told; with the console off it goes all the same
		}
	}
	if(card.value(QStringLiteral("where")).toString() == QLatin1String("console"))
	{
		if(action == QLatin1String("run"))
		{
			payloads_->sendToTheOneInUse(path, true);
			return;
		}
		QVariantMap item = card;
		item[QStringLiteral("folder")] = card.value(QStringLiteral("card")).toString() == QLatin1String("folder")
			|| card.value(QStringLiteral("app")).toBool();
		// The library's own picture travels to its card in the installs panel.
		const QString picture = card.value(QStringLiteral("picture")).toString();
		item[QStringLiteral("icon")] = picture;
		consoleLibrary_->perform(item, action);
		return;
	}
	if(action == QLatin1String("install"))
		app_->addPaths({ path }, 0);
	else if(action == QLatin1String("send"))
		app_->addPaths({ path }, 1);
	else if(action == QLatin1String("sendFile"))
	{
		QStringList files { path };
#ifdef ORBISLINK_HAS_FPKG
		// A cue sheet goes with every file it names: it is no use without them.
		if(path.endsWith(QLatin1String(".cue"), Qt::CaseInsensitive))
			for(const std::string &track : fpkg::cueFilePaths(path.toStdString()))
				files << QString::fromStdString(track);
#endif
		app_->addPaths(files, 1);
	}
	else if(action == QLatin1String("convert") || action == QLatin1String("convertOnly"))
		games_->convertFile(path, action == QLatin1String("convert"));
	else if(action == QLatin1String("joinParts") || action == QLatin1String("joinPartsOnly"))
		games_->joinParts(path, action == QLatin1String("joinParts"));
	else if(action == QLatin1String("extract") || action == QLatin1String("extractOnly"))
		games_->extractArchive(path, archiveTitle(card), action == QLatin1String("extract"));
	else if(action == QLatin1String("pack") || action == QLatin1String("packOnly"))
		games_->packFolder(path, action == QLatin1String("pack"));
	else if(action == QLatin1String("packPs5") || action == QLatin1String("packPs5Only"))
		games_->packPs5(path, action == QLatin1String("packPs5"));
	else if(action == QLatin1String("imagePs5") || action == QLatin1String("imagePs5Only"))
		games_->imagePs5(path, action == QLatin1String("imagePs5"));
	else if(action == QLatin1String("sendImage"))
		app_->sendTo(path, QStringLiteral("/data/homebrew/"), false);
	else if(action == QLatin1String("runPayload"))
		payloads_->sendToTheOneInUse(path, false);
	else if(action == QLatin1String("reveal"))
	{
		const QFileInfo info(path);
		QDesktopServices::openUrl(QUrl::fromLocalFile(info.isDir() && card.value(QStringLiteral("card")) == QLatin1String("folder")
				? info.absoluteFilePath() : info.absolutePath()));
	}
}

// ── several at once ──────────────────────────────────────────────────────

QVariantMap ShelfController::cardByKey(const QString &key) const
{
	for(int i = 0; i < rows_.count(); ++i)
	{
		const QVariantMap card = rows_.card(i);
		if(card.value(QStringLiteral("key")).toString() == key)
			return card;
	}
	for(const QVariant &entry : all_)
		if(entry.toMap().value(QStringLiteral("key")).toString() == key)
			return entry.toMap();
	return QVariantMap();
}

namespace {

// What "install" and "only convert" do to one card, of what it can do.
QString batchStep(const QVariantMap &card, const QString &action)
{
	const QStringList actions = card.value(QStringLiteral("actions")).toStringList();
	if(action == QLatin1String("install"))
	{
		for(const char *step : { "convert", "pack", "joinParts", "extract", "sendImage", "packPs5", "install",
				 "installPending" })
			if(actions.contains(QLatin1String(step)))
				return QLatin1String(step);
		return QString();
	}
	if(action == QLatin1String("convertOnly"))
	{
		for(const char *step : { "convertOnly", "packOnly", "joinPartsOnly", "extractOnly", "packPs5Only" })
			if(actions.contains(QLatin1String(step)))
				return QLatin1String(step);
		return QString();
	}
	if(action == QLatin1String("copyToPc") || action == QLatin1String("delete"))
		return actions.contains(action) ? action : QString();
	return QString();
}

} // namespace

QVariantMap ShelfController::batchActions(const QStringList &keys) const
{
	int install = 0, converts = 0, convertOnly = 0, copy = 0, console = 0, remove = 0;
	for(const QString &key : keys)
	{
		const QVariantMap card = cardByKey(key);
		if(card.isEmpty())
			continue;
		const QString step = batchStep(card, QStringLiteral("install"));
		install += step.isEmpty() ? 0 : 1;
		converts += step == QLatin1String("convert") || step == QLatin1String("pack") || step == QLatin1String("packPs5")
				|| step == QLatin1String("joinParts") || step == QLatin1String("extract")
			? 1 : 0;
		convertOnly += batchStep(card, QStringLiteral("convertOnly")).isEmpty() ? 0 : 1;
		copy += batchStep(card, QStringLiteral("copyToPc")).isEmpty() ? 0 : 1;
		remove += batchStep(card, QStringLiteral("delete")).isEmpty() ? 0 : 1;
		console += card.value(QStringLiteral("where")).toString() == QLatin1String("console") ? 1 : 0;
	}
	return { { QStringLiteral("install"), install }, { QStringLiteral("converts"), converts },
		{ QStringLiteral("convertOnly"), convertOnly },
		{ QStringLiteral("copyToPc"), copy }, { QStringLiteral("console"), console },
		{ QStringLiteral("delete"), remove } };
}

void ShelfController::actMany(const QStringList &keys, const QString &action)
{
	if(action == QLatin1String("copyToPc"))
	{
		copyToPc(keys, true, true);
		return;
	}
	// The console's files picked, deleted one after the other as one job.
	if(action == QLatin1String("delete"))
	{
		QStringList paths;
		for(const QString &key : keys)
		{
			const QVariantMap card = cardByKey(key);
			if(!card.isEmpty() && !batchStep(card, action).isEmpty()
				&& card.value(QStringLiteral("where")).toString() == QLatin1String("console"))
				paths << card.value(QStringLiteral("path")).toString();
		}
		consoleLibrary_->removeMany(paths);
		return;
	}
	// The packages of this PC go to the queue together, each game's in the order that installs.
	QStringList packages;
	std::vector<library::InstallPackage> asked;
	int done = 0;
	for(const QString &key : keys)
	{
		const QVariantMap card = cardByKey(key);
		const QString step = card.isEmpty() ? QString() : batchStep(card, action);
		const QVariantList pieces = card.value(QStringLiteral("pieces")).toList();
		if(step.isEmpty() || (!pieces.isEmpty() && !stillThere(chosenOf(card))))
			continue;
		++done;
		if(!pieces.isEmpty() && (step == QLatin1String("install") || step == QLatin1String("installPending")))
			for(const QVariant &entry : pieces)
			{
				const QVariantMap piece = entry.toMap();
				if(!piece.value(QStringLiteral("chosen")).toBool())
					continue;
				packages << piece.value(QStringLiteral("ids")).toStringList().value(0);
				asked.push_back(pieceOf(card, piece));
			}
		else if(step == QLatin1String("install") && card.value(QStringLiteral("where")).toString() != QLatin1String("console"))
		{
			packages << card.value(QStringLiteral("path")).toString();
			asked.push_back(packageOf(card));
		}
		else
			actOn(card, step);
	}
	if(!packages.isEmpty())
	{
		QStringList goes;
		for(const size_t place : take(asked))
			goes << packages[static_cast<int>(place)];
		if(!goes.isEmpty())
			app_->addPaths(goes, 0);
		showCards();
	}
	if(done < keys.size())
		emit notice(tr("%n of the games picked cannot be done that way and were left as they are.", "",
			static_cast<int>(keys.size() - done)), false);
}

// ── what the console has installed ───────────────────────────────────────

QVariantMap ShelfController::installedCard(const library::InstalledTitle &title, const Source &from, bool ps5,
	const QList<QPair<QString, QString>> &others) const
{
	ShelfItem item;
	item.path = from.path.toStdString() + "/" + title.titleId;
	item.name = title.titleId;
	item.kind = Kind::Package;
	item.group = "games";
	item.title = title.title;
	item.titleId = title.titleId;
	item.version = title.version;
	item.platform = title.platform;
	item.category = title.category;
	item.size = title.size();
	item.readable = true;
	const std::string picture = cache_->pictureFor(title.titleId);
	item.pictureFile = picture;
	QVariantMap card = cardFor(item, from, QSet<QString>(), ps5);
	card[QStringLiteral("key")] = QStringLiteral("installed:") + QString::fromStdString(title.titleId);
	card[QStringLiteral("kind")] = QStringLiteral("installed");
	card[QStringLiteral("ext")] = QString();
	// Not a file: its title ID says which it is.
	card[QStringLiteral("name")] = QString();
	card[QStringLiteral("installed")] = true;
	card[QStringLiteral("sizeText")] = title.copyable() ? QString::fromStdString(humanBytes(title.size())) : QString();

	QVariantList parts;
	int addons = 0;
	bool update = false;
	for(const library::InstalledPart &part : title.parts)
	{
		const QString what = part.kind == "patch" ? QStringLiteral("update")
			: part.kind == "addon" ? QStringLiteral("addon") : QStringLiteral("game");
		addons += part.kind == "addon" ? 1 : 0;
		update = update || part.kind == "patch";
		parts << QVariantMap { { QStringLiteral("what"), what },
			{ QStringLiteral("path"), QString::fromStdString(part.path) },
			{ QStringLiteral("fileName"), QString::fromStdString(library::copyFileName(title, part)) },
			{ QStringLiteral("size"), static_cast<double>(part.size) },
			{ QStringLiteral("sizeText"), QString::fromStdString(humanBytes(part.size)) } };
	}
	card[QStringLiteral("parts")] = parts;
	// The same list as a game of this PC; what this PC has of it joins later (byGame).
	QVariantList pieces;
	for(const char *kind : { "app", "patch", "addon" })
		for(const library::InstalledPart &part : title.parts)
			if(part.kind == kind)
				pieces << QVariantMap { { QStringLiteral("ids"), QStringList() },
					{ QStringLiteral("kind"), part.kind == "patch" ? QStringLiteral("update")
						: part.kind == "addon" ? QStringLiteral("addon") : QStringLiteral("game") },
					{ QStringLiteral("title"), QString::fromStdString(part.label) },
					// The version is the one that runs: the update's, when there is one.
					{ QStringLiteral("version"), part.kind == "patch" || (part.kind == "app" && !update)
						? QString::fromStdString(title.version) : QString() },
					{ QStringLiteral("size"), static_cast<double>(part.size) },
					{ QStringLiteral("sizeText"), part.size > 0 ? QString::fromStdString(humanBytes(part.size)) : QString() },
					{ QStringLiteral("why"), QStringLiteral("installed") }, { QStringLiteral("there"), QString() },
					{ QStringLiteral("chosen"), false } };
	card[QStringLiteral("pieces")] = pieces;
	card[QStringLiteral("state")] = QStringLiteral("there");
	card[QStringLiteral("reach")] = true;
	card[QStringLiteral("lacks")] = 0;
	card[QStringLiteral("copyFolderName")] = QString::fromStdString(library::copyFolderName(title));
	QStringList has;
	if(title.copyable() && title.parts.front().kind == "app")
		has << tr("the game");
	if(update)
		has << tr("its update");
	if(addons > 0)
		has << tr("%n add-on(s)", "", addons);
	card[QStringLiteral("partsText")] = has.join(QStringLiteral(" · "));
	QStringList actions;
	if(title.copyable())
		actions << QStringLiteral("copyToPc");
	// To another console, through this PC: a PS4 game to any other console
	// (a PS5 runs PS4 games), a PS5 game to another PS5.
	if(title.copyable())
		for(const auto &other : others)
			if(title.platform != "ps5" || other.second == QLatin1String("ps5"))
				actions << QStringLiteral("copyTo:") + other.first;
	// Cheats and game patches for it, from GoldHEN's and etaHEN's lists.
	actions << QStringLiteral("cheats");
	// Taken off the console through Remote Package Installer, a PS4's; the
	// PS5's installer has no such call.
	if(!ps5)
	{
		actions << QStringLiteral("uninstall");
		if(update)
			actions << QStringLiteral("uninstallUpdate");
	}
	card[QStringLiteral("actions")] = actions;
	QString note = title.copyable()
		? tr("Copied to this PC as the console has it. A fake package (a converted game, or one made with a "
			 "packager) installs again on any console with a homebrew enabler; a game from the PlayStation Store or "
			 "a disc stays tied to its licence, and only a dump made on the console plays elsewhere.")
		: tr("The console has no package of it to copy: a game ShadowMountPlus puts on the home screen is copied "
			 "from its own folder.");
	if(ps5)
		note += QLatin1Char(' ') + tr("To uninstall it, use the console's own menu: the PS5's installer cannot.");
	card[QStringLiteral("note")] = note;
	return card;
}

namespace {

// The updates and add-ons in the folders of this PC (each place and three
// levels of folders under it, so much of it), as their headers say: what an
// installed title may lack.
std::vector<library::PcPackage> pcExtras(const QStringList &roots, const std::atomic<bool> *cancel)
{
	namespace fs = std::filesystem;
	// Each package read once while it stays the same (its size and date); a
	// package no longer found in a whole walk is forgotten.
	struct Known
	{
		int64_t size = 0;
		int64_t time = 0;
		bool extra = false;
		library::PcPackage package;
	};
	static std::mutex knownMutex;
	static std::map<std::string, Known> known;
	std::vector<library::PcPackage> found;
	std::set<std::string> seen;
	for(const QString &root : roots)
	{
		// Each place its own share, so one big drive does not use it all.
		int budget = 8000;
		std::deque<std::pair<fs::path, int>> dirs { { fs::u8path(root.toStdString()), 0 } };
		while(!dirs.empty() && budget > 0 && !cancel->load())
		{
			const auto [dir, depth] = dirs.front();
			dirs.pop_front();
			std::error_code ec;
			for(fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
				!ec && it != end && budget > 0 && !cancel->load(); it.increment(ec))
			{
				--budget;
				const std::string name = it->path().filename().u8string();
				if(name.empty() || name[0] == '.' || name[0] == '$')
					continue;
				std::error_code kind;
				if(it->is_directory(kind))
				{
					if(depth < 3)
						dirs.emplace_back(it->path(), depth + 1);
					continue;
				}
				if(fileExtensionLower(name) != ".pkg")
					continue;
				const std::string path = it->path().u8string();
				if(!seen.insert(path).second)
					continue;
				std::error_code stat;
				const int64_t size = static_cast<int64_t>(it->file_size(stat));
				const int64_t time = static_cast<int64_t>(it->last_write_time(stat).time_since_epoch().count());
				{
					std::lock_guard<std::mutex> lock(knownMutex);
					const auto hit = known.find(path);
					if(hit != known.end() && hit->second.size == size && hit->second.time == time)
					{
						if(hit->second.extra)
							found.push_back(hit->second.package);
						continue;
					}
				}
				PkgInspector::Options options;
				options.extractIcon = false;
				const PkgInfo info = PkgInspector(options).inspect(path);
				const std::string category = pkgCategoryCode(info.kind);
				Known entry;
				entry.size = size;
				entry.time = time;
				entry.extra = info.valid && (category == "gp" || category == "ac");
				entry.package = { path, info.titleId, info.contentId, info.appVersion, category, info.fileSize };
				{
					std::lock_guard<std::mutex> lock(knownMutex);
					known[path] = entry;
				}
				if(entry.extra)
					found.push_back(entry.package);
			}
		}
	}
	// A walk cut short has not seen all of them.
	if(!cancel->load())
	{
		std::lock_guard<std::mutex> lock(knownMutex);
		for(auto it = known.begin(); it != known.end();)
			it = seen.count(it->first) ? std::next(it) : known.erase(it);
	}
	return found;
}

} // namespace

QVariantMap ShelfController::withPending(QVariantMap card, const library::InstalledTitle &title,
	const std::vector<library::PcPackage> &packages) const
{
	const library::PendingExtras pending = library::pendingExtras(title, packages);
	if(pending.empty())
		return card;
	QStringList paths;
	QStringList said;
	if(!pending.update.path.empty())
	{
		paths << QString::fromStdString(pending.update.path);
		said << tr("update %1").arg(QString::fromStdString(pending.update.version));
	}
	for(const library::PcPackage &addon : pending.addons)
		paths << QString::fromStdString(addon.path);
	if(!pending.addons.empty())
		said << tr("%n add-on(s)", "", static_cast<int>(pending.addons.size()));
	QVariantList extras;
	std::vector<library::PcPackage> all = pending.addons;
	if(!pending.update.path.empty())
		all.insert(all.begin(), pending.update);
	for(const library::PcPackage &one : all)
		extras << QVariantMap { { QStringLiteral("kind"), QStringLiteral("package") }, { QStringLiteral("path"), QString::fromStdString(one.path) },
			{ QStringLiteral("name"), QFileInfo(QString::fromStdString(one.path)).fileName() },
			{ QStringLiteral("titleId"), QString::fromStdString(one.titleId) }, { QStringLiteral("version"), QString::fromStdString(one.version) },
			{ QStringLiteral("category"), QString::fromStdString(one.category) },
			{ QStringLiteral("label"), QString::fromStdString(library::contentLabel(one.contentId)) },
			{ QStringLiteral("platform"), card.value(QStringLiteral("platform")) }, { QStringLiteral("size"), static_cast<double>(one.size) } };
	card[QStringLiteral("extras")] = extras;
	card[QStringLiteral("pendingPaths")] = paths;
	card[QStringLiteral("pendingUpdate")] = !pending.update.path.empty();
	card[QStringLiteral("pendingText")] = said.join(QStringLiteral(" · "));
	QStringList actions = card.value(QStringLiteral("actions")).toStringList();
	actions.prepend(QStringLiteral("installPending"));
	card[QStringLiteral("actions")] = actions;
	return card;
}

void ShelfController::loadInstalled(bool forPlace)
{
	const Source *found = source(kConsoleInstalled);
	const bool first = found && found->available && record_ && !record_->knowsConsole();
	if(!first)
		setFirstReading(false);
	if(!found)
		return;
	if(forPlace)
	{
		if(!found->available)
		{
			setGone(true, tr("The console's FTP is not answering: what it has installed is read over it."));
			return;
		}
		all_ = installedCards_;
		// Once the titles are read they are all there; only "New on this PC"
		// waits for this PC's places. Said first: what is missing may still come.
		setLoading(!installedScanning_ || filter_ == QLatin1String("pending"));
		showCards();
	}
	if(!found->available)
		return;
	if(installedReading_)
	{
		// A cancelled read ends without showing what it read: this one is
		// made after it.
		if(installedCancel_ && installedCancel_->load())
		{
			installedAgain_ = true;
			setFirstReading(first);
		}
		return; // the one under way says itself when it is over
	}
	setFirstReading(first);
	installedReading_ = true;
	installedAgain_ = false;
	const Source copy = *found;
	const FtpClient::Config config = ftpConfig();
	const std::string address = app_->settings().consoleAddress, place = "installed:" + address;
	const bool ps5 = app_->installsFromConsole();
	std::shared_ptr<std::atomic<bool>> cancel = sourcesCancel_;
	installedCancel_ = cancel;
	// The folders of this PC, for the updates and add-ons the console lacks:
	// those in the search, the places of one's own first, whole drives last.
	QStringList roots, later;
	for(const Source &item : sources_)
		if(item.where == QLatin1String("pc") && item.available && item.inSearch && !item.path.isEmpty())
			(item.kind == QLatin1String("usb") || item.kind == QLatin1String("drive") ? later : roots) << item.path;
	roots << later;
	// The other consoles, for "Copy to…" (the list changes on this thread).
	QList<QPair<QString, QString>> others;
	const Settings &settings = app_->settings();
	for(const ConsoleEntry &other : settings.consoles)
		if(other.address != settings.consoleAddress && !other.address.empty())
			others << qMakePair(QString::fromStdString(other.address), QString::fromStdString(other.type));
	post(forPlace || first, [this, copy, config, address, place, ps5, cancel, roots, others]() { // nothing installs until then
		FtpClient ftp(config);
		library::FtpSource files(ftp);
		QVariantList cards;
		std::vector<library::InstalledTitle> titles;
		QElapsedTimer flushed;
		flushed.start();
		// The titles so far; the last time, all of them, and whether this PC's
		// places are looked through after.
		auto show = [this, cancel](const QVariantList &list, bool last, bool scanning) {
			onUi([this, cancel, list, last, scanning]() {
				if(cancel->load())
				{
					if(last && !scanning)
						installedReadEnded();
					return;
				}
				if(firstReading_)
					firstReadingLimit_.start();
				installedCards_ = list;
				searchIndex_[kConsoleInstalled] = list;
				if(last)
				{
					installedScanning_ = scanning;
					QVariantList previews;
					for(const QVariant &entry : list)
					{
						const QVariantMap card = entry.toMap();
						if(previews.size() >= 3 || card.value(QStringLiteral("picture")).toString().isEmpty())
							continue;
						previews << QVariantMap { { QStringLiteral("picture"), card.value(QStringLiteral("picture")) },
							{ QStringLiteral("title"), card.value(QStringLiteral("title")) } };
					}
					// Gone meanwhile: this may not be all of them, and it is read again once it answers.
					if(consoleUsable())
						sourceLooks_[kConsoleInstalled] = QVariantMap { { QStringLiteral("count"), list.size() },
							{ QStringLiteral("previews"), previews } };
				}
				if(place_.sourceId == kConsoleInstalled)
				{
					all_ = list;
					showCards();
					if(last && !(scanning && filter_ == QLatin1String("pending")))
						setLoading(false);
				}
				else if(place_.sourceId.isEmpty() && last)
					showCards();
				if(last && !scanning)
					installedReadEnded();
			});
		};
		int64_t freeBytes = -1;
		const auto whole = library::readWholeConsole(ftp, cancel.get(), &freeBytes, [&](const library::InstalledTitle &title) {
			// Its icon, once: kept with the other pictures, by its title ID.
			if(cache_->pictureFor(title.titleId).empty() && !title.iconPath.empty())
			{
				ShelfItem icon;
				icon.path = title.iconPath;
				icon.name = title.titleId;
				icon.titleId = title.titleId;
				icon.title = title.title;
				icon.group = "games";
				if(files.read(title.iconPath, 0, 4 * 1024 * 1024, &icon.picture) && !icon.picture.empty())
				{
					icon.pictureExt = ".png";
					icon.pictureFrom = "metadata";
					cache_->store(library::ShelfCache::keyOf(place, icon), &icon);
				}
			}
			cards << installedCard(title, copy, ps5, others);
			titles.push_back(title);
			if(flushed.elapsed() > 300)
			{
				flushed.restart();
				show(cards, false, false);
			}
		});
		if(cancel->load())
		{
			onUi([this]() { installedReadEnded(); });
			return;
		}
		cache_->save();
		// The games of this PC go by it too.
		onUi([this, cancel, address, whole, freeBytes]() {
			if(cancel->load())
				return;
			if(record_)
				record_->consoleRead(address, whole, freeBytes);
			setFirstReading(false); // also when it did not read whole: it may be a while until it does
		});
		// The titles are shown as soon as they are read: this PC's places,
		// whole drives among them, can take much longer.
		const bool scan = !titles.empty() && !roots.isEmpty();
		show(cards, true, scan);
		if(!scan)
		{
			logInfo("Library: " + std::to_string(titles.size()) + " title(s) installed.");
			return;
		}
		// What this PC has for them that the console does not.
		const std::vector<library::PcPackage> extras = pcExtras(roots, cancel.get());
		if(cancel->load())
		{
			onUi([this]() {
				if(place_.sourceId == kConsoleInstalled && !installedAgain_)
					setLoading(false);
				installedReadEnded();
			});
			return;
		}
		QVariantList changed;
		for(int i = 0; i < cards.size() && i < static_cast<int>(titles.size()); ++i)
		{
			const QVariantMap card = withPending(cards[i].toMap(), titles[static_cast<size_t>(i)], extras);
			if(!card.contains(QStringLiteral("pendingPaths")))
				continue;
			cards[i] = card;
			changed << card;
		}
		logInfo("Library: " + std::to_string(titles.size()) + " title(s) installed; " + std::to_string(extras.size())
			+ " update(s) and add-on(s) in this PC's places, new for " + std::to_string(changed.size())
			+ " of them.");
		// The same cards with what is new for them, changed in place: the list
		// keeps where it is and what is picked.
		onUi([this, cards, changed, cancel]() {
			installedScanning_ = false;
			if(cancel->load())
			{
				if(place_.sourceId == kConsoleInstalled && !installedAgain_)
					setLoading(false);
				installedReadEnded();
				return;
			}
			installedReading_ = false;
			installedCards_ = cards;
			searchIndex_[kConsoleInstalled] = cards;
			if(place_.sourceId == kConsoleInstalled)
			{
				// "New on this PC" gains cards, so it is laid out again.
				if(filter_ == QLatin1String("pending"))
				{
					all_ = cards;
					showCards();
				}
				else if(!changed.isEmpty())
					updateCards(changed);
				setLoading(false);
			}
			else if(level() == QLatin1String("search") && !changed.isEmpty())
				updateCards(changed);
		});
	});
}

void ShelfController::installedReadEnded()
{
	installedReading_ = false;
	installedScanning_ = false;
	if(!installedAgain_)
	{
		setFirstReading(false);
		return;
	}
	installedAgain_ = false;
	loadInstalled(false);
}

QString ShelfController::copyFolder() const
{
	const std::string chosen = app_->settings().consoleCopyFolder;
	if(!chosen.empty())
		return QString::fromStdString(chosen);
	return QDir::toNativeSeparators(QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
			.filePath(QStringLiteral("OrbisLink/From the console")));
}

void ShelfController::setCopyFolder(const QUrl &folder)
{
	const QString path = folder.isLocalFile() ? folder.toLocalFile() : folder.toString();
	if(path.isEmpty())
		return;
	app_->updateSettings([&](Settings &s) { s.consoleCopyFolder = QDir::toNativeSeparators(path).toStdString(); });
	emit copyFolderChanged();
}

void ShelfController::openCopyFolder()
{
	const QString folder = copyFolder();
	QDir().mkpath(folder);
	QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

QVariantMap ShelfController::copyPlan(const QStringList &keys, bool updates, bool addons) const
{
	int titles = 0, files = 0, skipped = 0;
	qint64 size = 0;
	for(const QString &key : keys)
	{
		const QVariantMap card = cardByKey(key);
		if(!card.value(QStringLiteral("actions")).toStringList().contains(QStringLiteral("copyToPc")))
		{
			skipped += card.isEmpty() ? 0 : 1;
			continue;
		}
		int taken = 0;
		for(const QVariant &entry : card.value(QStringLiteral("parts")).toList())
		{
			const QVariantMap part = entry.toMap();
			const QString what = part.value(QStringLiteral("what")).toString();
			if((what == QLatin1String("update") && !updates) || (what == QLatin1String("addon") && !addons))
				continue;
			++taken;
			size += static_cast<qint64>(part.value(QStringLiteral("size")).toDouble());
		}
		files += taken;
		titles += taken > 0 ? 1 : 0;
	}
	QString folder = copyFolder();
	while(!folder.isEmpty() && !QFileInfo::exists(folder))
		folder = QFileInfo(folder).absolutePath() == folder ? QString() : QFileInfo(folder).absolutePath();
	const QStorageInfo space(folder.isEmpty() ? QDir::homePath() : folder);
	const qint64 room = space.isValid() ? space.bytesAvailable() : -1;
	return { { QStringLiteral("titles"), titles }, { QStringLiteral("files"), files },
		{ QStringLiteral("skipped"), skipped }, { QStringLiteral("size"), static_cast<double>(size) },
		{ QStringLiteral("sizeText"), QString::fromStdString(humanBytes(size)) },
		{ QStringLiteral("free"), static_cast<double>(room) },
		{ QStringLiteral("freeText"), room >= 0 ? QString::fromStdString(humanBytes(room)) : QString() },
		{ QStringLiteral("enough"), room < 0 || room >= size } };
}

void ShelfController::copyToPc(const QStringList &keys, bool updates, bool addons)
{
	const QString base = copyFolder();
	for(const QString &key : keys)
	{
		const QVariantMap card = cardByKey(key);
		if(!card.value(QStringLiteral("actions")).toStringList().contains(QStringLiteral("copyToPc")))
			continue;
		const QString folder = QDir(base).filePath(card.value(QStringLiteral("copyFolderName")).toString());
		const QVector<LibraryController::CopyItem> files = copyItemsOf(card, folder, updates, addons);
		if(!files.isEmpty())
			consoleLibrary_->copyToPc(card.value(QStringLiteral("title")).toString(),
				card.value(QStringLiteral("picture")).toString(), folder, files);
	}
}

// ── managing the places ──────────────────────────────────────────────────

void ShelfController::addFolder(const QUrl &folder)
{
	const QString path = folder.isLocalFile() ? folder.toLocalFile() : folder.toString();
	addPlace(path, QStringLiteral("pc"));
}

void ShelfController::addPlace(const QString &path, const QString &where)
{
	const bool console = where == QLatin1String("console");
	QString clean = path.trimmed();
	if(clean.isEmpty())
		return;
	if(console)
	{
		if(!clean.startsWith(QLatin1Char('/')))
			clean.prepend(QLatin1Char('/'));
	}
	else
	{
		if(!QFileInfo(clean).isDir())
		{
			emit notice(tr("%1 is not a folder of this PC.").arg(clean), true);
			return;
		}
		clean = QDir::toNativeSeparators(QDir::cleanPath(clean));
		if(isDriveRoot(clean) && !clean.endsWith(QDir::separator()))
			clean += QDir::separator();
	}
	for(const LibraryLocation &place : app_->settings().libraryLocations)
		if(QString::fromStdString(place.where) == (console ? QStringLiteral("console") : QStringLiteral("pc"))
			&& samePathKey(QString::fromStdString(place.path)) == samePathKey(clean))
		{
			emit notice(tr("%1 is already in the library.").arg(clean), false);
			return;
		}
	const std::string id = "loc-" + randomToken(4);
	app_->updateSettings([&](Settings &s) {
		LibraryLocation place;
		place.id = id;
		place.path = clean.toStdString();
		place.where = console ? "console" : "pc";
		s.libraryLocations.push_back(place);
	});
	rebuildSources();
	watchPlace();
	if(const Source *added = source(QString::fromStdString(id)))
	{
		refreshSourcePreview(*added);
		emit notice(tr("%1 is in the library.").arg(added->name), false);
	}
}

void ShelfController::addPreset(const QString &which)
{
	QString path;
	std::string where = "pc";
	if(which == QLatin1String("desktop"))
		path = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
	else if(which == QLatin1String("downloads"))
		path = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
	else if(which == QLatin1String("documents"))
		path = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
	else if(which == QLatin1String("console-pkg"))
	{
		path = QString::fromStdString(app_->settings().ftpUploadDirectory.empty() ? "/data/pkg/"
																				   : app_->settings().ftpUploadDirectory);
		where = "console";
	}
	if(path.isEmpty())
		return;
	const std::string id = "preset-" + which.toStdString();
	for(const LibraryLocation &place : app_->settings().libraryLocations)
		if(place.id == id)
			return;
	app_->updateSettings([&](Settings &s) {
		LibraryLocation place;
		place.id = id;
		place.path = where == "pc" ? QDir::toNativeSeparators(path).toStdString() : path.toStdString();
		place.where = where;
		s.libraryLocations.push_back(place);
	});
	rebuildSources();
	watchPlace();
	if(const Source *added = source(QString::fromStdString(id)))
		refreshSourcePreview(*added);
}

void ShelfController::removeLocation(const QString &id)
{
	app_->updateSettings([&](Settings &s) {
		s.libraryLocations.erase(std::remove_if(s.libraryLocations.begin(), s.libraryLocations.end(),
									 [&](const LibraryLocation &place) { return QString::fromStdString(place.id) == id; }),
			s.libraryLocations.end());
	});
	sourceLooks_.remove(id);
	searchIndex_.remove(id);
	if(place_.sourceId == id)
		home();
	rebuildSources();
	watchPlace();
}

void ShelfController::renameLocation(const QString &id, const QString &name)
{
	app_->updateSettings([&](Settings &s) {
		for(LibraryLocation &place : s.libraryLocations)
			if(QString::fromStdString(place.id) == id)
				place.name = name.trimmed().toStdString();
	});
	rebuildSources();
}

void ShelfController::setLocationPath(const QString &id, const QString &path)
{
	QString clean = path.trimmed();
	if(clean.isEmpty())
		return;
	app_->updateSettings([&](Settings &s) {
		for(LibraryLocation &place : s.libraryLocations)
			if(QString::fromStdString(place.id) == id)
			{
				if(place.where == "console" && !clean.startsWith(QLatin1Char('/')))
					clean.prepend(QLatin1Char('/'));
				place.path = clean.toStdString();
			}
	});
	sourceLooks_.remove(id);
	searchIndex_.remove(id);
	if(place_.sourceId == id)
		home();
	rebuildSources();
	watchPlace();
}

void ShelfController::setFavorite(const QString &id, bool on)
{
	app_->updateSettings([&](Settings &s) {
		for(LibraryLocation &place : s.libraryLocations)
			if(QString::fromStdString(place.id) == id)
				place.favorite = on;
	});
	rebuildSources();
}

void ShelfController::setInSearch(const QString &id, bool on)
{
	app_->updateSettings([&](Settings &s) {
		for(LibraryLocation &place : s.libraryLocations)
			if(QString::fromStdString(place.id) == id)
				place.inSearch = on;
	});
	rebuildSources();
}

} // namespace orbislink
