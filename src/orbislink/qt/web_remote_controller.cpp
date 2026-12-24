// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/web_remote_controller.h"

#include "orbislink/net/net_utils.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/queue_model.h"

#include <QDir>
#include <QFile>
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

Json fromString(const QString &text) { return Json::fromString(text.toStdString()); }

} // namespace

WebRemoteController::WebRemoteController(AppController *app, QObject *parent)
	: QObject(parent), app_(app), snapshot_(Json::makeObject())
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
	server_.setBackend(backend);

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

WebRemoteController::~WebRemoteController() { server_.stop(); }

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
	for(const QVariant &entry : app_->queue()->rows())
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
		const bool finished = state == QLatin1String("completed") || state == QLatin1String("error")
			|| state == QLatin1String("cancelled");
		(finished ? history : active).push(task);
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
