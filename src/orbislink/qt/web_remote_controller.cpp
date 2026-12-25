// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/web_remote_controller.h"

#include "orbislink/common/util.h"
#include "orbislink/library/shelf.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/games_controller.h"
#include "orbislink/qt/queue_model.h"
#include "orbislink/update/sha256.h"

#ifdef ORBISLINK_HAS_FPKG
#include "orbislink/fpkg/disc_scanner.h"
#endif

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
#include <QStandardPaths>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>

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

library::SharedFolders::DiscReader discReader()
{
#ifdef ORBISLINK_HAS_FPKG
	return [](const std::string &path, library::SharedItem *item) {
		const fpkg::DiscInfo disc = fpkg::inspectDisc(path);
		if(disc.platform.empty())
			return false;
		item->path = disc.path;
		item->title = disc.title;
		item->titleId = disc.titleId;
		item->platform = disc.platform;
		return true;
	};
#else
	return {};
#endif
}

// A job of the queue, as the rules of what goes to a console see it.
library::InstallPackage packageOf(const QVariantMap &row)
{
	const auto text = [&row](const char *key) { return row.value(QLatin1String(key)).toString().toStdString(); };
	library::InstallPackage package;
	package.kind = text("kind");
	package.titleId = text("titleId");
	package.title = text("title");
	package.version = text("version");
	package.label = text("label");
	package.size = static_cast<int64_t>(row.value(QStringLiteral("totalBytes")).toDouble());
	return package;
}

bool ended(const QString &state)
{
	return state == QLatin1String("completed") || state == QLatin1String("error") || state == QLatin1String("cancelled");
}

Json fromString(const QString &text) { return Json::fromString(text.toStdString()); }

} // namespace

WebRemoteController::WebRemoteController(AppController *app, GamesController *games, QObject *parent)
	: QObject(parent), app_(app), games_(games), shared_(std::make_shared<Shared>(discReader())), idSalt_(randomToken()),
	  snapshot_(Json::makeObject())
{
	server_.setAssets(loadAssets());

	WebRemoteServer::Backend backend;
	backend.state = [this]() { return snapshot(); };
	// Asked from the server's threads: done on the UI thread, as a click on
	// the queue panel would.
	const QPointer<AppController> target(app_);
	backend.queueAction = [target](const std::string &action, const std::string &id, std::string *) {
		const QString taskId = QString::fromStdString(id);
		const QString name = QString::fromStdString(action);
		return QMetaObject::invokeMethod(target.data(), [target, name, taskId]() {
			if(!target)
				return;
			if(name == QLatin1String("cancel"))
				target->cancelTask(taskId);
			else if(name == QLatin1String("retry"))
				target->retryTask(taskId);
			else if(name == QLatin1String("pause"))
				target->pauseQueue();
			else if(name == QLatin1String("resume"))
				target->resumeQueue();
		}, Qt::QueuedConnection);
	};
	backend.send = [this, target](const std::vector<std::string> &paths, bool install, const std::string &directory,
					   std::string *error) {
		if(!install && !ftpAvailable_.load())
		{
			*error = "FTP is not running on the console";
			return false;
		}
		QStringList list;
		for(const std::string &path : paths)
			list << QString::fromStdString(path);
		const QString folder = QString::fromStdString(directory);
		// The same entry point as files dropped on the window: the same
		// checks, the same conflict questions, the same queue.
		return QMetaObject::invokeMethod(target.data(), [target, list, install, folder]() {
			if(target)
				target->addPaths(list, install ? 0 : 1, folder);
		}, Qt::QueuedConnection);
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
	const QPointer<GamesController> converter(games_);
	backend.installShared = [shared = shared_, target, converter](const std::string &console,
								const std::vector<std::string> &items) {
		using Answer = WebRemoteServer::LibraryAnswer;
		const library::PhoneLibrary::Order order = shared->library.order(console, items);
		if(!order.error.empty())
			return Answer { order.unknown ? Answer::Result::Unknown : Answer::Result::Question, "refused", order.error, -1 };
		QStringList packages, discs;
		for(const library::SharedItem &item : order.goes)
			(item.action == "convert" ? discs : packages) << QString::fromStdString(item.path);
		// The same entry points as in the window: the same checks, the same queue.
		QMetaObject::invokeMethod(target.data(), [target, converter, packages, discs]() {
			if(target && !packages.isEmpty())
				target->addPaths(packages, 0);
			if(converter)
				for(const QString &disc : discs)
					converter->convertFile(disc, true);
		}, Qt::QueuedConnection);
		return Answer { Answer::Result::Accepted, "", "", static_cast<int>(order.goes.size()) };
	};
	server_.setBackend(backend);
	worker_ = std::thread([this]() { work(); });

	snapshotTimer_.setInterval(500);
	connect(&snapshotTimer_, &QTimer::timeout, this, &WebRemoteController::refreshSnapshot);
	const auto allow = [this]() { server_.setPermissions(WebRemoteServer::permissionsOf(app_->settings().webPermissions)); };
	allow();
	connect(app_, &AppController::settingsChanged, this, allow);
	// Another console may be on another network: the server follows it.
	connect(app_, &AppController::settingsChanged, this, [this]() {
		if(enabled() && running() && chooseBindAddress() != boundFor_)
			restart();
	});
	if(enabled())
		restart();
}

WebRemoteController::~WebRemoteController()
{
	server_.stop();
	{
		std::lock_guard<std::mutex> lock(workMutex_);
		ending_ = true;
	}
	cancelWork_.store(true);
	workWake_.notify_all();
	worker_.join();
}

void WebRemoteController::work()
{
	for(;;)
	{
		bool scan = false, read = false;
		std::string console;
		FtpClient::Config from;
		{
			std::unique_lock<std::mutex> lock(workMutex_);
			workWake_.wait(lock, [this]() { return ending_ || scan_ || read_; });
			if(ending_)
				return;
			scan = std::exchange(scan_, false);
			read = std::exchange(read_, false);
			console = readConsole_;
			from = readFrom_;
		}
		if(read)
		{
			// A console that does not answer is not one with nothing on it.
			std::shared_ptr<const std::vector<library::InstalledTitle>> titles;
			FtpClient ftp(from);
			std::vector<FtpEntry> apps;
			if(ftp.list("/user/app", &apps).ok)
			{
				library::FtpSource source(ftp);
				titles = std::make_shared<const std::vector<library::InstalledTitle>>(
					library::readInstalled(source, std::string(), &cancelWork_));
			}
			if(cancelWork_.load())
				return;
			shared_->library.setInstalled(console, titles);
			// This thread is waited for before the object goes.
			QMetaObject::invokeMethod(this, [this]() { reading_ = false; }, Qt::QueuedConnection);
		}
		if(scan)
			shared_->folders.scan(&cancelWork_);
	}
}

void WebRemoteController::refreshLibrary(const QVariantList &rows)
{
	const Settings &settings = app_->settings();
	if(settings.webSharedFolders != sharedFolders_)
	{
		sharedFolders_ = settings.webSharedFolders;
		shared_->folders.setFolders(sharedFolders_);
		scanAge_.invalidate();
	}

	library::PhoneLibrary::Console console;
	if(!settings.consoleAddress.empty())
		console.id = sha256Hex(idSalt_ + settings.consoleAddress).substr(0, 8);
	for(const ConsoleEntry &entry : settings.consoles)
		if(entry.address == settings.consoleAddress)
			console.platform = entry.type;
	const QString away = QStringLiteral("unavailable");
	console.on = !console.id.empty() && !(app_->ftpState() == away && app_->installerState() == away);
	const bool other = console.id != console_;
	console_ = console.id;
	shared_->library.setConsole(console);
	if(other)
	{
		readAge_.invalidate();
		readAfter_.clear();
	}

	// What waits or is on its way; and what has just got there, until the
	// console is read again, or it would be offered in between.
	std::vector<library::InstallPackage> queued;
	QSet<QString> done;
	bool sending = false;
	for(const QVariant &entry : rows)
	{
		const QVariantMap row = entry.toMap();
		const QString state = row.value(QStringLiteral("state")).toString(), id = row.value(QStringLiteral("taskId")).toString();
		if(!row.value(QStringLiteral("install")).toBool())
		{
			sending = sending || row.value(QStringLiteral("active")).toBool();
			continue;
		}
		if(state == QLatin1String("completed"))
			done.insert(id);
		if(!ended(state) || (state == QLatin1String("completed") && !readAfter_.contains(id)))
			queued.push_back(packageOf(row));
	}
	shared_->library.setQueue(std::move(queued));

	// Only for somebody who is looking, and never in the way of a session or of
	// a file on its way there over the same FTP.
	const int devices = server_.running() ? server_.sessionCount() : 0;
	const bool arrived = devices > devicesSeen_;
	devicesSeen_ = devices;
	if(devices == 0)
		return;
	const bool scan = arrived || !scanAge_.isValid() || scanAge_.elapsed() > kScanAgainMs;
	const bool read = !reading_ && !console.id.empty() && app_->canUseFtp() && !app_->streaming() && !sending
		&& (!readAge_.isValid() || readAge_.elapsed() > kReadAgainMs || !(done - readAfter_).isEmpty());
	if(!scan && !read)
		return;
	{
		std::lock_guard<std::mutex> lock(workMutex_);
		scan_ = scan_ || scan;
		if(read)
		{
			read_ = true;
			readConsole_ = console.id;
			readFrom_ = app_->ftpClientConfigFor(settings.consoleAddress);
		}
	}
	workWake_.notify_all();
	if(scan)
		scanAge_.start();
	if(read)
	{
		reading_ = true;
		readAge_.start();
		readAfter_ = done;
	}
}

void WebRemoteController::describe(const QVariantMap &row, Json *task) const
{
	const library::InstallPackage package = packageOf(row);
	const QString state = row.value(QStringLiteral("state")).toString();
	const library::PhoneLibrary::Face face = shared_->library.face(package.titleId);
	task->set("kind", Json::fromString(package.kind));
	task->set("version", Json::fromString(package.version));
	task->set("game", Json::fromString(!face.title.empty() || package.kind == "addon" ? face.title : package.title));
	if(!face.cover.empty())
	{
		Json cover = Json::makeObject();
		cover.set("id", Json::fromString(face.id));
		cover.set("cover", Json::fromString(face.cover));
		task->set("cover", cover);
	}
	task->set("bytes", Json::fromInt(package.size));
	task->set("etaSeconds", Json::fromInt(row.value(QStringLiteral("etaSeconds")).toLongLong()));
	// A pause does not stop the job under way: that one is not said to be paused.
	task->set("paused", Json::fromBool(app_->queuePaused() && state == QLatin1String("pending")));
	if(state != QLatin1String("completed") && ended(state) && !package.kind.empty())
	{
		library::InstallPackage game = package; // tried again together with it
		game.kind = "game";
		task->set("again", Json::fromBool(shared_->library.refusal(package, { game }) == library::Refusal::None));
	}
}

bool WebRemoteController::enabled() const { return app_->settings().webRemoteEnabled; }

QString WebRemoteController::url() const
{
	return running() ? QString::fromStdString(server_.url()) : QString();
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
	return address.empty() ? std::string("127.0.0.1") : address;
}

void WebRemoteController::restart()
{
	server_.stop();
	snapshotTimer_.stop();
	error_.clear();
	if(enabled())
	{
		WebRemoteServer::Config config;
		config.bindAddress = chooseBindAddress();
		config.port = app_->settings().webRemotePort;
		config.incomingDirectory = QDir::toNativeSeparators(incomingDirectory()).toStdString();
		// In 64-bit bytes, from at most 1 TiB (the settings keep it there too).
		config.maxUploadBytes =
			std::clamp<int64_t>(app_->settings().webMaxUploadMiB, 1, kMaxUploadMiB) * int64_t(1024) * 1024;
		boundFor_ = config.bindAddress;
		refreshSnapshot();
		std::string message;
		if(server_.start(config, &message))
			snapshotTimer_.start();
		else
			error_ = tr("The phone page did not start: %1").arg(QString::fromStdString(message));
	}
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
	for(const ConsoleEntry &entry : app_->settings().consoles)
		if(entry.address == app_->settings().consoleAddress)
			console.set("type", Json::fromString(entry.type));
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
	ftpAvailable_.store(app_->canUseFtp());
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
		(ended(state) ? history : active).push(task);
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
