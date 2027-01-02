// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/app_controller.h"
#include "orbislink/net/link_rate.h"

#include "orbislink/library/console_library.h"
#include "orbislink/payloads/payload_catalog.h"
#include "orbislink/queue/queue_activity.h"
#include "orbislink/qt/shadowmount_control.h"

#include "orbislink/qt/backdrop.h"
#include "orbislink/qt/diagnostics.h"
#include "orbislink/qt/translate_message.h"
#ifdef ORBISLINK_HAS_STREAM
#include "orbislink/stream/chiaki_log_bridge.h"
extern "C" {
#include <libavutil/avutil.h>
}
#endif

#include "orbislink/common/installation.h"
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/remote_move.h"
#include "orbislink/common/json.h"
#include "orbislink/net/http_client.h"
#include "orbislink/net/lan_scan.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/pkg/pkg_inspector.h"
#include "orbislink/console/activator_safety.h"
#include "orbislink/shadowmount/smp_client.h"
#ifdef ORBISLINK_HAS_CONSOLE_ENV
#include "orbislink/console/compat_table.h"
#endif
#include "orbislink/update/sha256.h"
#include "orbislink/update/update_checker.h"
#ifdef ORBISLINK_HAS_TRANSFER
#	include "orbislink/transfer/transfer_names.h"
#endif

#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QColor>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QDrag>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QMetaObject>
#include <QMimeData>
#include <QPixmap>
#include <QProcess>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QUrl>
#include <QWindow>
#include <thread>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <map>
#include <mutex>
#include <numeric>
#include <set>

namespace orbislink {

namespace {

std::string asciiUpper(std::string text)
{
	for(char &c : text)
		c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
	return text;
}

} // namespace


namespace {

QString stateName(ServiceState state)
{
	switch(state)
	{
		case ServiceState::Available: return QStringLiteral("available");
		case ServiceState::Unavailable: return QStringLiteral("unavailable");
		case ServiceState::Checking: return QStringLiteral("checking");
		case ServiceState::Unknown: break;
	}
	return QStringLiteral("unknown");
}

constexpr qint64 kJailbreakKeptMs = 60000;
constexpr qint64 kJailbreakSilentGraceMs = 30000;
// From a change in a queue to it being written.
constexpr int kKeepMs = 2000;

std::string fileServerOf(const Settings &settings) { return settings.httpBindAddress + " " + std::to_string(settings.httpPort); }

} // namespace

AppController::AppController(QObject *parent)
	: QObject(parent), store_(SettingsStore::defaultSettingsPath())
{
	// Markers at each step: if this fails on some machine, the log says
	// which step it stopped at.
	qInfo("Startup: data folder");
	SettingsStore::ensureDirectory(SettingsStore::defaultDirectory());
	keepInstallationId(installationDirectory());
	qInfo("Startup: reading settings");
	store_.load(&settings_);
	prepareBackdrop();
	qInfo("Startup: working out the log path");
	const std::string coreLogPath = SettingsStore::defaultLogPath();
	qInfo("Startup: core log at %s", coreLogPath.c_str());
	Logger::instance().setLevel(settings_.debugLogging ? LogLevel::Debug : LogLevel::Info);
	qInfo("Startup: log level set");
	// Writing to the console is useless in a windowed application; the
	// file is enough.
	Logger::instance().setConsoleOutput(false);
	qInfo("Startup: opening the log file");
	if(!Logger::instance().setFile(coreLogPath))
		qWarning("Could not open %s", coreLogPath.c_str());
	qInfo("Startup: log file open");

	// Everything written to the log also goes to the diagnostics window.
	// The message arriving here is already masked.
	Logger::instance().setSink([this, life = lifeline_](LogLevel level, const std::string &message) {
		const QString levelName = QString::fromLatin1(logLevelName(level));
		const QString lineText = QString::fromStdString(message);
		life->post([this, levelName, lineText]() { emit logLine(levelName, lineText); });
	});

	qInfo("Startup: preparing the services");
	who_->setOnAnother([this, life = lifeline_](const std::string &, const std::string &why) {
		life->post([this, why]() {
			emit notify(tr("Consoles"), translateMessage(why), true);
			checkConsoleAddresses({}, true, {}); // where is the one that was there, and where was this one?
		});
	});
	connect(this, &AppController::settingsChanged, this, &AppController::knowConsoles);
	settleAgain_.setSingleShot(true);
	settleAgain_.setInterval(500);
	connect(&settleAgain_, &QTimer::timeout, this, &AppController::settle);
	// The queues are kept as they change, for an app that dies or a PC that loses power. The disk may take seconds while
	// something is copied: not waited for on this thread. A long queue takes its time to put together here: then less often.
	keepSoon_.setSingleShot(true);
	keepSoon_.setInterval(kKeepMs);
	connect(&keepSoon_, &QTimer::timeout, this, [this]() {
		if(keeping_.valid() && keeping_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
		{
			keepSoon_.start();
			return;
		}
		const int64_t began = monotonicMillis();
		if(!posts_.empty())
			keeping_ = std::async(std::launch::async,
				[queues = queuesNow(), left = oldQueueLeft_]() {
					if(saveQueues(SettingsStore::defaultQueuesPath(), queues) && left)
						takeOldQueue(SettingsStore::defaultQueuePath());
				});
		keepSoon_.setInterval(static_cast<int>(std::min<int64_t>(60000, std::max<int64_t>(kKeepMs, 50 * (monotonicMillis() - began)))));
	});
	rebuildBackends();
	qInfo("Startup: services ready");
	if(!settings_.ftpUploadDirectory.empty())
		ftpPath_ = QString::fromStdString(settings_.ftpUploadDirectory);

	// Now and then, whether each saved console is still at its address
	// (findMovedConsoles): a first look shortly after starting, then every
	// minute. A look is a knock at each saved address and a read of the
	// neighbour table; the network is only searched when one is missing.
	auto *addressTimer = new QTimer(this);
	addressTimer->setInterval(60 * 1000);
	connect(addressTimer, &QTimer::timeout, this, [this]() { checkConsoleAddresses({}, false, {}); });
	addressTimer->start();
	// A file found damaged is told once the window is there; one found later, within the minute.
	const auto tellDamagedFiles = [this]() {
		QStringList said;
		bool damaged = false;
		for(const DamagedFile &file : takeDamagedFiles())
		{
			// Again here: the settings are read before the log file is open.
			logWarning((!file.keptAs.empty() ? "Damaged: " + file.name + "; kept as " + file.keptAs
							: (file.held ? "Could not be read, so nothing is saved: " : "Missing: ") + file.name)
				+ (file.copyDay.empty() ? "" : "; using the copy from " + file.copyDay));
			const QString day = QLocale().toString(
				QDate::fromString(QString::fromStdString(file.copyDay), Qt::ISODate), QLocale::ShortFormat);
			if(file.held && !file.copyDay.empty())
				said << tr("The settings could not be read: the copy from %1 is used, and nothing you change now is saved. "
						   "Close OrbisLink and open it again.").arg(day);
			else if(file.held)
				said << tr("The settings could not be read: OrbisLink starts with the defaults, and nothing you change now "
						   "is saved. Close it and open it again.");
			else if(file.keptAs.empty())
				said << tr("The settings file was missing: the copy from %1 is used instead.").arg(day);
			else if(!file.copyDay.empty())
				said << tr("The settings were damaged: the copy from %1 is used instead.").arg(day);
			else if(file.name == baseName(store_.path()))
				said << tr("The settings were damaged and there was no good copy: OrbisLink starts with the defaults.");
			else if(file.name == "nova-devices.json")
				said << tr("The NOVA pairings were damaged: pair with each console again.");
			else
				said << tr("The Remote Play registrations were damaged: register each console again.");
			if(file.keptAs.empty())
				continue;
			damaged = true;
			said << tr("The damaged file was kept in the data folder: %1.").arg(QString::fromStdString(file.keptAs));
		}
		if(said.isEmpty())
			return;
		// The notice goes away by itself; the line at the bottom stays.
		setStatusMessage(said.join(QLatin1Char(' ')));
		emit notify(damaged ? tr("Damaged file") : tr("Settings"), statusMessage_, true);
	};
	connect(addressTimer, &QTimer::timeout, this, tellDamagedFiles);
	QTimer::singleShot(1200, this, tellDamagedFiles);
	QTimer::singleShot(20 * 1000, this, [this]() { checkConsoleAddresses({}, false, {}); });
}

AppController::~AppController()
{
	// Threads still running answer to nobody from here on, and the log
	// stops pointing at this object: a line written by a late thread would
	// otherwise post to freed memory and crash the app on its way out.
	lifeline_->cut();
	Logger::instance().setSink(nullptr);
	downloadCancel_->store(true);
	stopPosts();
}

// At work, and on none of its jobs: what a cancelled one left on the console is being taken off.
bool AppController::takingOff(const InstallQueue &queue)
{
	const std::vector<QueueTask> tasks = queue.tasks();
	return queue.atWork() && std::none_of(tasks.begin(), tasks.end(),
		[](const QueueTask &task) { return !task.isTerminal() && task.state != TaskState::Pending; });
}

bool AppController::unfinished(const InstallQueue &queue)
{
	const std::vector<QueueTask> tasks = queue.tasks();
	return std::any_of(tasks.begin(), tasks.end(), [](const QueueTask &task) { return !task.isTerminal(); });
}

bool AppController::consoleIsPs5(const std::string &address) const
{
	return std::any_of(settings_.consoles.begin(), settings_.consoles.end(),
		[&address](const ConsoleEntry &console) { return console.address == address && console.type == "ps5"; });
}

std::vector<SavedQueue> AppController::saveForNextTime()
{
	store_.save(settings_);
	return keepQueues();
}

std::vector<SavedQueue> AppController::queuesNow() const
{
	std::vector<SavedQueue> queues;
	for(const auto &[id, post] : posts_)
	{
		SavedQueue saved { post.entry, post.gone, post.queue->toJson() };
		for(const ConsoleEntry &console : settings_.consoles)
			if(console.id == id)
				saved.console = console;
		queues.push_back(std::move(saved));
	}
	return queues;
}

std::vector<SavedQueue> AppController::keepQueues()
{
	keepSoon_.stop();
	if(keeping_.valid())
		keeping_.get(); // or it could put older queues over these
	if(posts_.empty())
		return {};
	const std::vector<SavedQueue> queues = queuesNow();
	if(saveQueues(SettingsStore::defaultQueuesPath(), queues) && oldQueueLeft_)
		oldQueueLeft_ = !takeOldQueue(SettingsStore::defaultQueuePath());
	return queues;
}

void AppController::endChecks(const std::shared_ptr<ConsoleManager> &console)
{
	ending_.erase(std::remove_if(ending_.begin(), ending_.end(), [](const std::future<void> &one) {
		return one.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
	}), ending_.end());
	ending_.push_back(std::async(std::launch::async, [console]() { console->stop(); }));
}

void AppController::endActivity(const std::shared_ptr<library::ActivityKeeper> &activity)
{
	ending_.push_back(std::async(std::launch::async, [activity]() { activity->stop(); }));
}

std::vector<SavedQueue> AppController::stopPosts()
{
	saveForNextTime(); // before anything is waited for
	{
		std::vector<std::future<void>> stopping; // each may wait a second for a console that says nothing: all at once
		for(auto &[id, post] : posts_)
		{
			endChecks(post.console);
			stopping.push_back(std::async(std::launch::async, [queue = post.queue, activity = post.activity]() {
				activity->stop(); // the queue may be asking it
				queue->stop();
			}));
		}
	}
	if(httpServer_)
		httpServer_->stop();
	// As they ended up: what each was at is still to do, and what ended meanwhile is not done again.
	const std::vector<SavedQueue> queues = saveForNextTime();
	posts_.clear();
	return queues;
}

void AppController::rebuildBackends()
{
	// They go on as they were, and not as the file has them: when it cannot be
	// written, jobs added since would be lost and finished ones run again.
	const std::vector<SavedQueue> open = stopPosts();
	httpServer_ = std::make_unique<LocalHttpServer>();
	served_.clear();
	// The identifiers say whose each queue is: they are kept first.
	store_.save(settings_);
	const std::vector<SavedQueue> queues =
		loadQueues(SettingsStore::defaultQueuesPath(), SettingsStore::defaultQueuePath(), settings_, open);
	const bool written = saveQueues(SettingsStore::defaultQueuesPath(), queues);
	if(open.empty())
		oldQueueLeft_ = !written || !takeOldQueue(SettingsStore::defaultQueuePath());
	qInfo("Services: one post for each console");
	for(const SavedQueue &saved : queues)
		makePost(saved);
	useConsole();
	// What another console still had to do goes on too, there.
	for(const auto &[id, post] : posts_)
		workIfAny(id);
}

void AppController::knowConsoles()
{
	std::map<std::string, WhoAnswers::Saved> consoles;
	std::set<std::string> ps5s;
	for(const ConsoleEntry &console : settings_.consoles)
	{
		consoles[console.id] = { console.address, console.hostId, console.mac };
		if(console.type == "ps5" && !console.hostId.empty()) // both came with its own answer (rememberConsoleType)
			ps5s.insert(console.address);
	}
	who_->know(std::move(consoles));
	provider::consolesSavedAsPs5(ps5s);
}

bool AppController::asSettings(const ConsolePost &post, const ConsoleEntry &console) const
{
	const Settings now = settingsFor(settings_, console.address);
	const FtpClient::Config ftp = post.ftp->config();
	return ftp.host == console.address && ftp.port == now.ftpPort
		&& ftp.advancedMode == now.ftpAdvancedMode && post.installerPort == now.installerPort && post.ps5 == consoleIsPs5(console.address);
}

ServeMove AppController::fileServerMove() const
{
	if(!httpServer_ || (httpServer_->running() && !settings_.httpBindAddress.empty()))
		return ServeMove::Stay;
	std::vector<std::string> offeredTo;
	for(const auto &[id, post] : posts_)
		for(const QueueTask &task : post.queue->needThisPc())
			if(!task.httpToken.empty())
				offeredTo.push_back(post.entry.address);
	return serveMove(httpServer_->running() ? httpServer_->bindAddress() : std::string(), settings_.consoleAddress, offeredTo,
		localInterfaces());
}

bool AppController::settle()
{
	bool again = false, waits = false;
	// One file server for all: another address or port of it waits for the installs of every console.
	const ServeMove moved = fileServerMove();
	const bool asked = httpServer_ && served_ != fileServerOf(settings_);
	bool serve = asked || moved != ServeMove::Stay, installing = false;
	for(auto &[id, post] : posts_)
		installing = post.queue->holdInstalls(serve) || installing;
	if(installing && !asked && moved == ServeMove::WhenFree)
		serve = false; // where it is still works: another time
	if(serve && (!installing || moved == ServeMove::Now))
	{
		httpServer_->stop();
		serveFiles();
		serve = false;
	}
	waits = serve;
	std::vector<ConsoleEntry> old;
	for(auto &[id, post] : posts_)
	{
		if(moving_.count(id))
			continue; // it is made again as the settings have it then
		const auto entry = std::find_if(settings_.consoles.begin(), settings_.consoles.end(),
			[&id = id](const ConsoleEntry &console) { return console.id == id; });
		const bool changed = !post.gone && entry != settings_.consoles.end() && !asSettings(post, *entry);
		if(changed)
			post.entry.name = entry->name;
		else if(entry != settings_.consoles.end())
			post.entry = *entry;
		// An upload goes on from where it was, in the new post; an install would begin anew.
		if(post.queue->holdInstalls(changed || serve) && (changed || serve))
			waits = true;
		else if(changed && entry->address == post.ftp->config().host && takingOff(*post.queue)) // another address has none of it
			again = true;
		else if(changed)
			old.push_back(*entry);
		else if(post.queue != queue_ && post.queue->running() && !unfinished(*post.queue))
		{
			// What a cancelled one left on the console is still being taken off.
			again = again || post.queue->atWork();
			if(!post.queue->atWork())
			{
				post.queue->stop();
				endChecks(post.console);
			}
		}
	}
	for(const ConsoleEntry &console : old)
		movePost(console);
	if(again || waits)
		settleAgain_.start();
	return waits;
}

void AppController::goWhereTyped(const std::string &console)
{
	const auto entry = std::find_if(settings_.consoles.begin(), settings_.consoles.end(),
		[&console](const ConsoleEntry &one) { return one.id == console; });
	const auto its = posts_.find(console);
	if(entry == settings_.consoles.end() || its == posts_.end() || entry->hostId.empty() || !askWho)
		return;
	const std::string from = its->second.ftp->config().host;
	if(entry->address == from)
		return;
	std::thread([this, life = lifeline_, ask = askWho, typed = *entry, from, work = std::weak_ptr<InstallQueue>(its->second.queue)]() {
		const auto isAt = [&](const std::string &address) { return normaliseHardwareId(ask(address)) == normaliseHardwareId(typed.hostId); };
		const auto atWork = [&work]() { const auto queue = work.lock(); return queue && queue->running(); };
		// Typed before it is there, too: asked for two minutes, while its work is still at the other address.
		for(int turn = 0; turn < 24 && atWork(); ++turn, std::this_thread::sleep_for(std::chrono::seconds(5)))
			if(isAt(typed.address) && !isAt(from))
				return life->post([this, typed, from]() {
					const auto post = posts_.find(typed.id);
					if(post != posts_.end() && post->second.ftp->config().host == from && addressOf(typed.id) == typed.address)
						moveOnceStopped(typed.id);
				});
	}).detach();
}

void AppController::moveOnceStopped(const std::string &console)
{
	const auto its = posts_.find(console);
	if(its == posts_.end() || !moving_.insert(console).second)
		return;
	std::thread([this, life = lifeline_, console, queue = its->second.queue, activity = its->second.activity]() {
		activity->stop(); // the queue may be asking it
		queue->stop();
		life->post([this, console, queue]() {
			const auto post = posts_.find(console);
			if(post == posts_.end() || post->second.queue != queue)
				return; // it was made again meanwhile
			moving_.erase(console);
			for(const ConsoleEntry &now : settings_.consoles)
				if(now.id == console)
					return movePost(now); // wherever it is by now: this queue is over
		});
	}).detach();
}

void AppController::workIfAny(const std::string &console)
{
	const auto its = posts_.find(console);
	if(its == posts_.end() || its->second.gone || !unfinished(*its->second.queue))
		return;
	if(!moving_.count(console)) // that one would be waited for until it stops, and is over
		its->second.queue->start();
	its->second.console->start(10);
}

std::string AppController::consoleAt(const std::string &address) const
{
	for(const ConsoleEntry &console : settings_.consoles)
		if(console.address == address)
			return console.id;
	return std::string();
}

std::string AppController::addressOf(const std::string &console) const
{
	for(const ConsoleEntry &entry : settings_.consoles)
		if(entry.id == console)
			return entry.address;
	return std::string();
}

std::shared_ptr<InstallQueue> AppController::queueFor(const std::string &console)
{
	if(console.empty() || console == consoleInUse())
		return queue_;
	const auto its = posts_.find(console);
	for(const ConsoleEntry &entry : settings_.consoles)
		if(entry.id == console)
		{
			// One that ended its work is stopped: a new one takes its place.
			if(its == posts_.end() || (!unfinished(*its->second.queue) && !its->second.queue->atWork()))
				makePost({ entry, false, its == posts_.end() ? std::string() : its->second.queue->toJson(true) });
			return posts_[console].queue;
		}
	mayGoOnHere(console, tr("Consoles"));
	return nullptr;
}

bool AppController::mayGoOnHere(const std::string &console, const QString &what)
{
	if(console.empty() || console == consoleInUse())
		return true;
	const auto shown = [](const ConsoleEntry &entry) { return QString::fromStdString(entry.name.empty() ? entry.address : entry.name); };
	for(const ConsoleEntry &entry : settings_.consoles)
		if(entry.id == console)
		{
			emit notify(what, tr("This was for %1: choose that console first.").arg(shown(entry)), true);
			return false;
		}
	const auto its = posts_.find(console);
	emit notify(what, tr("This was for %1, which is no longer in the list.")
		.arg(its == posts_.end() ? tr("another console") : shown(its->second.entry)), true);
	return false;
}

// A console got another address, or its settings changed: what it still has to
// do goes on there.
void AppController::movePost(const ConsoleEntry &console)
{
	const auto its = posts_.find(console.id);
	if(its == posts_.end())
		return;
	const bool inUse = its->second.queue == queue_;
	endActivity(std::exchange(its->second.activity, nullptr)); // its queue may be asking it
	its->second.queue->stop();
	const std::string jobs = its->second.queue->toJson(true);
	makePost({ console, false, jobs });
	if(inUse)
		useConsole();
	else
		workIfAny(console.id);
}

void AppController::makePost(const SavedQueue &saved)
{
	const bool moving = moving_.erase(saved.console.id) != 0; // the one being stopped is over
	const Settings its = settingsFor(settings_, saved.console.address);
	// The one before may still be running, with all its work done: it uses what goes with it.
	std::shared_ptr<library::ActivityKeeper> activityThere;
	std::shared_ptr<library::ActivityKeeper::Besides> besides;
	if(const auto before = posts_.find(saved.console.id); before != posts_.end())
	{
		const FtpClient::Config was = before->second.ftp->config();
		if(before->second.activity && !moving && !before->second.gone && was.host == its.consoleAddress && was.port == its.ftpPort
			&& was.advancedMode == its.ftpAdvancedMode)
			activityThere = before->second.activity; // what the Store or the Library does there goes on being said
		else if(before->second.activity)
			endActivity(before->second.activity);
		besides = before->second.besides;
		before->second.queue->stop();
		endChecks(before->second.console);
	}
	knowConsoles(); // before its queue starts
	ConsolePost post;
	post.number = ++lastPost_;
	post.entry = saved.console;
	post.gone = saved.gone;
	post.console = std::make_shared<ConsoleManager>(its);
	post.console->setListener([this, life = lifeline_, number = post.number](const ConsoleStatus &status) {
		life->post([this, status, number]() { takeStatus(number, status); });
	});

	// The same console with other settings: what is known of it stays.
	const ConsoleStatus known = its.consoleAddress == listedConsole_ ? status_ : ConsoleStatus();
	post.installerPort = its.installerPort;
	post.ps5 = consoleIsPs5(its.consoleAddress);
	post.installer = routerFor(its);
	post.installer->setFacts(providerFacts(known));
	post.installer->adopt(known.providers);

	FtpClient::Config ftpConfig;
	ftpConfig.host = its.consoleAddress;
	ftpConfig.port = its.ftpPort;
	askAtOnce(&ftpConfig, its.consoleAddress);
	ftpConfig.advancedMode = its.ftpAdvancedMode;
	ftpConfig.mayChange = [who = who_, id = saved.console.id, address = its.consoleAddress](std::string *why) {
		return who->mayChange(id, address, why);
	};
	ftpConfig.connectionLost = [who = who_, address = its.consoleAddress]() { who->askAgain(address); };
	post.console->setMayAskNexHen([may = ftpConfig.mayChange]() { return may(nullptr); });
	post.ftp = std::make_shared<FtpClient>(ftpConfig);
	// A transfer of this app keeping the console's FTP busy is not taken
	// for an FTP that stopped answering.
	post.console->setFtpAnsweredAt([ftp = post.ftp]() { return ftp->lastAnsweredMs(); });

	InstallQueue::Dependencies deps;
	deps.httpServer = httpServer_.get();
	deps.installer = post.installer.get();
	deps.ftp = post.ftp.get();
	deps.mayChange = ftpConfig.mayChange;
	library::ActivityKeeper::Setup activity;
	activity.ftp = ftpConfig;
	activity.me = installationId();
	activity.draft = joinPath(SettingsStore::defaultDirectory(), "activity-" + sha256Hex(saved.console.id).substr(0, 16) + ".json");
	const auto itsQueue = std::make_shared<std::weak_ptr<InstallQueue>>();
	activity.mine = [itsQueue]() {
		const std::shared_ptr<InstallQueue> queue = itsQueue->lock();
		return queue ? activityOfQueue(queue->tasks(), queue->history(100), queue->paused(), queue->settings().installAfterUpload)
					 : library::Activity();
	};
	activity.changed = [this, life = lifeline_]() { life->post([this]() { readOthers(); }); };
	activity.besides = besides;
	if(!activityThere)
	{
		post.activity = std::make_shared<library::ActivityKeeper>(activity);
		post.activity->watch(false);        // until it is the one in use (useConsole)
		post.activity->setReachable(false); // until it is checked (takeStatus)
	}
	else
		post.activity = activityThere;
	post.besides = post.activity->besides();
	deps.mayBegin = askOthers(post.activity);
	deps.turns = sendTurns_;
	post.queue = std::make_shared<InstallQueue>(deps, its);
	*itsQueue = post.queue;
	if(!saved.jobs.empty())
		post.queue->fromJson(saved.jobs);
	if(activityThere)
		activityThere->setMine(activity.mine); // with its jobs in it, as it may be asked at once
	if(pausedByPerson_)
		pauseByPerson(*post.queue);
	if(!served_.empty() && served_ != fileServerOf(settings_))
		post.queue->holdInstalls(true); // as the others: another file server is coming (settle)
	waitingHelpSaid_.erase(saved.console.id); // another address, say: another wait
	post.queue->setListener([this, life = lifeline_, id = saved.console.id](const QueueTask &task) {
		const bool terminal = task.isTerminal();
		const QString title = QString::fromStdString(task.title);
		const QString message = translateMessage(task.message);
		const bool failed = task.state == TaskState::Error;
		// A PS5 game (PPSA) the console installed: followed once, to say
		// what starts it (and Titan Core's progress preparing it).
		const bool ps5Installed = task.state == TaskState::Completed
			&& (task.mode == TransferMode::DirectInstall || task.installedFromConsole)
			&& startsWith(asciiUpper(task.titleId), "PPSA");
		const QString taskId = QString::fromStdString(task.id);
		const QString titleId = QString::fromStdString(task.titleId);
		const bool installed = task.installed();
		const bool sent = task.state == TaskState::Completed && !installed && task.mode != TransferMode::ConsoleInstall;
		// An upload that reached the console: the folder it went into.
		QString landedIn;
		// A PS5 game image put in a folder ShadowMountPlus looks in (its
		// first level): it is asked to look now.
		QString imageLanded;
		if(task.mode == TransferMode::FtpUpload && task.state == TaskState::Completed)
		{
			const std::string &path = task.remotePath;
			const std::string folder = path.substr(0, path.find_last_of('/') + 1);
			landedIn = QString::fromStdString(folder);
			const std::string name = path.substr(folder.size());
			if(library::kindOf(name, false, task.totalBytes) == library::Kind::Image
				&& library::mountFolderFor(path) + "/" == folder)
				imageLanded = QString::fromStdString(path);
		}
		life->post(
			[this, id, terminal, title, message, failed, landedIn, ps5Installed, taskId, titleId, imageLanded, installed, sent,
				mode = task.mode]() {
				const auto its = posts_.find(id);
				if(its == posts_.end())
					return;
				const std::shared_ptr<InstallQueue> from = its->second.queue;
				const bool inUse = from == queue_;
				const std::string address = from->settings().consoleAddress;
				const bool ps5 = consoleIsPs5(address);
				refreshQueueModel();
				if(ps5Installed && ps5 && !ps5Followed_.contains(taskId))
				{
					ps5Followed_.insert(taskId);
					followPs5Install(taskId, titleId, address);
				}
				if(!imageLanded.isEmpty() && ps5 && !ps5Followed_.contains(taskId))
				{
					ps5Followed_.insert(taskId);
					handImageToShadowMount(taskId, imageLanded, address);
				}
				emit queueStateChanged();
				// Once, as the queue starts waiting, what to do: on a PS4 open
				// Remote Package Installer; on a PS5 the installer is a payload
				// or an etaHEN setting.
				if(!from->waitingForService())
					waitingHelpSaid_.erase(id);
				else if(!from->waitingForFtp())
					sayWaitingHelp(id, *from);
				if(inUse)
				{
					// Waiting for the installer: a fresh look at the console
					// decides when to go on.
					const bool waiting = from->waitingForService();
					if(waiting && !installerRecheckPending_)
						checkServices(false);
				}
				if(terminal)
				{
					settle();
					emit notify(title, message, failed);
					emit jobFinished(title, message, failed);
				}
				// Files sent one by one are one transfer: its end is the last one's.
				bool more = false;
				if(sent)
					for(const QueueTask &other : from->tasks())
						more = more || (other.mode == mode && !other.isTerminal());
				if(installed || (sent && !more))
					emit consoleJobEnded(QString::fromStdString(address), installed);
				// The file list shows it without anyone pressing refresh.
				if(inUse && !landedIn.isEmpty()
					&& normalizeRemotePath(landedIn.toStdString())
						== normalizeRemotePath(ftpPath_.toStdString()))
					refreshFtpListing(false);
			});
	});
	if(!post.gone && !its.consoleAddress.empty())
		post.activity->start();
	posts_[saved.console.id] = std::move(post);
	readOthers(); // the new one knows nothing yet, and says so only once it has read something
}

QString AppController::shownName(const ConsolePost &post) const
{
	const bool sameName = std::count_if(posts_.begin(), posts_.end(),
		[name = post.entry.name](const auto &other) { return other.second.entry.name == name; }) > 1;
	return QString::fromStdString(post.entry.name.empty() ? post.entry.address
		: sameName ? post.entry.name + " (" + post.entry.address + ")" : post.entry.name);
}

void AppController::checkServicesNow()
{
	for(const auto &[id, post] : posts_)
		post.activity->lookNow();
	checkServices(true);
}

void AppController::readOthers()
{
	QVariantList rows;
	bool unsure = false;
	for(const auto &[id, post] : posts_)
	{
		if(post.gone)
			continue;
		unsure = unsure || post.activity->unsure();
		for(const library::ActivityKeeper::Other &other : post.activity->others())
			for(const library::ActivityJob &job : other.activity.jobs)
				rows << QVariantMap {
					{ QStringLiteral("title"), QString::fromStdString(job.title.empty() ? job.titleId : job.title) },
					{ QStringLiteral("titleId"), QString::fromStdString(job.titleId) },
					{ QStringLiteral("who"), startsWith(job.from, "phone") ? QStringLiteral("phone") : QString::fromStdString(job.from) },
					{ QStringLiteral("state"), QString::fromStdString(job.state) },
					{ QStringLiteral("percent"), job.percent },
					{ QStringLiteral("console"), post.queue == queue_ ? QString() : shownName(post) },
					{ QStringLiteral("silent"), other.silent && job.running() },
				};
	}
	if(rows == otherDevices_ && unsure == otherDevicesUnsure_)
		return;
	otherDevices_ = rows;
	otherDevicesUnsure_ = unsure;
	emit otherDevicesChanged();
}

AppController::ConsolePost *AppController::postNumber(uint64_t number)
{
	for(auto &[id, post] : posts_)
		if(post.number == number)
			return &post;
	return nullptr;
}

static bool whatItWaitsForIsBack(const InstallQueue &queue, const ConsoleStatus &status)
{
	return queue.waitingForService()
		&& (queue.waitingForFtp() ? status.canUseFtp() : status.installer.state == ServiceState::Available);
}

void AppController::takeStatus(uint64_t number, const ConsoleStatus &status)
{
	// Only from a post still at work: a late answer from one before speaks of
	// another console, or of another address.
	ConsolePost *const post = postNumber(number);
	if(!post || post->gone)
		return;
	post->installer->setFacts(providerFacts(status));
	post->installer->adopt(status.providers);
	if(status.canUseFtp() && status.ftpPort != 0)
		adoptFtpPort(*post, status.ftpPort);
	if(status.ftp.state != ServiceState::Checking)
		post->activity->setReachable(status.canUseFtp());
	QMetaObject::invokeMethod(this, [this, number]() { correctConsoleType(number); }, Qt::QueuedConnection);
	if(status.nexHenPort != 0) // later: it may put another post in this one's place
		QMetaObject::invokeMethod(this, [this, number, port = status.nexHenPort]() { adoptInstallerPort(number, port); },
			Qt::QueuedConnection);
	if(post->console != console_)
	{
		if(whatItWaitsForIsBack(*post->queue, status))
			installerIsBack(*post->queue);
		return;
	}
	const bool ftpWas = status_.canUseFtp();
	status_ = status;
	// The jailbreak goes with each check, and with the console: the
	// next one may run another.
	const QString address = QString::fromStdString(settings_.consoleAddress);
	if(status.canUseFtp() || status.jailbreak.seen() || !status.jailbreak.installer.empty())
		setJailbreak(address, &status.jailbreak);
	else if(status.ftp.state == ServiceState::Unavailable)
		setJailbreak(address, nullptr);
	emit statusChanged();
	resumeWhenInstallerIsBack();
	// "Connects directly" follows FTP coming and going.
	if(ftpWas != status.canUseFtp() && lastRemotePlayState_ == QLatin1String("direct"))
		reportRemotePlayState(lastRemotePlayState_, lastRemotePlayDetail_);
	// FTP has just answered: the file list is read now, instead of
	// staying on what it said while FTP was not there.
	if(!ftpWas && status.canUseFtp())
		refreshFtpListing(false);
	// It stopped answering (the console turned off or went to rest):
	// the list does not keep showing what is no longer reachable.
	else if(ftpWas && !status.canUseFtp())
		refreshFtpListing(false);
	if(fileServerMove() != ServeMove::Stay) // this PC has another address
	{
		settle();
		emit statusChanged(); // the address shown
	}
}

void AppController::useConsole()
{
	if(settings_.consoleAddress != listedConsole_)
	{
		ftpModel_.clear();
		listedConsole_ = settings_.consoleAddress;
		// What the services said was about the console before: until this
		// one is checked, nothing counts as answering, so no page asks its
		// FTP (or its installer) in the meantime.
		const bool hadStatus = status_.ftp.state != ServiceState::Unknown
			|| status_.installer.state != ServiceState::Unknown;
		status_ = ConsoleStatus();
		status_.ftp.state = ServiceState::Checking;
		status_.installer.state = ServiceState::Checking;
		if(hadStatus)
			emit statusChanged();
		// Another console: the firmware it last reported, until its own
		// discovery says it again.
		uint16_t known = 0;
		for(const ConsoleEntry &console : settings_.consoles)
			if(console.address == settings_.consoleAddress)
				known = static_cast<uint16_t>(console.firmware);
		if(consoleFirmware_ != known)
		{
			consoleFirmware_ = known;
			emit consoleFirmwareChanged();
			refreshPackageWarnings();
		}
	}

	uint64_t number = 0;
	for(const auto &[id, post] : posts_)
		post.activity->watch(id == consoleInUse());
	for(const auto &[id, post] : posts_)
		if(!post.gone && id == consoleInUse())
		{
			number = post.number;
			console_ = post.console;
			installer_ = post.installer;
			ftp_ = post.ftp;
			queue_ = post.queue;
		}
	readOthers(); // whose console each is on is said against this one
	// The new manager is born knowing nothing about Remote Play; give it
	// what was already known, otherwise the indicator goes blank mid-session.
	if(!lastRemotePlayState_.isEmpty())
	{
		const QString stateCopy = lastRemotePlayState_;
		const QString detailCopy = lastRemotePlayDetail_;
		QTimer::singleShot(0, this, [this, stateCopy, detailCopy]() {
			reportRemotePlayState(stateCopy, detailCopy);
		});
	}
	serveFiles();
	// The room left that was known is another client's (perhaps another
	// console's): asked again.
	ftpFree_.clear();
	if(!moving_.count(consoleInUse()))
		queue_->start();
	refreshQueueModel();
	emit queueStateChanged(); // paused, or waiting for the installer: it is this one's now

	qInfo("Services: periodic check");
	// It may have been working there already: what it knows is shown now.
	if(const ConsoleStatus last = console_->status(); last.ftp.state != ServiceState::Unknown)
		takeStatus(number, last);
	console_->start(10);
	emit settingsChanged();
	emit statusChanged();
	// The pinned folders are the console's kind's: a PS5 keeps things elsewhere.
	emit ftpShortcutsChanged();
}

void AppController::serveFiles()
{
	LocalHttpServer::Config httpConfig;
	if(settings_.httpBindAddress.empty())
	{
		// Walks the system's network interfaces. If this fails, the server
		// stays on the local address instead of bringing everything down.
		qInfo("Services: looking for the network interface");
		try
		{
			httpConfig.bindAddress = localAddressForConsole(settings_.consoleAddress);
		}
		catch(const std::exception &error)
		{
			qWarning("Could not list the network interfaces: %s", error.what());
		}
		catch(...)
		{
			qWarning("Could not list the network interfaces.");
		}
	}
	else
		httpConfig.bindAddress = settings_.httpBindAddress;
	if(httpConfig.bindAddress.empty())
		httpConfig.bindAddress = "127.0.0.1";
	httpConfig.port = settings_.httpPort;
	const std::string wanted = fileServerOf(settings_);
	// shortcut: one address for every console, so while another one's file is being fetched it stays, and a console on another
	// network waits for the next switch; until consoles are switched without waiting for the queue.
	if(httpServer_->running() && ((httpServer_->bindAddress() == httpConfig.bindAddress && served_ == wanted)
		|| !httpServer_->allStats().empty()))
		return;
	served_ = wanted;
	httpServer_->stop();
	qInfo("Services: starting the HTTP server on %s:%u", httpConfig.bindAddress.c_str(),
		static_cast<unsigned>(httpConfig.port));
	std::string httpError;
	if(!httpServer_->start(httpConfig, &httpError))
		setStatusMessage(tr("The local HTTP server did not start: %1").arg(QString::fromStdString(httpError)));
}

QString AppController::consoleName() const { return QString::fromStdString(settings_.consoleName); }

QVariantList AppController::consoles() const
{
	QVariantList items;
	for(const ConsoleEntry &console : settings_.consoles)
	{
		QVariantMap input;
		input[QStringLiteral("id")] = QString::fromStdString(console.id);
		input[QStringLiteral("name")] = QString::fromStdString(console.name);
		input[QStringLiteral("address")] = QString::fromStdString(console.address);
		input[QStringLiteral("active")] = console.address == settings_.consoleAddress;
		input[QStringLiteral("type")] = QString::fromStdString(console.type);
		input[QStringLiteral("hostId")] = QString::fromStdString(console.hostId);
		input[QStringLiteral("startMode")] = console.startMode == "ftp"
			? QStringLiteral("ftp") : QStringLiteral("remoteplay");
		input[QStringLiteral("accountId")] = QString::fromStdString(console.accountId);
		input[QStringLiteral("provider")] = console.provider.empty() ? QStringLiteral("auto")
			: QString::fromStdString(console.provider);
		input[QStringLiteral("remotePlayPin")] = QString::fromStdString(console.remotePlayPin);
		input[QStringLiteral("connectsDirectly")] = console.connectsDirectly;
		QString accountLabel;
		for(const SavedAccount &account : settings_.accounts)
			if(account.accountId == console.accountId)
				accountLabel = orbislink::accountLabel(account.label);
		input[QStringLiteral("accountLabel")] = accountLabel;
		items.append(input);
	}
	return items;
}

QVariantList AppController::accounts() const
{
	QVariantList items;
	for(const SavedAccount &account : settings_.accounts)
	{
		QStringList usedBy;
		for(const ConsoleEntry &console : settings_.consoles)
			if(console.accountId == account.accountId)
				usedBy << QString::fromStdString(console.name);
		QVariantMap entry;
		entry[QStringLiteral("label")] = accountLabel(account.label);
		entry[QStringLiteral("accountId")] = QString::fromStdString(account.accountId);
		entry[QStringLiteral("remotePlayPin")] = QString::fromStdString(account.remotePlayPin);
		entry[QStringLiteral("usedBy")] = usedBy;
		items.append(entry);
	}
	return items;
}

bool AppController::saveAccount(const QString &oldAccountId, const QString &label, const QString &accountId,
	const QString &remotePlayPin)
{
	const std::string from = trim(oldAccountId.toStdString());
	const std::string id = trim(accountId.toStdString());
	std::string name = trim(label.toStdString());
	const std::string pin = trim(remotePlayPin.toStdString());
	if(id.empty())
	{
		setStatusMessage(tr("The Account ID is empty or not valid."));
		return false;
	}
	// The passcode has four digits, the pairing PIN eight.
	if(!pin.empty() && ((pin.size() != 4 && pin.size() != 8)
						   || pin.find_first_not_of("0123456789") != std::string::npos))
	{
		setStatusMessage(tr("The Remote Play PIN is 4 digits (the account's passcode) or 8 (the "
			"pairing PIN the console shows)."));
		return false;
	}
	SavedAccount *target = nullptr;
	for(SavedAccount &account : settings_.accounts)
	{
		if(!from.empty() && account.accountId == from)
			target = &account;
		else if(account.accountId == id)
		{
			setStatusMessage(tr("That Account ID is already saved as \"%1\".")
				.arg(QString::fromStdString(account.label)));
			return false;
		}
	}
	if(name.empty())
		name = tr("PSN account %1").arg(settings_.accounts.size() + (target ? 0 : 1)).toStdString();
	if(target)
	{
		target->label = name;
		target->accountId = id;
		target->remotePlayPin = pin;
		// Consoles using the old ID follow the edit.
		for(ConsoleEntry &console : settings_.consoles)
			if(console.accountId == from)
				console.accountId = id;
		if(settings_.streamAccountId == from)
			settings_.streamAccountId = id;
	}
	else
	{
		SavedAccount account;
		account.label = name;
		account.accountId = id;
		account.remotePlayPin = pin;
		settings_.accounts.push_back(account);
	}
	store_.save(settings_);
	emit settingsChanged();
	setStatusMessage(tr("Account ID \"%1\" saved.").arg(QString::fromStdString(name)));
	return true;
}

void AppController::removeAccount(const QString &accountId)
{
	const std::string id = trim(accountId.toStdString());
	auto &items = settings_.accounts;
	const auto before = items.size();
	items.erase(std::remove_if(items.begin(), items.end(),
					[&id](const SavedAccount &a) { return a.accountId == id; }),
		items.end());
	if(items.size() == before)
		return;
	for(ConsoleEntry &console : settings_.consoles)
		if(console.accountId == id)
			console.accountId.clear();
	if(settings_.streamAccountId == id)
		settings_.streamAccountId.clear();
	store_.save(settings_);
	emit settingsChanged();
}

void AppController::setConsoleAccount(const QString &address, const QString &accountId)
{
	const std::string target = address.trimmed().toStdString();
	const std::string id = trim(accountId.toStdString());
	for(ConsoleEntry &console : settings_.consoles)
	{
		if(console.address != target || console.accountId == id)
			continue;
		console.accountId = id;
		store_.save(settings_);
		emit settingsChanged();
		return;
	}
}

void AppController::selectConsole(const QString &address)
{
	const std::string trimmedAddress = address.trimmed().toStdString();
	if(trimmedAddress == settings_.consoleAddress)
		return;
	for(const ConsoleEntry &console : settings_.consoles)
	{
		if(console.address != trimmedAddress)
			continue;
		settings_.consoleName = console.name;
		settings_.consoleAddress = console.address;
		store_.save(settings_);
		// FTP, the installer and the queue shown are now its own. The one before stops, unless it still has something to do.
		const auto its = posts_.find(console.id);
		if(posts_.count(std::string()) != 0)
			rebuildBackends(); // the first console: what was queued before there was any is for it
		else
		{
			if(its == posts_.end() || (!unfinished(*its->second.queue) && !its->second.queue->atWork()))
				makePost({ console, false, its == posts_.end() ? std::string() : its->second.queue->toJson(true) });
			useConsole();
			settle();
		}
		setStatusMessage(tr("Using %1 (%2).").arg(QString::fromStdString(console.name),
			QString::fromStdString(console.address)));
		return;
	}
}

bool AppController::windowOpen()
{
	// The system's own file dialogs too.
	const auto open = [](const QObject *object) {
		return object->property("visible").toBool()
			&& ((object->inherits("QQuickPopup") && !object->inherits("QQuickToolTip")) || object->inherits("QQuickAbstractDialog"));
	};
	// A list's rows are not among the window's objects, only among its items: a menu of one is found there.
	const std::function<bool(const QQuickItem *)> holds = [&open, &holds](const QQuickItem *item) {
		const QObjectList &objects = item->children();
		const QList<QQuickItem *> items = item->childItems();
		return std::any_of(objects.begin(), objects.end(), open) || std::any_of(items.begin(), items.end(), holds);
	};
	for(const QWindow *window : QGuiApplication::topLevelWindows())
	{
		const QList<QObject *> objects = window->findChildren<QObject *>();
		const auto *quick = qobject_cast<const QQuickWindow *>(window);
		if(std::any_of(objects.begin(), objects.end(), open) || (quick && holds(quick->contentItem())))
			return true;
	}
	return false;
}

QString AppController::plainNetworkError(const QString &raw) const
{
	return orbislink::plainNetworkError(raw);
}

void AppController::rememberConsoleType(const QString &address, bool ps5, const QString &hostId)
{
	const std::string trimmedAddress = address.trimmed().toStdString();
	const std::string kind = ps5 ? "ps5" : "ps4";
	const std::string id = hostId.trimmed().toStdString();
	for(ConsoleEntry &console : settings_.consoles)
	{
		if(console.address != trimmedAddress)
			continue;
		// Another console answers at this one's address: the router gave it
		// the address this one had. This one is looked for, instead of
		// taking the newcomer for it.
		if(!id.empty() && !console.hostId.empty()
			&& normaliseHardwareId(console.hostId) != normaliseHardwareId(id))
		{
			checkConsoleAddresses({ address.trimmed() }, true, {});
			return;
		}
		// It answered Remote Play as itself here: its hardware address, from
		// the neighbour table, is kept to find it again if it moves.
		if(!id.empty() && console.mac.empty())
		{
			const auto neighbours = neighbourMacs();
			const auto mac = neighbours.find(trimmedAddress);
			if(mac != neighbours.end())
				learnConsoleMac(trimmedAddress, mac->second);
		}
		// Another of the list says that it is here, at an address typed for this one: WhoAnswers tells them apart by the host-id.
		bool others = !id.empty() && std::any_of(settings_.consoles.begin(), settings_.consoles.end(),
			[&](const ConsoleEntry &other) { return &other != &console && normaliseHardwareId(other.hostId) == normaliseHardwareId(id); });
		// Nor is the first host-id heard there taken for this one's when another hardware address answers.
		if(!id.empty() && !others && console.hostId.empty() && !console.mac.empty())
		{
			const auto neighbours = neighbourMacs();
			const auto mac = neighbours.find(trimmedAddress);
			others = mac != neighbours.end() && normaliseHardwareId(mac->second) != normaliseHardwareId(console.mac);
		}
		if(console.type == kind && (id.empty() || others || console.hostId == id))
			return;
		const bool wrong = !console.type.empty() && console.type != kind;
		console.type = kind;
		if(!id.empty() && !others)
			console.hostId = id;
		store_.save(settings_);
		if(wrong) // what was made for the other kind is made again
			settle();
		emit settingsChanged();
		emit statusChanged();
		return;
	}
}

bool AppController::updateConsole(const QString &oldAddress, const QString &name, const QString &address)
{
	const std::string from = oldAddress.trimmed().toStdString();
	const std::string to = address.trimmed().toStdString();
	const std::string newName = name.trimmed().toStdString();
	if(to.empty())
	{
		setStatusMessage(tr("The IP address cannot be empty."));
		return false;
	}
	ConsoleEntry *target = nullptr;
	for(ConsoleEntry &console : settings_.consoles)
	{
		if(console.address == from)
			target = &console;
		else if(console.address == to)
		{
			setStatusMessage(tr("Another console in the list already uses %1.").arg(address.trimmed()));
			return false;
		}
	}
	if(!target)
		return false;
	// A new address may be a different console: what was learned about
	// the old one (type, host-id) no longer applies. Nor does it at the same
	// address where another answers that is none of the list: whoever saves it
	// has read that it does (WhoAnswers), and it is their console now.
	const std::string answers = who_->lastAnswer(to);
	const bool moved = target->address != to;
	// The same console at its new address, when what answers there says so.
	bool same = false, known = false;
	if(moved)
	{
		const auto neighbours = neighbourMacs();
		const auto mac = neighbours.find(to);
		const std::string its = normaliseHardwareId(target->hostId), adapter = normaliseHardwareId(target->mac);
		if(!answers.empty() && !its.empty())
			known = true, same = answers == its;
		else if(mac != neighbours.end() && !adapter.empty())
			known = true, same = normaliseHardwareId(mac->second) == adapter;
	}
	// What it has to do is for the console it was asked for: another one gets it only once its owner, told of it, saves it again.
	const auto post = posts_.find(target->id);
	const bool waits = post != posts_.end() && unfinished(*post->second.queue);
	const bool anotherConsole = moved ? !same && !waits
		: !answers.empty() && !target->hostId.empty()
			&& std::none_of(settings_.consoles.begin(), settings_.consoles.end(),
				[&answers](const ConsoleEntry &console) { return normaliseHardwareId(console.hostId) == answers; })
			&& !who_->mayChange(target->id, to);
	target->name = newName.empty() ? to : newName;
	target->address = to;
	if(anotherConsole)
	{
		// Nobody answers there yet: most likely the same one, and its waiting jobs are for that type.
		if(!moved || known)
			target->type.clear();
		target->hostId.clear();
		target->mac.clear();
		target->forgetNova();
	}
	if(moved || anotherConsole)
		provider::forgetConsoleSaid(to);
	const bool active = from == settings_.consoleAddress;
	if(active)
	{
		settings_.consoleName = target->name;
		settings_.consoleAddress = target->address;
	}
	store_.save(settings_);
	if(anotherConsole && !moved)
		movePost(*target);
	settle();
	goWhereTyped(target->id);
	const auto its = posts_.find(target->id);
	const bool later = its != posts_.end() && !asSettings(its->second, *target);
	emit settingsChanged();
	emit statusChanged();
	setStatusMessage(later ? tr("Settings saved. What changed in the connection is used once the install under way ends.")
		: tr("Console %1 saved.").arg(QString::fromStdString(target->name)));
	return true;
}

void AppController::addConsole(const QString &name, const QString &address, const QString &type,
	bool select, const QString &startMode)
{
	const std::string trimmedAddress = address.trimmed().toStdString();
	if(trimmedAddress.empty())
		return;
	bool alreadyListed = false;
	for(const ConsoleEntry &console : settings_.consoles)
		alreadyListed = alreadyListed || console.address == trimmedAddress;
	if(!alreadyListed)
	{
		std::string entryName = name.trimmed().toStdString();
		if(entryName.empty())
			entryName = trimmedAddress;
		const std::string kind = type == QStringLiteral("ps5") ? "ps5"
			: type == QStringLiteral("ps4") ? "ps4" : "";
		ConsoleEntry entry;
		entry.name = entryName;
		entry.address = trimmedAddress;
		entry.type = kind;
		entry.startMode = startMode == QStringLiteral("ftp") ? "ftp" : "";
		settings_.consoles.push_back(entry);
		normaliseConsoles(settings_);
	}
	if(select)
		selectConsole(address);
	// selectConsole() does nothing if it was already in use; the list
	// changed anyway.
	store_.save(settings_);
	emit settingsChanged();
}

void AppController::setConsoleStartMode(const QString &address, const QString &startMode)
{
	const std::string trimmedAddress = address.trimmed().toStdString();
	const std::string mode = startMode == QStringLiteral("ftp") ? "ftp" : "";
	for(ConsoleEntry &console : settings_.consoles)
	{
		if(console.address != trimmedAddress || console.startMode == mode)
			continue;
		console.startMode = mode;
		store_.save(settings_);
		emit settingsChanged();
		return;
	}
}

void AppController::setConsoleProvider(const QString &address, const QString &providerId)
{
	const std::string trimmedAddress = address.trimmed().toStdString();
	std::string id;
	for(const provider::ProviderListing &known : provider::listConsoleProviders())
		if(providerId.toStdString() == known.id)
			id = known.id;
	for(ConsoleEntry &console : settings_.consoles)
	{
		if(console.address != trimmedAddress || console.provider == id)
			continue;
		console.provider = id;
		store_.save(settings_);
		if(const auto its = posts_.find(console.id); its != posts_.end())
		{
			const Settings effective = settingsFor(settings_, trimmedAddress);
			its->second.installer->setChoice(activeProviderChoice(effective));
			its->second.console->setSettings(effective);
		}
		if(trimmedAddress == settings_.consoleAddress)
		{
			// The installer's state follows the new choice at once.
			checkServices(false);
			emit statusChanged();
		}
		emit settingsChanged();
		return;
	}
}

void AppController::setConsoleKind(const QString &address, bool ps5)
{
	const std::string at = address.trimmed().toStdString();
	for(ConsoleEntry &console : settings_.consoles)
		if(console.address == at && console.type != (ps5 ? "ps5" : "ps4"))
		{
			const provider::ConsoleSaid said = provider::consoleSaid(at);
			if((said.sure && said.kind != (ps5 ? "ps5" : "ps4")) || (ps5 && !console.type.empty() && !console.hostId.empty()))
				return; // it says itself what it is, or did
			console.type = ps5 ? "ps5" : "ps4";
			store_.save(settings_);
			settle();
			emit settingsChanged();
			emit statusChanged();
			checkServices(false);
			return;
		}
}

void AppController::useInstallerPort(int port)
{
	if(port <= 0 || port > 65535 || settings_.consoleAddress.empty())
		return;
	if(port == 9090 && (activeConsoleType() != "ps5" || provider::consoleSaid(settings_.consoleAddress).kind == "ps4"))
		return; // a PS4 takes payloads on it
	setPortsFor(settings_, settings_.consoleAddress, activeFtpPort(), static_cast<uint16_t>(port));
	store_.save(settings_);
	settle();
	emit settingsChanged();
	checkServices(false);
}

void AppController::askNovaAgain()
{
	console_->askNovaAgain();
}

void AppController::lookAgain()
{
	if(consoleAway() && status_.nova.found)
		console_->askNovaAgain();
}

QVariantList AppController::consoleProviders() const
{
	QVariantList items;
	for(const provider::ProviderListing &known : provider::listConsoleProviders())
	{
		QVariantMap item;
		item[QStringLiteral("id")] = QString::fromStdString(known.id);
		item[QStringLiteral("name")] = translateMessage(known.name);
		item[QStringLiteral("versions")] = QString::fromStdString(known.versionsChecked);
		items << item;
	}
	return items;
}

bool AppController::setConsolePin(const QString &address, const QString &pin)
{
	const std::string trimmedAddress = address.trimmed().toStdString();
	const std::string digits = trim(pin.toStdString());
	if(!digits.empty() && ((digits.size() != 4 && digits.size() != 8)
							  || digits.find_first_not_of("0123456789") != std::string::npos))
	{
		setStatusMessage(tr("The console's Remote Play PIN is 8 digits (the one it shows to register this "
			"PC) or 4 (the passcode it asks for when connecting)."));
		return false;
	}
	for(ConsoleEntry &console : settings_.consoles)
	{
		if(console.address != trimmedAddress)
			continue;
		if(console.remotePlayPin != digits)
		{
			console.remotePlayPin = digits;
			store_.save(settings_);
			emit settingsChanged();
		}
		return true;
	}
	return false;
}

QVariantMap AppController::jailbreaks() const
{
	QVariantMap names;
	for(auto it = jailbreaks_.cbegin(); it != jailbreaks_.cend(); ++it)
		names[it.key()] = it->name.empty() ? QStringLiteral("HEN") : QString::fromStdString(it->name);
	return names;
}

QVariantMap AppController::henVersions() const
{
	QVariantMap versions;
	for(auto it = jailbreaks_.cbegin(); it != jailbreaks_.cend(); ++it)
		versions[it.key()] = QString::fromStdString(it->version);
	return versions;
}

QVariantMap AppController::jailbreakNotes() const
{
	QVariantMap notes;
	for(auto it = jailbreaks_.cbegin(); it != jailbreaks_.cend(); ++it)
	{
		QString note;
		if(!it->together.empty())
		{
			QStringList names;
			for(const std::string &name : it->together)
				names << QString::fromStdString(name);
			note = tr("Running at the same time: %1. They can get in each other's way: restart the console and start only one.")
					   .arg(names.join(QStringLiteral(", ")));
		}
		else if(it->by == provider::JailbreakBy::RpiAndFolder)
			note = tr("The Remote Package Installer answers, and only %1's folder is in /data: %1 itself did not say its "
					  "name.").arg(QString::fromStdString(it->name));
		else if(it->by == provider::JailbreakBy::Folder)
			note = tr("Only its folder in /data says so: %1 itself did not answer this PC.")
					   .arg(QString::fromStdString(it->name));
		else if(it->answered())
			note.clear();
		else if(!it->installer.empty())
			note = tr("A jailbreak is active, but it is not known which: the Remote Package Installer answers, and it "
					  "runs with GoldHEN and with others, nexHEN too.");
		else if(it->folders.empty())
			note = tr("A jailbreak is active, but it is not known which: GoldHEN, etaHEN, nexHEN and OnionHEN did "
					  "not answer this PC, and /data could not be read or has none of their folders.");
		else
		{
			QStringList folders;
			for(const std::string &folder : it->folders)
				folders << QString::fromStdString(folder);
			note = tr("A jailbreak is active, but it is not known which: /data has the folders of %1, and none of them "
					  "answered this PC.").arg(folders.join(QStringLiteral(", ")));
			if(folders.contains(QStringLiteral("nexHEN")))
				note += QLatin1Char(' ')
					+ tr("If it is nexHEN, set the installer port to 12800 on a PS4 or 9090 on a PS5.");
		}
		notes[it.key()] = note;
	}
	return notes;
}

QString AppController::kindFromJailbreak(const QString &address) const
{
	const auto found = jailbreaks_.constFind(address);
	if(found == jailbreaks_.cend())
		return QString();
	const std::string kind = found->kind(); // none for a nexHEN NOVA names: what else the console said, then
	return QString::fromStdString(kind.empty() ? provider::consoleSaid(address.toStdString()).kind : kind);
}

void AppController::setJailbreak(const QString &address, const provider::Jailbreak *jailbreak)
{
	const auto known = jailbreaks_.constFind(address);
	if(jailbreak ? known != jailbreaks_.cend() && *known == *jailbreak : known == jailbreaks_.cend())
		return;
	if(jailbreak)
		jailbreaks_[address] = *jailbreak;
	else
		jailbreaks_.remove(address);
	emit ftpReachableChanged();
}

void AppController::probeFtp(const QStringList &addresses)
{
	if(probingFtp_ || addresses.isEmpty())
		return;
	probingFtp_ = true;
	struct Target
	{
		provider::ProviderTarget console;
		uint16_t ftpPort;
		bool keep, ask; // keep: what was known, while its FTP is silent
	};
	std::vector<Target> targets;
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	for(const QString &address : addresses)
	{
		// The console in use: each status check says it (rebuildBackends).
		const qint64 keptUntil = jailbreakKeptUntil_.value(address);
		const Settings effective = settingsFor(settings_, address.trimmed().toStdString());
		Target target { {}, effective.ftpPort,
			!jailbreaks_.value(address).name.empty() && now < keptUntil + kJailbreakSilentGraceMs,
			address.toStdString() != settings_.consoleAddress && now >= keptUntil };
		target.console.host = effective.consoleAddress;
		target.console.installerPort = effective.installerPort;
		target.console.probeTimeoutMs = 3000;
		for(const ConsoleEntry &console : settings_.consoles)
			target.console.ps5 = target.console.ps5 || (console.address == target.console.host && console.type == "ps5");
		targets.push_back(target);
	}
	std::thread([this, life = lifeline_, targets]() {
		QVariantMap answers;
		QHash<QString, provider::Jailbreak> found;
		for(const Target &target : targets)
		{
			const QString address = QString::fromStdString(target.console.host);
			std::string greeting;
			const bool reachable = tcpProbe(target.console.host, target.ftpPort, 1200, target.ask ? &greeting : nullptr);
			answers[address] = reachable;
			if(!reachable || !target.ask)
				continue;
			provider::ProviderFacts facts;
			facts.ftpOk = greeting.compare(0, 3, "220") == 0;
			if(facts.ftpOk)
			{
				facts.ftpPort = target.ftpPort;
				facts.ftpGreeting = greeting;
			}
			provider::consoleGreeted(target.console.host, facts.ftpGreeting);
			provider::findJailbreak(target.console, provider::makeConsoleProviders(target.console), facts);
			// No greeting (rest mode, or a server busy with a transfer): what
			// was known stays for a moment, and it is asked at the next look.
			if(!facts.ftpOk && target.keep && !facts.jailbreak.seen())
				continue;
			found[address] = facts.jailbreak;
		}
		life->post(
			[this, answers, found]() {
				probingFtp_ = false;
				QVariantMap merged = ftpReachable_;
				const QString inUse = QString::fromStdString(settings_.consoleAddress);
				for(auto it = answers.begin(); it != answers.end(); ++it)
				{
					merged[it.key()] = it.value();
					// Restarted, another may run: asked again as it comes back.
					if(!it.value().toBool() && it.key() != inUse)
					{
						jailbreakKeptUntil_.remove(it.key());
						setJailbreak(it.key(), nullptr);
					}
				}
				for(auto it = found.begin(); it != found.end(); ++it)
					if(it.key() != inUse)
					{
						jailbreakKeptUntil_[it.key()] = QDateTime::currentMSecsSinceEpoch() + kJailbreakKeptMs;
						setJailbreak(it.key(), &it.value());
					}
				if(merged != ftpReachable_)
				{
					ftpReachable_ = merged;
					emit ftpReachableChanged();
				}
			});
	}).detach();
}

void AppController::openFiles()
{
	emit showPanel(QStringLiteral("files"));
	if(status_.ftp.state == ServiceState::Unavailable)
		emit serviceHelp(QStringLiteral("ftp"), ftpHelpTitle(), ftpHelpText());
	// Always listed again: after switching console, what is on screen may
	// be the previous console's folder. If FTP does not answer, the listing
	// says so.
	ftpNavigate(uploadDirectory());
}

QString AppController::staysInList(const QString &address) const
{
	const std::string at = address.trimmed().toStdString();
	const std::string console = consoleAt(at);
	const auto post = posts_.find(console);
	const QString block = post != posts_.end() && !post->second.gone && unfinished(*post->second.queue)
		? tr("It has jobs in the queue: finish or remove them first.")
		: sendsPending_ && sendsPending_(console) ? tr("A conversion or a download is to be sent there: wait until it is done.") : QString();
	if(block.isEmpty())
		return QString();
	const auto its = std::find_if(settings_.consoles.begin(), settings_.consoles.end(),
		[&at](const ConsoleEntry &console) { return console.address == at; });
	return tr("%1 stays in the list.").arg(QString::fromStdString(its == settings_.consoles.end() || its->name.empty() ? at : its->name))
		+ QLatin1Char(' ') + block;
}

void AppController::removeConsole(const QString &address)
{
	const std::string trimmedAddress = address.trimmed().toStdString();
	if(trimmedAddress == settings_.consoleAddress)
	{
		// The console in use can go too, as long as another one takes its
		// place: the services always need somewhere to point.
		const ConsoleEntry *next = nullptr;
		for(const ConsoleEntry &console : settings_.consoles)
			if(console.address != trimmedAddress)
			{
				next = &console;
				break;
			}
		if(!next)
		{
			setStatusMessage(tr("This is the only console in the list: add another one before removing it."));
			return;
		}
		selectConsole(QString::fromStdString(next->address));
	}
	const std::string gone = consoleAt(trimmedAddress);
	auto &items = settings_.consoles;
	const auto before = items.size();
	items.erase(std::remove_if(items.begin(), items.end(),
					[&trimmedAddress](const ConsoleEntry &c) { return c.address == trimmedAddress; }),
		items.end());
	if(items.size() == before)
		return;
	provider::forgetConsoleSaid(trimmedAddress);
	for(auto &[id, post] : posts_)
		if(!post.gone && id == gone)
		{
			post.gone = true;
			for(const QueueTask &task : post.queue->tasks())
				post.queue->cancel(task.id);
			endActivity(post.activity);
		}
	readOthers();
	store_.save(settings_);
	emit settingsChanged();
}

QString AppController::consoleAddress() const
{
	return QString::fromStdString(settings_.consoleAddress);
}

QString AppController::remotePlayState() const { return stateName(status_.remotePlay.state); }
QString AppController::remotePlayHint() const
{
	// Any rebuild of the services resets the state to Unknown; without this,
	// the indicator would say "Remote Play not built in" in the middle of a
	// running session. The real state comes from StreamController.
	if(status_.remotePlay.state == ServiceState::Unknown)
		return tr("I have not asked the console yet. Click its box to search.");
	return translateMessage(status_.remotePlay.hint);
}
std::string AppController::activeAccountId() const
{
	for(const ConsoleEntry &console : settings_.consoles)
		if(console.address == settings_.consoleAddress && !console.accountId.empty())
			return console.accountId;
	return settings_.streamAccountId;
}

std::string AppController::activeConsoleType() const
{
	for(const ConsoleEntry &console : settings_.consoles)
		if(console.address == settings_.consoleAddress)
			return console.type;
	return std::string();
}

bool AppController::activeTakenForPs5() const
{
	const std::string type = activeConsoleType();
	return type.empty() ? kindFromJailbreak(QString::fromStdString(settings_.consoleAddress)) == QLatin1String("ps5")
						: type == "ps5";
}

uint16_t AppController::activeFtpPort() const
{
	return settingsFor(settings_, settings_.consoleAddress).ftpPort;
}

uint16_t AppController::activeInstallerPort() const
{
	return settingsFor(settings_, settings_.consoleAddress).installerPort;
}

bool AppController::answersForItsConsole(const ConsolePost &post) const
{
	if(addressOf(post.entry.id) != post.entry.address)
		return false;
	// Another console that has its address by now: not this one's port.
	const std::string answers = who_->lastAnswer(post.entry.address);
	for(const ConsoleEntry &console : settings_.consoles)
		if(console.id == post.entry.id && !answers.empty() && !console.hostId.empty() && normaliseHardwareId(console.hostId) != answers)
			return false;
	return true;
}

void AppController::adoptInstallerPort(uint64_t number, uint16_t port)
{
	const ConsolePost *const post = postNumber(number);
	if(!post || post->gone || !answersForItsConsole(*post) || !consoleIsPs5(post->entry.address))
		return;
	const std::string address = post->entry.address;
	const Settings its = settingsFor(settings_, address);
	const uint16_t before = its.installerPort;
	if(before == port || before != post->installerPort) // typed since
		return;
	setPortsFor(settings_, address, its.ftpPort, port);
	store_.save(settings_);
	qInfo("Installer: using port %u from now on (nexHEN's package server is there, nothing on %u)",
		static_cast<unsigned>(port), static_cast<unsigned>(before));
	setStatusMessage(tr("nexHEN's installer answered on port %1, not on %2: OrbisLink uses port %1 from now on.")
						 .arg(port)
						 .arg(before));
	settle();
	emit settingsChanged();
}

void AppController::correctConsoleType(uint64_t number)
{
	const ConsolePost *const post = postNumber(number);
	if(!post || post->gone || !answersForItsConsole(*post))
		return;
	const std::string address = post->entry.address;
	const provider::ConsoleSaid said = provider::consoleSaid(address);
	// Only what was saved and is wrong: a type not known yet is for Remote Play's answer, or the person's. One that said who it
	// is is put right only by itself: what greets there now, or answers with another host-id, may be another console.
	for(const ConsoleEntry &console : settings_.consoles)
		if(console.address == address && said.sure && !console.type.empty() && console.type != said.kind
			&& (console.hostId.empty() || normaliseHardwareId(console.hostId) == normaliseHardwareId(said.hostId)))
			return rememberConsoleType(QString::fromStdString(address), said.kind == "ps5", QString::fromStdString(said.hostId));
}

void AppController::adoptFtpPort(ConsolePost &post, uint16_t port)
{
	const Settings its = settingsFor(settings_, post.entry.address);
	const uint16_t before = its.ftpPort;
	if(port == before || !answersForItsConsole(post))
		return;
	for(const ConsoleEntry &console : settings_.consoles)
		if(console.id == post.entry.id && console.ftpPort != post.entry.ftpPort) // typed since: it is used once its install ends (settle)
			return;
	setPortsFor(settings_, post.entry.address, port, its.installerPort);
	for(const ConsoleEntry &console : settings_.consoles)
		if(console.id == post.entry.id)
			post.entry.ftpPort = console.ftpPort;
	store_.save(settings_);
	// The console manager moved to it already; the FTP client follows. The
	// rest asks for the port each time it connects.
	FtpClient::Config config = post.ftp->config();
	config.port = port;
	post.ftp->setConfig(config);
	post.activity->setPort(port);
	qInfo("FTP: using port %u from now on (it did not answer on %u)", static_cast<unsigned>(port),
		static_cast<unsigned>(before));
	setStatusMessage(tr("FTP answered on port %1, not on %2: OrbisLink uses port %1 from now on.")
						 .arg(port)
						 .arg(before));
	emit settingsChanged();
}

QString AppController::ftpSearchReport() const
{
	if(status_.ftpSearch.empty())
		return QString();
	const bool ps5 = activeIsPs5();
	QString report;
	for(const PortAnswer &answer : status_.ftpSearch)
	{
		QString said;
		if(!answer.open)
			said = QStringLiteral("closed");
		else if(answer.ftp())
			said = QStringLiteral("FTP — ") + QString::fromStdString(answer.greeting);
		else if(answer.greeting.empty())
			said = QStringLiteral("open, but it did not greet as FTP");
		else
			said = QStringLiteral("open, not FTP — ") + QString::fromStdString(answer.greeting);
		const std::string use = knownPortUse(answer.port, ps5);
		report += QStringLiteral("  %1  %2").arg(answer.port, -5).arg(said, -36);
		if(!use.empty())
			report += QStringLiteral("  %1").arg(QString::fromStdString(use));
		report += QLatin1Char('\n');
	}
	return report;
}

// On a PS5, FTP and the installer only exist with a jailbreak (etaHEN has
// both, off by default). When they answer they are used as on the PS4;
// when they do not, they are not "broken" — most likely they do not exist —
// and the indicator stays grey explaining what is missing.
bool AppController::consoleAway() const
{
	return status_.ftp.state == ServiceState::Unavailable && status_.installer.state == ServiceState::Unavailable;
}
QString AppController::ftpState() const
{
	if(activeIsPs5() && status_.ftp.state == ServiceState::Unavailable)
		return QStringLiteral("not-applicable");
	return stateName(status_.ftp.state);
}
QString AppController::ftpHint() const
{
	if(status_.ftp.state == ServiceState::Available)
		return QString::fromStdString(status_.ftp.detail);
	QStringList tried;
	for(const PortAnswer &answer : status_.ftpSearch)
		tried << QString::number(answer.port);
	if(tried.isEmpty())
		tried << QString::number(activeFtpPort());
	return tr("FTP is not running on the console: nothing answered on %1.").arg(tried.join(QStringLiteral(", ")))
		+ QLatin1Char('\n') + ftpWays();
}
QString AppController::installerHelpKind() const
{
	// "installer": a PS5's, where Payloads can start it; "rpi": a PS4's app.
	return activeTakenForPs5() ? QStringLiteral("installer") : QStringLiteral("rpi");
}

QString AppController::installerHelpTitle() const
{
	return tr("No installer running on the console");
}

QString AppController::installerWays() const
{
	const bool ps5 = activeTakenForPs5();
	const provider::Jailbreak runs = jailbreaks_.value(QString::fromStdString(settings_.consoleAddress));
	const std::string &name = runs.name;
	QStringList ways;
	if(activeInstallerPort() == 9090
		&& std::any_of(settings_.consoles.begin(), settings_.consoles.end(), [this](const ConsoleEntry &console) {
			   return console.address == settings_.consoleAddress && console.type.empty();
		   }))
		ways << tr("• It is not known whether this is a PS4 or a PS5, so it was asked on port 12800 and not on 9090. The "
				   "app learns which once it finds the console on the network, turned on.");
	if(ps5 && silentLoader_ == settings_.consoleAddress)
		ways << tr("• nexHEN cannot be sent: the console's ELF loader (port 9021) does not answer. Run the jailbreak again, "
				   "then press Try now in the queue. If the app does not offer to send nexHEN then, send it in Payloads.");
	if(ps5)
		ways << tr("• In Payloads, press Run on Prospero Manager (when it is on the console).");
	if(ps5 ? name.empty() || name == "etaHEN" : name == "etaHEN")
		ways << tr("• In etaHEN, turn on DPI v2 (Direct Package Installer V2) in its toolbox, under Services.");
	if(name == "OnionHEN" && runs.by == provider::JailbreakBy::Api)
		ways << tr("• OnionHEN's package installer is on, but it takes packages from a browser only: open http://%1:%2 and "
				   "drop the package there.").arg(QString::fromStdString(settings_.consoleAddress))
				   .arg(activeInstallerPort() == 9090 ? 12800 : activeInstallerPort());
	if(name == "OnionHEN" || (name.empty() && ps5))
		ways << tr("• OnionHEN has no installer this app can use: send the package over FTP to /data/pkg and install it "
				   "from its Toolbox.");
	if(name == "GoldHEN" || (name.empty() && !ps5))
		ways << tr("• With GoldHEN, open Remote Package Installer on the PS4 and keep it in the foreground: in the "
				   "background it does not answer.");
	if(name.empty() || name == "nexHEN")
		ways << tr("• With nexHEN, its package server has to be on (it is by default), with the installer port here at "
				   "%1.").arg(ps5 ? 9090 : 12800);
	return ways.join(QLatin1Char('\n'));
}

QString AppController::ftpWays() const
{
	const std::string type = activeConsoleType();
	const std::string name = jailbreaks_.value(QString::fromStdString(settings_.consoleAddress)).name;
	const bool anyPs4 = name.empty() && type != "ps5";
	const bool anyPs5 = name.empty() && type != "ps4";
	QStringList ways;
	if(anyPs4 || name == "GoldHEN")
		ways << tr("• With GoldHEN, its FTP server has to be on (it is by default): in GoldHEN's settings, the server "
				   "settings.");
	if(name.empty() || name == "nexHEN")
		ways << tr("• With nexHEN, its FTP service (port 2121) is on by default: check it in the toolbox.");
	if(anyPs5 || name == "etaHEN")
		ways << tr("• In etaHEN, turn on FTP in its toolbox, under Services.");
	if(anyPs5 || name == "OnionHEN")
		ways << tr("• With OnionHEN, add its FTP plugin (FTPS00001.elf, port 1337).");
	// The official ftpsrv does not start there, though it is the one the community list has.
	if((anyPs5 || name == "etaHEN") && ps5FirmwareOf(settings_, settings_.consoleAddress) >= 0x1440)
		ways << tr("• Load zftpd 1.7.3 or newer (port 2120), or drakmor's ftpsrv 1.16.1-ng or newer (port 2121), with your "
				   "payload loader or from this PC in Payloads → Send from this PC…. The official ftpsrv 0.23 stops at "
				   "firmware 14.23.");
	else if(anyPs5 || name == "etaHEN")
		ways << tr("• On a PS5, load the ftpsrv payload with your payload loader, or from this PC in Payloads → Send "
				   "from this PC…");
	return ways.join(QLatin1Char('\n'));
}

QString AppController::installerHelpText() const
{
	if(!activeTakenForPs5())
		return tr("To install packages, the PS4 needs an installer running on it:") + QLatin1Char('\n') + installerWays()
			+ QLatin1Char('\n') + tr("The install waits in the queue and starts by itself once it answers.");
	const std::string name = jailbreaks_.value(QString::fromStdString(settings_.consoleAddress)).name;
	QStringList after { tr("The install waits in the queue and goes on by itself once one of them answers.") };
	if(name != "nexHEN")
		after << tr("To have it every time, turn on Prospero Manager's switch in Payloads: it then starts with each "
					"jailbreak. When Payload Manager keeps it, add it to the autoload list on its page instead.");
	if(name.empty() || name == "nexHEN")
		after << tr("nexHEN does not use the switches in Payloads: its own package server starts with it.");
	return tr("To install packages, the PS5 needs an installer running on it. Do one of these:") + QLatin1Char('\n')
		+ installerWays() + QLatin1Char('\n') + after.join(QLatin1Char(' '));
}

QString AppController::ftpHelpTitle() const
{
	return tr("FTP is not running on the console");
}

QString AppController::ftpHelpText() const
{
	return tr("OrbisLink reaches the console's files over FTP, and nothing answers. Check this:\n"
			  "• The jailbreak is loaded: after the console restarts, it has to be run again.") + QLatin1Char('\n')
		+ ftpWays() + QLatin1Char('\n') + tr("OrbisLink finds it by itself on the usual ports (%1).")
			.arg(activeTakenForPs5() ? QStringLiteral("1337, 2121, 21, 2120") : QStringLiteral("2121, 1337, 21"));
}

QString AppController::installerState() const
{
	if(activeIsPs5() && status_.installer.state == ServiceState::Unavailable)
		return QStringLiteral("not-applicable");
	return stateName(status_.installer.state);
}
QString AppController::installerHint() const
{
	// A provider that installs was found but cannot now, or what answers refuses: its own reason.
	bool told = startsWith(status_.installer.hint, provider::kNotAccepted);
	for(const provider::ProviderReport &report : status_.providers)
		told = told || (report.present && report.info(provider::Capability::Install).support != provider::Support::Unsupported);
	if(activeTakenForPs5() && status_.installer.state != ServiceState::Available && !told)
		return tr("No installer is running on the console:") + QLatin1Char('\n') + installerWays();
	return status_.installer.state == ServiceState::Available
		? QString::fromStdString(status_.installer.detail)
		: translateMessage(status_.installer.hint);
}
bool AppController::canInstallDirectly() const { return status_.canInstallDirectly(); }
bool AppController::canUseFtp() const { return status_.canUseFtp(); }
std::string AppController::consoleOf(const QString &taskId) const
{
	const InstallQueue *const queue = queueWith(taskId);
	for(const auto &[id, post] : posts_)
		if(queue && post.queue.get() == queue)
			return id;
	return std::string();
}

bool AppController::isOfAnotherConsole(const QString &taskId) const
{
	const InstallQueue *const queue = queueWith(taskId);
	return queue && queue != queue_.get();
}

bool AppController::queuePaused() const { return pausedByPerson_ || (queue_ && queue_->paused()); }
bool AppController::waitingForInstaller() const { return queue_ && queue_->waitingForService() && !queue_->waitingForFtp(); }
bool AppController::waitingForFtp() const { return queue_ && queue_->waitingForFtp(); }
QString AppController::pauseReason() const
{
	return queue_ ? translateMessage(queue_->pauseReason()) : QString();
}

QString AppController::httpServerAddress() const
{
	if(!httpServer_ || !httpServer_->running())
		return tr("stopped");
	return QStringLiteral("http://%1:%2")
		.arg(QString::fromStdString(httpServer_->bindAddress()))
		.arg(httpServer_->port());
}

namespace {

// A folder as the pinned chips show it: "/data/pkg/" (the root stays "/").
std::string pinnedForm(const std::string &path)
{
	const std::string folder = normalizeRemotePath(path);
	return folder == "/" ? folder : folder + "/";
}

} // namespace

std::vector<std::string> &AppController::pinnedFolders()
{
	return activeIsPs5() ? settings_.ftpPinnedFoldersPs5 : settings_.ftpPinnedFolders;
}

const std::vector<std::string> &AppController::pinnedFolders() const
{
	return activeIsPs5() ? settings_.ftpPinnedFoldersPs5 : settings_.ftpPinnedFolders;
}

QStringList AppController::ftpShortcuts() const
{
	QStringList shortcuts;
	for(const std::string &path : pinnedFolders())
		shortcuts << QString::fromStdString(pinnedForm(path));
	return shortcuts;
}

void AppController::setStreamAspect(const QString &aspect)
{
	if(aspect != QLatin1String("fit") && aspect != QLatin1String("4:3") && aspect != QLatin1String("fill"))
		return;
	if(settings_.streamAspect == aspect.toStdString())
		return;
	settings_.streamAspect = aspect.toStdString();
	store_.save(settings_);
	emit streamAspectChanged();
}

void AppController::setStreamQuality(int resolution, int fps)
{
	if(!validStreamQuality(resolution, fps))
		return;
	if(settings_.streamResolution == resolution && settings_.streamFps == fps)
		return;
	settings_.streamResolution = resolution;
	settings_.streamFps = fps;
	store_.save(settings_);
}

void AppController::setStreamLayout(const QString &layout)
{
	if(layout != QLatin1String("side") && layout != QLatin1String("stacked") && layout != QLatin1String("pip"))
		return;
	if(settings_.streamLayout == layout.toStdString())
		return;
	settings_.streamLayout = layout.toStdString();
	store_.save(settings_);
	emit streamLayoutChanged();
}

namespace {

const QStringList &themeColorKeys()
{
	static const QStringList keys = { QStringLiteral("accent"), QStringLiteral("hen"), QStringLiteral("ok"),
		QStringLiteral("warn"), QStringLiteral("error"), QStringLiteral("background"),
		QStringLiteral("panel"), QStringLiteral("text") };
	return keys;
}

QVariantMap colorsToMap(const std::map<std::string, std::string> &colors)
{
	QVariantMap map;
	for(const auto &pair : colors)
		map.insert(QString::fromStdString(pair.first), QString::fromStdString(pair.second));
	return map;
}

} // namespace

FtpClient::Config AppController::ftpClientConfig() const
{
	if(ftp_)
		return ftp_->config();
	FtpClient::Config config;
	config.host = settings_.consoleAddress;
	config.port = activeFtpPort();
	return config;
}

std::shared_ptr<library::ActivityKeeper> AppController::activityAt(const std::string &address) const
{
	const auto its = std::find_if(posts_.begin(), posts_.end(),
		[&address](const auto &one) { return !one.second.gone && one.second.entry.address == address; });
	return its == posts_.end() ? nullptr : its->second.activity;
}

QString AppController::otherIsAtIt(const library::ActivityJob &whose)
{
	const QString title = QString::fromStdString(whose.title.empty() ? whose.titleId : whose.title);
	return (whose.from == "tv" ? tr("The TV is working on «%1» on this console: try again once it is done.")
		: whose.from == "pc" ? tr("Another PC is working on «%1» on this console: try again once it is done.")
		: tr("Somebody is working on «%1» on this console from the phone: try again once that is done.")).arg(title);
}

QString AppController::atWorkAt(const QString &address, QString *installing) const
{
	const auto its = std::find_if(posts_.begin(), posts_.end(),
		[host = address.toStdString()](const auto &one) { return !one.second.gone && one.second.entry.address == host; });
	if(its == posts_.end())
		return QString();
	const ConsolePost &post = its->second;
	const auto changes = [installing](const library::ActivityJob &job) {
		if(job.state == "installing" && installing && installing->isEmpty())
			*installing = QString::fromStdString(job.title.empty() ? job.titleId : job.title);
		return job.state == "sending" || job.state == "removing";
	};
	std::vector<library::ActivityJob> ours;
	if(post.queue)
		ours = activityOfQueue(post.queue->tasks(), {}, post.queue->paused()).jobs;
	if(post.besides)
	{
		std::lock_guard<std::mutex> lock(post.besides->mutex);
		ours.insert(ours.end(), post.besides->jobs.begin(), post.besides->jobs.end());
	}
	for(const library::ActivityJob &job : ours)
		if(changes(job))
			return tr("OrbisLink is working on «%1» on this console: try again once it is done, or cancel it.")
				.arg(QString::fromStdString(job.title.empty() ? job.titleId : job.title));
	if(post.activity)
		for(const library::ActivityKeeper::Other &other : post.activity->others())
			for(const library::ActivityJob &job : other.activity.jobs)
				if(!other.silent && changes(job))
					return otherIsAtIt(job);
	return QString();
}

FtpClient::Config AppController::ftpClientConfigFor(const std::string &address) const
{
	FtpClient::Config config = ftpClientConfig();
	if(address == settings_.consoleAddress)
		return config;
	config.host = address;
	config.port = settingsFor(settings_, address).ftpPort;
	config.mayChange = mayChangeAt(address);
	config.connectionLost = [who = who_, address]() { who->askAgain(address); };
	askAtOnce(&config, address);
	return config;
}

void AppController::askAtOnce(FtpClient::Config *config, const std::string &address) const
{
	const std::string console = consoleAt(address);
	std::shared_ptr<std::atomic<int>> &files = atOnce_[console];
	if(!files)
		files = std::make_shared<std::atomic<int>>(settingsFor(settings_, address).ftpMaxConnections);
	config->atOnce = files;
	config->tookFewer = [self = const_cast<AppController *>(this), life = lifeline_, console]() {
		life->post([self, console]() { self->tookFewer(console); });
	};
}

void AppController::tellAtOnce()
{
	for(auto &[console, files] : atOnce_)
		if(const int now = settingsFor(settings_, addressOf(console)).ftpMaxConnections; files->exchange(now) != now)
			tookTold_.erase(console);
}

void AppController::setFtpAtOnce(int files)
{
	if(files == ftpAtOnce())
		return;
	setFtpMaxConnectionsFor(settings_, settings_.consoleAddress, files);
	store_.save(settings_);
	tellAtOnce();
	emit settingsChanged();
}

void AppController::tookFewer(const std::string &console)
{
	// The first is refused before the others are all in: how many it takes is known a moment later.
	QTimer::singleShot(3000, this, [this, console]() {
		const FtpClient::Config config = ftpClientConfigFor(addressOf(console));
		const int most = FtpClient::mostLetIn(config);
		if(most < 1 || most >= FtpClient::filesAtOnce(config) || !tookTold_.insert(console).second)
			return;
		emit notify(tr("FTP"), tr("The console took only %1 at a time. The other files wait for their turn.").arg(most), false);
	});
}

FtpClient::Config AppController::ftpCopyConfigFor(const std::string &address) const
{
	FtpClient::Config config = ftpClientConfigFor(address);
	config.asStored = consoleIsPs5(address);
	return config;
}

std::function<bool(std::string *)> AppController::mayChangeAt(const std::string &address) const
{
	for(const ConsoleEntry &console : settings_.consoles)
		if(console.address == address)
			return [who = who_, id = console.id, address](std::string *why) { return who->mayChange(id, address, why); };
	return [](std::string *) { return true; }; // not one of the list
}

std::function<bool(std::string *)> AppController::mayInstallOn(const std::string &console) const
{
	return [who = who_, console, may = mayChangeAt(addressOf(console))](std::string *why) {
		if(console.empty() || who->listed(console))
			return may(why);
		*why = QT_TRANSLATE_NOOP("Messages", "The console this was for is no longer in the list: nothing was sent to another one");
		return false;
	};
}

std::function<std::vector<QueueTask>()> AppController::queueTasks() const
{
	return [queue = queue_]() {
		std::vector<QueueTask> tasks = queue->tasks();
		for(QueueTask &past : queue->history())
			tasks.push_back(std::move(past));
		return tasks;
	};
}

bool AppController::ftpAnswers(const std::string &address) const
{
	if(address == settings_.consoleAddress)
		return canUseFtp();
	return ftpReachable_.value(QString::fromStdString(address)).toBool();
}

QVariantMap AppController::themeColors() const { return colorsToMap(settings_.themeColors); }

QVariantList AppController::themePresets() const
{
	QVariantList list;
	for(const ThemePreset &preset : settings_.themePresets)
	{
		QVariantMap item;
		item[QStringLiteral("name")] = QString::fromStdString(preset.name);
		item[QStringLiteral("theme")] = QString::fromStdString(preset.theme);
		item[QStringLiteral("colors")] = colorsToMap(preset.colors);
		list << item;
	}
	return list;
}

void AppController::setThemeColor(const QString &key, const QString &color)
{
	if(!themeColorKeys().contains(key))
		return;
	const QColor parsed(color);
	if(color.isEmpty() || !parsed.isValid())
		settings_.themeColors.erase(key.toStdString());
	else
		settings_.themeColors[key.toStdString()] = parsed.name(QColor::HexRgb).toUpper().toStdString();
	// Changed by hand: it is no longer exactly the saved look.
	settings_.activePreset.clear();
	store_.save(settings_);
	emit themeColorsChanged();
}

namespace {

QString backdropFolder()
{
	return QDir(QString::fromStdString(SettingsStore::defaultDirectory())).filePath(QStringLiteral("backgrounds"));
}

} // namespace

void AppController::prepareBackdrop()
{
	backdropPath_.clear();
	if(settings_.backgroundImage.empty())
		return;
	const QFileInfo source(QString::fromStdString(settings_.backgroundImage));
	if(!source.exists())
	{
		logWarning("The background picture is gone (" + settings_.backgroundImage + "); back to the room.");
		settings_.backgroundImage.clear();
		settings_.backgroundTones.clear();
		return;
	}
	QDir folder = source.dir();
	const QString name = source.completeBaseName() + QStringLiteral("-blur%1.jpg").arg(settings_.backgroundBlur);
	const QString made = folder.filePath(name);
	if(!QFileInfo::exists(made))
	{
		const QImage picture = backdrop::load(source.filePath());
		if(picture.isNull() || !backdrop::blurred(picture, settings_.backgroundBlur).save(made, "JPG", 90))
		{
			logWarning("Could not prepare the background picture.");
			return;
		}
	}
	// Only the version in use is kept.
	const QStringList others = folder.entryList({ source.completeBaseName() + QStringLiteral("-blur*.jpg") }, QDir::Files);
	for(const QString &other : others)
		if(other != name)
			folder.remove(other);
	backdropPath_ = made;
}

QString AppController::backgroundUrl() const
{
	return backdropPath_.isEmpty() ? QString() : QUrl::fromLocalFile(backdropPath_).toString();
}

QVariantMap AppController::backgroundTones() const
{
	QVariantMap map;
	if(backdropPath_.isEmpty())
		return map;
	for(const auto &pair : settings_.backgroundTones)
		map.insert(QString::fromStdString(pair.first), QString::fromStdString(pair.second));
	return map;
}

bool AppController::chooseBackground(const QString &file)
{
	const QUrl url(file);
	const QString path = url.isLocalFile() ? url.toLocalFile() : file;
	const QImage picture = backdrop::load(path);
	if(picture.isNull())
	{
		emit notify(tr("Background"), tr("This picture cannot be read: it is damaged, too large or of a kind this version does not read. "
			"Save it again as PNG or JPEG, or smaller, and choose that one."), true);
		return false;
	}
	// A copy of its own: the original may move or be deleted.
	const QDir folder(backdropFolder());
	folder.mkpath(QStringLiteral("."));
	const QString copy = folder.filePath(QStringLiteral("picture-%1.jpg").arg(QDateTime::currentMSecsSinceEpoch()));
	if(!picture.save(copy, "JPG", 92))
	{
		emit notify(tr("Background"), tr("The picture could not be saved in the data folder."), true);
		return false;
	}
	const std::string previous = settings_.backgroundImage;
	const backdrop::Tones tones = backdrop::analyse(picture);
	settings_.backgroundImage = copy.toStdString();
	settings_.backgroundTones.clear();
	if(tones.average.isValid())
		settings_.backgroundTones["average"] = tones.average.name(QColor::HexRgb).toUpper().toStdString();
	if(tones.primary.isValid())
		settings_.backgroundTones["primary"] = tones.primary.name(QColor::HexRgb).toUpper().toStdString();
	if(tones.secondary.isValid())
		settings_.backgroundTones["secondary"] = tones.secondary.name(QColor::HexRgb).toUpper().toStdString();
	prepareBackdrop();
	// The picture chosen before, and what was made from it, go.
	if(!previous.empty() && previous != settings_.backgroundImage)
	{
		const QFileInfo old(QString::fromStdString(previous));
		for(const QString &made : old.dir().entryList({ old.completeBaseName() + QStringLiteral("*") }, QDir::Files))
			old.dir().remove(made);
	}
	store_.save(settings_);
	emit backgroundChanged();
	return true;
}

void AppController::clearBackground()
{
	if(settings_.backgroundImage.empty())
		return;
	const QFileInfo old(QString::fromStdString(settings_.backgroundImage));
	for(const QString &made : old.dir().entryList({ old.completeBaseName() + QStringLiteral("*") }, QDir::Files))
		old.dir().remove(made);
	settings_.backgroundImage.clear();
	settings_.backgroundTones.clear();
	backdropPath_.clear();
	store_.save(settings_);
	emit backgroundChanged();
}

void AppController::setBackgroundBlur(int strength)
{
	strength = std::clamp(strength, 0, 100);
	if(strength == settings_.backgroundBlur)
		return;
	settings_.backgroundBlur = strength;
	prepareBackdrop();
	store_.save(settings_);
	emit backgroundChanged();
}

void AppController::setBackgroundPalette(bool fromPicture)
{
	if(fromPicture == settings_.backgroundPalette)
		return;
	settings_.backgroundPalette = fromPicture;
	store_.save(settings_);
	emit backgroundChanged();
}

void AppController::setBackgroundMotion(bool moving)
{
	if(moving == settings_.backgroundMotion)
		return;
	settings_.backgroundMotion = moving;
	store_.save(settings_);
	emit backgroundChanged();
}

void AppController::setSoundLight(bool follows)
{
	if(follows == settings_.soundLight)
		return;
	settings_.soundLight = follows;
	store_.save(settings_);
	emit backgroundChanged();
}

void AppController::setShowSiblingTip(bool show)
{
	if(show == settings_.showSiblingTip)
		return;
	settings_.showSiblingTip = show;
	store_.save(settings_);
	emit showSiblingTipChanged();
}

void AppController::setShowTechnicalDetails(bool show)
{
	if(show == settings_.showTechnicalDetails)
		return;
	settings_.showTechnicalDetails = show;
	store_.save(settings_);
	emit showTechnicalDetailsChanged();
}

void AppController::setShadowMountMove(const std::string &address, const std::map<std::string, std::string> &move)
{
	const auto found = settings_.shadowMountMoves.find(address);
	if(move.empty() ? found == settings_.shadowMountMoves.end() : found != settings_.shadowMountMoves.end() && found->second == move)
		return;
	if(move.empty())
		settings_.shadowMountMoves.erase(address);
	else
		settings_.shadowMountMoves[address] = move;
	store_.save(settings_);
}

void AppController::setBackgroundAnimation(const QString &mode)
{
	const std::string value = mode.toStdString();
	if((value != "on" && value != "reduced" && value != "off") || value == settings_.backgroundAnimation)
		return;
	settings_.backgroundAnimation = value;
	store_.save(settings_);
	emit backgroundChanged();
}

QVariantMap AppController::scene() const
{
	const Settings::Scene &scene = settings_.scene;
	return { { QStringLiteral("shown"), scene.shown }, { QStringLiteral("sparks"), scene.sparks },
		{ QStringLiteral("glow"), scene.glow }, { QStringLiteral("speed"), scene.speed },
		{ QStringLiteral("light"), scene.light }, { QStringLiteral("theme"), QString::fromStdString(scene.theme) } };
}

void AppController::setScene(const QString &name, const QVariant &value)
{
	const QVariantMap before = scene();
	Settings::Scene &scene = settings_.scene;
	const int percent = std::clamp(value.toInt(), 0, 200);
	if(name == QLatin1String("shown"))
		scene.shown = value.toBool();
	else if(name == QLatin1String("light"))
		scene.light = value.toBool();
	else if(name == QLatin1String("sparks"))
		scene.sparks = percent;
	else if(name == QLatin1String("glow"))
		scene.glow = percent;
	else if(name == QLatin1String("speed"))
		scene.speed = percent;
	if(this->scene() == before)
		return;
	store_.save(settings_);
	emit backgroundChanged();
}

void AppController::resetThemeColors()
{
	if(settings_.themeColors.empty())
		return;
	settings_.themeColors.clear();
	settings_.activePreset.clear();
	store_.save(settings_);
	emit themeColorsChanged();
}

void AppController::saveThemePreset(const QString &name)
{
	const std::string trimmed = name.trimmed().toStdString();
	if(trimmed.empty())
		return;
	ThemePreset preset { trimmed, settings_.theme, settings_.themeColors };
	auto &presets = settings_.themePresets;
	auto same = std::find_if(presets.begin(), presets.end(),
		[&](const ThemePreset &p) { return p.name == trimmed; });
	if(same != presets.end())
		*same = preset;
	else
		presets.push_back(preset);
	settings_.activePreset = trimmed;
	store_.save(settings_);
	emit themePresetsChanged();
	emit themeColorsChanged();
	setStatusMessage(tr("Look \"%1\" saved.").arg(name.trimmed()));
}

void AppController::applyThemePreset(const QString &name)
{
	for(const ThemePreset &preset : settings_.themePresets)
	{
		if(preset.name != name.toStdString())
			continue;
		useTheme(settings_, knownTheme(preset.theme) ? preset.theme : "dark");
		settings_.themeColors = preset.colors;
		settings_.activePreset = preset.name;
		store_.save(settings_);
		emit backgroundChanged(); // the scene's last theme
		emit themeColorsChanged();
		emit settingsChanged();
		return;
	}
}

bool AppController::applyCustomLook()
{
	for(const ThemePreset &preset : settings_.themePresets)
	{
		if(preset.name == settings_.activePreset && !preset.colors.empty())
		{
			applyThemePreset(QString::fromStdString(preset.name));
			return true;
		}
	}
	if(settings_.lastCustomColors.empty())
		return false;
	settings_.themeColors = settings_.lastCustomColors;
	if(!settings_.lastCustomTheme.empty())
		useTheme(settings_, settings_.lastCustomTheme);
	store_.save(settings_);
	emit backgroundChanged(); // the scene's last theme
	emit themeColorsChanged();
	emit settingsChanged();
	return true;
}

void AppController::deleteThemePreset(const QString &name)
{
	auto &presets = settings_.themePresets;
	const auto before = presets.size();
	presets.erase(std::remove_if(presets.begin(), presets.end(),
					  [&](const ThemePreset &p) { return p.name == name.toStdString(); }),
		presets.end());
	if(presets.size() == before)
		return;
	if(settings_.activePreset == name.toStdString())
		settings_.activePreset.clear();
	store_.save(settings_);
	emit themePresetsChanged();
}

bool AppController::isFtpPinned(const QString &path) const
{
	const std::string folder = pinnedForm(path.toStdString());
	for(const std::string &pinned : pinnedFolders())
		if(pinnedForm(pinned) == folder)
			return true;
	return false;
}

void AppController::pinFtpFolder(const QString &path)
{
	if(path.trimmed().isEmpty() || isFtpPinned(path))
		return;
	pinnedFolders().push_back(pinnedForm(path.toStdString()));
	store_.save(settings_);
	emit ftpShortcutsChanged();
	setStatusMessage(tr("%1 pinned to the top.").arg(QString::fromStdString(pinnedForm(path.toStdString()))));
}

void AppController::unpinFtpFolder(const QString &path)
{
	const std::string folder = pinnedForm(path.toStdString());
	auto &pinned = pinnedFolders();
	const auto before = pinned.size();
	pinned.erase(std::remove_if(pinned.begin(), pinned.end(),
					 [&](const std::string &p) { return pinnedForm(p) == folder; }),
		pinned.end());
	if(pinned.size() == before)
		return;
	store_.save(settings_);
	emit ftpShortcutsChanged();
	setStatusMessage(tr("%1 removed from the top.").arg(QString::fromStdString(folder)));
}

QString AppController::version() const { return QCoreApplication::applicationVersion(); }

void AppController::setStatusMessage(const QString &message)
{
	statusMessage_ = message;
	emit statusMessageChanged();
}

void AppController::setFtpBusy(bool busy)
{
	if(ftpBusy_ == busy)
		return;
	ftpBusy_ = busy;
	emit ftpBusyChanged();
}

void AppController::refreshQueueModel()
{
	if(!queue_)
		return;
	if(!keepSoon_.isActive())
		keepSoon_.start(); // something in a queue changed
	// Pending/running tasks first, then the recent history.
	std::vector<QueueTask> combined = queue_->tasks();
	// Its newest only: with a big folder to recover it keeps thousands more.
	std::vector<QueueTask> history = queue_->history(100);
	// The other consoles' too, the newest first among them all.
	bool others = false;
	std::vector<QueueTask> stranded; // of consoles that left the list: they show, but nothing is on its way
	std::map<std::string, std::string> whose; // which console each of theirs is for: more than one may be at work
	for(const auto &[id, post] : posts_)
		if(post.queue != queue_)
		{
			const std::vector<QueueTask> waiting = post.queue->tasks(), past = post.queue->history(100);
			const std::string name = shownName(post).toStdString();
			for(const auto *jobs : { &waiting, &past })
				for(const QueueTask &job : *jobs)
					whose[job.id] = name;
			std::vector<QueueTask> &to = post.gone ? stranded : combined;
			to.insert(to.end(), waiting.begin(), waiting.end());
			history.insert(history.end(), past.begin(), past.end());
			others = others || !past.empty();
		}
	if(others)
		std::stable_sort(history.begin(), history.end(),
			[](const QueueTask &a, const QueueTask &b) { return a.finishedAtUnix > b.finishedAtUnix; });
	const std::vector<QueueTask> tasks = combined;
	combined.insert(combined.end(), stranded.begin(), stranded.end());
	const size_t historyShown = 20;
	for(size_t i = 0; i < history.size() && i < historyShown; ++i)
		combined.push_back(history[i]);
	queueModel_.applySnapshot(combined, whose);
	if(!queuedMessage_.isEmpty() && std::all_of(tasks.begin(), tasks.end(), [](const QueueTask &task) { return task.isTerminal(); }))
	{
		if(statusMessage_ == queuedMessage_)
			setStatusMessage(QString());
		queuedMessage_.clear();
	}

	// The uploads still on their way, for the file list.
	QVariantList uploads;
	for(const QueueTask &task : queue_->tasks())
	{
		if(task.mode != TransferMode::FtpUpload || task.isTerminal())
			continue;
		QVariantMap item;
		const auto [directory, name] = uploadLandsAt(task);
		item[QStringLiteral("name")] = name;
		item[QStringLiteral("directory")] = directory;
		item[QStringLiteral("percent")] = task.percent();
		item[QStringLiteral("sending")] = task.state == TaskState::Sending;
		uploads << item;
		// One that starts going into the folder on screen: the list is read
		// again, so it shows there at once, with how far it is.
		if(task.state == TaskState::Sending && !uploadsListed_.contains(QString::fromStdString(task.id))
			&& normalizeRemotePath(item.value(QStringLiteral("directory")).toString().toStdString())
				== normalizeRemotePath(ftpPath_.toStdString()))
		{
			uploadsListed_.insert(QString::fromStdString(task.id));
			QTimer::singleShot(1500, this, [this]() { refreshFtpListing(false); });
		}
	}
	if(uploads != ftpUploads_)
	{
		ftpUploads_ = uploads;
		emit ftpUploadsChanged();
	}

	// Each file's latest news: a task under way wins (installing over
	// sending), otherwise the newest finished one says how it ended. And each send's own, as another of the same file may have
	// come after it.
	QVariantMap transfers, ofTasks;
	const auto sendOf = [](const QueueTask &task) { return QString::fromStdString(task.sentBy.empty() ? task.id : task.sentBy); };
	const auto tellWhose = [&](QVariantMap &item, const QueueTask &task) {
		item[QStringLiteral("taskId")] = QString::fromStdString(task.id);
		item[QStringLiteral("send")] = sendOf(task);
		item[QStringLiteral("mode")] = task.mode != TransferMode::FtpUpload ? QStringLiteral("install") : QStringLiteral("send");
		if(const auto its = whose.find(task.id); its != whose.end()) // only when it is not the console in use
			item[QStringLiteral("console")] = QString::fromStdString(its->second);
	};
	for(const QueueTask &task : tasks)
	{
		if(task.isTerminal())
			continue;
		const QString key = transferKey(QString::fromStdString(task.localPath));
		const bool installing = task.mode != TransferMode::FtpUpload;
		QVariantMap item;
		item[QStringLiteral("stage")] = installing ? QStringLiteral("installing") : QStringLiteral("sending");
		item[QStringLiteral("percent")] = task.percent();
		item[QStringLiteral("waiting")] = task.state == TaskState::Pending;
		// How fast it goes and how long it has left, while it moves.
		const bool moving = task.state == TaskState::Sending || task.state == TaskState::Installing;
		item[QStringLiteral("speedText")] = moving && task.bytesPerSecond > 1.0
			? QString::fromStdString(humanBytes(static_cast<int64_t>(task.bytesPerSecond))) + QStringLiteral("/s")
			: QString();
		item[QStringLiteral("etaText")] = moving && task.etaSeconds > 0
			? QString::fromStdString(humanDuration(task.etaSeconds))
			: QString();
		tellWhose(item, task);
		if(installing || !transfers.contains(key))
			transfers[key] = item;
		if(installing || !ofTasks.contains(sendOf(task)))
			ofTasks[sendOf(task)] = item;
	}
	QMap<QString, qlonglong> unfinished;
	for(const QueueTask &task : history)
	{
		const QString key = transferKey(QString::fromStdString(task.localPath));
		if(task.state != TaskState::Completed)
			unfinished[key] = unfinished.contains(key) && (unfinished[key] == 0 || task.finishedAtUnix <= 0)
				? 0 : qMax<qlonglong>(unfinished.value(key), task.finishedAtUnix);
		QVariantMap item;
		const bool installing = task.mode != TransferMode::FtpUpload || task.installedFromConsole;
		item[QStringLiteral("stage")] = task.state == TaskState::Completed
			? (installing ? QStringLiteral("installed") : QStringLiteral("sent"))
			: task.state == TaskState::Cancelled ? QStringLiteral("cancelled") : QStringLiteral("error");
		item[QStringLiteral("percent")] = 100.0;
		item[QStringLiteral("message")] = translateMessage(task.message);
		tellWhose(item, task);
		item[QStringLiteral("note")] = queueModel_.note(QString::fromStdString(task.id));
		item[QStringLiteral("fromConsole")] = task.installedFromConsole;
		if(!transfers.contains(key))
			transfers[key] = item;
		if(!ofTasks.contains(sendOf(task)))
			ofTasks[sendOf(task)] = item;
	}
	for(auto it = unfinished.cbegin(); it != unfinished.cend(); ++it)
	{
		QVariantMap item = transfers.value(it.key()).toMap();
		item[QStringLiteral("unfinished")] = it.value();
		transfers[it.key()] = item;
	}
	if(transfers != transfers_ || ofTasks != ofTasks_)
	{
		transfers_ = transfers;
		ofTasks_ = ofTasks;
		emit transfersChanged();
	}
}

QString AppController::transferKey(const QString &localPath)
{
	return QueueModel::fileKey(localPath);
}

std::pair<QString, QString> AppController::uploadLandsAt(const QueueTask &task) const
{
	return { task.remotePath.empty() ? uploadDirectory()
									 : QString::fromStdString(normalizeRemotePath(
										   task.remotePath.substr(0, task.remotePath.find_last_of('/') + 1))),
		QString::fromStdString(sanitizeFileName(task.remoteName.empty() ? task.localPath : task.remoteName)) };
}

QString AppController::uploadDirectory() const
{
	return QString::fromStdString(normalizeRemotePath(
		settings_.ftpUploadDirectory.empty() ? std::string("/data/pkg/") : settings_.ftpUploadDirectory));
}

bool AppController::isDiscImageName(const QString &fileName)
{
	// What the PS1/PS2 converter reads (fpkg/disc_scanner.cpp).
	const QString suffix = QFileInfo(fileName).suffix().toLower();
	return suffix == QLatin1String("iso") || suffix == QLatin1String("bin") || suffix == QLatin1String("img")
		|| suffix == QLatin1String("cue");
}

QStringList AppController::collectPkgFiles(const QStringList &paths)
{
	QStringList result;
	for(const QString &path : paths)
	{
		const QFileInfo info(path);
		if(info.isDir())
		{
			// Dropped folder: look for .pkg recursively (§5.7).
			QDirIterator it(path, QStringList { QStringLiteral("*.pkg") }, QDir::Files,
				QDirIterator::Subdirectories);
			while(it.hasNext())
				result << it.next();
		}
		else if(info.isFile())
			result << info.absoluteFilePath();
	}
	result.sort(Qt::CaseInsensitive);
	return result;
}

void AppController::dropUrls(const QList<QUrl> &urls, int mode)
{
	QStringList paths;
	for(const QUrl &url : urls)
	{
		if(url.isLocalFile())
			paths << url.toLocalFile();
	}
	addPaths(paths, mode, mode == 1 ? ftpPath_ : QString());
}

void AppController::readPackageFacts(const QStringList &paths, const QStringList &taskIds)
{
	// On a worker thread: it is disk reading.
	std::thread([this, life = lifeline_, paths, taskIds]() {
		PkgInspector inspector;
		for(int i = 0; i < paths.size() && i < taskIds.size(); ++i)
		{
			const PkgInfo info = inspector.inspect(paths[i].toStdString());
			const QString taskId = taskIds[i];
			if(!info.iconPng.empty())
			{
				const QByteArray png(reinterpret_cast<const char *>(info.iconPng.data()),
					static_cast<int>(info.iconPng.size()));
				const QString dataUri = QStringLiteral("data:image/png;base64,")
					+ QString::fromLatin1(png.toBase64());
				life->post([this, taskId, dataUri]() { queueModel_.setIcon(taskId, dataUri); });
			}
			if(!info.valid)
				continue;
			const bool official = info.official;
			const bool ps5 = info.ps5;
			const int required = info.requiredFirmware;
			const QString category = QString::fromLatin1(pkgCategoryCode(info.kind));
			const QString title = QString::fromStdString(info.displayTitle());
			life->post([this, taskId, official, ps5, required, category, title]() {
				PackageFacts facts;
				facts.official = official;
				facts.ps5 = ps5;
				facts.requiredFirmware = required;
				facts.category = category;
				facts.title = title;
				facts.warning = packageWarning(official, required, category, ps5);
				packageFacts_.insert(taskId, facts);
				queueModel_.setPackageFacts(taskId,
					QString::fromStdString(firmwareText(static_cast<uint16_t>(required))), facts.warning);
				if(!facts.warning.isEmpty())
					emit notify(title, facts.warning, true);
			});
		}
	}).detach();
}

QVariantMap AppController::consoleStatusDetails() const
{
	QVariantMap details;
	const bool ftpUp = status_.ftp.state == ServiceState::Available;
	details[QStringLiteral("ftpPort")] = ftpUp ? static_cast<int>(status_.ftpPort) : 0;
	const std::string greeting = ftpUp ? status_.ftp.detail : std::string();
	details[QStringLiteral("ftpGreeting")] = QString::fromStdString(greeting);
	const FtpServerInfo server = ftpServerFromGreeting(greeting);
	details[QStringLiteral("ftpServer")] = QString::fromStdString(server.name);
	details[QStringLiteral("ftpServerVersion")] = QString::fromStdString(server.version);
	details[QStringLiteral("installerPort")] = static_cast<int>(activeInstallerPort());
	// The room left on each disk the file list has asked about (AVBL), when
	// the server said it.
	QVariantList space;
	for(auto it = ftpFree_.cbegin(); it != ftpFree_.cend(); ++it)
		if(it.value().first >= 0)
		{
			QVariantMap disk;
			disk[QStringLiteral("disk")] = it.key();
			disk[QStringLiteral("bytes")] = static_cast<double>(it.value().first);
			space << disk;
		}
	details[QStringLiteral("freeSpace")] = space;
	details[QStringLiteral("freeSpaceRefused")] = ftp_ && ftp_->refusedFreeSpace();
	details[QStringLiteral("titanCore")] = titanCoreReport_;
	// The console providers, from what the last check found (providers/);
	// nothing is asked of the console here.
	QVariantList providers;
	for(const provider::ProviderReport &report : status_.providers)
	{
		QVariantMap item;
		item[QStringLiteral("id")] = QString::fromStdString(report.id);
		item[QStringLiteral("name")] = translateMessage(report.name);
		item[QStringLiteral("present")] = report.present;
		item[QStringLiteral("version")] = QString::fromStdString(report.version);
		item[QStringLiteral("detectedBy")] = translateMessage(report.detectedBy);
		item[QStringLiteral("capabilitiesUnknown")] = translateMessage(report.capabilitiesUnknown);
		QVariantList capabilities;
		for(provider::Capability capability : provider::kAllCapabilities)
		{
			const provider::CapabilityInfo &info = report.info(capability);
			QVariantMap entry;
			entry[QStringLiteral("id")] = QString::fromLatin1(provider::toString(capability));
			entry[QStringLiteral("support")] = QString::fromLatin1(provider::toString(info.support));
			entry[QStringLiteral("reach")] = QString::fromLatin1(provider::toString(info.reach));
			entry[QStringLiteral("port")] = static_cast<int>(info.port);
			entry[QStringLiteral("note")] = translateMessage(info.note);
			capabilities << entry;
		}
		item[QStringLiteral("capabilities")] = capabilities;
		providers << item;
	}
	details[QStringLiteral("providers")] = providers;
	details[QStringLiteral("providerChoice")] = QString::fromStdString(activeProviderChoice(settings_));
	details[QStringLiteral("novaPort")] = status_.nova.found ? static_cast<int>(status_.nova.port) : 0;
	details[QStringLiteral("novaRelease")] = QString::fromStdString(status_.nova.bridgeRelease);
	details[QStringLiteral("novaReplaceable")] = status_.nova.replaceable;
	details[QStringLiteral("novaVersion")] = QString::fromStdString(status_.nova.bridgeVersion);
	// Which provider an install goes through now, or why none.
	std::string why;
	const std::string via = installer_ ? installer_->pick(provider::Capability::Install, &why) : std::string();
	QVariantMap install;
	install[QStringLiteral("id")] = QString::fromStdString(via);
	install[QStringLiteral("why")] = translateMessage(why);
	for(const provider::ProviderReport &report : status_.providers)
		if(report.id == via)
		{
			install[QStringLiteral("name")] = translateMessage(report.name);
			install[QStringLiteral("port")] = static_cast<int>(report.info(provider::Capability::Install).port);
		}
	details[QStringLiteral("installVia")] = install;
	return details;
}

provider::ProviderFacts AppController::providerFacts(const ConsoleStatus &status) const
{
	provider::ProviderFacts facts;
	facts.ftpOk = status.canUseFtp();
	facts.ftpPort = facts.ftpOk ? status.ftpPort : 0;
	facts.ftpGreeting = facts.ftpOk ? status.ftp.detail : std::string();
	facts.nova = status.nova;
	facts.klogPort = settings_.klogPort;
	return facts;
}

std::shared_ptr<provider::ProviderRouter> AppController::routerFor(const Settings &its) const
{
	provider::ProviderTarget target;
	target.host = its.consoleAddress;
	target.ps5 = consoleIsPs5(its.consoleAddress);
	target.installerPort = its.installerPort;
	return std::make_shared<provider::ProviderRouter>(target, activeProviderChoice(its));
}

std::shared_ptr<provider::ProviderRouter> AppController::installerRouter() const
{
	auto router = routerFor(settingsFor(settings_, settings_.consoleAddress));
	router->setFacts(providerFacts(status_));
	router->adopt(status_.providers);
	return router;
}

bool AppController::nexHenPresent() const
{
	for(const provider::ProviderReport &report : status_.providers)
		if(report.id == "nexhen" && report.offers(provider::Capability::InstallQueue))
			return true;
	return false;
}

bool AppController::toldByItsCard(const provider::NexHenItem &item, const std::vector<QueueTask> &jobs)
{
	if(item.state == "paused")
		return false; // only in nexHEN's list can it go on
	const bool failed = item.state == "error", over = failed || item.state == "done";
	const std::string number = queue_->consoleTaskName(item.id), told = number + " " + item.target;
	for(const QueueTask &job : jobs)
	{
		const bool asking = job.state == TaskState::Installing && job.consoleTaskId < 0; // its number is not known yet
		if(job.consoleTask != number && !asking)
			continue;
		// One served by this PC is known by its name: the address may have changed since.
		if(job.mode == TransferMode::ConsoleInstall
				? item.target != job.remotePath && item.target != provider::asThePs5NamesIt(job.remotePath)
				: !startsWith(item.target, "http://") || !endsWith(item.target, "/" + urlEncodePath(baseName(job.localPath))))
			continue;
		if(!job.isTerminal())
			return true;
		// Its end, not that this app stopped following it.
		if(over && (job.state == TaskState::Completed ? !failed || provider::leftToTheConsole(item)
				: failed && job.state == TaskState::Error && !job.installedFromConsole))
			nexHenTold_.insert(told);
	}
	return over && nexHenTold_.count(told) > 0;
}

void AppController::refreshNexHenQueue()
{
	nexHenQueueAction(QString(), -1);
}

void AppController::nexHenQueueAction(const QString &action, int id)
{
	if(!nexHenPresent())
	{
		if(!nexHenQueue_.isEmpty())
		{
			nexHenQueue_.clear();
			emit nexHenQueueChanged();
		}
		return;
	}
	// A read while one is out is dropped; a command never is.
	if(action.isEmpty() && nexHenAsking_.exchange(true))
		return;
	provider::ProviderTarget target;
	target.host = settings_.consoleAddress;
	target.ps5 = activeIsPs5();
	target.installerPort = activeInstallerPort();
	target.timeoutMs = 4000;
	const std::string command = action.toStdString();
	std::thread([this, life = lifeline_, target, command, id]() {
		provider::NexHenQueue queue;
		const InstallerResult result = command.empty() ? provider::readNexHenQueue(target, &queue)
													   : provider::nexHenQueueAction(target, command, id, &queue);
		if(!command.empty())
			logInfo("nexHEN: " + command + (command == "clear" ? std::string() : " " + std::to_string(id)) + " -> "
				+ (result.ok ? std::string("done") : result.message));
		const bool read = command.empty();
		const bool ok = result.ok;
		const QString why = translateMessage(result.message);
		life->post([this, queue, read, ok, why, ps5 = target.ps5]() {
			if(read)
				nexHenAsking_ = false;
			else if(!ok)
				setStatusMessage(tr("nexHEN did not take the command: %1").arg(why));
			// A read that failed keeps what was shown.
			if(!ok)
				return;
			std::vector<QueueTask> jobs;
			if(ps5)
				for(const auto &some : { queue_->tasks(), queue_->history(100) })
					jobs.insert(jobs.end(), some.begin(), some.end());
			QVariantList items;
			for(const provider::NexHenItem &item : queue.items)
				if(!ps5 || !toldByItsCard(item, jobs))
					items.append(QVariantMap { { QStringLiteral("id"), item.id },
						{ QStringLiteral("label"), QString::fromStdString(item.label.empty() ? item.target : item.label) },
						{ QStringLiteral("target"), QString::fromStdString(item.target) },
						{ QStringLiteral("state"), QString::fromStdString(item.state) },
						{ QStringLiteral("percent"), item.size > 0 && item.state == "uploading"
								? 100.0 * static_cast<double>(item.sent) / static_cast<double>(item.size) : item.pct },
						{ QStringLiteral("message"), QString::fromStdString(item.msg) } });
			if(items != nexHenQueue_)
			{
				nexHenQueue_ = items;
				emit nexHenQueueChanged();
			}
		});
	}).detach();
}

QString AppController::consoleFirmware() const
{
	return QString::fromStdString(firmwareText(consoleFirmware_));
}

void AppController::reportConsoleFirmware(const QString &address, const QString &systemVersion)
{
	if(address.toStdString() != settings_.consoleAddress)
		return;
	const uint16_t version = firmwareFromDiscovery(systemVersion.toStdString());
	// Not answering is not a new firmware: the last one known stays.
	if(version == 0 || version == consoleFirmware_)
		return;
	consoleFirmware_ = version;
	// Kept with the console: it shows next time too, even when the console
	// does not answer the search then.
	for(ConsoleEntry &console : settings_.consoles)
		if(console.address == settings_.consoleAddress && console.firmware != version)
		{
			console.firmware = version;
			store_.save(settings_);
		}
	emit consoleFirmwareChanged();
	refreshPackageWarnings();
}

QStringList AppController::directConsoles() const
{
	QStringList addresses;
	for(const ConsoleEntry &console : settings_.consoles)
		if(console.connectsDirectly)
			addresses.append(QString::fromStdString(console.address));
	return addresses;
}

void AppController::rememberDirectConsole(const QString &address)
{
	const std::string wanted = address.trimmed().toStdString();
	for(ConsoleEntry &console : settings_.consoles)
		if(console.address == wanted && !console.connectsDirectly)
		{
			console.connectsDirectly = true;
			store_.save(settings_);
			logInfo("Remote Play: " + wanted + " does not answer the search but takes a direct connection; "
				"its card says so from now on.");
			emit settingsChanged();
		}
}

void AppController::refreshPackageWarnings()
{
	for(auto it = packageFacts_.begin(); it != packageFacts_.end(); ++it)
	{
		PackageFacts &facts = it.value();
		const QString warning = packageWarning(facts.official, facts.requiredFirmware, facts.category, facts.ps5);
		if(warning == facts.warning)
			continue;
		facts.warning = warning;
		queueModel_.setPackageFacts(it.key(),
			QString::fromStdString(firmwareText(static_cast<uint16_t>(facts.requiredFirmware))), warning);
		if(!warning.isEmpty())
			emit notify(facts.title, warning, true);
	}
}

QString AppController::packageWarning(bool official, int requiredFirmware, const QString &category,
	bool ps5Package) const
{
	if(official)
		return tr("An official store package: it installs only with its licence. A jailbroken console "
			"installs fake packages (fpkg).");
	if(ps5Package)
	{
		if(!activeIsPs5())
			return tr("A PS5 package: only a PS5 installs it.");
		// A PS5 game made for a newer system software does not start either.
		if(consoleFirmware_ != 0 && requiredFirmware > consoleFirmware_)
			return tr("Needs firmware %1, and this PS5 runs %2: it installs, but does not start. Look for a "
				"backport of it.")
				.arg(QString::fromStdString(firmwareText(static_cast<uint16_t>(requiredFirmware))), consoleFirmware());
		return QString();
	}
	// Only a PS4 refuses to start what was made for a newer firmware; a
	// PS5 runs PS4 games whatever their firmware. A game or its update.
	const bool startable = category == QLatin1String("gd") || category == QLatin1String("gp");
	if(!activeIsPs5() && startable && consoleFirmware_ != 0 && requiredFirmware > consoleFirmware_)
		return tr("Needs firmware %1, and this PS4 runs %2: it installs, but does not start. Look for a "
			"version backported to %2.")
			.arg(QString::fromStdString(firmwareText(static_cast<uint16_t>(requiredFirmware))),
				consoleFirmware());
	return QString();
}

QString AppController::ps5StartHint(uint16_t version) const
{
	const QString firmware = QString::fromStdString(firmwareText(version));
	const QString ready = QLatin1Char(' ') + tr("After loading kstuff, wait for its message that starts with \"FPKG patch "
		"installed successfully\" before you send anything else or open a game (about 20 seconds on 14.x).");
	if(version == 0)
		return tr("A PS5 fake package starts with kstuff loaded on firmware up to 11.60; on 12.00–13.60, with kstuff-ng "
			"1.00 or newer or the Titan Core payload, not both; on 14.00–14.42 it is experimental and needs a kstuff "
			"made for 14.x.");
	const QString crashes = QLatin1Char(' ') + tr("Some users report that kstuff-ng 1.06 crashes their console on firmware "
		"13.60 and below, and that 1.05 does not.");
	if(version <= 0x1160)
		return tr("Installed: on firmware %1 it starts with kstuff loaded (kstuff-lite, kstuff-ng, or the one your "
			"enabler loads).").arg(firmware) + crashes;
	if(version <= 0x1360)
		return tr("On firmware %1 it starts with kstuff-ng 1.00 or newer, or with the Titan Core payload, loaded on the "
			"console: one of them, not both.").arg(firmware) + crashes + ready;
	if(version <= 0x1442)
		return tr("Experimental on firmware %1: it needs a kstuff made for 14.x. In the official kstuff-ng 1.06 that is "
			"the file kstuff-14xx.elf, not kstuff.elf. nexHEN 2.00 and newer load the right one; the one inside 1.50 stops at 13.60. Load it again after every "
			"restart.").arg(firmware) + ready + QLatin1Char(' ')
			+ tr("Bought PS5 games may still refuse to start (CE-100096-6) with some versions of kstuff loaded.");
	return tr("On firmware %1 this app knows of no method that starts a PS5 fake package (checked December 2026).")
		.arg(firmware);
}

QString AppController::restModeWarning(const QString &address) const
{
	return ps5FirmwareOf(settings_, address.toStdString()) < 0x1400 ? QString()
		: tr("On firmware 14.00 and newer some users report that the PS5 turned itself off in rest mode and then needed a "
			 "storage repair or a factory reset, which erases everything. Turning it off completely is safer. Keep a backup of your saves.");
}

bool AppController::queueBusy() const { return queue_ && queue_->working(); }

QStringList AppController::underWay() const
{
	QStringList work;
	for(const auto &[id, post] : posts_)
		for(const QueueTask &task : post.queue->needThisPc())
		{
			const QString name = QString::fromStdString(task.title.empty() ? baseName(task.localPath) : task.title);
			work << (task.mode == TransferMode::FtpUpload ? tr("Copying %1 to the console").arg(name)
														  : tr("Installing %1 from this PC").arg(name));
		}
	if(downloadActive_)
		work << (downloadMoving_ ? tr("Moving %1").arg(downloadName_) : tr("Copying %1").arg(downloadName_));
	return otherWork_ ? work + otherWork_() : work;
}

QString AppController::closingQuestion() const
{
	const QStringList work = sessionEnds_ ? QStringList() : underWay();
	return work.isEmpty() ? QString()
		: work.size() == 1 ? tr("%1 is still running. Closing stops it.").arg(work.first())
						   : tr("These are still running, and closing stops them:") + QLatin1String("\n• ")
			+ work.join(QLatin1String("\n• "));
}

bool AppController::workLeft() const
{
	return std::any_of(posts_.begin(), posts_.end(),
		[](const auto &post) { return !post.second.gone && unfinished(*post.second.queue); });
}

void AppController::setTaskNote(const QString &taskId, const QString &text)
{
	queueModel_.setNote(taskId, text);
	// A package or image made here shows it on its conversion card too.
	bool changed = false;
	for(QVariantMap *const map : { &transfers_, &ofTasks_ })
		for(auto it = map->begin(); it != map->end(); ++it)
		{
			QVariantMap item = it.value().toMap();
			if(item.value(QStringLiteral("taskId")).toString() != taskId
				|| item.value(QStringLiteral("note")).toString() == text)
				continue;
			item[QStringLiteral("note")] = text;
			it.value() = item;
			changed = true;
		}
	if(changed)
		emit transfersChanged();
}

void AppController::handImageToShadowMount(const QString &taskId, const QString &remotePath, const std::string &address)
{
	setTaskNote(taskId, tr("ShadowMountPlus: asking it to look…"));
	std::thread([this, life = lifeline_, taskId, remotePath, address]() {
		const bool asked = shadowmount::rescan(address);
		// Through the lifeline: this thread can outlive the window.
		life->post([this, address, asked]() { noteShadowMountAnswer(address, asked); });
		// Then its own list says whether it took the image: it registers one
		// after its stability wait (10 s by default), so it is asked a few times.
		const smp::Client client(address, smp::kDefaultPort);
		const bool canConfirm = asked && client.refusal().empty();
		if(canConfirm)
			life->post([this, taskId]() {
				setTaskNote(taskId, tr("ShadowMountPlus was asked to look: waiting for it to list the image…"));
			});
		bool listed = false;
		for(int attempt = 0; canConfirm && !listed && attempt < 8; ++attempt)
		{
			std::this_thread::sleep_for(std::chrono::seconds(attempt == 0 ? 2 : 5));
			const smp::Result images = client.call("/api/v1/images");
			for(const std::string &path : smp::parseImagePaths(images.body))
				listed = listed || path == remotePath.toStdString();
		}
		logInfo(std::string("ShadowMountPlus: an image landed where it looks; ")
			+ (!asked ? "its API did not answer: it finds it at its next scan, if it runs."
				: listed ? "it lists it." : "it was asked to scan."));
		const QString text = !asked
			? tr("ShadowMountPlus did not answer: it puts it on the home screen at its next scan, if it runs "
				 "(load it in Payloads).")
			: listed ? tr("ShadowMountPlus lists the image: it puts it on the home screen.")
			: canConfirm ? tr("ShadowMountPlus was asked to look, but does not list the image yet: it may still be "
							  "checking it. Look at the console's home screen in a minute.")
						 : tr("ShadowMountPlus: it puts it on the home screen now.");
		life->post([this, taskId, text]() { setTaskNote(taskId, text); });
	}).detach();
}

void AppController::noteShadowMountAnswer(const std::string &address, bool answered)
{
	QMetaObject::invokeMethod(this, [this, at = QString::fromStdString(address), answered]() {
		const bool before = shadowMountSilent();
		if(answered && shadowMountSilentAt_ == at)
			shadowMountSilentAt_.clear();
		else if(!answered)
			shadowMountSilentAt_ = at;
		if(before != shadowMountSilent())
			emit shadowMountChanged();
	}, Qt::QueuedConnection);
}

void AppController::startShadowMount(bool download)
{
	if(shadowMountStarting_ || !activeIsPs5() || (download && shadowMountDownloadFrom().isEmpty()))
		return;
	shadowMountStarting_ = true;
	emit shadowMountChanged();
	const std::string address = settings_.consoleAddress;
	const FtpClient::Config config = ftpClientConfigFor(address);
	setStatusMessage(tr("Starting ShadowMountPlus again…"));
	std::thread([this, life = lifeline_, address, config, download]() {
		const std::atomic<bool> never { false };
		const shadowmount::Restart outcome = shadowmount::restart(config, address, &never, download);
		life->post([this, address, outcome]() {
			shadowMountStarting_ = false;
			const bool started = outcome == shadowmount::Restart::Started;
			if(started && shadowMountSilentAt_ == QString::fromStdString(address))
				shadowMountSilentAt_.clear();
			// Named before any download: the second click agrees to it.
			shadowMountDownloadFrom_ = outcome == shadowmount::Restart::NotOnConsole
				? QUrl(QString::fromLatin1(payloads::kCatalogUrl)).host() : QString();
			emit shadowMountChanged();
			if(outcome == shadowmount::Restart::NotOnConsole)
				return setStatusMessage(tr("ShadowMountPlus's file is not on the console: nothing was sent."));
			const QString message = started
				? tr("ShadowMountPlus was started again: it scans everything in a few seconds.")
				: tr("ShadowMountPlus could not be started again: the log says why.");
			setStatusMessage(message);
			emit notify(QStringLiteral("ShadowMountPlus"), message, !started);
		});
	}).detach();
}

void AppController::followPs5Install(const QString &taskId, const QString &titleId, const std::string &address)
{
	uint16_t version = 0;
	for(const ConsoleEntry &console : settings_.consoles)
		if(console.address == address)
			version = static_cast<uint16_t>(console.firmware);
	const std::string firmware = firmwareText(version);
	const QString hint = ps5StartHint(version);
	const std::string wanted = asciiUpper(titleId.toStdString());
	std::thread([this, life = lifeline_, taskId, wanted, address, hint, firmware]() {
		const std::string base = "http://" + address + ":8097";
		HttpClient http(2500);
		// Why the last read failed, for the log: no answer, or an answer that
		// is not Titan Core's (another program on the port, another version).
		std::string why;
		auto readState = [&http, &base, &why](Json *state) {
			const HttpResponse reply = http.get(base + "/api/state");
			if(!reply.transportOk)
			{
				why = "no answer (" + reply.error + ")";
				return false;
			}
			if(reply.status != 200)
			{
				why = "HTTP " + std::to_string(reply.status) + " to /api/state";
				return false;
			}
			*state = Json::parse(reply.body);
			if(state->isObject() && (*state)["games"].isArray())
				return true;
			why = "a reply that is not Titan Core's state: " + reply.body.substr(0, 160);
			return false;
		};
		auto note = [this, &life, &taskId](const QString &text) {
			life->post([this, taskId, text]() { setTaskNote(taskId, text); });
		};
		auto report = [this, &life](const std::string &text) {
			const QString line = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")) + QStringLiteral("  ")
				+ QString::fromStdString(text);
			life->post([this, line]() { titanCoreReport_ = line; });
		};
		Json state;
		if(!readState(&state))
		{
			// No Titan Core there: what starts it on this firmware.
			logInfo("Titan Core on " + base + ": " + why + ". " + wanted + " installed on firmware "
				+ (firmware.empty() ? std::string("unknown") : firmware) + "; the card says what starts it.");
			report(wanted + ": Titan Core did not answer on 8097 — " + why);
			note(hint);
			return;
		}
		const std::string version = state["version"].toString();
		logInfo("Titan Core " + (version.empty() ? std::string("(no version)") : version) + " answers on " + base
			+ ": asking it to look for " + wanted + ".");
		note(tr("Titan Core: looking for it…"));
		auto rescan = [&http, &base]() {
			const HttpResponse reply = http.post(base + "/api/rescan", std::string(), "text/plain");
			if(!reply.transportOk || reply.status >= 300)
				logDebug("Titan Core: rescan answered " + (reply.transportOk ? "HTTP " + std::to_string(reply.status)
					: "nothing (" + reply.error + ")"));
		};
		rescan();
		const int64_t started = monotonicMillis();
		int64_t lastRescan = started;
		bool announcedWait = false;
		bool lostIt = false;
		std::string lastStatus;
		while(life->alive() && monotonicMillis() - started < 30 * 60 * 1000)
		{
			std::this_thread::sleep_for(std::chrono::seconds(3));
			if(!readState(&state))
			{
				if(!lostIt)
				{
					lostIt = true;
					logInfo("Titan Core stopped answering while following " + wanted + ": " + why + ".");
				}
				continue;
			}
			if(lostIt)
			{
				lostIt = false;
				logInfo("Titan Core answers again.");
			}
			const Json *game = nullptr;
			for(const Json &item : state["games"].items())
				if(asciiUpper(item["title_id"].toString()) == wanted)
				{
					game = &item;
					// The installed package (not an image of it elsewhere).
					if(item["kind"].toString() == "pkg")
						break;
				}
			if(!game)
			{
				// Not seen yet: the console may still be installing it.
				if(monotonicMillis() - lastRescan > 15000)
				{
					rescan();
					lastRescan = monotonicMillis();
				}
				if(!announcedWait && monotonicMillis() - started > 60000)
				{
					announcedWait = true;
					std::string seen;
					int count = 0;
					for(const Json &item : state["games"].items())
						if(++count <= 12)
							seen += (seen.empty() ? "" : ", ") + item["title_id"].toString();
					logInfo("Titan Core has not listed " + wanted + " after a minute; it lists " + std::to_string(count)
						+ (count ? ": " + seen + (count > 12 ? "…" : "") : std::string()) + ".");
					report(wanted + ": not listed by Titan Core " + version + " after a minute");
					note(tr("Titan Core has not found it yet: once the console finishes installing it, Titan Core "
							"prepares it."));
				}
				continue;
			}
			const std::string status = (*game)["status"].toString();
			if(status == lastStatus)
				continue;
			lastStatus = status;
			const std::string error = (*game)["error"].toString();
			logInfo("Titan Core: " + wanted + " is " + status + (error.empty() ? std::string() : " — " + error)
				+ " (" + (*game)["kind"].toString() + ", " + (*game)["path"].toString() + ").");
			report(wanted + ": " + status + " (Titan Core " + version + ")" + (error.empty() ? "" : " — " + error));
			if(status == "ready")
			{
				note(tr("Titan Core: ready — it starts from the home screen."));
				return;
			}
			if(status == "error")
			{
				logWarning("Titan Core could not prepare " + wanted + ": " + error);
				note(error.find("belongs to another source") != std::string::npos
						? tr("Titan Core could not prepare it: the game was moved (to the M.2?) after it was "
							 "prepared. Move it back to the console's storage.")
						: tr("Titan Core could not prepare it: %1").arg(QString::fromStdString(error)));
				return;
			}
			if(status == "duplicate")
			{
				note(tr("Titan Core: another copy of this game is already there."));
				return;
			}
			note(status == "building" ? tr("Titan Core: preparing it to start (building its cache)…")
									  : tr("Titan Core: checking it…"));
		}
		if(life->alive())
		{
			logInfo("Titan Core: stopped following " + wanted + " after 30 minutes (last: "
				+ (lastStatus.empty() ? std::string("never listed") : lastStatus) + ").");
			report(wanted + ": still " + (lastStatus.empty() ? std::string("not listed") : lastStatus)
				+ " after 30 minutes");
		}
	}).detach();
}

void AppController::addPaths(const QStringList &paths, int mode, const QString &directory)
{
	if(!queue_)
		return;
	// Known not to answer (not merely unchecked yet): what to do, instead of
	// queueing what cannot go. An install with only the installer missing
	// is queued: it waits for it, and the queue says what to do.
	const bool ftpDown = status_.ftp.state == ServiceState::Unavailable;
	const bool installerDown = status_.installer.state == ServiceState::Unavailable;
	if(mode == 1 && ftpDown)
	{
		emit serviceHelp(QStringLiteral("ftp"), ftpHelpTitle(), ftpHelpText());
		return;
	}
	// With nexHEN off both are: the install waits while it is asked whether to send it.
	if(mode != 1 && activeIsPs5() && installerDown && ftpDown && !goesByNexHen(settings_.consoleAddress))
	{
		showInstallerHelp();
		return;
	}
	const TransferMode transferMode = mode == 1 ? TransferMode::FtpUpload : TransferMode::DirectInstall;
	// Over FTP a folder goes as it is — every file, in its tree (a homebrew
	// app's folder, a save, a dump). To install, only its packages count.
	QStringList loose = paths;
	if(transferMode == TransferMode::FtpUpload)
	{
		QStringList folders;
		loose.clear();
		for(const QString &path : paths)
			(QFileInfo(path).isDir() ? folders : loose) << path;
		if(!folders.isEmpty())
			enqueueFolderUploads(folders, directory.trimmed().isEmpty()
					? uploadDirectory()
					: QString::fromStdString(normalizeRemotePath(directory.toStdString())));
		if(loose.isEmpty())
			return;
	}
	// To install, PS1/PS2 disc images (and folders that may hold some) are
	// for the converter: the window asks before converting them.
	QStringList discs;
	if(transferMode == TransferMode::DirectInstall)
	{
		QStringList rest;
		for(const QString &path : loose)
		{
			const QFileInfo info(path);
			if(info.isDir() || isDiscImageName(info.fileName()))
				discs << path;
			if(!isDiscImageName(info.fileName()))
				rest << path;
		}
		loose = rest;
	}
	const QStringList files = collectPkgFiles(loose);
	if(!discs.isEmpty())
		emit discsDropped(discs, files.isEmpty());
	if(files.isEmpty())
	{
		if(discs.isEmpty())
			setStatusMessage(tr("None of the dropped files can be used."));
		return;
	}

	std::vector<std::string> nativePaths;
	QStringList accepted;
	for(const QString &file : files)
	{
		if(transferMode == TransferMode::DirectInstall
			&& QFileInfo(file).suffix().toLower() != QStringLiteral("pkg"))
		{
			setStatusMessage(tr("%1 is neither a .pkg nor a PS1/PS2 disc image — only the FTP zone takes it.")
					.arg(QFileInfo(file).fileName()));
			continue;
		}
		nativePaths.push_back(file.toStdString());
		accepted << file;
	}
	if(nativePaths.empty())
		return;

	// Going over FTP: first see what is already in the folder it goes to.
	if(transferMode == TransferMode::FtpUpload && ftp_)
	{
		checkUploadConflicts(accepted, directory.trimmed().isEmpty()
				? uploadDirectory()
				: QString::fromStdString(normalizeRemotePath(directory.toStdString())));
		return;
	}
	enqueueFiles(consoleInUse(), accepted, transferMode);
}

void AppController::enqueueFolderUploads(const QStringList &folders, const QString &baseDir)
{
	if(!queue_)
		return;
	// Each file goes to its own folder on the console: the dropped folder's
	// name, then its path inside it. Names are made safe one part at a time,
	// as a single file's are; the upload creates the folders that are missing.
	auto safePath = [](const QString &relative) {
		QStringList parts;
		for(const QString &part : relative.split(QLatin1Char('/'), Qt::SkipEmptyParts))
			if(part != QLatin1String("."))
				parts << QString::fromStdString(sanitizeFileName(part.toStdString()));
		return parts.join(QLatin1Char('/'));
	};
	std::vector<std::string> paths;
	std::map<std::string, std::string> into;
	struct Staged
	{
		std::string staged;
		std::string final;
		int64_t files = 0;
		int64_t bytes = 0;
	};
	std::map<std::string, Staged> stagedOf;
	const std::string base = normalizeRemotePath(baseDir.toStdString());
	bool refused = false;
	for(const QString &folder : folders)
	{
		const QDir root(folder);
		const QString top = safePath(root.dirName());
		// The game's own files in an order that keeps it from looking
		// complete early: eboot*.bin after the rest, its param file last.
		std::vector<std::pair<int, std::string>> files;
		std::map<std::string, std::string> insideOf;
		bool libraries = false;
		bool game = false;
		int64_t bytes = 0;
		QDirIterator it(folder, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
		while(it.hasNext())
		{
			const QString file = it.next();
			const std::string relative = root.relativeFilePath(file).toStdString();
			libraries = libraries || library::firmwareLibraryPath(base + "/" + relative);
			const QString inside = safePath(root.relativeFilePath(QFileInfo(file).path()));
			const std::string local = QDir::toNativeSeparators(file).toStdString();
			const int rank = library::folderUploadRank(relative);
			game = game || rank == 2;
			bytes += QFileInfo(file).size();
			files.emplace_back(rank, local);
			insideOf[local] = inside.isEmpty() ? std::string() : "/" + inside.toStdString();
		}
		// A game folder on one of the console's drives goes up outside where
		// ShadowMountPlus looks and is put in place whole (the queue's
		// stagedFolder): never half a game there, never one written over. A
		// PS4 has no ShadowMountPlus: its files go into the folder itself.
		const std::string finalFolder = normalizeRemotePath(base + "/" + top.toStdString());
		const std::string stagingFolder = game
			? library::gameFolderStaging(finalFolder, activeConsoleType(), randomToken(8)) : std::string();
		const std::string staged = stagingFolder.empty() ? std::string() : stagingFolder + "/" + top.toStdString();
		for(const auto &[local, inside] : insideOf)
		{
			into[local] = (staged.empty() ? finalFolder : staged) + inside;
			if(!staged.empty())
				stagedOf[local] = { staged, finalFolder, static_cast<int64_t>(files.size()), bytes };
		}
		if(libraries)
		{
			const QString why = tr("%1 was not sent: firmware library overrides are not sent by this app.").arg(root.dirName());
			setStatusMessage(why);
			emit notify(tr("Upload"), why, true);
			refused = true;
			continue;
		}
		std::stable_sort(files.begin(), files.end(),
			[](const auto &a, const auto &b) { return a.first < b.first; });
		for(const auto &file : files)
			paths.push_back(file.second);
	}
	if(paths.empty())
	{
		if(!refused)
			setStatusMessage(tr("The dropped folder has no files to send."));
		return;
	}
	std::vector<std::string> rejected;
	const std::vector<std::string> ids = queue_->enqueue(paths, TransferMode::FtpUpload, &rejected, nullptr,
		[&into, &stagedOf](QueueTask &task) {
			const auto found = into.find(task.localPath);
			if(found != into.end())
				task.remoteDirectory = found->second;
			// shortcut: a folder sent into one of that name goes over its files without a question, as it always
			// did, until the question about names taken (UploadConflictDialog) is asked of folders too.
			task.replaces = true;
			const auto folder = stagedOf.find(task.localPath);
			if(folder == stagedOf.end())
				return;
			task.stagedFolder = folder->second.staged;
			task.finalFolder = folder->second.final;
			task.folderFiles = folder->second.files;
			task.folderBytes = folder->second.bytes;
		});
	refreshQueueModel();
	if(!rejected.empty())
		setStatusMessage(translateMessage(rejected.front()));
	else
		setStatusMessage(queuedMessage_ = tr("%n file(s) queued, with their folders, for %1.", "", static_cast<int>(ids.size()))
				.arg(QString::fromStdString(base)));
	if(!ids.empty())
		emit showPanel(QStringLiteral("queue"));
}

void AppController::enqueueFiles(const std::string &console, const QStringList &files, TransferMode transferMode,
	const std::vector<std::string> &remoteNames, const QString &directory, const std::set<std::string> &replaced)
{
	const std::shared_ptr<InstallQueue> queue = files.isEmpty() ? nullptr : queueFor(console);
	if(!queue)
		return;
	std::vector<std::string> nativePaths;
	for(const QString &file : files)
		nativePaths.push_back(file.toStdString());

	// Another folder than the upload folder: the uploads go there.
	const std::string into = directory.toStdString();
	const bool elsewhere = transferMode == TransferMode::FtpUpload && !into.empty()
		&& normalizeRemotePath(into) != uploadDirectory().toStdString();
	std::vector<std::string> rejected;
	const std::vector<std::string> ids = queue->enqueue(nativePaths, transferMode, &rejected,
		remoteNames.empty() ? nullptr : &remoteNames,
		[&](QueueTask &task) {
			if(elsewhere)
				task.remoteDirectory = into;
			task.replaces = replaced.count(task.localPath) > 0;
		});
	workIfAny(console);

	// Each task with its own file: the queue sorts a batch (game, update,
	// add-ons) and leaves out the files it refused, so the ids do not follow
	// the order of `files`.
	QStringList taskIds;
	QStringList taskFiles;
	for(const std::string &id : ids)
	{
		QueueTask task;
		if(!queue->task(id, &task))
			continue;
		taskIds << QString::fromStdString(id);
		taskFiles << QString::fromStdString(task.localPath);
	}
	readPackageFacts(taskFiles, taskIds);

	refreshQueueModel();
	// To install, a file has to be a PS4 package; any other file (a PS3
	// package for RPCS3, an ISO) goes over FTP as it is.
	if(!rejected.empty())
		setStatusMessage(translateMessage(rejected.front())
			+ (transferMode == TransferMode::DirectInstall
					? QStringLiteral(" ") + tr("To copy a file as it is, drop it on Send over FTP.")
					: QString()));
	else
		setStatusMessage(queuedMessage_ = tr("%n file(s) queued.", "", static_cast<int>(ids.size())));
	if(ids.empty())
		return;

	// Uploads and installs alike are followed in the queue, with their
	// bars; the file list keeps showing the console's folders.
	emit showPanel(QStringLiteral("queue"));
}

void AppController::installFromConsole(const QString &remotePath)
{
	if(!queue_ || remotePath.isEmpty())
		return;
	const QString name = QFileInfo(remotePath).fileName();
	setStatusMessage(tr("Reading %1 on the console…").arg(name));
	const FtpClient::Config config = ftpClientConfigFor(settings_.consoleAddress);
	// What it is, read there in a few pieces; then a card in the queue that
	// follows the install.
	std::thread([this, life = lifeline_, config, remotePath, name, console = consoleInUse()]() {
		FtpClient ftp(config);
		int64_t size = 0;
		PkgInfo info;
		if(ftp.remoteSize(remotePath.toStdString(), &size).ok && size > 0)
		{
			library::BlockReader reader([&ftp, remotePath](int64_t offset, size_t length, std::vector<uint8_t> *bytes) {
				return ftp.read(remotePath.toStdString(), offset, length, bytes).ok;
			}, size);
			PkgInspector::Options options;
			options.maxIconBytes = 1024 * 1024;
			info = PkgInspector(options).inspect(remotePath.toStdString(), size,
				[&reader](int64_t offset, void *buffer, size_t length) { return reader.read(offset, buffer, length); });
		}
		QString icon;
		if(!info.iconPng.empty())
			icon = QStringLiteral("data:image/png;base64,")
				+ QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(info.iconPng.data()),
					static_cast<int>(info.iconPng.size())).toBase64());
		life->post([this, info, icon, remotePath, name, console]() {
			// Cut short: a copy to the console that stopped, or is still going on.
			const bool cut = info.valid && activeIsPs5() && info.declaredSize > static_cast<uint64_t>(info.fileSize);
			if(!info.valid || cut)
			{
				const QString message = tr("%1 was not installed: %2").arg(name,
					cut ? tr("it is not all there: its copy to the console may have stopped, or still be going on.")
						: translateMessage(info.error.empty() ? std::string("Could not read the file.") : info.error));
				setStatusMessage(message);
				emit notify(tr("Install"), message, true);
				return;
			}
			const std::shared_ptr<InstallQueue> queue = queueFor(console);
			if(!queue)
				return;
			const std::string id = queue->enqueueConsoleInstall(remotePath.toStdString(), info);
			workIfAny(console);
			if(!icon.isEmpty())
				queueModel_.setIcon(QString::fromStdString(id), icon);
			refreshQueueModel();
			setStatusMessage(queuedMessage_ = tr("%1: queued to install on the console.").arg(name));
			emit showPanel(QStringLiteral("queue"));
		});
	}).detach();
}

bool AppController::installOn(const std::string &console, const QStringList &packages)
{
	if(console.empty() || console == consoleInUse())
		addPaths(packages, 0);
	else if(!queueFor(console))
		return false;
	else
		enqueueFiles(console, packages, TransferMode::DirectInstall);
	return true;
}

QString AppController::sendTo(const QString &pkg, const QString &directory, bool install, const std::string &console, QString *why)
{
	const std::shared_ptr<InstallQueue> queue = queueFor(console);
	if(!queue)
	{
		if(why)
			*why = translateMessage("The console this was for is no longer in the list: nothing was sent to another one");
		return {};
	}
	std::string error;
	const std::string id = queue->enqueueUploadTo(pkg.toStdString(), directory.toStdString(), install, &error);
	if(id.empty())
	{
		setStatusMessage(translateMessage(error));
		if(why)
			*why = translateMessage(error);
		return {};
	}
	workIfAny(console);
	readPackageFacts(QStringList { pkg }, QStringList { QString::fromStdString(id) });
	refreshQueueModel();
	emit showPanel(QStringLiteral("queue"));
	return QString::fromStdString(id);
}

namespace {

// "name.pkg" → "name-1.pkg", "name-2.pkg"… the first one not taken.
std::string freeName(const std::string &name, const std::set<std::string> &taken)
{
	const size_t dot = name.find_last_of('.');
	const std::string stem = dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
	const std::string extension = dot == std::string::npos || dot == 0 ? std::string() : name.substr(dot);
	for(int n = 1; n < 10000; ++n)
	{
		const std::string candidate = stem + "-" + std::to_string(n) + extension;
		if(!taken.count(candidate))
			return candidate;
	}
	return stem + "-" + randomToken(4) + extension;
}

} // namespace

void AppController::checkUploadConflicts(const QStringList &files, const QString &into)
{
	setStatusMessage(tr("Checking what is already on the console…"));
	const auto check = uploadChecks_.insert(uploadChecks_.end(), UploadQuestion { files, consoleInUse(), into, {}, nowUnixSeconds() });
	std::thread([this, life = lifeline_, ftp = ftp_, check, question = *check]() mutable {
		std::vector<FtpEntry> entries;
		const bool listed = ftp->list(question.directory.toStdString(), &entries).ok;
		for(const FtpEntry &entry : entries)
			question.there[entry.name] = entry.size;
		life->post([this, check, question, listed]() {
			uploadChecks_.erase(check);
			// Without a listing there is nothing to compare with: the files
			// go as they always did (the upload itself will report a problem).
			if(listed)
				askAboutNames(question, false);
			else
				enqueueFiles(question.console, question.files, TransferMode::FtpUpload, {}, question.directory);
		});
	}).detach();
}

QStringList AppController::aboutToUpload() const
{
	QStringList files;
	for(const UploadQuestion &one : uploadChecks_)
		if(one.console == consoleInUse())
			files << one.files;
	for(const UploadQuestion &one : uploadQuestions_)
		if(one.console == consoleInUse())
			files << one.files;
	return files;
}

void AppController::askNextQuestion()
{
	uploadQuestions_.pop_front();
	if(!uploadQuestions_.empty())
		askAboutNames(uploadQuestions_.front(), true);
}

// One that waited is asked from what was seen then and what was queued since: the console is not listed again (it may say
// nothing any more, and others wait), as the queue looks before anything is written.
void AppController::askAboutNames(const UploadQuestion &question, bool next)
{
	const auto [files, console, into, there, listedAt] = question;
	std::map<std::string, int64_t> sizes;
	const auto lands = [this, &sizes, into = into](const QueueTask &task, int64_t size) {
		if(const auto [folder, landing] = uploadLandsAt(task); task.mode == TransferMode::FtpUpload && folder == into)
			sizes.emplace(landing.toStdString(), size);
	};
	// What was queued for this folder lands there too, or did since it was listed: the newest first.
	const auto its = posts_.find(console);
	const std::vector<QueueTask> queued = its == posts_.end() ? std::vector<QueueTask>() : its->second.queue->tasks();
	for(const QueueTask &task : its == posts_.end() ? std::vector<QueueTask>() : its->second.queue->history())
		if(task.state == TaskState::Completed && task.finishedAtUnix >= listedAt)
			lands(task, task.totalBytes);
	sizes.insert(there.begin(), there.end());
	for(const QueueTask &task : queued)
		if(!task.isTerminal())
			lands(task, -1);
	QVariantList conflicts;
	std::set<std::string> suggested;
	for(const auto &one : sizes)
		suggested.insert(one.first);
	for(int i = 0; i < files.size(); ++i)
	{
		const std::string name = sanitizeFileName(files[i].toStdString());
		if(!sizes.count(name))
			continue;
		const std::string suggestion = freeName(name, suggested);
		suggested.insert(suggestion);
		QVariantMap item;
		item[QStringLiteral("index")] = i;
		item[QStringLiteral("name")] = QString::fromStdString(name);
		item[QStringLiteral("localSize")] = QString::fromStdString(humanBytes(QFileInfo(files[i]).size()));
		// -1: not there yet, but already queued to go there.
		item[QStringLiteral("remoteSize")] = sizes[name] < 0
			? tr("queued") : QString::fromStdString(humanBytes(sizes[name]));
		item[QStringLiteral("suggestion")] = QString::fromStdString(suggestion);
		// An image where ShadowMountPlus looks is never written over (it may be mounted).
		item[QStringLiteral("canReplace")] = !library::imageOnADrive(into.toStdString() + "/" + name);
		conflicts << item;
	}
	const bool nobodys = !console.empty() && addressOf(console).empty(); // taken off the list meanwhile
	if(conflicts.isEmpty() || nobodys)
	{
		enqueueFiles(console, files, TransferMode::FtpUpload, {}, into); // it says why not
		if(next)
			askNextQuestion();
		return;
	}
	setStatusMessage(tr("%n file(s) already on the console.", "", static_cast<int>(conflicts.size())));
	if(!next)
		uploadQuestions_.push_back(question);
	if(!next && uploadQuestions_.size() > 1)
		return;
	QString other;
	for(const ConsoleEntry &entry : settings_.consoles)
		if(entry.id == console && console != consoleInUse())
			other = QString::fromStdString(entry.name.empty() ? entry.address : entry.name);
	emit uploadConflicts(conflicts, other);
}

void AppController::resolveUploadConflicts(const QVariantList &decisions)
{
	if(uploadQuestions_.empty())
		return;
	const auto [files, console, directory, asked, listedAt] = uploadQuestions_.front();
	std::map<int, QVariantMap> byIndex;
	for(const QVariant &value : decisions)
	{
		const QVariantMap decision = value.toMap();
		byIndex[decision.value(QStringLiteral("index")).toInt()] = decision;
	}
	QStringList chosen;
	std::vector<std::string> remoteNames;
	std::set<std::string> replaced;
	for(int i = 0; i < files.size(); ++i)
	{
		const auto found = byIndex.find(i);
		std::string remoteName;
		if(found != byIndex.end())
		{
			const QString action = found->second.value(QStringLiteral("action")).toString();
			if(action == QLatin1String("skip"))
				continue;
			if(action == QLatin1String("overwrite"))
				replaced.insert(files[i].toStdString());
			if(action == QLatin1String("rename"))
				remoteName = sanitizeFileName(
					found->second.value(QStringLiteral("name")).toString().trimmed().toStdString());
		}
		chosen << files[i];
		remoteNames.push_back(remoteName);
	}
	if(chosen.isEmpty())
	{
		setStatusMessage(tr("Nothing was sent: every file was skipped."));
		askNextQuestion();
		return;
	}
	enqueueFiles(console, chosen, TransferMode::FtpUpload, remoteNames, directory, replaced);
	askNextQuestion();
}

void AppController::sayWaitingHelp(const std::string &console, const InstallQueue &queue)
{
	const bool inUse = &queue == queue_.get();
	const std::string address = queue.settings().consoleAddress;
	if(inUse ? canInstallDirectly() : !goesByNexHen(address))
		return;
	const auto [said, first] = waitingHelpSaid_.try_emplace(console, true);
	if(!first && (said->second || !inUse))
		return;
	said->second = true;
	if(inUse)
		showInstallerHelp();
	else // of the others only what can be done from here
		emit nexHenIsOff(QString::fromStdString(address));
}

void AppController::helpNotSaid(const std::string &address)
{
	for(const auto &[id, post] : posts_)
		if(const auto said = waitingHelpSaid_.find(id); post.entry.address == address && said != waitingHelpSaid_.end())
			said->second = false;
}

bool AppController::goesByNexHen(const std::string &address) const
{
	const provider::Jailbreak runs = jailbreaks_.value(QString::fromStdString(address));
	return consoleIsPs5(address) && !runs.seen() && (runs.name.empty() || runs.name == "nexHEN")
		&& (settingsFor(settings_, address).installerPort == 9090 || runs.name == "nexHEN");
}

bool AppController::installerSilent(const std::string &address) const
{
	if(address == settings_.consoleAddress)
		return !canInstallDirectly();
	return std::any_of(posts_.begin(), posts_.end(), [&address](const auto &post) {
		return !post.second.gone && post.second.entry.address == address && post.second.queue->waitingForService();
	});
}

void AppController::showInstallerHelp()
{
	if(goesByNexHen(settings_.consoleAddress))
		emit nexHenIsOff(QString::fromStdString(settings_.consoleAddress));
	else
		sayInstallerHelp();
}

void AppController::loaderAnswers(const std::string &address)
{
	if(silentLoader_ != address)
		return;
	silentLoader_.clear();
	emit statusChanged(); // the text follows it
}

void AppController::sayInstallerHelp(const std::string &silentLoader)
{
	silentLoader_ = silentLoader;
	emit statusChanged(); // the text follows it
	emit serviceHelp(installerHelpKind(), installerHelpTitle(), installerHelpText());
}

void AppController::resumeWhenInstallerIsBack()
{
	if(!queue_ || !queue_->waitingForService())
		return;
	if(whatItWaitsForIsBack(*queue_, status_))
	{
		// Checked: the installer (or FTP) answers again, so the queue goes on.
		const bool ftp = queue_->waitingForFtp();
		installerIsBack(*queue_);
		emit queueStateChanged();
		if(!pausedByPerson_)
			emit notify(ftp ? tr("Transfers") : tr("Install"), ftp ? tr("The console's FTP answers: what was left goes on.")
				: tr("The console's installer answers: the install goes on."), false);
		return;
	}
	// The installer can go between two checks: the queue waits before they say so.
	if(!queue_->waitingForFtp())
		for(const auto &[id, post] : posts_)
			if(post.queue == queue_)
				sayWaitingHelp(id, *queue_);
	// Until then, ask again every few seconds.
	if(installerRecheckPending_)
		return;
	installerRecheckPending_ = true;
	QTimer::singleShot(3000, this, [this]() {
		installerRecheckPending_ = false;
		if(queue_ && queue_->waitingForService())
			checkServices(false);
	});
}

void AppController::checkServices(bool search)
{
	if(!console_)
		return;
	std::thread([console = console_]() { console->checkNow(); }).detach();
	// Asked for by hand: if the console is not where it was saved, it is
	// looked for now, without waiting for the next turn.
	if(!settings_.consoleAddress.empty())
		checkConsoleAddresses({ QString::fromStdString(settings_.consoleAddress) }, search, {});
}

void AppController::findMovedConsoles(const QStringList &addresses, bool urgent, LocateDone done)
{
	checkConsoleAddresses(addresses, urgent, std::move(done));
}

void AppController::checkConsoleAddresses(const QStringList &only, bool urgent, LocateDone done)
{
	auto finishEmpty = [&only, &done]() {
		if(done)
			for(const QString &address : only)
				done(address, QString());
	};
	if(streamBusy_ && !urgent)
		return finishEmpty();
	if(locating_)
	{
		// One look at a time; an urgent question waits for the look under
		// way and then asks again.
		if(urgent)
			locateWaiters_.emplace_back(only, std::move(done));
		return;
	}

	// The saved consoles to look at, with what identifies each; and those
	// whose FTP answered at their address, whose hardware address can be
	// learned there.
	std::vector<SoughtConsole> sought;
	std::vector<std::pair<std::string, std::string>> answering; // the address, and which console it is
	std::map<std::string, int64_t> notBefore;
	for(const ConsoleEntry &console : settings_.consoles)
	{
		const QString address = QString::fromStdString(console.address);
		if(!only.isEmpty() && !only.contains(address))
			continue;
		const bool ftpAnswers = ftpReachable_.value(address).toBool()
			|| (console.address == settings_.consoleAddress && status_.ftp.state == ServiceState::Available);
		if(ftpAnswers && console.mac.empty())
			answering.emplace_back(console.address, console.id);
		SoughtConsole item;
		item.address = console.address;
		if(!console.hostId.empty())
			item.ids.push_back(console.hostId);
		if(!console.mac.empty())
			item.ids.push_back(console.mac);
		if(item.ids.empty())
			continue;
		sought.push_back(item);
		const auto wait = locateWaits_.find(console.address);
		notBefore[console.address] = urgent || wait == locateWaits_.end() ? 0 : wait->second.nextMs;
	}
	if(sought.empty() && answering.empty())
		return finishEmpty();

	locating_ = true;
	const auto search = networkSearch_;
	std::thread([this, life = lifeline_, who = who_, sought, answering, notBefore, search, only, done]() {
		// A knock at each address (any port: what counts is that the PC asks
		// who has it), then the neighbour table says who answered.
		std::set<std::string> knocked;
		for(const SoughtConsole &console : sought)
			knocked.insert(console.address);
		for(const auto &[address, console] : answering)
			knocked.insert(address);
		for(const std::string &address : knocked)
			tcpProbe(address, 9, 300);
		std::map<std::string, std::string> neighbours = neighbourMacs();

		const int64_t now = monotonicMillis();
		std::vector<SoughtConsole> missing;
		std::vector<std::string> present;
		for(const SoughtConsole &console : sought)
		{
			const AddressCheck check = checkAddress(console, neighbours);
			if(check == AddressCheck::Present)
				present.push_back(console.address);
			// Another machine has its address: it has certainly moved.
			// Nothing answers there: it is off, or elsewhere — looked for
			// when its wait is over.
			else if(check == AddressCheck::Taken || now >= notBefore.at(console.address))
				missing.push_back(console);
		}

		std::vector<Sighting> sightings;
		std::map<std::string, std::string> moved;
		if(!missing.empty())
		{
			logInfo("Looking on the network for " + std::to_string(missing.size())
				+ " saved console(s) that did not answer at their address.");
			if(search)
				sightings = search();
			else
			{
				// Without Remote Play's search, every address of the network is
				// knocked at instead, which fills the neighbour table.
				std::vector<std::string> hosts = lanTargets(localInterfaces()).hosts;
				if(hosts.size() > 1024)
					hosts.resize(1024);
				hostsWithPort(hosts, 9, 600);
			}
			neighbours = neighbourMacs();
			moved = locateMoved(missing, sightings, neighbours);
		}

		// What each console's hardware address is, where it answered as
		// itself: by FTP, or to Remote Play's search with its host-id.
		std::map<std::string, std::string> learned;
		for(const auto &[address, console] : answering)
		{
			const auto mac = neighbours.find(address);
			// Not another's that says who it is: from then on it would be taken for this one.
			if(mac != neighbours.end() && who->mayChange(console, address))
				learned[address] = mac->second;
		}
		for(const SoughtConsole &console : missing)
			for(const Sighting &sighting : sightings)
				if(sighting.address == console.address
					&& !console.ids.empty() && normaliseHardwareId(sighting.id) == normaliseHardwareId(console.ids.front()))
				{
					present.push_back(console.address); // it said so itself: no wait for the next search
					const auto mac = neighbours.find(console.address);
					if(mac != neighbours.end())
						learned[console.address] = mac->second;
				}

		life->post([this, missing, present, moved, learned, only, done]() {
			locating_ = false;
			for(const auto &entry : learned)
				learnConsoleMac(entry.first, entry.second);
			const int64_t now = monotonicMillis();
			for(const SoughtConsole &console : missing)
			{
				if(moved.count(console.address))
				{
					locateWaits_.erase(console.address);
					continue;
				}
				// Not found anywhere: wait longer before the next search.
				LocateWait &wait = locateWaits_[console.address];
				wait.delayMs = std::min<int64_t>(30 * 60 * 1000,
					wait.delayMs == 0 ? 2 * 60 * 1000 : wait.delayMs * 5 / 2);
				wait.nextMs = now + wait.delayMs;
			}
			for(const std::string &address : present)
				locateWaits_.erase(address);
			// One that is now where another saved console was: that one may have moved too, and is looked for with it.
			if(std::any_of(moved.begin(), moved.end(), [&](const auto &entry) {
				   const QString there = QString::fromStdString(entry.second);
				   return !only.isEmpty() && !only.contains(there) && std::any_of(settings_.consoles.begin(), settings_.consoles.end(),
					   [&](const ConsoleEntry &console) { return console.address == entry.second; });
			   }))
			{
				QStringList all;
				for(const ConsoleEntry &console : settings_.consoles)
					all << QString::fromStdString(console.address);
				checkConsoleAddresses(all, true, [only, done](const QString &from, const QString &to) {
					if(done && only.contains(from))
						done(from, to);
				});
				return;
			}
			relocateConsoles(moved);
			if(done)
				for(const QString &address : only)
				{
					const auto found = moved.find(address.toStdString());
					done(address, found == moved.end() ? QString() : QString::fromStdString(found->second));
				}
			if(!locateWaiters_.empty())
			{
				auto next = std::move(locateWaiters_.front());
				locateWaiters_.erase(locateWaiters_.begin());
				checkConsoleAddresses(next.first, true, std::move(next.second));
			}
		});
	}).detach();
}

void AppController::learnConsoleMac(const std::string &address, const std::string &mac)
{
	const std::string normal = normaliseHardwareId(mac);
	if(normal.empty())
		return;
	for(ConsoleEntry &console : settings_.consoles)
	{
		// Only the first time: a console that already has one keeps it, so
		// another machine taking its address never becomes it.
		if(console.address != address || !console.mac.empty())
			continue;
		console.mac = normal;
		store_.save(settings_);
		return;
	}
}

void AppController::relocateConsoles(std::map<std::string, std::string> moved)
{
	// Two that swapped addresses move together; one that is now where a console that stays was does not, nor does one that
	// is where that one was.
	for(bool again = true; again;)
	{
		again = false;
		for(const ConsoleEntry &console : settings_.consoles)
			if(!moved.count(console.address))
				for(auto entry = moved.begin(); entry != moved.end();)
				{
					if(entry->second != console.address)
					{
						++entry;
						continue;
					}
					// Two saved consoles cannot share an address: say so, and leave
					// the choice to the person.
					logWarning("A saved console now answers at " + entry->second + ", where another saved console is.");
					emit notify(tr("Consoles"),
						tr("A saved console now answers at %1, which another saved console also uses. Check the "
							"addresses in Settings → Consoles.").arg(QString::fromStdString(entry->second)),
						true);
					entry = moved.erase(entry);
					again = true;
				}
	}
	std::vector<ConsoleEntry> here;
	QVariantMap reachable;
	QHash<QString, provider::Jailbreak> jailbreaks;
	QStringList said;
	for(ConsoleEntry &console : settings_.consoles)
	{
		const auto to = moved.find(console.address);
		if(to == moved.end())
			continue;
		// What was learned about the console goes with it.
		const QString oldKey = QString::fromStdString(to->first), newKey = QString::fromStdString(to->second);
		if(ftpReachable_.contains(oldKey))
			reachable.insert(newKey, ftpReachable_.take(oldKey));
		if(jailbreaks_.contains(oldKey))
			jailbreaks.insert(newKey, jailbreaks_.take(oldKey));
		logInfo(console.name + " moved on the network: " + to->first + " → " + to->second + ". Address updated.");
		said << tr("%1 has a new address on the network: it was at %2 and is now at %3. Updated by itself.")
					.arg(QString::fromStdString(console.name), oldKey, newKey);
		console.address = to->second;
		// What was said at either address was of who was there before.
		provider::forgetConsoleSaid(to->first);
		provider::forgetConsoleSaid(to->second);
		here.push_back(console);
	}
	if(here.empty())
		return;
	for(auto it = reachable.constBegin(); it != reachable.constEnd(); ++it)
		ftpReachable_.insert(it.key(), it.value());
	for(auto it = jailbreaks.constBegin(); it != jailbreaks.constEnd(); ++it)
		jailbreaks_.insert(it.key(), it.value());
	const auto active = moved.find(settings_.consoleAddress);
	const bool all = active != moved.end();
	if(all)
		settings_.consoleAddress = active->second;
	store_.save(settings_);
	for(const ConsoleEntry &console : here)
	{
		const auto its = posts_.find(console.id);
		if(its != posts_.end() && its->second.ftp->config().host != console.address)
			moveOnceStopped(console.id);
	}
	settle(); // one whose address was typed wrong has its work at the right one: it goes on, and waits for nothing more
	emit settingsChanged();
	emit statusChanged();
	emit ftpReachableChanged();
	for(const QString &one : said)
		emit notify(tr("Consoles"), one, false);
}

void AppController::cancelTask(const QString &id)
{
	if(InstallQueue *const queue = queueWith(id); queue && queue->cancel(id.toStdString()))
		refreshQueueModel();
}

std::vector<std::pair<const AppController::ConsolePost *, std::string>> AppController::jobsOfItsPackage(const QString &id) const
{
	std::vector<std::pair<const ConsolePost *, std::string>> jobs;
	QueueTask asked;
	if(const InstallQueue *const queue = queueWith(id); !queue || !queue->task(id.toStdString(), &asked) || asked.localPath.empty())
		return jobs;
	for(const auto &[console, post] : posts_)
		for(const QueueTask &task : post.queue->tasks())
			if(task.localPath == asked.localPath && task.mode == asked.mode && !task.isTerminal())
				jobs.emplace_back(&post, task.id);
	return jobs;
}

QStringList AppController::alsoGoingTo(const QString &id) const
{
	QStringList names;
	for(const auto &[post, task] : jobsOfItsPackage(id))
		if(post->queue.get() != queueWith(id))
			names << shownName(*post);
	names.removeDuplicates();
	return names;
}

void AppController::cancelEverywhere(const QString &id)
{
	for(const auto &[post, task] : jobsOfItsPackage(id))
		post->queue->cancel(task);
	refreshQueueModel();
}

InstallQueue *AppController::queueWith(const QString &taskId) const
{
	for(const auto &[id, post] : posts_)
		if(QueueTask task; post.queue->task(taskId.toStdString(), &task))
			return post.queue.get();
	return nullptr;
}

void AppController::retryTask(const QString &id, bool clearForeignTask)
{
	QueueTask task;
	InstallQueue *const queue = queueWith(id);
	if(!queue || !queue->task(id.toStdString(), &task))
		return;
	if(queue != queue_.get())
		// It goes to the console it was for, or to none.
		for(const auto &[consoleId, post] : posts_)
			if(post.queue.get() == queue)
			{
				mayGoOnHere(consoleId, QString::fromStdString(task.title));
				return;
			}
	if(!clearForeignTask && task.state == TaskState::Error && task.foreignTaskId >= 0)
	{
		emit foreignTaskAsked(id, QString::fromStdString(task.title));
		return;
	}
	if(queue->retry(id.toStdString(), clearForeignTask))
		refreshQueueModel();
}

void AppController::removeTask(const QString &id)
{
	if(InstallQueue *const queue = queueWith(id); queue && queue->remove(id.toStdString()))
		refreshQueueModel();
}

void AppController::removeFinished(const std::function<bool(const QueueTask &)> &which)
{
	bool removed = false;
	for(const auto &[id, post] : posts_)
	{
		std::vector<QueueTask> all = post.queue->tasks();
		const std::vector<QueueTask> done = post.queue->history();
		all.insert(all.end(), done.begin(), done.end());
		for(const QueueTask &task : all)
			if(task.isTerminal() && which(task))
				removed = post.queue->remove(task.id) || removed;
	}
	if(removed)
		refreshQueueModel();
}

void AppController::clearFinishedTasks()
{
	removeFinished([](const QueueTask &) { return true; });
}

void AppController::removeFinishedTasksOf(const QString &localPath)
{
	if(localPath.isEmpty())
		return;
	const QString key = transferKey(localPath);
	removeFinished([&key](const QueueTask &task) { return transferKey(QString::fromStdString(task.localPath)) == key; });
}

void AppController::removeFinishedSend(const QString &send)
{
	removeFinished([id = send.toStdString()](const QueueTask &task) { return task.id == id || task.sentBy == id; });
}

void AppController::goOverOther(const QString &id)
{
	if(InstallQueue *const queue = queueWith(id))
		queue->goOverOther(id.toStdString());
}

void AppController::moveTaskUp(const QString &id)
{
	if(InstallQueue *const queue = queueWith(id); queue && queue->moveUp(id.toStdString()))
		refreshQueueModel();
}

void AppController::moveTaskDown(const QString &id)
{
	if(InstallQueue *const queue = queueWith(id); queue && queue->moveDown(id.toStdString()))
		refreshQueueModel();
}

void AppController::pauseQueue()
{
	pausedByPerson_ = true;
	for(const auto &[id, post] : posts_)
		if(!post.gone)
			pauseByPerson(*post.queue);
	emit queueStateChanged();
}

void AppController::pauseByPerson(InstallQueue &queue) { queue.pause(tr("Paused by you.").toStdString()); }

void AppController::installerIsBack(InstallQueue &queue)
{
	if(pausedByPerson_)
		pauseByPerson(queue);
	else
		queue.resume(queue.waitingForFtp());
}

void AppController::resumeQueue()
{
	pausedByPerson_ = false;
	for(const auto &[id, post] : posts_)
		if(!post.gone)
			post.queue->resume();
	emit queueStateChanged();
}

bool AppController::ftpReady(const QString &operation)
{
	// Every operation always says why it cannot go ahead: a button that
	// does nothing and says nothing looks broken.
	if(!ftp_)
	{
		emit notify(operation,
			tr("FTP is not connected. Check the console IP and that its FTP server is running."),
			true);
		return false;
	}
	if(ftpBusy_)
	{
		emit notify(operation, tr("FTP is busy with another operation. Wait for it to finish."),
			true);
		return false;
	}
	if(status_.ftp.state == ServiceState::Unavailable)
	{
		emit serviceHelp(QStringLiteral("ftp"), ftpHelpTitle(), ftpHelpText());
		return false;
	}
	return true;
}

void AppController::ftpNavigate(const QString &path)
{
	// A filter is for the folder it was typed in.
	ftpModel_.setFilter(QString());
	ftpPath_ = QString::fromStdString(normalizeRemotePath(path.toStdString()));
	emit ftpPathChanged();
	ftpRefresh();
}

void AppController::ftpUp()
{
	ftpNavigate(ftpPath_ + QStringLiteral("/.."));
}

void AppController::ftpRefresh()
{
	refreshFtpListing(true);
}

void AppController::refreshFtpListing(bool announce)
{
	// Refresh is the only one that does not complain: it happens by itself
	// after other operations, and a notice for each one would be noise.
	if(!ftp_)
		return;
	// FTP is asked only once it has answered the check: not while that is
	// still going on (it is read as soon as it answers), and not when it
	// does not answer, which the list says.
	if(!canUseFtp())
	{
		ftpModel_.clear();
		setFtpListError(status_.ftp.state == ServiceState::Unavailable
				? tr("The console's FTP is not answering: start it on the console and try again.") + QLatin1Char('\n')
					+ ftpWays()
				: QString());
		return;
	}
	// A listing under way: another one once it is in.
	if(ftpBusy_)
	{
		ftpRelist_ = true;
		return;
	}
	setFtpBusy(true);
	const std::string path = ftpPath_.toStdString();
	std::thread([this, life = lifeline_, ftp = ftp_, path, announce]() {
		std::vector<FtpEntry> entries;
		FtpResult result = ftp->list(path, &entries);
		// A folder this console does not have (the PS4's /data/pkg on a
		// PS5): the nearest one up that it has, instead of an empty list.
		std::string shown = path;
		while(!result.ok && result.final && shown != "/")
		{
			shown = normalizeRemotePath(shown + "/..");
			entries.clear();
			result = ftp->list(shown, &entries);
		}
		if(!result.ok)
			shown = path;
		// A symbolic link may lead to a folder: asked, so it opens as one
		// (a few at most — each question is a connection of its own).
		int asked = 0;
		bool turned = false;
		for(FtpEntry &entry : entries)
			if(entry.isSymlink && !entry.isDirectory && asked++ < 16 && ftp->isDirectory(entry.path))
				entry.isDirectory = turned = true;
		// Folders first, as the listing has them.
		if(turned)
			std::stable_sort(entries.begin(), entries.end(), [](const FtpEntry &a, const FtpEntry &b) {
				if(a.isDirectory != b.isDirectory)
					return a.isDirectory;
				return toLower(a.name) < toLower(b.name);
			});
		const QString error = translateMessage(result.message);
		const QString missing = shown != path ? QString::fromStdString(path) : QString();
		const QString landed = QString::fromStdString(shown);
		life->post(
			[this, ftp, entries, result, error, announce, missing, landed]() {
				if(ftp != ftp_)
				{
					// Another console was chosen meanwhile: these files are not its, and what is deleted from the
					// list goes to the one in use.
					setFtpBusy(false);
					ftpRelist_ = false;
					refreshFtpListing(false);
					return;
				}
				if(result.ok && !missing.isEmpty())
				{
					ftpPath_ = landed;
					emit ftpPathChanged();
					setStatusMessage(tr("%1 is not on this console: showing %2.").arg(missing, landed));
				}
				if(result.ok)
				{
					setFtpListError(QString());
					ftpModel_.setEntries(entries);
					updateFtpSpace(entries);
					if(announce && missing.isEmpty())
						setStatusMessage(tr("%1: %2 entries").arg(ftpPath_).arg(entries.size()));
				}
				else if(!announce)
				{
					// A refresh nobody asked for keeps what was on screen —
					// and says why, when there was nothing on screen.
					if(ftpModel_.rowCount() == 0)
						setFtpListError(error);
				}
				else
				{
					ftpModel_.clear();
					setFtpListError(error);
					setStatusMessage(tr("FTP: %1").arg(error));
					emit notify(tr("FTP"),
						tr("I could not list %1: %2").arg(ftpPath_).arg(error), true);
				}
				setFtpBusy(false);
				if(ftpRelist_)
				{
					ftpRelist_ = false;
					refreshFtpListing(false);
				}
			});
	}).detach();
}

namespace {

// The disk a path of the console is on, as its first folders say: "/data",
// "/user", "/mnt/usb0".
QString diskOf(const QString &path)
{
	const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
	if(parts.isEmpty())
		return QStringLiteral("/");
	if(parts.first() == QLatin1String("mnt") && parts.size() > 1)
		return QStringLiteral("/mnt/") + parts.at(1);
	return QLatin1Char('/') + parts.first();
}

} // namespace

void AppController::updateFtpSpace(const std::vector<FtpEntry> &entries)
{
	int folders = 0;
	int files = 0;
	qint64 bytes = 0;
	for(const FtpEntry &entry : entries)
	{
		if(entry.isDirectory)
			++folders;
		else
		{
			++files;
			bytes += entry.size;
		}
	}
	const QString disk = diskOf(ftpPath_);
	QVariantMap space;
	space[QStringLiteral("folders")] = folders;
	space[QStringLiteral("files")] = files;
	space[QStringLiteral("bytes")] = static_cast<double>(bytes);
	const auto known = ftpFree_.constFind(disk);
	space[QStringLiteral("free")] = known != ftpFree_.cend() ? static_cast<double>(known->first) : -1.0;
	if(space != ftpSpace_)
	{
		ftpSpace_ = space;
		emit ftpSpaceChanged();
	}
	// The room left, asked once in a while for each disk ("/" is not one).
	const qint64 now = QDateTime::currentSecsSinceEpoch();
	if(!ftp_ || disk == QLatin1String("/") || (known != ftpFree_.cend() && now - known->second < 30))
		return;
	ftpFree_[disk] = qMakePair(known != ftpFree_.cend() ? known->first : qint64(-1), now);
	std::thread([this, life = lifeline_, ftp = ftp_, disk]() {
		int64_t free = -1;
		if(!ftp->freeSpace(disk.toStdString(), &free))
			return;
		life->post([this, disk, free]() {
			ftpFree_[disk] = qMakePair(static_cast<qint64>(free), QDateTime::currentSecsSinceEpoch());
			if(diskOf(ftpPath_) != disk)
				return;
			ftpSpace_[QStringLiteral("free")] = static_cast<double>(free);
			emit ftpSpaceChanged();
		});
	}).detach();
}

void AppController::ftpDeleteMany(const QVariantList &items, const QString &console)
{
	if(console != consoleAddress())
	{
		emit notify(tr("Delete"), tr("Another console is in use by now, or its address changed: nothing was deleted."), true);
		return;
	}
	if(items.isEmpty() || !ftpReady(tr("Delete")))
		return;
	std::vector<std::pair<std::string, bool>> targets;
	for(const QVariant &value : items)
	{
		const QVariantMap item = value.toMap();
		const QString path = item.value(QStringLiteral("path")).toString();
		if(path.isEmpty() || ftpDeleting_.contains(path))
			continue;
		targets.emplace_back(path.toStdString(), item.value(QStringLiteral("isDirectory")).toBool());
		ftpDeleting_ << path;
	}
	if(targets.empty())
		return;
	emit ftpDeletingChanged();
	std::thread([this, life = lifeline_, ftp = ftp_, targets]() {
		int deleted = 0;
		QString failure;
		for(const auto &[target, isDirectory] : targets)
		{
			// A folder goes with everything in it: a console's server refuses
			// RMD for one that is not empty ("QUOT string not accepted").
			const FtpResult result = removeOnConsole(*ftp, target, isDirectory);
			const QString path = QString::fromStdString(target);
			if(result.ok)
			{
				++deleted;
				logInfo("FTP: deleted " + target);
			}
			else if(failure.isEmpty())
				failure = tr("%1: %2").arg(QString::fromStdString(baseName(target)), translateMessage(result.message));
			life->post([this, path]() {
				ftpDeleting_.removeAll(path);
				emit ftpDeletingChanged();
				refreshFtpListing(false);
			});
		}
		const int count = static_cast<int>(targets.size());
		life->post([this, deleted, count, failure]() {
			const bool ok = failure.isEmpty();
			setStatusMessage(ok ? tr("Deleted.") : tr("FTP: %1").arg(failure));
			// Deleting is destructive: always confirm, whether it worked or not.
			emit notify(tr("Delete"),
				ok ? tr("%n item(s) deleted from the console.", "", deleted)
				   : count > 1 ? tr("%1 of %2 deleted. I could not delete %3").arg(deleted).arg(count).arg(failure)
							   : tr("I could not delete it: %1").arg(failure),
				!ok);
			refreshFtpListing(false);
		});
	}).detach();
}

void AppController::ftpMakeDirectory(const QString &name)
{
	if(name.trimmed().isEmpty())
	{
		emit notify(tr("Create folder"), tr("Type the folder name first."), true);
		return;
	}
	if(!ftpReady(tr("Create folder")))
		return;
	setFtpBusy(true);
	const std::string target =
		normalizeRemotePath((ftpPath_ + "/" + name.trimmed()).toStdString());
	std::thread([this, life = lifeline_, ftp = ftp_, target]() {
		const FtpResult result = ftp->makeDirectory(target);
		const QString message = translateMessage(result.message);
		const bool ok = result.ok;
		life->post(
			[this, ok, message]() {
				setFtpBusy(false);
				setStatusMessage(ok ? tr("Folder created.") : tr("FTP: %1").arg(message));
				emit notify(tr("Create folder"),
					ok ? tr("Folder created.") : tr("I could not create the folder: %1").arg(message),
					!ok);
				if(ok)
					ftpRefresh();
			});
	}).detach();
}

void AppController::ftpRename(const QString &path, const QString &newName)
{
	const QString trimmed = newName.trimmed();
	if(trimmed.isEmpty() || path.isEmpty())
	{
		emit notify(tr("Rename"), tr("Type the new name."), true);
		return;
	}
	// The new name stays in the same folder: a file is not moved by
	// mistake when typing a slash.
	if(trimmed.contains(QLatin1Char('/')) || trimmed.contains(QLatin1Char('\\')))
	{
		setStatusMessage(tr("The name cannot contain slashes."));
		emit notify(tr("Rename"), tr("The name cannot contain slashes."), true);
		return;
	}
	if(!ftpReady(tr("Rename")))
		return;
	const std::string from = path.toStdString();
	const std::string to = normalizeRemotePath(from + "/../" + trimmed.toStdString());
	setFtpBusy(true);
	std::thread([this, life = lifeline_, ftp = ftp_, from, to]() {
		const FtpResult result = ftp->rename(from, to);
		const QString message = translateMessage(result.message);
		const bool ok = result.ok;
		life->post(
			[this, ok, message]() {
				setFtpBusy(false);
				setStatusMessage(ok ? tr("Renamed.") : tr("FTP: %1").arg(message));
				if(!ok)
					emit notify(tr("Rename"),
						tr("I could not rename it: %1").arg(message), true);
				if(ok)
					ftpRefresh();
			});
	}).detach();
}

void AppController::ftpMove(const QString &path, const QString &destinationDir)
{
	ftpMoveMany({ path }, destinationDir);
}

void AppController::ftpMoveMany(const QStringList &paths, const QString &destinationDir)
{
	transferOnConsole(paths, destinationDir, false);
}

void AppController::ftpCopyMany(const QStringList &paths, const QString &destinationDir)
{
	transferOnConsole(paths, destinationDir, true);
}

void AppController::transferOnConsole(const QStringList &paths, const QString &destinationDir, bool copy)
{
	const QString title = copy ? tr("Copy") : tr("Move");
	const QString dir = destinationDir.trimmed();
	if(dir.isEmpty() || paths.isEmpty())
	{
		emit notify(title, copy ? tr("Type the folder to copy it to.") : tr("Type the folder to move it to."), true);
		return;
	}
	if(!ftpReady(title))
		return;
	// Names the folder open already has (a copy into it must not take one).
	const std::string here = normalizeRemotePath(ftpPath_.toStdString());
	auto taken = [this, &here](const std::string &dirPath, const std::string &name) {
		return normalizeRemotePath(dirPath) == here
			&& ftpModel_.containsPath(QString::fromStdString(normalizeRemotePath(here + "/" + name)));
	};
	std::vector<std::pair<std::string, std::string>> moves;
	for(const QString &path : paths)
	{
		const std::string from = normalizeRemotePath(path.toStdString());
		std::string name = from;
		while(!name.empty() && name.back() == '/')
			name.pop_back();
		name = name.substr(name.find_last_of('/') + 1);
		if(name.empty())
			continue;
		std::string to = normalizeRemotePath(dir.toStdString() + "/" + name);
		// A copy into its own folder: "name copy.ext", "name copy 2.ext"…
		if(copy && (to == from || taken(dir.toStdString(), name)))
		{
			const size_t dot = name.find_last_of('.');
			const bool keepExtension = dot != std::string::npos && dot > 0;
			const std::string stem = keepExtension ? name.substr(0, dot) : name;
			const std::string extension = keepExtension ? name.substr(dot) : std::string();
			for(int n = 1; n < 100; ++n)
			{
				const std::string candidate = stem + (n == 1 ? " copy" : " copy " + std::to_string(n)) + extension;
				if(!taken(dir.toStdString(), candidate))
				{
					to = normalizeRemotePath(dir.toStdString() + "/" + candidate);
					break;
				}
			}
		}
		if(to != from)
			moves.emplace_back(from, to);
	}
	if(moves.empty())
		return;
	// Between two disks (and every copy) it goes through this PC, on the
	// transfer bar: one transfer at a time there, of as many files as asked.
	if(downloadActive_)
	{
		emit notify(title,
			tr("A transfer is already running (%1). Wait for it to finish.").arg(downloadName_), true);
		return;
	}
	setFtpBusy(true);
	downloadCancel_ = std::make_shared<std::atomic<bool>>(false);
	const std::string scratch = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
									.filePath(QStringLiteral("moving"))
									.toStdString();
	std::shared_ptr<FtpClient> stored;
	if(const FtpClient::Config config = ftpCopyConfigFor(settings_.consoleAddress); config.asStored)
		stored = std::make_shared<FtpClient>(config);
	std::thread([this, life = lifeline_, ftp = ftp_, stored, cancel = downloadCancel_, moves, scratch, copy]() {
		std::mutex mutex; // of all that follows: several go at the same time
		bool shown = false;
		bool cancelled = false;
		int moved = 0;
		QString failure;
		QString lastTarget;
		std::vector<double> parts(moves.size(), 0.0); // how far each is
		std::map<size_t, QString> going;
		std::map<std::string, double> files;
		int64_t lastPost = 0;
		AtOnce atOnce([config = ftp->config()]() { return FtpClient::filesAtOnce(config); });
		const auto one = [&](size_t index) {
			const auto &[from, to] = moves[index];
			const QString shownName = QString::fromStdString(baseName(from));
			bool announced = false;
			bool throughPc = false;
			const FtpProgressCallback progress = [&](int64_t done, int64_t total) {
				if(cancel->load())
					return false;
				std::lock_guard<std::mutex> lock(mutex);
				parts[index] = total > 0 ? static_cast<double>(done) / static_cast<double>(total) : 0.0;
				going[index] = shownName;
				const int64_t now = monotonicMillis();
				if(!announced || now - lastPost >= 200)
				{
					const double fraction = std::accumulate(parts.begin(), parts.end(), 0.0) / static_cast<double>(parts.size());
					const QString name = going.size() == 1 ? shownName : tr("%n item(s)", "", static_cast<int>(going.size()));
					QVariantList each;
					for(const auto &[file, part] : files)
						each << QVariantMap { { QStringLiteral("name"), QString::fromStdString(baseName(file)) },
							{ QStringLiteral("percent"), 100.0 * part } };
					const bool first = !announced;
					announced = true;
					shown = true;
					lastPost = now;
					life->post([this, fraction, first, shownName, name, each, copy]() {
						if(first)
						{
							downloadActive_ = true;
							downloadMoving_ = !copy;
							downloadCopying_ = copy;
							setStatusMessage(copy ? tr("Copying %1 through this PC…").arg(shownName)
												  : tr("Moving %1 to another disk through this PC…").arg(shownName));
						}
						downloadName_ = name;
						downloadFiles_ = each;
						downloadProgress_ = fraction;
						emit downloadChanged();
					});
				}
				return true;
			};
			ManyFiles many { &atOnce, [&](const std::string &file, int64_t done, int64_t total) {
				std::lock_guard<std::mutex> lock(mutex);
				if(done < 0)
					files.erase(file);
				else
					files[file] = total > 0 ? static_cast<double>(done) / static_cast<double>(total) : 0.0;
			} };
			if(copy && stored && FtpClient::filesAtOnce(ftp->config()) > 1)
				ftp->dropIdleHandles();
			const FtpResult result = copy ? copyOnConsole(stored ? *stored : *ftp, from, to, scratch, progress, many)
										  : moveOnConsole(*ftp, from, to, scratch, progress, &throughPc, stored.get(), many);
			std::lock_guard<std::mutex> lock(mutex);
			going.erase(index);
			parts[index] = 1.0;
			if(result.cancelled || cancel->load())
				cancelled = true;
			else if(!result.ok)
			{
				if(failure.isEmpty())
					failure = tr("%1: %2").arg(shownName, translateMessage(result.message));
			}
			else
			{
				++moved;
				lastTarget = QString::fromStdString(to);
			}
		};
		size_t next = 0;
		atOnce.run([&]() -> AtOnce::Work {
			std::lock_guard<std::mutex> lock(mutex);
			if(cancelled || cancel->load() || next >= moves.size())
				return {};
			return [&one, index = next++]() { one(index); };
		});
		// At one at a time they are kept for what comes next, as ever; as many as files would keep the other pages out.
		if(FtpClient::filesAtOnce(ftp->config()) > 1)
		{
			ftp->dropIdleHandles();
			if(stored)
				stored->dropIdleHandles();
		}
		const int count = static_cast<int>(moves.size());
		life->post(
			[this, moved, count, cancelled, failure, lastTarget, shown, copy]() {
				setFtpBusy(false);
				if(shown)
				{
					downloadActive_ = false;
					downloadMoving_ = false;
					downloadCopying_ = false;
					downloadProgress_ = 0.0;
					downloadFiles_.clear();
					emit downloadChanged();
				}
				if(cancelled)
					setStatusMessage(copy ? tr("Copy cancelled: the original is where it was.")
										  : tr("Move cancelled: the original is where it was."));
				else if(!failure.isEmpty())
				{
					setStatusMessage(tr("FTP: %1").arg(failure));
					if(copy)
						emit notify(tr("Copy"), count > 1 ? tr("%1 of %2 copied. I could not copy %3").arg(moved).arg(count).arg(failure)
														 : tr("I could not copy it: %1").arg(failure), true);
					else
						emit notify(tr("Move"), count > 1 ? tr("%1 of %2 moved. I could not move %3").arg(moved).arg(count).arg(failure)
														 : tr("I could not move it: %1").arg(failure), true);
				}
				else if(copy)
					setStatusMessage(count > 1 ? tr("%n item(s) copied.", "", moved) : tr("Copied to %1").arg(lastTarget));
				else
					setStatusMessage(count > 1 ? tr("%n item(s) moved.", "", moved) : tr("Moved to %1").arg(lastTarget));
				ftpRefresh();
			});
	}).detach();
}

void AppController::ftpChmod(const QVariantList &items, const QString &mode, bool everythingInside)
{
	const std::string octal = mode.trimmed().toStdString();
	if(octal.empty() || octal.size() > 4 || octal.find_first_not_of("01234567") != std::string::npos)
	{
		emit notify(tr("Permissions"), tr("The permissions are three digits from 0 to 7, as 755 or 777."), true);
		return;
	}
	if(!ftpReady(tr("Permissions")))
		return;
	std::vector<std::pair<std::string, bool>> targets;
	for(const QVariant &item : items)
	{
		const QVariantMap map = item.toMap();
		const std::string path = map.value(QStringLiteral("path")).toString().toStdString();
		if(!path.empty())
			targets.emplace_back(path, map.value(QStringLiteral("isDirectory")).toBool());
	}
	if(targets.empty())
		return;
	setFtpBusy(true);
	std::thread([this, life = lifeline_, ftp = ftp_, targets, octal, everythingInside]() {
		int changed = 0;
		QString failure;
		bool refused = false;
		for(const auto &[path, isDirectory] : targets)
		{
			const FtpResult result = chmodOnConsole(*ftp, path, isDirectory, octal, everythingInside);
			if(result.ok)
				++changed;
			else if(failure.isEmpty())
			{
				failure = tr("%1: %2").arg(QString::fromStdString(baseName(path)), translateMessage(result.message));
				refused = result.final;
			}
		}
		const QString shownMode = QString::fromStdString(octal);
		life->post([this, changed, failure, refused, shownMode]() {
			setFtpBusy(false);
			if(!failure.isEmpty())
			{
				setStatusMessage(tr("FTP: %1").arg(failure));
				emit notify(tr("Permissions"),
					(refused ? tr("The console did not change the permissions: %1. Its FTP server may not have SITE CHMOD.")
							 : tr("FTP: %1")).arg(failure),
					true);
			}
			else
				setStatusMessage(tr("Permissions %1 set on %n item(s).", "", changed).arg(shownMode));
			ftpRefresh();
		});
	}).detach();
}

void AppController::ftpLoadText(const QString &path)
{
	if(!ftp_)
		return;
	const std::string remote = normalizeRemotePath(path.toStdString());
	const QString local = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
							  .filePath(QStringLiteral("edit-read.txt"));
	QDir().mkpath(QFileInfo(local).absolutePath());
	std::thread([this, life = lifeline_, ftp = ftp_, remote, local, path]() {
		QString text;
		QString error;
		int64_t size = -1;
		if(ftp->remoteSize(remote, &size).ok && size > 1024 * 1024)
			error = tr("It is too big to edit here (%1; up to 1 MB).").arg(QString::fromStdString(humanBytes(size)));
		else
		{
			const FtpResult got = ftp->download(remote, local.toStdString());
			if(!got.ok)
				error = translateMessage(got.message);
			else
			{
				QFile file(local);
				QByteArray bytes;
				if(file.open(QIODevice::ReadOnly))
					bytes = file.read(1024 * 1024 + 1);
				file.close();
				QFile::remove(local);
				QStringDecoder utf8(QStringDecoder::Utf8);
				const QString decoded = utf8(bytes);
				// Read only up to 1 MB: a bigger one (its server did not say
				// its size) would be cut short when saved back.
				if(bytes.size() > 1024 * 1024)
					error = tr("It is too big to edit here (%1; up to 1 MB).").arg(tr("over 1 MB"));
				// A NUL byte, or bytes that are not UTF-8: saving it back
				// from here would spoil it.
				else if(bytes.contains('\0'))
					error = tr("It is not a text file.");
				else if(utf8.hasError())
					error = tr("It is not UTF-8 text: saving it from here could spoil it.");
				else
					text = decoded;
			}
		}
		life->post([this, path, text, error]() { emit ftpTextLoaded(path, text, error); });
	}).detach();
}

void AppController::ftpSaveText(const QString &path, const QString &text)
{
	if(!ftpReady(tr("Save")))
		return;
	const std::string remote = normalizeRemotePath(path.toStdString());
	const QString local = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
							  .filePath(QStringLiteral("edit-write.txt"));
	QDir().mkpath(QFileInfo(local).absolutePath());
	{
		QFile file(local);
		if(!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		{
			emit ftpTextSaved(path, tr("Could not write a temporary file on this PC."));
			return;
		}
		file.write(text.toUtf8());
	}
	setFtpBusy(true);
	std::thread([this, life = lifeline_, ftp = ftp_, remote, local, path]() {
		const FtpResult sent = ftp->upload(local.toStdString(), remote);
		QFile::remove(local);
		const QString error = sent.ok ? QString() : translateMessage(sent.message);
		life->post([this, path, error]() {
			setFtpBusy(false);
			if(error.isEmpty())
				setStatusMessage(tr("%1 saved on the console.").arg(QFileInfo(path).fileName()));
			else
				emit notify(tr("Save"), tr("Could not save %1: %2").arg(QFileInfo(path).fileName(), error), true);
			emit ftpTextSaved(path, error);
			ftpRefresh();
		});
	}).detach();
}

void AppController::ftpServerCommand(const QString &command)
{
	// Only these, and only in Advanced mode: they act on the console itself.
	const QString name = command.trimmed().toUpper();
	if(!settings_.ftpAdvancedMode || (name != QLatin1String("MTRW") && name != QLatin1String("KILL")))
		return;
	if(!ftpReady(tr("FTP server")))
		return;
	std::thread([this, life = lifeline_, ftp = ftp_, name]() {
		std::string reply;
		const FtpResult result = ftp->command(name.toStdString(), &reply);
		logInfo("FTP: " + name.toStdString() + " -> " + (reply.empty() ? result.message : reply));
		const QString answer = QString::fromStdString(reply.empty() ? result.message : reply);
		life->post([this, name, result, answer]() {
			if(result.ok)
				emit notify(tr("FTP server"), tr("The console's FTP server answered %1: %2").arg(name, answer), false);
			else
				emit notify(tr("FTP server"),
					tr("The console's FTP server does not take %1 (%2). Only ftpsrv on a PS5 has it.").arg(name, answer),
					true);
			if(name == QLatin1String("KILL"))
				checkServicesNow();
		});
	}).detach();
}

QString AppController::uniqueLocalPath(const QString &wanted)
{
	if(!QFileInfo::exists(wanted))
		return wanted;
	// What is already there is not overwritten: "game.pkg" becomes "game (2).pkg".
	const QFileInfo info(wanted);
	const QString dir = info.path();
	const QString base = info.completeBaseName();
	const QString suffix = info.suffix().isEmpty() ? QString() : "." + info.suffix();
	for(int n = 2; n < 1000; ++n)
	{
		const QString candidate = QDir(dir).filePath(QStringLiteral("%1 (%2)%3")
				.arg(base).arg(n).arg(suffix));
		if(!QFileInfo::exists(candidate))
			return candidate;
	}
	return wanted;
}

QString AppController::defaultDownloadDirectory() const
{
	QString dir = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
	if(dir.isEmpty() || !QDir(dir).exists())
		dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
	if(dir.isEmpty() || !QDir(dir).exists())
		dir = QDir::homePath();
	return dir;
}

QString AppController::dragCacheDirectory()
{
	const QString base = QString::fromStdString(SettingsStore::defaultDirectory());
	return QDir(base).filePath(QStringLiteral("cache/ftp"));
}

QString AppController::cachePathFor(const QString &remotePath) const
{
	const QString name = QString::fromStdString(baseName(remotePath.toStdString()));
	if(name.isEmpty())
		return {};
	// One subfolder per remote path: two files with the same name in
	// different folders on the console cannot share the local copy.
	QString parent = QString::fromStdString(
		normalizeRemotePath(remotePath.toStdString() + "/.."));
	if(activeIsPs5())
		parent += QStringLiteral("\nas stored"); // an earlier version kept its programs decrypted: not those
	const QByteArray digest =
		QCryptographicHash::hash(parent.toUtf8(), QCryptographicHash::Sha1).toHex().left(10);
	return QDir(QDir(dragCacheDirectory()).filePath(QString::fromLatin1(digest))).filePath(name);
}

QString AppController::cachedFileUrl(const QString &remotePath, qint64 size) const
{
	const QString cached = cachePathFor(remotePath);
	if(cached.isEmpty())
		return {};
	const QFileInfo info(cached);
	// Only usable if complete: a different size is an interrupted transfer
	// and must not be handed to the file manager. Unless it came whole when that
	// size was listed: a PS5's program may be listed with its decrypted one.
	if(!info.exists() || (size > 0 && info.size() != size && dragListedSize_.value(cached, -1) != size))
		return {};
	return QUrl::fromLocalFile(info.absoluteFilePath()).toString();
}

void AppController::ftpListFolders(const QString &path)
{
	if(!ftp_)
	{
		emit ftpFoldersListed(path, {}, tr("FTP is not connected."));
		return;
	}
	const std::string dir = normalizeRemotePath(path.toStdString());
	std::thread([this, life = lifeline_, ftp = ftp_, path, dir]() {
		std::vector<FtpEntry> entries;
		const FtpResult result = ftp->list(dir, &entries);
		QStringList folders;
		for(const FtpEntry &e : entries)
			if(e.isDirectory || e.isSymlink)
				folders << QString::fromStdString(e.name);
		const QString error = result.ok ? QString() : translateMessage(result.message);
		life->post([this, path, folders, error]() {
			emit ftpFoldersListed(path, folders, error);
		});
	}).detach();
}

void AppController::ftpCreateFolder(const QString &path)
{
	if(!ftp_)
	{
		emit ftpFolderCreated(path, tr("FTP is not connected."));
		return;
	}
	const std::string target = normalizeRemotePath(path.toStdString());
	std::thread([this, life = lifeline_, ftp = ftp_, path, target]() {
		const FtpResult result = ftp->makeDirectory(target);
		const QString error = result.ok ? QString() : translateMessage(result.message);
		life->post([this, path, error]() {
			emit ftpFolderCreated(path, error);
			if(error.isEmpty())
				refreshFtpListing(false);
		});
	}).detach();
}

void AppController::startFtpDrag(const QString &remotePath, const QString &localUrl)
{
	// A real system drag: the file (when it is on the PC) for the desktop and
	// other programs, and the console path for the folders of the list.
	auto *data = new QMimeData;
	data->setData(QStringLiteral("application/x-orbislink-ftp-path"), remotePath.toUtf8());
	if(!localUrl.isEmpty())
		data->setUrls({ QUrl(localUrl) });
	auto *drag = new QDrag(this);
	drag->setMimeData(data);
	drag->setPixmap(QPixmap(QStringLiteral(":/icons/app/48.png")));
	drag->exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction);
}

void AppController::ftpPrepareForDrag(const QString &remotePath, const QString &name, qint64 size)
{
	const QString cached = cachedFileUrl(remotePath, size);
	if(!cached.isEmpty())
	{
		emit dragFileReady(remotePath, cached);
		return;
	}
	const QString target = cachePathFor(remotePath);
	if(target.isEmpty())
		return;
	QDir().mkpath(QFileInfo(target).path());
	startDownload(remotePath, name, target, true, activeIsPs5() ? size : -1);
}

void AppController::startDownload(const QString &remotePath, const QString &name,
	const QString &localPath, bool forDrag, qint64 listedSize)
{
	if(downloadActive_)
	{
		setStatusMessage(tr("A download is already running."));
		emit notify(tr("Bring to the PC"),
			tr("A transfer is already running (%1). Wait for it to finish.").arg(downloadName_),
			true);
		return;
	}
	if(!ftp_)
	{
		emit notify(tr("Bring to the PC"),
			tr("FTP is not connected. Check the console IP and that its FTP server is running."),
			true);
		return;
	}

	downloadCancel_ = std::make_shared<std::atomic<bool>>(false);
	downloadActive_ = true;
	downloadName_ = name;
	downloadProgress_ = 0.0;
	emit downloadChanged();
	setStatusMessage(tr("Downloading %1…").arg(name));

	const std::string remote = remotePath.toStdString();
	const std::string local = localPath.toStdString();
	std::shared_ptr<FtpClient> from = ftp_;
	if(const FtpClient::Config config = ftpCopyConfigFor(settings_.consoleAddress); config.asStored)
		from = std::make_shared<FtpClient>(config);
	std::thread([this, life = lifeline_, ftp = from, cancel = downloadCancel_, remote, local, remotePath, localPath, name, forDrag, listedSize]() {
		int64_t lastReported = -1;
		const FtpResult result = ftp->download(
			remote, local,
			[this, life, cancel, &lastReported](int64_t done, int64_t total) {
				if(cancel->load())
					return false;
				// The UI is only woken on each percentage point: in a
				// gigabyte transfer this is called thousands of times.
				const int64_t percent = total > 0 ? (done * 100) / total : 0;
				if(percent != lastReported)
				{
					lastReported = percent;
					const double fraction = total > 0 ? double(done) / double(total) : 0.0;
					life->post(
						[this, fraction]() {
							downloadProgress_ = fraction;
							emit downloadChanged();
						});
				}
				return true;
			});

		const bool ok = result.ok;
		const bool cancelled = result.cancelled || cancel->load();
		const QString message = translateMessage(result.message);
		life->post(
			[this, ok, cancelled, message, name, remotePath, localPath, forDrag, listedSize]() {
				downloadActive_ = false;
				downloadProgress_ = ok ? 1.0 : 0.0;
				emit downloadChanged();
				if(cancelled)
				{
					QFile::remove(localPath);
					setStatusMessage(tr("Download cancelled."));
					return;
				}
				if(!ok)
				{
					QFile::remove(localPath);
					setStatusMessage(tr("FTP: %1").arg(message));
					emit notify(tr("Download failed"), message, true);
					emit jobFinished(tr("Download failed"), message, true);
					return;
				}
				if(forDrag)
				{
					dragListedSize_[localPath] = listedSize;
					setStatusMessage(tr("%1 is ready to drag.").arg(name));
					emit dragFileReady(remotePath, QUrl::fromLocalFile(localPath).toString());
				}
				else
				{
					setStatusMessage(tr("%1 saved to %2").arg(name, QFileInfo(localPath).path()));
					const QString done = tr("%1 saved to %2").arg(name, QFileInfo(localPath).path());
					emit notify(tr("Download finished"), done, false);
					emit jobFinished(tr("Download finished"), done, false);
					emit consoleJobEnded(consoleAddress(), false);
				}
			});
	}).detach();
}

void AppController::cancelDownload()
{
	if(!downloadActive_)
		return;
	// It is enough for the progress callback to return false: it aborts
	// only this transfer. FtpClient::cancel() is for the whole client and
	// would also kill a queue upload running at the same time.
	downloadCancel_->store(true);
}

void AppController::openLocalFolder(const QString &path) const
{
	QString target = path;
	if(target.startsWith(QStringLiteral("file:")))
		target = QUrl(target).toLocalFile();
	if(target.isEmpty())
		target = defaultDownloadDirectory();
	const QFileInfo info(target);
	QDesktopServices::openUrl(QUrl::fromLocalFile(info.isDir() ? info.absoluteFilePath()
															  : info.absolutePath()));
}

void AppController::copyToClipboard(const QString &text) const
{
	if(QClipboard *clipboard = QGuiApplication::clipboard())
		clipboard->setText(text);
}

void AppController::setOverlayOpacity(double opacity)
{
	opacity = std::min(1.0, std::max(overlayMinOpacity(), opacity));
	if(std::abs(opacity - settings_.overlayOpacity) < 0.001)
		return;
	updateSettings([opacity](Settings &s) { s.overlayOpacity = opacity; });
}

void AppController::updateSettings(const std::function<void(Settings &)> &change)
{
	change(settings_);
	store_.save(settings_);
	emit settingsChanged();
}

void AppController::setFtpUploadDirectory(const QString &path)
{
	settings_.ftpUploadDirectory = normalizeRemotePath(path.toStdString());
	store_.save(settings_);
	// Only the queue reads it: nothing under way is stopped for it.
	for(auto &[id, post] : posts_)
		post.queue->setSettings(settingsFor(settings_, post.entry.address));
	emit settingsChanged();
	setStatusMessage(tr("FTP uploads will now go to %1")
			.arg(QString::fromStdString(settings_.ftpUploadDirectory)));
}

void AppController::noteDrag(const QString &eventName, bool withFiles)
{
	if(eventName == QLatin1String("entered"))
	{
		++dragsSeen_;
		if(!withFiles)
			++dragsRefused_;
		logInfo("Drag: entered the window"
			+ std::string(withFiles ? " (with files)" : " — NO files, refused"));
	}
	else if(eventName == QLatin1String("dropped"))
	{
		++dragsDropped_;
		logInfo("Drag: dropped on the window.");
	}
}

QString AppController::dragSummary() const
{
	if(dragsSeen_ == 0)
	{
		return QStringLiteral("no drag reached the window in this session. If you tried "
							  "dragging and it did not work, Windows did not deliver the "
							  "event — the most common cause is the app running as "
							  "administrator (see the \"Privileges\" line above).");
	}
	return QStringLiteral("%1 drag(s) seen, %2 dropped, %3 refused for not carrying "
						  "files.")
		.arg(dragsSeen_).arg(dragsDropped_).arg(dragsRefused_);
}

void AppController::setAudioProbe(std::function<QString()> probe)
{
	audioProbe_ = std::move(probe);
}

QString AppController::audioProbe() const
{
	return audioProbe_ ? audioProbe_() : QString();
}

void AppController::setVideoProbe(std::function<QString()> probe)
{
	videoProbe_ = std::move(probe);
}

QString AppController::videoProbe() const
{
	return videoProbe_ ? videoProbe_() : QString();
}

void AppController::reportRemotePlayState(const QString &state, const QString &detail)
{
	// Kept to survive a rebuildBackends(): the ConsoleManager is created
	// anew and knows nothing about Remote Play, which is watched through
	// another path. Without this the indicator would go blank by itself
	// now and then, in the middle of a session.
	lastRemotePlayState_ = state;
	lastRemotePlayDetail_ = detail;
	if(!console_)
		return;
	RemotePlayState mapped = RemotePlayState::Unknown;
	if(state == QLatin1String("ready"))
		mapped = RemotePlayState::Ready;
	else if(state == QLatin1String("standby"))
		mapped = RemotePlayState::Standby;
	else if(state == QLatin1String("offline"))
		mapped = RemotePlayState::Offline;
	// Taking a direct connection says nothing while the console is off: its
	// FTP answering is what says it is on.
	else if(state == QLatin1String("direct"))
		mapped = canUseFtp() ? RemotePlayState::Direct : RemotePlayState::Offline;
	console_->setRemotePlayState(mapped, detail.toStdString());
}

void AppController::probeConsole(const QString &address, int ftpPort, int installerPort, bool ps5)
{
	const std::string host = trim(address.toStdString());
	const auto port = [](int value, uint16_t fallback) -> uint16_t {
		return (value > 0 && value < 65536) ? static_cast<uint16_t>(value) : fallback;
	};
	const uint16_t ftp = port(ftpPort, 2121);
	const uint16_t rpi = port(installerPort, 12800);
	const uint64_t generation = ++probeGeneration_;

	std::thread([this, life = lifeline_, address, host, ftp, rpi, ps5, generation]() {
		// Short timeout: this runs while typing, it must not drag on. The
		// other FTP ports are asked at the same time, so it takes no longer.
		const ProbeResult probe = probeConsoleServices(host, ftp, rpi, 1200, ftpPortCandidates(ftp, ps5), ps5);
		const QString detail =
			probe.ftpOk ? QString::fromStdString(probe.ftpDetail) : translateMessage(probe.installerDetail);
		const int foundPort = probe.ftpPort;
		life->post(
			[this, address, probe, detail, foundPort, generation]() {
				if(generation != probeGeneration_.load())
					return;
				emit consoleProbed(address, probe.ftpOk, probe.installerOk, detail, foundPort);
			});
	}).detach();
}

void AppController::rememberAccountId(const QString &address, const QString &accountId)
{
	// Stored on the console that accepted it (a Remote Play session can be on
	// another than the one in use) and as the last used, which is what shows
	// up when registering a new console.
	const std::string trimmedId = trim(accountId.toStdString());
	const std::string target = address.trimmed().isEmpty() ? settings_.consoleAddress : trim(address.toStdString());
	bool changed = settings_.streamAccountId != trimmedId;
	settings_.streamAccountId = trimmedId;
	for(ConsoleEntry &console : settings_.consoles)
	{
		if(console.address != target || console.accountId == trimmedId)
			continue;
		console.accountId = trimmedId;
		changed = true;
	}
	// An ID the console just accepted goes into the saved list too.
	const size_t savedBefore = settings_.accounts.size();
	normaliseAccounts(settings_);
	changed = changed || settings_.accounts.size() != savedBefore;
	if(!changed)
		return;
	store_.save(settings_);
	emit settingsChanged();
}

QStringList AppController::recentLog(int lines) const
{
	QStringList out;
	const std::vector<std::string> tail =
		Logger::instance().recent(lines > 0 ? static_cast<size_t>(lines) : 0);
	out.reserve(static_cast<int>(tail.size()));
	for(const std::string &line : tail)
		out << QString::fromStdString(line);
	return out;
}

QString AppController::diagnosticsReport() const
{
	return Diagnostics::report(const_cast<AppController *>(this));
}

QString AppController::exportSharedReport(const QString &directory)
{
	QString err;
	const QString savedPath = Diagnostics::write(this, directory, &err, true);
	if(savedPath.isEmpty())
	{
		setStatusMessage(tr("Could not write the report: %1").arg(err));
		return {};
	}
	setStatusMessage(tr("Report to share saved to %1 (addresses, ids and names taken out)").arg(savedPath));
	return savedPath;
}

bool AppController::consoleEnvBuilt()
{
#ifdef ORBISLINK_HAS_CONSOLE_ENV
	return true;
#else
	return false;
#endif
}

QVariantMap AppController::firmwareAdvice() const
{
	QVariantMap out { { QStringLiteral("built"), consoleEnvBuilt() } };
#ifdef ORBISLINK_HAS_CONSOLE_ENV
	// The table is data built into the app: nothing is fetched for it.
	const bool ps5 = activeIsPs5();
	QFile file(ps5 ? QStringLiteral(":/compat/ps5.json") : QStringLiteral(":/compat/ps4.json"));
	CompatTable table;
	std::string why;
	if(!file.open(QIODevice::ReadOnly) || !parseCompatTable(file.readAll().toStdString(), &table, &why))
	{
		out[QStringLiteral("error")] = tr("This app's firmware table could not be read.");
		return out;
	}
	const QString address = QString::fromStdString(settings_.consoleAddress);
	bool unlocked = jailbreaks_.contains(address);
	for(const provider::ProviderReport &report : status_.providers)
		unlocked = unlocked || report.present;
	const FirmwareAdvice advice = adviseFirmware(table, consoleFirmware_, unlocked,
		QDate::currentDate().toString(Qt::ISODate).toStdString());
	QStringList names;
	for(const std::string &name : advice.names)
		names << QString::fromStdString(name);
	out[QStringLiteral("known")] = advice.firmwareKnown;
	out[QStringLiteral("firmware")] = consoleFirmware();
	out[QStringLiteral("covered")] = advice.covered;
	out[QStringLiteral("names")] = names.join(QStringLiteral(", "));
	out[QStringLiteral("warn")] = advice.warn;
	out[QStringLiteral("namesLatest")] = advice.namesLatest;
	out[QStringLiteral("latest")] = QString::fromStdString(advice.latest);
	out[QStringLiteral("tableDate")] = QString::fromStdString(advice.tableDate);
	out[QStringLiteral("stale")] = advice.stale;
#endif
	return out;
}

QString AppController::shadowMountText(const smp::Probe &found)
{
	const uint16_t port = found.api.port;
	switch(found.state)
	{
	case smp::Probe::State::Answered:
		return tr("ShadowMountPlus %1 answers this PC on port %2.")
			.arg(QString::fromStdString(smp::shortText(found.version.version))).arg(port);
	case smp::Probe::State::OtherApi:
		return tr("ShadowMountPlus answered with API version %1, which this app does not know: nothing more is sent.")
			.arg(found.answer.body["api_version"].toInt());
	case smp::Probe::State::Refused:
		return found.api.portSet && smp::portRefused(port)
			? tr("Its settings put ShadowMountPlus's API on port %1, which another service on the console uses: this "
				 "app sends nothing there.").arg(port)
				+ QLatin1Char(' ')
				+ tr("Give its API a free port (port under [api]; 10101 is its default), then start it again.")
			: translateMessage(found.answer.error);
	case smp::Probe::State::NotApi:
		return tr("Port %1 answered, but not as ShadowMountPlus's API: nothing more is sent.").arg(port);
	case smp::Probe::State::Off:
		return tr("ShadowMountPlus is installed, and its settings turn its API off. To let this PC use it, set "
				  "enabled = on under [api] in /data/shadowmount/config.ini (1.7beta1: api_enabled=1), then start "
				  "ShadowMountPlus again.");
	case smp::Probe::State::Silent:
		// The cause only when its own file names it: anything else would be a guess.
		if(found.api.bindAddress == "127.0.0.1")
			return tr("ShadowMountPlus's settings let only the console itself use its API (bind address 127.0.0.1), "
					  "so it does not answer this PC. To let this PC use it, set bind_address = 0.0.0.0 under [api] "
					  "in /data/shadowmount/config.ini (1.7beta1: api_bind_address=0.0.0.0), then start "
					  "ShadowMountPlus again. Any device on your network can then use its API, with no password.");
		return tr("ShadowMountPlus is installed, but its API does not answer this PC: it may not be running. If it "
				  "is not, start it from Payloads.");
	case smp::Probe::State::NoFtp:
		return tr("Can't tell whether ShadowMountPlus is installed: its API does not answer this PC, and FTP is not "
				  "answering.");
	case smp::Probe::State::Absent:
		return tr("ShadowMountPlus was not found: there is no settings file at /data/shadowmount/config.ini, and "
				  "its API does not answer this PC. If it is installed, start it from Payloads.");
	case smp::Probe::State::Unknown:
		break;
	}
	return tr("Can't tell whether ShadowMountPlus is installed: its settings file could not be read, "
			  "and its API does not answer this PC.");
}

void AppController::checkConsoleSafety()
{
	if(consoleSafety_.value(QStringLiteral("state")).toString() == QLatin1String("reading"))
		return;
	const QString address = QString::fromStdString(settings_.consoleAddress);
	QString activator = jailbreaks().value(address).toString();
	QString version = henVersions().value(address).toString();
	for(const provider::ProviderReport &report : status_.providers)
		if((report.id == "nexhen" || report.id == "etahen") && report.present)
		{
			activator = report.id == "nexhen" ? QStringLiteral("nexHEN") : QStringLiteral("etaHEN");
			version = QString::fromStdString(report.version);
		}
	QVariantMap safety { { QStringLiteral("activator"), activator.isEmpty() ? tr("not known") : activator },
		{ QStringLiteral("version"), version }, { QStringLiteral("read"), false },
		{ QStringLiteral("address"), address } };
	const auto finish = [this](QVariantMap result, const QString &note) {
		result[QStringLiteral("state")] = QStringLiteral("done");
		result[QStringLiteral("note")] = note;
		consoleSafety_ = result;
		emit consoleSafetyChanged();
	};
	const bool ps5 = activeIsPs5();
	const bool ftpUp = canUseFtp();
	// The settings files read, the first one there of each list.
	std::vector<std::string> activatorFiles;
	if(activator == QLatin1String("nexHEN"))
		activatorFiles = { kNexHenConfigPath };
	else if(consoleEnvBuilt() && activator == QLatin1String("etaHEN"))
		activatorFiles = { kEtaHenConfigPath, kEtaHenPortConfigPath };
	const QString readable = consoleEnvBuilt() ? tr("Settings this app can read: nexHEN's and etaHEN's.")
											   : tr("Settings this app can read: nexHEN's.");
	// ShadowMountPlus runs on a PS5; its API is asked even when FTP is down.
	const bool askShadowMount = consoleEnvBuilt() && ps5;
	if(!askShadowMount)
	{
		if(!ftpUp)
			return finish(safety, tr("FTP is not answering: its settings cannot be read."));
		if(activatorFiles.empty())
			return finish(safety, readable);
	}
	safety[QStringLiteral("state")] = QStringLiteral("reading");
	consoleSafety_ = safety;
	emit consoleSafetyChanged();
	FtpClient::Config config = ftpClientConfig();
	config.maxRetries = 0;
	config.connectTimeoutSeconds = 5;
	const std::string host = settings_.consoleAddress;
	std::thread([this, life = lifeline_, config, ps5, ftpUp, activatorFiles, askShadowMount, host, safety,
					readable, finish]() mutable {
		// Read only, into memory.
		FtpClient ftp(config);
		std::vector<uint8_t> bytes;
		FtpResult read = FtpResult::failure(QT_TRANSLATE_NOOP("Messages", "FTP is not answering"));
		std::string readPath = activatorFiles.empty() ? std::string() : activatorFiles.front();
		if(ftpUp && !activatorFiles.empty())
			read = readActivatorSettings(ftp, activatorFiles, &bytes, &readPath);
		const std::string why = read.message;
		QVariantMap shadowMount;
		int shadowMountRed = 0;
#ifdef ORBISLINK_HAS_CONSOLE_ENV
		if(askShadowMount)
		{
			const smp::Probe found = smp::probe(host, ftpUp ? &ftp : nullptr);
			static const char *const names[] = { "answered", "otherApi", "refused", "notApi", "off", "silent",
				"unknown", "absent", "unknown" };
			const QString state = QString::fromLatin1(names[static_cast<int>(found.state)]);
			const QString text = shadowMountText(found);
			shadowMountRed = found.state == smp::Probe::State::Answered ? 1 : 0;
			shadowMount = { { QStringLiteral("state"), state }, { QStringLiteral("text"), text },
				{ QStringLiteral("lan"), shadowMountRed == 1 } };
		}
#endif
#ifndef ORBISLINK_HAS_CONSOLE_ENV
		(void)askShadowMount;
		(void)host;
#endif
		life->post([this, bytes, ok = read.ok, ps5, safety, readable, finish, why, readPath, activatorFiles, shadowMount,
					   shadowMountRed]() mutable {
			QString note;
			QVariantList list;
			int warnings = shadowMountRed;
			if(!activatorFiles.empty())
			{
				if(!ok)
					note = tr("Its settings file (%1) could not be read: %2. Its defaults are shown.")
							   .arg(QString::fromStdString(readPath), translateMessage(why));
				const std::string ini = ok ? std::string(bytes.begin(), bytes.end()) : std::string();
				const std::vector<ActivatorService> services = readPath == kNexHenConfigPath
					? nexHenServices(ini, ps5) : etaHenServices(ini);
				for(const ActivatorService &service : services)
				{
					warnings += service.warn ? 1 : 0;
					list.append(QVariantMap { { QStringLiteral("name"), translateMessage(service.name) },
						{ QStringLiteral("key"), QString::fromStdString(service.key) },
						{ QStringLiteral("port"), service.port }, { QStringLiteral("enabled"), service.enabled },
						{ QStringLiteral("fromDefault"), service.fromDefault }, { QStringLiteral("alwaysOn"), service.alwaysOn },
						{ QStringLiteral("warn"), service.warn }, { QStringLiteral("caution"), service.caution },
						{ QStringLiteral("what"), translateMessage(service.what) } });
				}
				safety[QStringLiteral("read")] = ok;
			}
			safety[QStringLiteral("services")] = list;
			safety[QStringLiteral("warnings")] = warnings;
			if(!shadowMount.isEmpty())
				safety[QStringLiteral("shadowMount")] = shadowMount;
			finish(safety, note.isEmpty() ? readable : note + QLatin1Char(' ') + readable);
		});
	}).detach();
}

QString AppController::exportDiagnostics(const QString &directory)
{
	QString err;
	const QString savedPath = Diagnostics::write(this, directory, &err);
	if(savedPath.isEmpty())
	{
		setStatusMessage(tr("Could not write the diagnostics file: %1").arg(err));
		emit notify(tr("Diagnostics"), err, true);
		return {};
	}
	setStatusMessage(tr("Diagnostics saved to %1").arg(savedPath));
	emit notify(tr("Diagnostics"), tr("Saved to %1").arg(savedPath), false);
	return savedPath;
}

void AppController::copyDiagnosticsToClipboard()
{
	copyToClipboard(diagnosticsReport());
	setStatusMessage(tr("Diagnostics copied."));
}

QString AppController::logFilePath() const
{
	return QString::fromStdString(SettingsStore::defaultLogPath());
}

QString AppController::ffmpegVersion() const
{
#ifdef ORBISLINK_HAS_STREAM
	return QStringLiteral("FFmpeg %1 · %2").arg(QString::fromUtf8(av_version_info()), QString::fromUtf8(avutil_license()));
#else
	return {};
#endif
}

void AppController::setStreamVerbose(bool verbose)
{
	streamVerbose_ = verbose;
#ifdef ORBISLINK_HAS_STREAM
	// chiaki's verbose log is very chatty; it is only enabled when
	// someone is actually diagnosing.
	setChiakiVerbose(verbose);
#endif
	Logger::instance().setLevel(verbose || settings_.debugLogging ? LogLevel::Debug
																  : LogLevel::Info);
	// With verbose logging on, more lines are kept in memory: the Remote
	// Play handshake alone fills the usual 500.
	Logger::instance().setRecentCapacity(verbose ? 4000 : 500);
	logInfo(verbose ? "Detailed Remote Play log on."
					: "Detailed Remote Play log off.");
}


// ───────────────────────────────── updates

void AppController::setUpdateState(const QString &state, const QString &message)
{
	updateState_ = state;
	updateMessage_ = message;
	emit updateChanged();
}

void AppController::checkForUpdatesNow(bool silentWhenUpToDate)
{
	if(updateBusy_.exchange(true))
		return;

	UpdateChecker::Config config;
	config.repository = settings_.updateRepository;
	config.channel = updateChannelFromName(settings_.updateChannel, UpdateChannel::Stable);
	config.currentVersion = version().toStdString();
	config.assetSuffix = platformAssetSuffix();

	setUpdateState(QStringLiteral("checking"), tr("Looking for new versions…"));

	std::thread([this, life = lifeline_, config, silentWhenUpToDate]() {
		const UpdateCheckResult result = UpdateChecker(config).check();
		life->post(
			[this, result, silentWhenUpToDate]() {
				updateBusy_.store(false);
				const QString text = translateMessage(result.message);
				// A newer stable version, seen from the test builds: kept apart.
				stableRelease_ = result.stable;
				stableUpdateVersion_ = result.ok && result.stableAvailable
					? QString::fromStdString(result.stable.version().toString()) : QString();
				if(!result.ok)
				{
					setUpdateState(QStringLiteral("error"), text);
					if(!silentWhenUpToDate)
						emit notify(tr("Updates"), text, true);
					return;
				}
				if(!result.updateAvailable)
				{
					updateVersion_.clear();
					updateAssetUrl_.clear();
					setUpdateState(QStringLiteral("up-to-date"), text);
					// At the start, a newer stable version is told once; asked for, always.
					const std::string stable = stableUpdateVersion_.toStdString();
					const bool toldNow = !stable.empty() && stable != settings_.stableUpdateTold;
					if(toldNow)
					{
						settings_.stableUpdateTold = stable;
						store_.save(settings_);
					}
					if(!silentWhenUpToDate || toldNow)
						emit notify(tr("Updates"), text, false);
					return;
				}
				updateVersion_ = QString::fromStdString(result.release.version().toString());
				updateNotes_ = QString::fromStdString(result.release.notes);
				updatePageUrl_ = QString::fromStdString(result.release.pageUrl);
				updateAssetUrl_ = QString::fromStdString(result.release.assetUrl);
				updateAssetName_ = QString::fromStdString(result.release.assetName);
				updateAssetSha256_ = QString::fromStdString(result.release.assetSha256);
				updateAssetSha256Url_ = QString::fromStdString(result.release.assetSha256Url);
				updateAssetSize_ = result.release.assetSize;
				updateProgress_ = 0.0;
				setUpdateState(QStringLiteral("available"), text);
				emit updateAvailable(updateVersion_);
			});
	}).detach();
}

void AppController::openUpdatePage() const
{
	if(!updatePageUrl_.isEmpty())
		QDesktopServices::openUrl(QUrl(updatePageUrl_));
}

void AppController::switchToStableUpdate()
{
	if(stableUpdateVersion_.isEmpty() || updateBusy_.load())
		return;
	updateSettings([](Settings &s) { s.updateChannel = updateChannelName(UpdateChannel::Stable); });
	const ReleaseInfo &release = stableRelease_;
	updateVersion_ = stableUpdateVersion_;
	updateNotes_ = QString::fromStdString(release.notes);
	updatePageUrl_ = QString::fromStdString(release.pageUrl);
	updateAssetUrl_ = QString::fromStdString(release.assetUrl);
	updateAssetName_ = QString::fromStdString(release.assetName);
	updateAssetSha256_ = QString::fromStdString(release.assetSha256);
	updateAssetSha256Url_ = QString::fromStdString(release.assetSha256Url);
	updateAssetSize_ = release.assetSize;
	updateProgress_ = 0.0;
	stableUpdateVersion_.clear();
	logInfo("Updates: from the test builds to the stable channel, for " + updateVersion_.toStdString());
	setUpdateState(QStringLiteral("available"), translateMessage(std::string(QT_TRANSLATE_NOOP("Messages",
		"A new version is available")) + ": " + updateVersion_.toStdString()));
	emit updateAvailable(updateVersion_);
}

void AppController::dismissUpdate()
{
	// It does not forget there is a new version — it just stops showing it up front.
	setUpdateState(QStringLiteral("available"), updateMessage_);
}

void AppController::loadDemoUpdate(const QString &state)
{
	static const char *sample = R"([{
	  "tag_name": "v0.1.9",
	  "name": "v0.1.9",
	  "body": "Remote Play confirmed on a real PS4.\n\n- Hardware decoding on Windows\n- Full screen with F11\n- Controller rumble\n- First-run wizard\n\nOrbisLink-0.1.9-setup.exe\n",
	  "html_url": "https://github.com/example/orbislink/releases/tag/v0.1.9",
	  "draft": false, "prerelease": false,
	  "assets": [{ "name": "OrbisLink-0.1.9-setup.exe",
	    "browser_download_url": "https://exemplo/OrbisLink-0.1.9-setup.exe", "size": 48234496 }]
	}])";
	const auto releases = UpdateChecker::parseReleases(sample, "-setup.exe");
	if(releases.empty())
		return;
	const ReleaseInfo &info = releases.front();
	updateVersion_ = QString::fromStdString(info.version().toString());
	updateNotes_ = QString::fromStdString(info.notes);
	updatePageUrl_ = QString::fromStdString(info.pageUrl);
	updateAssetUrl_ = QString::fromStdString(info.assetUrl);
	updateAssetName_ = QString::fromStdString(info.assetName);
	updateAssetSize_ = info.assetSize;
	stableUpdateVersion_ = state == QLatin1String("stable") ? updateVersion_ : QString();
	updateProgress_ = 0.42;
	if(state == QLatin1String("downloading"))
		setUpdateState(state, tr("Downloading %1…").arg(updateAssetName_));
	else if(state == QLatin1String("error"))
		setUpdateState(state, tr("The downloaded file does not match the published SHA-256. I will not install it."));
	else
		setUpdateState(QStringLiteral("available"), tr("There is a new version: %1.").arg(updateVersion_));
}

void AppController::endsByItself()
{
	sessionEnds_ = true;
	QTimer::singleShot(60000, this, [this]() { sessionEnds_ = false; }); // another program may have stopped the session's end
}

// The app closes to be updated: what is under way would stop, and a console that is installing from this PC begin anew.
bool AppController::updateWaitsForWork()
{
	if(underWay().isEmpty()
		&& std::none_of(posts_.begin(), posts_.end(), [](const auto &post) { return post.second.queue->atWork(); }))
		return false;
	const QString message = tr("The app closes to be updated, and something is still running. Update it when that ends.");
	setUpdateState(QStringLiteral("error"), message);
	emit notify(tr("Update"), message, true);
	return true;
}

void AppController::installUpdate()
{
	if(updateAssetUrl_.isEmpty())
	{
		// Without an installer for this platform, the best that can be done
		// is to take the person there.
		openUpdatePage();
		return;
	}
	if(updateWaitsForWork() || updateBusy_.exchange(true))
		return;

	const QString destination = QDir(QDir::tempPath()).filePath(
		updateAssetName_.isEmpty() ? QStringLiteral("orbislink-update.exe") : updateAssetName_);
	const QString url = updateAssetUrl_;
	const QString shaUrl = updateAssetSha256Url_;
	const QString expectedSha = updateAssetSha256_;

	updateProgress_ = 0.0;
	setUpdateState(QStringLiteral("downloading"), tr("Downloading %1…").arg(updateAssetName_));

	std::thread([this, life = lifeline_, url, destination, shaUrl, expectedSha]() {
		HttpClient client(20000);

		// The hash may come in a separate asset. It is fetched before
		// downloading 80 MB, so as not to find out at the end that there is
		// nothing to compare against.
		std::string expected = expectedSha.toStdString();
		if(expected.empty() && !shaUrl.isEmpty())
		{
			HttpClient::FetchOptions options;
			const HttpResponse reply = client.fetch(shaUrl.toStdString(), options);
			if(reply.transportOk && reply.status >= 200 && reply.status < 300)
			{
				// sha256sum format: "<hash>  <name>".
				const std::string body = trim(reply.body);
				const size_t space = body.find_first_of(" \t");
				const std::string firstWord =
					space == std::string::npos ? body : body.substr(0, space);
				if(firstWord.size() == 64)
					expected = toLower(firstWord);
			}
		}

		if(expected.empty())
			return life->post([this]() {
				updateBusy_.store(false);
				const QString message = tr("The SHA-256 of this version could not be read, so it is not installed. Try "
					"again later, or download it from its page.");
				setUpdateState(QStringLiteral("error"), message);
				emit notify(tr("Update"), message, true);
			});

		const auto outcome = client.download(
			url.toStdString(), destination.toStdString(),
			[this, life, told = -1](int64_t received, int64_t total) mutable {
				const double fraction = total > 0
					? static_cast<double>(received) / static_cast<double>(total)
					: 0.0;
				// Once per 1%: told of every block, the window did nothing
				// else and stopped answering.
				if(static_cast<int>(fraction * 100) == told)
					return true;
				told = static_cast<int>(fraction * 100);
				life->post(
					[this, fraction]() {
						updateProgress_ = fraction;
						emit updateChanged();
					});
				return true;
			});

		QString err;
		if(!outcome.ok)
			err = tr("The download failed: %1").arg(translateMessage(outcome.error));
		else if(const std::string actual = sha256File(destination.toStdString()); actual != expected)
		{
			err = tr("The downloaded file does not match the published SHA-256. I will not install it.");
			logError("Update SHA-256 does not match: expected " + expected + ", got " + actual);
			QFile::remove(destination);
		}

		life->post(
			[this, destination, err]() {
				updateBusy_.store(false);
				if(!err.isEmpty())
				{
					setUpdateState(QStringLiteral("error"), err);
					emit notify(tr("Update"), err, true);
					return;
				}
				if(updateWaitsForWork()) // begun since
					return;
				setUpdateState(QStringLiteral("ready"),
					tr("Downloaded. The installer will open and the app will close."));
				emit updateChanged();

				// The installer cannot replace a running executable, so it
				// is launched and the app quits. UAC appears here, because
				// the installer asks for elevation — there is no avoiding it
				// without switching to a per-user install.
				if(!QProcess::startDetached(destination, QStringList()))
				{
					setUpdateState(QStringLiteral("error"),
						tr("I could not open the installer at %1.").arg(destination));
					return;
				}
				logInfo("Update installer launched; closing the app.");
				endsByItself();
				QTimer::singleShot(500, qApp, &QCoreApplication::quit);
			});
	}).detach();
}

QVariantMap AppController::settingsMap() const
{
	QVariantMap map;
	map[QStringLiteral("consoleName")] = QString::fromStdString(settings_.consoleName);
	map[QStringLiteral("consoleAddress")] = QString::fromStdString(settings_.consoleAddress);
	// The FTP port shown and edited is the one of the console in use.
	map[QStringLiteral("ftpPort")] = activeFtpPort();
	map[QStringLiteral("consoleIsPs5")] = activeIsPs5();
	map[QStringLiteral("installerPort")] = activeInstallerPort();
	map[QStringLiteral("httpPort")] = settings_.httpPort;
	map[QStringLiteral("httpBindAddress")] = QString::fromStdString(settings_.httpBindAddress);
	map[QStringLiteral("restrictToConsoleIp")] = settings_.restrictToConsoleIp;
	map[QStringLiteral("defaultMode")] = settings_.defaultMode == TransferMode::FtpUpload ? 1 : 0;
	map[QStringLiteral("ftpUploadDirectory")] = QString::fromStdString(settings_.ftpUploadDirectory);
	map[QStringLiteral("checkAlreadyInstalled")] = settings_.checkAlreadyInstalled;
	map[QStringLiteral("installAfterUpload")] = settings_.installAfterUpload;
	map[QStringLiteral("deleteFromConsoleAfterInstall")] = settings_.deleteFromConsoleAfterInstall;
	map[QStringLiteral("keepConvertedPackages")] = settings_.keepConvertedPackages;
	map[QStringLiteral("autoSaveBackup")] = settings_.autoSaveBackup;
	map[QStringLiteral("ftpMaxConnections")] = ftpAtOnce();
	map[QStringLiteral("ftpAdvancedMode")] = settings_.ftpAdvancedMode;
	map[QStringLiteral("debugLogging")] = settings_.debugLogging;
	map[QStringLiteral("language")] = QString::fromStdString(settings_.language);
	map[QStringLiteral("theme")] = QString::fromStdString(settings_.theme);
	map[QStringLiteral("streamResolution")] = settings_.streamResolution;
	map[QStringLiteral("streamFps")] = settings_.streamFps;
	map[QStringLiteral("streamBitrateKbps")] = settings_.streamBitrateKbps;
	map[QStringLiteral("streamHardwareDecode")] = settings_.streamHardwareDecode;
	map[QStringLiteral("streamFullscreenOnConnect")] = settings_.streamFullscreenOnConnect;
	map[QStringLiteral("streamRumble")] = settings_.streamRumble;
	map[QStringLiteral("streamTriggerEffects")] = settings_.streamTriggerEffects;
	map[QStringLiteral("streamHaptics")] = settings_.streamHaptics;
	map[QStringLiteral("streamTouchpadFromMouse")] = settings_.streamTouchpadFromMouse;
	map[QStringLiteral("streamCapturesFolder")] = QString::fromStdString(settings_.streamCapturesFolder);
	map[QStringLiteral("pcName")] = QString::fromStdString(settings_.pcName);
	// The settings show the one for the console in use, which is what goes
	// to it on the next registration.
	map[QStringLiteral("streamAccountId")] = QString::fromStdString(activeAccountId());
	map[QStringLiteral("firstRunDone")] = settings_.firstRunDone;
	map[QStringLiteral("checkForUpdates")] = settings_.checkForUpdates;
	map[QStringLiteral("updateRepository")] = QString::fromStdString(settings_.updateRepository);
	map[QStringLiteral("updateChannel")] = QString::fromStdString(settings_.updateChannel);
	return map;
}

void AppController::applySettings(const QVariantMap &values)
{
	auto stringOr = [&](const char *key, const std::string &fallback) {
		return values.contains(QString::fromLatin1(key))
			? values.value(QString::fromLatin1(key)).toString().toStdString()
			: fallback;
	};
	auto intOr = [&](const char *key, int fallback) {
		return values.contains(QString::fromLatin1(key))
			? values.value(QString::fromLatin1(key)).toInt()
			: fallback;
	};
	auto boolOr = [&](const char *key, bool fallback) {
		return values.contains(QString::fromLatin1(key))
			? values.value(QString::fromLatin1(key)).toBool()
			: fallback;
	};

	// Changing the name or IP in the settings edits the console in use, and
	// does not add another to the list: its entry takes the new values.
	const std::string oldAddress = settings_.consoleAddress;
	std::string address = trim(stringOr("consoleAddress", oldAddress));
	if(address.empty())
		address = oldAddress; // as in updateConsole: a field left empty takes no console out of the list
	// The address of another in the list chooses that one, as its card does, once the rest is kept.
	const std::string another = address != oldAddress && !consoleAt(address).empty() ? address : std::string();
	if(another.empty())
	{
		if(address != oldAddress)
			provider::forgetConsoleSaid(address);
		settings_.consoleAddress = address;
		settings_.consoleName = stringOr("consoleName", settings_.consoleName);
		for(ConsoleEntry &console : settings_.consoles)
		{
			if(console.address != oldAddress)
				continue;
			console.address = address;
			console.name = settings_.consoleName;
			// Another address may be another console (as in updateConsole). Its type stays: its FTP port goes with it.
			if(address != oldAddress && !(queue_ && unfinished(*queue_)))
			{
				console.hostId.clear();
				console.mac.clear();
				console.forgetNova();
			}
		}
	}
	normaliseConsoles(settings_);
	if(another.empty())
		setPortsFor(settings_, settings_.consoleAddress, static_cast<uint16_t>(intOr("ftpPort", activeFtpPort())),
			static_cast<uint16_t>(intOr("installerPort", activeInstallerPort())));
	settings_.httpPort = static_cast<uint16_t>(intOr("httpPort", settings_.httpPort));
	settings_.httpBindAddress = stringOr("httpBindAddress", settings_.httpBindAddress);
	settings_.restrictToConsoleIp = boolOr("restrictToConsoleIp", settings_.restrictToConsoleIp);
	settings_.defaultMode = intOr("defaultMode", settings_.defaultMode == TransferMode::FtpUpload ? 1 : 0) == 1
		? TransferMode::FtpUpload
		: TransferMode::DirectInstall;
	settings_.ftpUploadDirectory = stringOr("ftpUploadDirectory", settings_.ftpUploadDirectory);
	settings_.checkAlreadyInstalled = boolOr("checkAlreadyInstalled", settings_.checkAlreadyInstalled);
	settings_.installAfterUpload = boolOr("installAfterUpload", settings_.installAfterUpload);
	settings_.deleteFromConsoleAfterInstall =
		boolOr("deleteFromConsoleAfterInstall", settings_.deleteFromConsoleAfterInstall);
	settings_.keepConvertedPackages = boolOr("keepConvertedPackages", settings_.keepConvertedPackages);
	settings_.autoSaveBackup = boolOr("autoSaveBackup", settings_.autoSaveBackup);
	if(another.empty())
		setFtpMaxConnectionsFor(settings_, settings_.consoleAddress, intOr("ftpMaxConnections", ftpAtOnce()));
	settings_.ftpAdvancedMode = boolOr("ftpAdvancedMode", settings_.ftpAdvancedMode);
	settings_.theme = stringOr("theme", settings_.theme);
	settings_.streamResolution = intOr("streamResolution", settings_.streamResolution);
	settings_.streamFps = intOr("streamFps", settings_.streamFps);
	settings_.streamBitrateKbps = intOr("streamBitrateKbps", settings_.streamBitrateKbps);
	settings_.streamHardwareDecode =
		boolOr("streamHardwareDecode", settings_.streamHardwareDecode);
	settings_.streamFullscreenOnConnect =
		boolOr("streamFullscreenOnConnect", settings_.streamFullscreenOnConnect);
	settings_.streamRumble = boolOr("streamRumble", settings_.streamRumble);
	settings_.streamTriggerEffects = boolOr("streamTriggerEffects", settings_.streamTriggerEffects);
	settings_.streamHaptics = boolOr("streamHaptics", settings_.streamHaptics);
	settings_.streamTouchpadFromMouse =
		boolOr("streamTouchpadFromMouse", settings_.streamTouchpadFromMouse);
	{
		// A folder picked in a dialog may come as a file: URL.
		const QString folder = QString::fromStdString(trim(stringOr("streamCapturesFolder", settings_.streamCapturesFolder)));
		const QUrl url(folder);
		settings_.streamCapturesFolder = (folder.startsWith(QStringLiteral("file:")) && url.isLocalFile()
			? QDir::cleanPath(url.toLocalFile()) : folder).toStdString();
	}
	{
		const std::string before = activeAccountId();
		const std::string after = trim(stringOr("streamAccountId", before));
		if(after != before && another.empty())
		{
			settings_.streamAccountId = after;
			for(ConsoleEntry &console : settings_.consoles)
				if(console.address == settings_.consoleAddress)
					console.accountId = after;
		}
	}
#ifdef ORBISLINK_HAS_TRANSFER
	{
		// Kept only when spec 7 allows it as a pc_name (no digits).
		const std::string name = trim(stringOr("pcName", settings_.pcName));
		if(transfer::deviceNameOk(name))
			settings_.pcName = name;
	}
#endif
	normaliseAccounts(settings_);
	settings_.debugLogging = boolOr("debugLogging", settings_.debugLogging);
	settings_.language = stringOr("language", settings_.language);
	settings_.firstRunDone = boolOr("firstRunDone", settings_.firstRunDone);
	settings_.checkForUpdates = boolOr("checkForUpdates", settings_.checkForUpdates);
	settings_.updateRepository = stringOr("updateRepository", settings_.updateRepository);
	settings_.updateChannel = stringOr("updateChannel", settings_.updateChannel);

	store_.save(settings_);
	tellAtOnce();
	Logger::instance().setLevel(settings_.debugLogging ? LogLevel::Debug : LogLevel::Info);
	if(posts_.count(std::string()) != 0)
		rebuildBackends(); // no console yet, or the first one: what was queued before is for it
	// The queue's own are read as each job begins.
	for(auto &[id, post] : posts_)
		if(const std::string address = post.queue->settings().consoleAddress; address == addressOf(id))
			post.queue->setSettings(settingsFor(settings_, address));
	const bool waits = settle();
	if(another.empty())
		goWhereTyped(consoleInUse());
	emit settingsChanged();
	if(!another.empty())
		selectConsole(QString::fromStdString(another));
	else if(waits)
		setStatusMessage(tr("Settings saved. What changed in the connection is used once the install under way ends."));
	else
		setStatusMessage(tr("Settings saved."));
}

void AppController::setTheme(const QString &theme)
{
	const std::string themeName = theme.toStdString();
	if(!knownTheme(themeName))
		return;
	// A plain theme is just that: the custom colours step aside (kept for
	// the "custom" button) instead of being mixed with it.
	const bool hadCustom = !settings_.themeColors.empty();
	if(hadCustom)
	{
		settings_.lastCustomColors = settings_.themeColors;
		settings_.lastCustomTheme = settings_.theme;
		settings_.themeColors.clear();
	}
	if(settings_.theme == themeName && !hadCustom)
		return;
	useTheme(settings_, themeName);
	store_.save(settings_);
	emit backgroundChanged(); // the scene's last theme
	if(hadCustom)
		emit themeColorsChanged();
	emit settingsChanged();
}

void AppController::saveKeyBindings(const std::map<std::string, int> &bindings)
{
	// Into the profile in use too, if it carries the keyboard.
	recordKeyboardBindings(settings_, bindings);
	store_.save(settings_);
	emit settingsChanged();
}

void AppController::savePadBindings(const std::map<std::string, std::string> &bindings)
{
	recordPadBindings(settings_, bindings);
	store_.save(settings_);
	emit settingsChanged();
}

QVariantList AppController::controllerProfiles() const
{
	QVariantList list;
	for(const ControllerProfile &profile : settings_.controllerProfiles)
	{
		QVariantMap item;
		item[QStringLiteral("name")] = QString::fromStdString(profile.name);
		item[QStringLiteral("keyboard")] = profile.withKeyboard;
		list.append(item);
	}
	return list;
}

bool AppController::createControllerProfile(const QString &name, bool withKeyboard)
{
	if(!orbislink::createControllerProfile(settings_, name.toStdString(), withKeyboard))
		return false;
	store_.save(settings_);
	emit controllerProfilesChanged();
	return true;
}

bool AppController::renameControllerProfile(const QString &from, const QString &to)
{
	if(!orbislink::renameControllerProfile(settings_, from.toStdString(), to.toStdString()))
		return false;
	store_.save(settings_);
	emit controllerProfilesChanged();
	return true;
}

bool AppController::deleteControllerProfile(const QString &name)
{
	if(!orbislink::deleteControllerProfile(settings_, name.toStdString()))
		return false;
	store_.save(settings_);
	emit controllerProfilesChanged();
	return true;
}

bool AppController::useControllerProfile(const QString &name)
{
	if(!orbislink::useControllerProfile(settings_, name.toStdString()))
		return false;
	store_.save(settings_);
	emit controllerProfilesChanged();
	// The maps come back to both sessions through settingsChanged, as when
	// they are edited.
	emit settingsChanged();
	return true;
}

void AppController::restoreControllerDefaults()
{
	orbislink::restoreControllerDefaults(settings_);
	store_.save(settings_);
	emit settingsChanged();
}

void AppController::saveUpdateSettings(bool checkForUpdates, const QString &repository,
	const QString &channel)
{
	settings_.checkForUpdates = checkForUpdates;
	settings_.updateRepository = repository.trimmed().toStdString();
	settings_.updateChannel = channel == QStringLiteral("testing") ? "testing" : "stable";
	store_.save(settings_);
}

} // namespace orbislink
