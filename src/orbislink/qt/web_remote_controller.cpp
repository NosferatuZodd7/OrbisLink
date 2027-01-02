// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/web_remote_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/common/qr_code.h"
#include "orbislink/common/util.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/games_controller.h"
#include "orbislink/qt/install_jobs.h"
#include "orbislink/qt/library_controller.h"
#include "orbislink/qt/queue_model.h"
#include "orbislink/qt/translate_message.h"
#include "orbislink/update/sha256.h"

#ifdef ORBISLINK_HAS_FPKG
#include "orbislink/fpkg/classic_converter.h"
#include "orbislink/fpkg/cue_sheet.h"
#include "orbislink/fpkg/disc_scanner.h"
#endif

#include <QBuffer>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMetaObject>
#include <QPointer>
#include <QStandardPaths>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>

namespace orbislink {

namespace {

// The largest upload limit: 1 TiB, in MiB.
constexpr int64_t kMaxUploadMiB = int64_t(1024) * 1024;

// The page's files, from the resources: they travel inside the executable.
std::map<std::string, WebRemoteServer::Asset> loadAssets()
{
	struct File
	{
		const char *path;
		const char *resource;
		const char *type;
	};
	static const File files[] = {
		{ "/", ":/web/index.html", "text/html; charset=utf-8" },
		{ "/app.js", ":/web/app.js", "text/javascript; charset=utf-8" },
		{ "/app.css", ":/web/app.css", "text/css; charset=utf-8" },
		{ "/icon.svg", ":/web/icon.svg", "image/svg+xml" },
	};
	std::map<std::string, WebRemoteServer::Asset> assets;
	for(const File &file : files)
	{
		QFile resource(QString::fromLatin1(file.resource));
		if(!resource.open(QIODevice::ReadOnly))
			continue;
		const QByteArray bytes = resource.readAll();
		assets[file.path] = { file.type, std::string(bytes.constData(), static_cast<size_t>(bytes.size())) };
	}
	return assets;
}

// How often each is read again by itself, with a phone there to see it: what
// was put in a folder or done on the console without this app.
constexpr qint64 kScanAgainMs = 5 * 60 * 1000;
constexpr qint64 kReadAgainMs = 10 * 60 * 1000;
// After something got there, or was taken off it: not at each package of many.
constexpr qint64 kArrivalsMs = 20 * 1000;

// `afresh`: a scan begins, and what the one before knew of the cue sheets is forgotten.
library::SharedFolders::DiscReader discReader(const std::shared_ptr<std::atomic<bool>> &afresh)
{
#ifdef ORBISLINK_HAS_FPKG
	namespace fs = std::filesystem;
	const auto same = [](const std::string &path) { return fs::u8path(path).lexically_normal().make_preferred().u8string(); };
	// The files each cue sheet stands for, with its date: a disc of 20 tracks is not looked at 20 times more. scan() reads the
	// sheets first; another thread may ask about one file.
	struct Tracks
	{
		std::mutex mutex;
		std::map<std::string, std::pair<fs::path, fs::file_time_type>> sheet; // by file
	};
	return [same, afresh, tracks = std::make_shared<Tracks>()](const std::string &path, library::SharedItem *item) {
		std::error_code ec;
		{
			std::lock_guard<std::mutex> lock(tracks->mutex);
			if(afresh->exchange(false))
				tracks->sheet.clear();
			const auto of = tracks->sheet.find(same(path));
			if(of != tracks->sheet.end() && fs::last_write_time(of->second.first, ec) == of->second.second && !ec)
				return false;
		}
		const fpkg::DiscInfo disc = fpkg::inspectDisc(path);
		if(disc.listedPath != path) // a track: its cue sheet is the one listed
			return false;
		const bool taken = fpkg::whyNotConverted(disc).empty(); // else the PC would refuse it
		if(const fs::path sheet = fs::u8path(path); toLower(sheet.extension().u8string()) == ".cue")
		{
			const auto written = fs::last_write_time(sheet, ec);
			std::vector<std::string> files = fpkg::cueFilePaths(path);
			if(taken)
				files.push_back(disc.path);
			else if(!disc.platform.empty() || disc.path == path) // not for the discs of other consoles; its own path: no image was found
			{
				// Its tracks are not listed by themselves, in its folder or below: that game would have no music.
				fpkg::CueSheet cue;
				fpkg::parseCue(fpkg::readCueText(path), &cue, nullptr);
				std::string why = fpkg::whyNotConverted(disc);
				for(const fpkg::CueSheet::File &file : cue.files) // never a path, were it only one written in the sheet
					if(const size_t at = why.find(file.name); at != std::string::npos)
						why.replace(at, file.name.size(), file.name.substr(file.name.find_last_of("/\\:") + 1));
				const bool music = !cue.tracks.empty() && std::all_of(cue.tracks.begin(), cue.tracks.end(),
					[](const fpkg::CueSheet::Track &track) { return track.mode == "AUDIO"; });
				if(!music || !disc.platform.empty()) // an album is no game
					item->problem = translateMessage(why).toStdString();
			}
			std::lock_guard<std::mutex> lock(tracks->mutex);
			for(const std::string &file : files)
				if(!ec && same(file) != same(path))
					tracks->sheet[same(file)] = { sheet, written };
		}
		if(!taken)
			return false;
		item->path = disc.path;
		item->title = disc.title;
		item->titleId = disc.titleId;
		item->platform = disc.platform;
		return true;
	};
#else
	(void)afresh;
	return {};
#endif
}

// How long the console's network may be out before the phone page goes to this PC's other adapter.
constexpr qint64 kNetworkOutMs = 60 * 1000;
// A conversion's identifier among the queue's.
constexpr char kConversion[] = "convert-";
// With the page open it asks every second; nobody is looking after this long.
constexpr int64_t kLookingMs = 15 * 1000;

struct Received
{
	std::mutex mutex;
	std::map<std::string, std::pair<int64_t, library::InstallPackage>> packages; // by upload: its size then, and what it says
};

Json fromString(const QString &text) { return Json::fromString(text.toStdString()); }

} // namespace

WebRemoteController::WebRemoteController(AppController *app, GamesController *games, LibraryController *library, QObject *parent)
	: QObject(parent), app_(app), games_(games), library_(library), shared_(std::make_shared<Shared>(&discReader)), idSalt_(randomToken()),
	  snapshot_(Json::makeObject())
{
	server_.setAssets(loadAssets());

	WebRemoteServer::Backend backend;
	backend.state = [this]() {
		askedAtMs_.store(monotonicMillis()); // somebody is looking
		return snapshot();
	};
	// Asked from the server's threads: done on the UI thread, as a click on
	// the queue panel would.
	const QPointer<AppController> target(app_);
	const QPointer<GamesController> converter(games_);
	backend.queueAction = [this, target, converter](const std::string &action, const std::vector<std::string> &ids,
							  const std::string &console, std::string *error) {
		std::vector<std::string> jobs = ids, conversions;
		if(action == "retry")
		{
			*error = shared_->library.elsewhere(console);
			if(!error->empty())
				return false;
			// What installs keeps the rules; a copy that failed is only made again.
			std::vector<std::string> installs, copies;
			{
				std::lock_guard<std::mutex> lock(snapshotMutex_);
				for(const std::string &id : jobs)
					if(!ofOthers_.count(id))
						(installs_.count(id) ? installs : copies).push_back(id);
			}
			if(installs.empty() && copies.empty())
			{
				*error = "the PC is connected to another console";
				return false;
			}
			jobs = shared_->library.retry(console, installs, error);
			jobs.insert(jobs.end(), copies.begin(), copies.end());
			if(jobs.empty())
				return false;
			error->clear();
		}
		const auto converted = std::stable_partition(jobs.begin(), jobs.end(),
			[](const std::string &id) { return id.rfind(kConversion, 0) != 0; });
		for(auto id = converted; id != jobs.end(); ++id)
			conversions.push_back(id->substr(std::string(kConversion).size()));
		jobs.erase(converted, jobs.end());
		const QString name = QString::fromStdString(action);
		return QMetaObject::invokeMethod(this, [this, target, converter, name, jobs, conversions, console]() {
			if(!target || (name == QLatin1String("retry") && !stillOn(console)))
				return;
			if(name == QLatin1String("pause"))
				target->pauseQueue();
			else if(name == QLatin1String("resume"))
				target->resumeQueue();
			else if(name == QLatin1String("clear"))
			{
				target->clearFinishedTasks();
				if(converter)
					converter->clearFinishedConversions();
			}
			const bool cancel = name == QLatin1String("cancel");
			for(const std::string &id : jobs)
				cancel ? target->cancelTask(QString::fromStdString(id)) : target->retryTask(QString::fromStdString(id));
			if(converter)
				for(const std::string &id : conversions)
					cancel ? converter->cancelConversion(QString::fromStdString(id))
						   : converter->retryConversion(QString::fromStdString(id));
		}, Qt::QueuedConnection);
	};
	// Looking at the files may go on after this object is gone: only `then` uses it.
	using Answer = WebRemoteServer::LibraryAnswer;
	backend.send = [this, shared = shared_, target](const std::string &console, const std::vector<std::string> &paths,
					   bool install, const std::string &directory) {
		const auto refused = [](const std::string &why) { return Answer { Answer::Result::Question, "refused", why, -1, {} }; };
		if(!install && !shared->ftpAvailable.load())
			return refused("FTP is not running on the console");
		// The packages, one by one, so that each keeps the rules, a folder's too: also
		// those of a copy, when the queue installs what it copied.
		std::vector<library::InstallPackage> packages;
		QStringList files, list;
		for(const std::string &path : install || shared->installsCopies.load() ? paths : std::vector<std::string>())
		{
			const QFileInfo info(QString::fromStdString(path));
			QStringList found { info.filePath() };
			if(info.isDir())
			{
				found.clear();
				for(QDirIterator it(info.filePath(), { QStringLiteral("*.pkg") }, QDir::Files, QDirIterator::Subdirectories);
					it.hasNext();)
					found << it.next();
			}
			for(const QString &file : found)
			{
				library::SharedItem item;
				if(!library::inspectFile(file.toStdString(), &item))
					continue;
				packages.push_back(library::packageOf(item));
				files << file;
			}
		}
		if(install && packages.empty())
			return refused("not a package that can be installed");
		// A copy goes as it is, so all of it or nothing.
		const library::PhoneLibrary::Taken taken = shared->library.take(console, packages, !install);
		if(!taken.error.empty())
			return refused(taken.error);
		if(install)
			for(const size_t place : taken.goes)
				list << files[static_cast<int>(place)];
		else
			for(const std::string &path : paths)
				list << QString::fromStdString(path);
		const QString folder = QString::fromStdString(directory);
		// The same entry point as files dropped on the window: the same
		// checks, the same conflict questions, the same queue.
		const auto add = [this, target, list, install, folder, console]() {
			if(target && stillOn(console))
				target->addPaths(list, install ? 0 : 1, folder);
		};
		return Answer { Answer::Result::Accepted, "", "", -1,
			[this, add]() { QMetaObject::invokeMethod(this, add, Qt::QueuedConnection); } };
	};
	// What a received file says it is: read once, and again only when it grows.
	backend.aboutUpload = [shared = shared_, seen = std::make_shared<Received>()](const WebRemoteServer::Upload &upload) {
		Json about = Json::makeObject();
		if(upload.folder || !upload.hasPkg)
			return about;
		library::InstallPackage package;
		{
			std::lock_guard<std::mutex> lock(seen->mutex);
			auto known = seen->packages.find(upload.id);
			if(known == seen->packages.end() || known->second.first != upload.bytes)
			{
				library::SharedItem item;
				library::inspectFile(upload.path, &item);
				known = seen->packages.insert_or_assign(upload.id, std::make_pair(upload.bytes, library::packageOf(item))).first;
			}
			package = known->second.second;
		}
		if(package.kind.empty())
			return about;
		const auto [refusal, game] = shared->library.stands(package);
		about.set("title", Json::fromString(package.title));
		about.set("titleId", Json::fromString(package.titleId));
		about.set("kind", Json::fromString(package.kind));
		about.set("version", Json::fromString(package.version));
		about.set("platform", Json::fromString(package.platform));
		about.set("action", Json::fromString("install"));
		about.set("refusal", Json::fromString(refusal));
		about.set("game", Json::fromString(game));
		return about;
	};
	backend.library = [shared = shared_]() { return shared->library.listing(); };
	backend.librarySummary = [shared = shared_]() {
		Json value = shared->library.summary();
		Json rev = Json::makeObject(); // one for each place the page can show
		rev.set("pc", value["rev"]);
		value.set("rev", rev);
		return value;
	};
	backend.libraryCover = [shared = shared_](const std::string &id, std::string *bytes, std::string *version) {
		return shared->folders.cover(id, bytes, version);
	};
	backend.installShared = [this, shared = shared_, target, converter](const std::string &console,
								const std::vector<std::string> &items) {
		const library::PhoneLibrary::Order order = shared->library.order(console, items);
		if(!order.error.empty())
			return Answer { order.unknown ? Answer::Result::Unknown : Answer::Result::Question, "refused", order.error, -1, {} };
		QStringList packages, discs;
		for(const library::SharedItem &item : order.goes)
			(item.action == "convert" ? discs : packages) << QString::fromStdString(item.path);
		// The same entry points as in the window: the same checks, the same queue.
		const auto send = [this, target, converter, packages, discs, console]() {
			if(!stillOn(console))
				return;
			if(target && !packages.isEmpty())
				target->addPaths(packages, 0);
			if(converter)
				for(const QString &disc : discs)
					converter->convertFile(disc, true);
		};
		return Answer { Answer::Result::Accepted, "", "", static_cast<int>(order.goes.size()),
			[this, send]() { QMetaObject::invokeMethod(this, send, Qt::QueuedConnection); } };
	};
	server_.setBackend(backend);
	readWaitMs_ = kArrivalsMs;
	worker_ = std::thread([this]() { work(); });

	snapshotTimer_.setInterval(500);
	connect(&snapshotTimer_, &QTimer::timeout, this, &WebRemoteController::turn);
	// A job is seen as it comes in, also with nobody looking: else, once over, it would say nothing of the console.
	connect(app_->queue(), &QueueModel::countChanged, this, [this]() { refreshLibrary(app_->queue()->rows()); });
	followSettings();
	connect(app_, &AppController::settingsChanged, this, &WebRemoteController::followSettings);
	// Another console may be on another network: the server follows it.
	connect(app_, &AppController::settingsChanged, this, &WebRemoteController::followAddress);
	// And this PC may get another address, or its first one, at any moment.
	addressTimer_.setInterval(2000);
	connect(&addressTimer_, &QTimer::timeout, this, &WebRemoteController::followAddress);
	// Something may have been taken off the console, by whoever in this app.
	const auto changed = [this]() {
		readSoon_ = true;
		readWaitMs_ = kArrivalsMs;
	};
	connect(app_, &AppController::jobFinished, this, changed);
	connect(app_, &AppController::consoleJobEnded, this, changed);
	connect(library_, &LibraryController::finished, this, changed);
	if(enabled())
		restart();
}

WebRemoteController::~WebRemoteController()
{
	server_.stop();
	{
		std::lock_guard<std::mutex> lock(workMutex_);
		ending_ = true;
		stopCovers_.store(true);
	}
	stopReading();
	cancelScan_.store(true);
	workWake_.notify_all();
	worker_.join();
}

void WebRemoteController::stopReading()
{
	std::lock_guard<std::mutex> lock(workMutex_);
	cancelRead_.store(true);
	if(readClient_)
		readClient_->stop();
}

void WebRemoteController::work()
{
	for(;;)
	{
		bool scan = false, read = false, covers = false;
		std::string console;
		std::unique_ptr<FtpClient> ftp;
		{
			std::unique_lock<std::mutex> lock(workMutex_);
			workWake_.wait(lock, [this]() { return ending_ || scan_ || read_ || (covers_ && !session_); });
			if(ending_)
				return;
			scan = std::exchange(scan_, false);
			if(scan)
				cancelScan_.store(false);
			read = std::exchange(read_, false);
			covers = covers_ && !session_;
			covers_ = covers_ && session_;
			stopCovers_.store(session_);
			console = readConsole_;
			if(read)
			{
				ftp = std::make_unique<FtpClient>(readFrom_);
				readClient_ = ftp.get();
				cancelRead_.store(false);
			}
		}
		// First: a moment, where reading a console may take minutes.
		if(scan)
		{
			shared_->afresh->store(true);
			shared_->folders.scan(&cancelScan_);
			shared_->library.refresh();
		}
		if(read)
		{
			int64_t freeBytes = -1;
			const auto titles = library::readWholeConsole(*ftp, &cancelRead_, &freeBytes);
			{
				std::lock_guard<std::mutex> lock(workMutex_);
				readClient_ = nullptr;
			}
			const bool stopped = cancelRead_.load();
			// One that failed says nothing: what was read before stands.
			if(!stopped && titles)
				shared_->library.setInstalled(console, titles, freeBytes);
			// This thread is waited for before the object goes.
			QMetaObject::invokeMethod(this, [this, stopped, failed = !titles]() {
				reading_ = false;
				readSoon_ = readSoon_ || failed;
				if(stopped)
					readAge_.invalidate(); // once more, when it is not in the way
			}, Qt::QueuedConnection);
		}
		shared_->library.refresh();
		if(scan || covers)
			findCovers(covers); // last: it may wait for the network
	}
}

void WebRemoteController::setCoverFinder(CoverFinder finder)
{
	std::lock_guard<std::mutex> lock(workMutex_);
	coverFinder_ = std::move(finder);
}

void WebRemoteController::turn()
{
	if(running())
		refreshSnapshot();
	else
		refreshLibrary(app_->queue()->rows());
	const auto now = std::make_pair(shared_->library.changes(), shared_->library.room());
	if(now == told_)
		return;
	told_ = now;
	emit recordChanged();
}

void WebRemoteController::setWindowLooks(bool looks)
{
	if(looks == windowLooks_)
		return;
	if(looks)
		turn(); // what ended with nobody looking has not had the time to be read
	windowLooks_ = looks;
	if(looks)
	{
		turn();
		snapshotTimer_.start();
	}
	else if(!running())
		snapshotTimer_.stop();
}

void WebRemoteController::consoleRead(const std::string &address,
	std::shared_ptr<const std::vector<library::InstalledTitle>> titles, int64_t freeBytes)
{
	if(address != app_->settings().consoleAddress)
		return;
	followSettings();
	if(titles)
	{
		shared_->library.setInstalled(console_, std::move(titles), freeBytes);
		readAge_.start();
	}
	else
		readSoon_ = true;
	if(windowLooks_)
		turn();
}

// Asked right after the console was changed too, before the next turn.
std::vector<library::GameParts> WebRemoteController::gamesOf(const std::vector<library::NamedPackage> &packages)
{
	followSettings();
	return shared_->library.games(packages);
}

std::string WebRemoteController::refusalOf(const library::InstallPackage &package)
{
	followSettings();
	return shared_->library.refusal(package);
}

bool WebRemoteController::knowsConsole()
{
	followSettings();
	return shared_->library.known();
}

std::string WebRemoteController::whyNotAgain(const QString &taskId)
{
	followSettings();
	refreshLibrary(app_->queue()->rows());
	return shared_->library.whyNotAgain(taskId.toStdString());
}

void WebRemoteController::readAgain()
{
	readNow_ = readSoon_ = true;
	readAge_.invalidate();
	turn();
}

library::PhoneLibrary::Taken WebRemoteController::take(const std::vector<library::InstallPackage> &packages)
{
	followSettings();
	return shared_->library.take(console_, packages);
}

bool WebRemoteController::phoneLooks() const
{
	const int64_t asked = askedAtMs_.load();
	return asked > 0 && monotonicMillis() - asked < kLookingMs;
}

void WebRemoteController::findCovers(bool online)
{
	CoverFinder finder;
	{
		std::lock_guard<std::mutex> lock(workMutex_);
		finder = coverFinder_;
	}
	if(!finder)
		return;
	std::vector<std::pair<std::string, std::string>> found;
	auto told = std::chrono::steady_clock::now();
	// A few at a time: with each telling the phones read the list again.
	const auto tell = [&]() {
		if(found.empty())
			return;
		shared_->folders.setCovers(found);
		shared_->library.refresh();
		found.clear();
		told = std::chrono::steady_clock::now();
	};
	std::vector<library::SharedItem> missing;
	for(library::SharedItem &item : shared_->folders.items())
	{
		std::string file;
		if(!item.cover.empty() || item.titleId.empty())
			continue;
		finder(item.platform, item.titleId, nullptr, &file);
		if(!file.empty())
			found.emplace_back(item.id, file);
		else
			missing.push_back(std::move(item));
	}
	tell();
	if(!online)
		return;
	// As the phones list them: what is on their screens comes first.
	std::sort(missing.begin(), missing.end(),
		[](const library::SharedItem &a, const library::SharedItem &b) { return toLower(a.title) < toLower(b.title); });
	for(const library::SharedItem &item : missing)
	{
		if(!phoneLooks())
			break; // nobody waits for the rest: with the next scan
		std::string file;
		const bool asked = !stopCovers_.load() && finder(item.platform, item.titleId, &stopCovers_, &file);
		if(!file.empty())
			found.emplace_back(item.id, file);
		if(stopCovers_.load())
		{
			std::lock_guard<std::mutex> lock(workMutex_);
			covers_ = true; // the rest after what goes first
			break;
		}
		if(!asked)
			break; // no network: with the next scan
		if(std::chrono::steady_clock::now() - told > std::chrono::seconds(2))
			tell();
	}
	tell();
}

std::string WebRemoteController::consoleId() const
{
	const std::string &address = app_->settings().consoleAddress;
	return address.empty() ? std::string() : sha256Hex(idSalt_ + address).substr(0, 8);
}

// Asked on the interface thread, right before something goes: the console may
// have been changed since the phone was told that it would.
bool WebRemoteController::stillOn(const std::string &console) const
{
	if(console == consoleId())
		return true;
	logWarning("Phone page: nothing was sent, the console in use changed meanwhile.");
	return false;
}

// What a phone may do, on which console and with what of this PC, from the next
// request on: never what it was half a second ago.
void WebRemoteController::followSettings()
{
	const Settings &settings = app_->settings();
	server_.setPermissions(WebRemoteServer::permissionsOf(settings.webPermissions));
	shared_->installsCopies.store(settings.installAfterUpload);
	if(settings.webSharedFolders != sharedFolders_)
	{
		sharedFolders_ = settings.webSharedFolders;
		shared_->folders.setFolders(sharedFolders_);
		cancelScan_.store(true); // of the others
		stopCovers_.store(true);
		stopReading();
		scanSoon_ = true;
	}
	library::PhoneLibrary::Console console;
	console.id = consoleId();
	console.platform = app_->activeConsoleType();
	console.on = !console.id.empty() && !app_->consoleAway();
	if(console.id != console_)
	{
		console_ = console.id;
		readAge_.invalidate();
		readWaitMs_ = kArrivalsMs;
		stopReading(); // it is of the other one
	}
	consoleOn_ = console.on;
	shared_->library.setConsole(console);
}

void WebRemoteController::refreshLibrary(const QVariantList &rows)
{
	followSettings(); // whether the console is on is no setting
	const Settings &settings = app_->settings();

	// What installs something: from here, from the console, once copied there,
	// or once converted.
	using Job = library::PhoneLibrary::Job;
	std::vector<Job> jobs;
	std::set<std::string> installs, ofOthers;
	bool installing = false, copying = false;
	for(const QVariant &entry : rows)
	{
		const QVariantMap row = entry.toMap();
		const QString state = row.value(QStringLiteral("state")).toString();
		const bool active = row.value(QStringLiteral("active")).toBool();
		const QString taskId = row.value(QStringLiteral("taskId")).toString();
		const std::string id = taskId.toStdString();
		if(app_->isOfAnotherConsole(taskId))
		{
			ofOthers.insert(id); // it says nothing of what this one has, or will have
			continue;
		}
		Job job { id, packageOfJob(row), Job::State::Open };
		const bool copy = !row.value(QStringLiteral("install")).toBool();
		copying = copying || (copy && active);
		if(onlyCopied(row, settings.installAfterUpload))
			continue;
		installing = installing || active;
		if(jobEnded(state))
			job.state = state == QLatin1String("completed") ? Job::State::Done : Job::State::Failed;
		installs.insert(id);
		jobs.push_back(std::move(job));
	}
	// Copies that wait for an answer about their name: asked for already, for as long as that takes.
	std::map<QString, library::InstallPackage> asked;
	for(const QString &file : settings.installAfterUpload ? app_->aboutToUpload() : QStringList())
	{
		if(const auto read = asked_.find(file); read != asked_.end())
		{
			asked.insert(*read);
			continue;
		}
		library::SharedItem item;
		if(library::inspectFile(file.toStdString(), &item))
			asked.emplace(file, library::packageOf(item));
	}
	asked_ = std::move(asked);
	for(const auto &[file, package] : asked_)
		jobs.push_back({ "asked-" + file.toStdString(), package, Job::State::Open });
	for(const QVariant &entry : games_->conversions())
	{
		const QVariantMap one = entry.toMap();
		const QString state = one.value(QStringLiteral("state")).toString();
		if(!one.value(QStringLiteral("install")).toBool() || state == QLatin1String("done")) // its package goes on by itself
			continue;
		Job job;
		job.state = jobEnded(state) ? Job::State::Failed : Job::State::Open;
		job.id = kConversion + one.value(QStringLiteral("id")).toString().toStdString();
		job.package.kind = "disc";
		job.package.titleId = one.value(QStringLiteral("serial")).toString().remove(QLatin1Char('-')).toStdString();
		job.package.title = one.value(QStringLiteral("title")).toString().toStdString();
		job.package.size = static_cast<int64_t>(one.value(QStringLiteral("size")).toDouble());
		installs.insert(job.id);
		jobs.push_back(std::move(job));
	}
	{
		std::lock_guard<std::mutex> lock(snapshotMutex_);
		installs_ = std::move(installs);
		ofOthers_ = std::move(ofOthers);
	}

	// Never in the way of a session, nor of a file on its way over the same FTP.
	const bool inTheWay = app_->streaming() || copying || installing;
	if(reading_ && (app_->streaming() || copying))
		stopReading();
	const bool phone = server_.running() && phoneLooks(), looking = phone || windowLooks_;
	const bool opened = phone && !looking_;
	looking_ = phone;
	shared_->library.setJobs(jobs, looking && !inTheWay);
	// By itself only with the disk and the network free. A phone that comes back, or a
	// folder just chosen: at once, also during a long queue or a session.
	const bool soon = scanSoon_ || opened;
	{
		std::lock_guard<std::mutex> lock(workMutex_);
		const bool ended = session_ && !app_->streaming();
		session_ = app_->streaming();
		if(session_)
			stopCovers_.store(true);
		if(ended)
			workWake_.notify_all();
	}
	if(!looking && !soon && !readNow_)
		return;
	if(soon)
		scanSoon_ = false;
	const bool scan = soon || (phone && !inTheWay && (!scanAge_.isValid() || scanAge_.elapsed() > kScanAgainMs));
	const bool waited = reading_ || readSoon_ || shared_->library.arrivals();
	if(!waited)
		readWaitMs_ = kArrivalsMs;
	// Never read yet: the window does it for its own list (consoleRead).
	const bool read = (looking || readNow_) && !reading_ && !inTheWay && !console_.empty() && app_->canUseFtp()
		&& (readAge_.isValid() ? readAge_.elapsed() > (waited ? readWaitMs_ : kReadAgainMs) : phone || waited);
	if(!scan && !read)
		return;
	{
		std::lock_guard<std::mutex> lock(workMutex_);
		if(scan)
		{
			scan_ = true;
			covers_ = covers_ || phone; // nothing is asked outside this PC for nobody
		}
		if(read)
		{
			read_ = true;
			readConsole_ = console_;
			readFrom_ = app_->ftpClientConfigFor(settings.consoleAddress);
			readFrom_.maxRetries = 1; // it is asked again later
			readFrom_.maxConnections = 1;
		}
		stopCovers_.store(true); // this goes first
	}
	workWake_.notify_all();
	if(scan)
		scanAge_.start();
	if(read)
	{
		reading_ = true;
		readSoon_ = readNow_ = false;
		// Longer each time it does not settle what is waited for.
		readWaitMs_ = std::min(readWaitMs_ * 2, kReadAgainMs);
		readAge_.start();
	}
}

static void wearCover(const library::PhoneLibrary::Face &face, Json *task)
{
	if(face.cover.empty())
		return;
	Json cover = Json::makeObject();
	cover.set("id", Json::fromString(face.id));
	cover.set("cover", Json::fromString(face.cover));
	task->set("cover", cover);
}

void WebRemoteController::describe(const QVariantMap &row, Json *task) const
{
	const library::InstallPackage package = packageOfJob(row);
	const QString state = row.value(QStringLiteral("state")).toString();
	const library::PhoneLibrary::Face face = shared_->library.face(package.titleId);
	task->set("kind", Json::fromString(package.kind));
	task->set("version", Json::fromString(package.version));
	task->set("game", Json::fromString(!face.title.empty() || package.kind == "addon" ? face.title : package.title));
	wearCover(face, task);
	task->set("bytes", Json::fromInt(package.size));
	task->set("etaSeconds", Json::fromInt(row.value(QStringLiteral("etaSeconds")).toLongLong()));
	// A pause does not stop the job under way: that one is not said to be paused.
	task->set("paused", Json::fromBool(app_->queuePaused() && state == QLatin1String("pending")));
	const std::string id = row.value(QStringLiteral("taskId")).toString().toStdString();
	if(jobEnded(state) && app_->isOfAnotherConsole(QString::fromStdString(id)))
		task->set("again", Json::fromBool(false));
	const std::string order = shared_->library.orderOf(id); // empty for what installs nothing
	if(order.empty())
		return;
	task->set("order", Json::fromString(order));
	if(jobEnded(state) && state != QLatin1String("completed"))
		task->set("again", Json::fromBool(shared_->library.again(id)));
}

bool WebRemoteController::enabled() const { return app_->settings().webRemoteEnabled; }

QString WebRemoteController::url() const
{
	return running() ? QString::fromStdString(server_.url()) : QString();
}

QString WebRemoteController::urlCode() const
{
	const auto modules = qrCode(url().toStdString());
	if(!running() || address_.empty() || address_ == "127.0.0.1" || modules.empty())
		return QString();
	constexpr int kQuiet = 4; // modules, by the standard
	const int size = static_cast<int>(modules.size());
	QImage image(size + 2 * kQuiet, size + 2 * kQuiet, QImage::Format_Grayscale8);
	image.fill(Qt::white);
	for(int y = 0; y < size; ++y)
		for(int x = 0; x < size; ++x)
			if(modules[y][x])
				image.setPixelColor(x + kQuiet, y + kQuiet, Qt::black);
	QBuffer png;
	png.open(QIODevice::WriteOnly);
	image.save(&png, "PNG");
	return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.data().toBase64());
}

QString WebRemoteController::pairingCode() const
{
	return running() ? QString::fromStdString(server_.pairingCode()) : QString();
}

QString WebRemoteController::incomingDirectory() const
{
	const std::string &chosen = app_->settings().webIncomingDirectory;
	if(!chosen.empty())
		return QString::fromStdString(chosen);
	return QDir(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation))
		.filePath(QStringLiteral("OrbisLink phone uploads"));
}

int WebRemoteController::maxUploadGiB() const
{
	return static_cast<int>(std::max<int64_t>(1, app_->settings().webMaxUploadMiB / 1024));
}

std::string WebRemoteController::chooseBindAddress() const
{
	// The interface the console server uses: the one on the console's network.
	const Settings &settings = app_->settings();
	if(!settings.httpBindAddress.empty())
		return settings.httpBindAddress;
	std::string address;
	try
	{
		address = localAddressForConsole(settings.consoleAddress);
	}
	catch(...)
	{
	}
	return address;
}

std::string WebRemoteController::addressSettings() const
{
	return app_->settings().httpBindAddress + "|" + app_->settings().consoleAddress;
}

void WebRemoteController::followAddress()
{
	if(!addressTimer_.isActive())
		return; // the page is off
	std::string address = chooseBindAddress();
	const bool asked = boundBy_ != addressSettings(); // another console, or another address: at once
	if(!address.empty() && address != boundFor_ && !boundFor_.empty() && !asked)
	{
		const std::string best = address;
		try
		{
			address = followedAddress(boundFor_, best, app_->settings().consoleAddress, localInterfaces());
		}
		catch(...)
		{
			return;
		}
		if(!address.empty())
			out_.invalidate();
		else if(!out_.isValid())
			out_.start();
		else if(out_.elapsed() >= kNetworkOutMs)
			address = best;
	}
	else
		out_.invalidate();
	if(!address.empty() && address != boundFor_)
	{
		restart();
		return;
	}
	if(!address.empty())
		boundBy_ = addressSettings();
	// Off the network, or back on it with the same address: the server stays,
	// so that a Wi-Fi that fails for a moment does not make the phones pair again.
	if(address == address_)
		return;
	address_ = address;
	emit changed();
}

void WebRemoteController::restart()
{
	server_.stop();
	snapshotTimer_.stop();
	askedAtMs_.store(0); // nobody looks until one asks again
	addressTimer_.stop();
	error_.clear();
	if(enabled())
	{
		addressTimer_.start();
		WebRemoteServer::Config config;
		config.bindAddress = address_ = boundFor_ = chooseBindAddress(); // empty: this PC only
		boundBy_ = addressSettings();
		out_.invalidate();
		config.port = app_->settings().webRemotePort;
		config.incomingDirectory = QDir::toNativeSeparators(incomingDirectory()).toStdString();
		// In 64-bit bytes, from at most 1 TiB (the settings keep it there too).
		config.maxUploadBytes =
			std::clamp<int64_t>(app_->settings().webMaxUploadMiB, 1, kMaxUploadMiB) * int64_t(1024) * 1024;
		refreshSnapshot();
		std::string message;
		if(server_.start(config, &message))
			snapshotTimer_.start();
		else
			error_ = tr("The phone page did not start: %1").arg(QString::fromStdString(message));
	}
	if(windowLooks_)
		snapshotTimer_.start();
	if(deviceCount_ != 0)
	{
		deviceCount_ = 0;
		emit devicesChanged();
	}
	emit changed();
}

void WebRemoteController::setEnabled(bool on)
{
	if(on == enabled())
		return;
	app_->updateSettings([on](Settings &settings) { settings.webRemoteEnabled = on; });
	restart();
}

void WebRemoteController::rotateCode()
{
	if(!running())
		return;
	server_.rotatePairingCode();
	emit changed();
}

void WebRemoteController::disconnectDevices()
{
	server_.revokeAllSessions();
	refreshSnapshot();
}

void WebRemoteController::setIncomingDirectory(const QString &path)
{
	QString local = path;
	if(local.startsWith(QStringLiteral("file:")))
		local = QUrl(local).toLocalFile();
	app_->updateSettings([local](Settings &settings) { settings.webIncomingDirectory = local.toStdString(); });
	if(running())
		restart();
	else
		emit changed();
}

void WebRemoteController::setMaxUploadGiB(int gib)
{
	const int64_t mib = std::clamp<int64_t>(gib, 1, kMaxUploadMiB / 1024) * 1024;
	app_->updateSettings([mib](Settings &settings) { settings.webMaxUploadMiB = mib; });
	if(running())
		restart();
	else
		emit changed();
}

bool WebRemoteController::libraryAllowed() const
{
	const std::vector<std::string> &may = app_->settings().webPermissions;
	return std::find(may.begin(), may.end(), "library") != may.end();
}

void WebRemoteController::setLibraryAllowed(bool on)
{
	if(on == libraryAllowed())
		return;
	app_->updateSettings([on](Settings &settings) {
		std::vector<std::string> &may = settings.webPermissions;
		may.erase(std::remove(may.begin(), may.end(), "library"), may.end());
		if(on)
			may.push_back("library");
	});
	emit changed();
}

void WebRemoteController::openIncomingFolder() const
{
	QDir().mkpath(incomingDirectory());
	app_->openLocalFolder(incomingDirectory());
}

QStringList WebRemoteController::sharedFolders() const
{
	QStringList folders;
	for(const std::string &folder : app_->settings().webSharedFolders)
		folders << QString::fromStdString(folder);
	return folders;
}

void WebRemoteController::addSharedFolder(const QString &path)
{
	const QUrl url(path);
	const QString local = QDir::cleanPath(url.isLocalFile() ? url.toLocalFile() : path);
	if(!QFileInfo(local).isDir() || sharedFolders().contains(local))
		return;
	app_->updateSettings([local](Settings &settings) { settings.webSharedFolders.push_back(local.toStdString()); });
	emit changed();
}

void WebRemoteController::removeSharedFolder(const QString &path)
{
	app_->updateSettings([path](Settings &settings) {
		std::vector<std::string> &folders = settings.webSharedFolders;
		folders.erase(std::remove(folders.begin(), folders.end(), path.toStdString()), folders.end());
	});
	emit changed();
}

Json WebRemoteController::snapshot() const
{
	std::lock_guard<std::mutex> lock(snapshotMutex_);
	return snapshot_;
}

void WebRemoteController::refreshSnapshot()
{
	// What the window shows, as plain data for the page.
	Json value = Json::makeObject();
	Json console = Json::makeObject();
	console.set("name", fromString(app_->consoleName()));
	console.set("address", fromString(app_->consoleAddress()));
	const QVariantList rows = app_->queue()->rows();
	refreshLibrary(rows);
	console.set("id", Json::fromString(console_));
	console.set("on", Json::fromBool(consoleOn_));
	const int64_t room = shared_->library.room();
	if(room >= 0)
		console.set("free", Json::fromInt(room));
	console.set("type", Json::fromString(app_->activeConsoleType()));
	value.set("console", console);

	Json services = Json::makeObject();
	auto service = [](const QString &state, const QString &hint) {
		Json item = Json::makeObject();
		item.set("state", fromString(state));
		item.set("hint", fromString(hint));
		return item;
	};
	services.set("remotePlay", service(app_->remotePlayState(), app_->remotePlayHint()));
	services.set("ftp", service(app_->ftpState(), app_->ftpHint()));
	services.set("installer", service(app_->installerState(), app_->installerHint()));
	value.set("services", services);
	shared_->ftpAvailable.store(app_->canUseFtp());
	value.set("canUseFtp", Json::fromBool(app_->canUseFtp()));
	value.set("queuePaused", Json::fromBool(app_->queuePaused()));
	value.set("pauseReason", fromString(app_->pauseReason()));
	value.set("waitingForInstaller", Json::fromBool(app_->waitingForInstaller()));
	value.set("uploadDirectory", Json::fromString(app_->settings().ftpUploadDirectory));
	value.set("statusMessage", fromString(app_->statusMessage()));

	// The queue as the panel has it: waiting and running tasks, then the
	// history it keeps. No icons: they are large and would go every second.
	Json active = Json::makeArray();
	Json history = Json::makeArray();
	for(const QVariant &entry : rows)
	{
		const QVariantMap row = entry.toMap();
		if(row.value(QStringLiteral("superseded")).toBool())
			continue;
		Json task = Json::makeObject();
		const QString state = row.value(QStringLiteral("state")).toString();
		task.set("id", fromString(row.value(QStringLiteral("taskId")).toString()));
		task.set("title", fromString(row.value(QStringLiteral("title")).toString()));
		task.set("titleId", fromString(row.value(QStringLiteral("titleId")).toString()));
		task.set("state", fromString(state));
		task.set("stateLabel", fromString(row.value(QStringLiteral("stateLabel")).toString()));
		task.set("percent", Json::fromDouble(row.value(QStringLiteral("percent")).toDouble()));
		task.set("sizeText", fromString(row.value(QStringLiteral("sizeText")).toString()));
		task.set("speedText", fromString(row.value(QStringLiteral("speedText")).toString()));
		task.set("etaText", fromString(row.value(QStringLiteral("etaText")).toString()));
		task.set("message", fromString(row.value(QStringLiteral("message")).toString()));
		task.set("install", Json::fromBool(row.value(QStringLiteral("install")).toBool()));
		task.set("active", Json::fromBool(row.value(QStringLiteral("active")).toBool()));
		describe(row, &task);
		(jobEnded(state) ? history : active).push(task);
	}
	// The discs being converted here: what comes of each goes into the queue after.
	for(const QVariant &entry : games_->conversions())
	{
		const QVariantMap one = entry.toMap();
		const QString state = one.value(QStringLiteral("state")).toString();
		const bool converting = state == QLatin1String("converting");
		if(state == QLatin1String("done"))
			continue;
		const bool stopped = jobEnded(state);
		const std::string id = kConversion + one.value(QStringLiteral("id")).toString().toStdString();
		Json task = Json::makeObject();
		task.set("id", Json::fromString(id));
		task.set("title", fromString(one.value(QStringLiteral("title")).toString()));
		task.set("titleId", fromString(one.value(QStringLiteral("serial")).toString().remove(QLatin1Char('-'))));
		task.set("kind", fromString(one.value(QStringLiteral("platform")).toString()));
		wearCover(shared_->library.face(task["titleId"].toString()), &task);
		task.set("state", converting ? Json::fromString("converting") : stopped ? fromString(state) : Json::fromString("pending"));
		task.set("percent", Json::fromDouble(one.value(QStringLiteral("percent")).toDouble()));
		task.set("speedText", fromString(one.value(QStringLiteral("speedText")).toString()));
		task.set("bytes", Json::fromInt(static_cast<int64_t>(one.value(QStringLiteral("size")).toDouble())));
		task.set("convert", Json::fromBool(true));
		task.set("install", Json::fromBool(one.value(QStringLiteral("install")).toBool()));
		task.set("active", Json::fromBool(converting));
		const std::string order = shared_->library.orderOf(id);
		if(!order.empty())
			task.set("order", Json::fromString(order));
		if(stopped)
		{
			task.set("message", fromString(one.value(QStringLiteral("message")).toString()));
			// One that needs its password is tried again in the window, where it is asked.
			task.set("again", Json::fromBool(!one.value(QStringLiteral("needsPassword")).toBool()
				&& (order.empty() || shared_->library.again(id))));
		}
		(stopped ? history : active).push(task);
	}
	value.set("queue", active);
	value.set("history", history);
	{
		std::lock_guard<std::mutex> lock(snapshotMutex_);
		snapshot_ = value;
	}
	const int devices = server_.running() ? server_.sessionCount() : 0;
	if(devices != deviceCount_)
	{
		deviceCount_ = devices;
		emit devicesChanged();
	}
}

} // namespace orbislink
