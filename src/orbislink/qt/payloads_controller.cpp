// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/payloads_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/net/http_client.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/net/curl_global.h"
#include "orbislink/net/payload_sender.h"
#include "orbislink/payloads/payload_firmware.h"
#include "orbislink/pkg/pkg_inspector.h"
#include "orbislink/providers/console_provider.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/payload_picture.h"
#include "orbislink/qt/translate_message.h"
#include "orbislink/update/sha256.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QMetaObject>
#include <QPair>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <optional>
#include <utility>

namespace orbislink {

using namespace payloads;

namespace {
// What a PS5 has loaded already, over which nexHEN is not to go.
struct Loaded
{
	std::string name;     // the enabler that names itself; "" for none
	bool another = false; // something answers where only enablers do, and it is not known which
	uint16_t ftpPort = 0; // where an FTP server greets; 0: nowhere
	bool any() const { return another || !name.empty(); }
};
Loaded whatRuns(const std::string &host, uint16_t ftpPort)
{
	provider::ProviderTarget console;
	console.host = host;
	console.installerPort = 9090; // nexHEN's package server
	console.ps5 = true;
	console.probeTimeoutMs = 2000;
	Loaded loaded;
	provider::ProviderFacts facts;
	bool named = false; // by an enabler's greeting; else the first that greets, the set port's before the others'
	for(const PortAnswer &answer : askPorts(host, ftpPortCandidates(ftpPort, true), 1200))
	{
		// etaHEN's and OnionHEN's port, and any that is open and does not greet: one busy with somebody else greets late.
		loaded.another = loaded.another || (answer.open && (answer.port == 1337 || answer.greeting.empty()));
		const std::string name = ftpServerFromGreeting(answer.greeting).name;
		const bool names = !name.empty() && name != "ftpsrv";
		if(!answer.ftp() || named || (facts.ftpOk && !names))
			continue;
		named = names;
		facts.ftpOk = true;
		facts.ftpPort = loaded.ftpPort = answer.port;
		facts.ftpGreeting = answer.greeting;
	}
	// 9090 open and not nexHEN's: etaHEN's DPI v1. Not asked with a greeting that says whose it is.
	provider::consoleGreeted(host, facts.ftpGreeting);
	loaded.another = loaded.another || (!named && provider::takesPs5Port(host) && tcpProbe(host, console.installerPort, 1200));
	provider::findJailbreak(console, provider::makeConsoleProviders(console), facts);
	loaded.another = loaded.another || !facts.jailbreak.together.empty();
	if(facts.jailbreak.answered() && facts.jailbreak.by != provider::JailbreakBy::Port)
		loaded.name = facts.jailbreak.name;
	return loaded;
}

bool startsAsElf(const QString &path)
{
	QFile file(path);
	return !path.isEmpty() && file.open(QIODevice::ReadOnly) && file.read(4) == "\x7f" "ELF";
}

QString localPathOf(const QString &file)
{
	const QUrl url(file);
	return url.isLocalFile() ? url.toLocalFile() : file;
}

QString scratchDir()
{
	const QString dir = QDir(QDir::tempPath()).filePath(
		QStringLiteral("orbislink-payloads-%1").arg(QCoreApplication::applicationPid()));
	QDir().mkpath(dir);
	return dir;
}

QString scratchFile(const QString &name)
{
	return QDir(scratchDir()).filePath(QStringLiteral("%1-%2").arg(QDateTime::currentMSecsSinceEpoch()).arg(name));
}

// What the user said about a tool from its author's release: the version
// agreed to ("" for none yet), and whether newer ones may come unasked.
std::pair<std::string, bool> fetchConsent(const Settings &settings, const std::string &name)
{
	const auto agreed = settings.payloadFetchAgreed.find(name);
	const auto automatic = settings.payloadAutoUpdate.find(name);
	return { agreed == settings.payloadFetchAgreed.end() ? std::string() : agreed->second,
		automatic != settings.payloadAutoUpdate.end() && automatic->second };
}

std::string parentOf(const std::string &path)
{
	const size_t slash = path.rfind('/');
	return slash == std::string::npos || slash == 0 ? std::string("/") : path.substr(0, slash);
}

std::string nameOf(const std::string &path)
{
	const size_t slash = path.rfind('/');
	return slash == std::string::npos ? path : path.substr(slash + 1);
}

// The name a console file takes on this PC. The console names it: a "\\"
// or a ".." in it must not lead out of the folder it goes to.
QString localNameOf(const std::string &remote)
{
	QString name = QString::fromStdString(nameOf(remote));
	name = name.mid(name.lastIndexOf(QLatin1Char('\\')) + 1);
	// Not a name Windows takes either.
	for(QChar &c : name)
		if(c.unicode() < 0x20 || QStringLiteral(":*?\"<>|").contains(c))
			c = QLatin1Char('_');
	if(name.isEmpty() || name == QLatin1String(".") || name == QLatin1String(".."))
		name = QStringLiteral("download");
	return name;
}

// Local files through Qt: a Windows user folder with accents in its name
// is not a path the narrow C++ streams can open.
QByteArray readLocal(const QString &path)
{
	QFile file(path);
	return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

std::vector<uint8_t> bytesOf(const QByteArray &data)
{
	return std::vector<uint8_t>(reinterpret_cast<const uint8_t *>(data.constData()),
		reinterpret_cast<const uint8_t *>(data.constData()) + data.size());
}

// The payload itself changed, and what starts by itself did not follow.
QString listUnchanged(const FtpResult &listed)
{
	return PayloadsController::tr("Done, but the list of what starts by itself could not be changed: %1")
		.arg(translateMessage(listed.message));
}

// nexHEN names what it starts in lists only its toolbox writes: they keep the
// old name of a file that has another now.
QString nexHenListNote()
{
	return PayloadsController::tr("If nexHEN starts it by itself, choose it again in its toolbox: its list still has the "
								  "old name.");
}

// A small text file on the console; a missing one reads as empty.
FtpResult readRemoteText(FtpClient &ftp, const std::string &path, std::string *text)
{
	text->clear();
	const QString local = scratchFile(QStringLiteral("read.txt"));
	const FtpResult got = ftp.download(path, local.toStdString());
	if(got.ok)
	{
		const QByteArray bytes = readLocal(local);
		text->assign(bytes.constData(), static_cast<size_t>(bytes.size()));
	}
	QFile::remove(local);
	return got;
}

FtpResult writeRemoteText(FtpClient &ftp, const std::string &path, const std::string &text)
{
	const QString local = scratchFile(QStringLiteral("write.txt"));
	{
		QFile file(local);
		if(file.open(QIODevice::WriteOnly | QIODevice::Truncate))
			file.write(text.data(), static_cast<qint64>(text.size()));
	}
	ftp.makeDirectory(parentOf(path));
	const FtpResult sent = ftp.replaceFile(local.toStdString(), path);
	QFile::remove(local);
	return sent;
}

// Why `path` may not be changed from here: Payload Manager keeps its payloads
// in slots, with checksums, and one wrong line stops its whole list. The
// console is asked each time, as it may have moved to slots since the last
// reading. "" when it may be changed.
QString keptByManager(FtpClient &ftp, const std::string &path)
{
	for(const Folder &folder : folders(Kind::Ps5))
	{
		if(!folder.nested || !startsWith(path, parentOf(folder.path) + "/"))
			continue;
		std::vector<FtpEntry> entries;
		const FtpResult listed = ftp.list(folder.path, &entries);
		// `final`: no such folder, so no slots.
		if(!listed.ok && !listed.final)
			return translateMessage(listed.message);
		if(std::any_of(entries.begin(), entries.end(), [](const FtpEntry &entry) { return holdsSlots(entry.name); }))
			return PayloadsController::tr("Payload Manager keeps its payloads and its list itself: change them on its page.");
	}
	return QString();
}

QString autoStartName(AutoStart style)
{
	switch(style)
	{
		case AutoStart::Marker: return QStringLiteral("marker");
		case AutoStart::List: return QStringLiteral("list");
		case AutoStart::Ini: return QStringLiteral("ini");
		case AutoStart::None: break;
	}
	return QStringLiteral("none");
}

bool keepLocal(const QString &path, const QByteArray &data)
{
	QDir().mkpath(QFileInfo(path).path());
	QSaveFile file(path);
	return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

QByteArray bytesFrom(const std::string &text)
{
	return QByteArray(text.data(), static_cast<int>(text.size()));
}

std::string textFrom(const QByteArray &bytes)
{
	return std::string(bytes.constData(), static_cast<size_t>(bytes.size()));
}

// A tool from its author's release, in the list; never beside an entry of the same name.
void addTool(std::vector<CatalogPayload> *list, const CatalogPayload &tool)
{
	list->erase(std::remove_if(list->begin(), list->end(),
		[&tool](const CatalogPayload &payload) { return toLower(payload.name) == toLower(tool.name); }), list->end());
	list->push_back(tool);
}

// A folder name made of a payload's name.
std::string folderNameOf(const std::string &name)
{
	std::string out = name;
	for(char &c : out)
		if(c == '/' || c == '\\' || c == ':')
			c = '_';
	if(out == "." || out == "..")
		return "payload";
	return holdsSlots(out) ? out + "_" : out; // that name would say it keeps slots
}

QString uniqueLocal(const QString &dir, const QString &name)
{
	const QString wanted = QDir(dir).filePath(name);
	if(!QFileInfo::exists(wanted))
		return wanted;
	const QFileInfo info(wanted);
	const QString suffix = info.suffix().isEmpty() ? QString() : QStringLiteral(".") + info.suffix();
	for(int n = 2; n < 1000; ++n)
	{
		const QString candidate = QDir(dir).filePath(
			QStringLiteral("%1 (%2)%3").arg(info.completeBaseName()).arg(n).arg(suffix));
		if(!QFileInfo::exists(candidate))
			return candidate;
	}
	return wanted;
}

} // namespace

PayloadsController::PayloadsController(AppController *app, QObject *parent) : QObject(parent), app_(app)
{
	connect(app_, &AppController::settingsChanged, this, &PayloadsController::consolesChanged);
	connect(app_, &AppController::statusChanged, this, &PayloadsController::consolesChanged);
	connect(app_, &AppController::ftpReachableChanged, this, &PayloadsController::consolesChanged);
	connect(app_, &AppController::consoleFirmwareChanged, this, &PayloadsController::consolesChanged);
	connect(this, &PayloadsController::consolesChanged, this, &PayloadsController::followTarget);
	listedFor_ = target();
	listedKind_ = kind();
	listedRunning_ = enabler();
	// What is installed, and which is older, follows each reading.
	connect(this, &PayloadsController::foldersChanged, this, &PayloadsController::publishCatalog);
	connect(app_, &AppController::nexHenIsOff, this, &PayloadsController::offerNexHen);
	// Back by itself, another enabler there, or its console gone from the list: there is nothing left to ask.
	connect(this, &PayloadsController::consolesChanged, this, [this]() {
		const std::string asked = nexHenQuestion_.value(QStringLiteral("address")).toString().toStdString();
		if(asked.empty() || (app_->installerSilent(asked) && app_->goesByNexHen(asked)))
			return;
		nextNexHen();
		if(!app_->installerSilent(asked))
			return;
		if(asked == app_->settings().consoleAddress) // the other enabler has its own way to an installer
			app_->sayInstallerHelp();
		else
			app_->helpNotSaid(asked);
	});
}

PayloadsController::~PayloadsController()
{
	cancel_->store(true);
	if(worker_.joinable())
		worker_.join();
	if(catalogThread_.joinable())
		catalogThread_.join();
	if(nexHenThread_.joinable())
		nexHenThread_.join();
	QDir(scratchDir()).removeRecursively();
}

QVariantList PayloadsController::consoles() const
{
	QVariantList items;
	const Settings &settings = app_->settings();
	const QString shown = target();
	for(const ConsoleEntry &console : settings.consoles)
	{
		const QString address = QString::fromStdString(console.address);
		QVariantMap item;
		item[QStringLiteral("address")] = address;
		item[QStringLiteral("name")] = QString::fromStdString(console.name.empty() ? console.address : console.name);
		item[QStringLiteral("type")] = QString::fromStdString(console.type);
		item[QStringLiteral("active")] = console.address == settings.consoleAddress;
		item[QStringLiteral("ftp")] = app_->ftpAnswers(console.address);
		item[QStringLiteral("target")] = address == shown;
		items << item;
	}
	return items;
}

QString PayloadsController::target() const
{
	const Settings &settings = app_->settings();
	if(!target_.isEmpty())
		for(const ConsoleEntry &console : settings.consoles)
			if(QString::fromStdString(console.address) == target_)
				return target_;
	return QString::fromStdString(settings.consoleAddress);
}

QString PayloadsController::targetName() const
{
	const QString address = target();
	for(const ConsoleEntry &console : app_->settings().consoles)
		if(QString::fromStdString(console.address) == address && !console.name.empty())
			return QString::fromStdString(console.name);
	return address;
}

Kind PayloadsController::consoleKind() const
{
	return kind() == QLatin1String("ps5") ? Kind::Ps5 : Kind::Ps4;
}

QString PayloadsController::kindOf(const QString &address) const
{
	for(const ConsoleEntry &console : app_->settings().consoles)
		if(QString::fromStdString(console.address) == address && !console.type.empty())
			return QString::fromStdString(console.type);
	// Never answered Remote Play: the jailbreak it runs says which it is.
	const QString told = app_->kindFromJailbreak(address);
	return told.isEmpty() && !app_->jailbreaks().contains(address) ? QStringLiteral("ps4") : told;
}

int PayloadsController::ps5Firmware() const { return ps5FirmwareOf(app_->settings(), target().toStdString()); }

QString PayloadsController::enabler() const
{
	const QString name = app_->jailbreaks().value(target()).toString();
	return name == QLatin1String("HEN") ? QString() : name; // one is there, not known which
}

QVariantList PayloadsController::folders() const
{
	const QString running = enabler();
	QVariantList shown;
	int own = 0;
	for(const QVariant &f : folders_)
	{
		QVariantMap folder = f.toMap();
		const QString whose = folder.value(QStringLiteral("enabler")).toString();
		if(!shownFor(whose.toStdString(), running.toStdString(), folder.value(QStringLiteral("exists")).toBool(),
			   !folder.value(QStringLiteral("files")).toList().isEmpty()))
			continue;
		folder[QStringLiteral("leftover")] = !whose.isEmpty() && !running.isEmpty() && whose != running;
		if(!whose.isEmpty() && whose == running)
			shown.insert(own++, folder);
		else
			shown << folder;
	}
	return shown;
}

QVariantList PayloadsController::configs() const
{
	const std::string running = enabler().toStdString();
	QVariantList shown;
	for(const QVariant &c : configs_)
	{
		const QVariantMap config = c.toMap();
		const bool exists = config.value(QStringLiteral("exists")).toBool();
		if(shownFor(config.value(QStringLiteral("enabler")).toString().toStdString(), running, exists, exists))
			shown << config;
	}
	return shown;
}

bool PayloadsController::online() const { return app_->ftpAnswers(target().toStdString()); }

FtpClient::Config PayloadsController::ftpConfig() const
{
	return app_->ftpClientConfigFor(target().toStdString());
}

void PayloadsController::setTarget(const QString &address)
{
	const QString chosen = address.trimmed();
	const QString active = QString::fromStdString(app_->settings().consoleAddress);
	const QString next = chosen == active ? QString() : chosen;
	if(next == target_)
		return;
	target_ = next;
	emit consolesChanged();
	refresh();
}

// The list is never another console's: emptied as soon as the console it is
// of changes, here or in the app. The page reads the new one.
void PayloadsController::followTarget()
{
	const QString running = enabler();
	if(target() == listedFor_ && kind() == listedKind_)
	{
		// The enabler was found, or another runs: other folders to show.
		if(running != listedRunning_)
		{
			listedRunning_ = running;
			emit foldersChanged();
		}
		return;
	}
	listedFor_ = target();
	listedKind_ = kind();
	listedRunning_ = running;
	folders_.clear();
	configs_.clear();
	scanned_ = false;
	loaderAdvice_.clear();
	emit outputChanged();
	emit foldersChanged();
}

int PayloadsController::portFor(const QString &fileName) const
{
	return loaderPort(consoleKind(), fileName.toStdString());
}

const Folder *PayloadsController::folderOf(const std::string &path, std::vector<Folder> &all) const
{
	const std::string parent = parentOf(path);
	for(const Folder &folder : all)
		if(folder.path == parent || (folder.nested && parentOf(parent) == folder.path))
			return &folder;
	return nullptr;
}

void PayloadsController::run(const QString &what, Job job, bool rescan, const std::string &changes)
{
	if(busy_)
		return;
	if(worker_.joinable())
		worker_.join();
	busy_ = true;
	status_ = what;
	emit busyChanged();

	const FtpClient::Config config = ftpConfig();
	const Kind kind = consoleKind();
	const QString shown = target();
	const QString shownKind = this->kind();
	worker_ = std::thread([this, config, kind, shown, shownKind, job, rescan, changes]() {
		FtpClient ftp(config);
		QString message = changes.empty() ? QString() : keptByManager(ftp, changes);
		bool error = !message.isEmpty();
		if(!error && job)
			message = job(ftp, &error);

		// What each folder holds now, read here and handed over whole.
		QVariantList folders;
		QVariantList configs;
		FtpResult cut = FtpResult::success();
		if(rescan)
		{
			// The first thing the console did not answer: a folder not read is not a folder that is not there.
			const auto read = [&ftp, &cut](const std::string &path, const auto &ask) {
				if(!cut.ok)
					return false;
				const FtpResult result = ask();
				if(!result.ok && !result.refused && !ftp.isMissing(path))
					cut = result;
				return result.ok;
			};
			const auto list = [&](const std::string &path, std::vector<FtpEntry> *entries) {
				return read(path, [&] { return ftp.list(path, entries); });
			};
			const auto readText = [&](const std::string &path, std::string *text) {
				return read(path, [&] { return readRemoteText(ftp, path, text); });
			};
			std::string kept; // Payload Manager's own folder, when it keeps slots
			for(const Folder &folder : payloads::folders(kind))
			{
				std::vector<FtpEntry> entries;
				const bool exists = list(folder.path, &entries);
				// A folder per payload (PLDMGR): what is in each, with its
				// ".json" left out but read: the name and version it says.
				QHash<QString, QPair<QString, QString>> details;
				const bool inSlots = folder.nested && std::any_of(entries.begin(), entries.end(),
					[](const FtpEntry &entry) { return holdsSlots(entry.name); });
				if(inSlots)
				{
					kept = parentOf(folder.path) + "/";
					std::vector<FtpEntry> inside;
					for(const FtpEntry &group : entries)
					{
						std::vector<FtpEntry> found;
						if(!holdsSlots(group.name) || !list(group.path, &found))
							continue;
						for(const FtpEntry &entry : found)
						{
							std::vector<FtpEntry> files;
							// ".txn-…": one it is still writing.
							if(!entry.isDirectory || entry.name[0] == '.' || !list(entry.path, &files))
								continue;
							std::vector<std::string> names;
							for(const FtpEntry &file : files)
								if(!file.isDirectory)
									names.push_back(file.name);
							std::string meta;
							if(std::find(names.begin(), names.end(), "meta.json") != names.end())
								readText(entry.path + "/meta.json", &meta);
							const Slot slot = readSlot(names, meta);
							for(const FtpEntry &file : files)
								if(!file.isDirectory && file.name == slot.file)
								{
									inside.push_back(file);
									details.insert(QString::fromStdString(file.path),
										{ QString::fromStdString(slot.name), QString::fromStdString(slot.version) });
								}
						}
					}
					entries = inside;
				}
				else if(exists && folder.nested)
				{
					std::vector<FtpEntry> inside;
					for(const FtpEntry &entry : entries)
					{
						if(!entry.isDirectory || entry.name == "." || entry.name == "..")
							continue;
						std::vector<FtpEntry> files;
						if(!list(entry.path, &files))
							continue;
						QSet<QString> sidecars;
						for(const FtpEntry &file : files)
							if(!file.isDirectory && endsWith(file.name, ".json"))
								sidecars.insert(QString::fromStdString(file.name));
						for(const FtpEntry &file : files)
						{
							if(file.isDirectory || endsWith(file.name, ".json"))
								continue;
							inside.push_back(file);
							if(!sidecars.contains(QString::fromStdString(file.name + ".json")))
								continue;
							std::string json;
							std::string name;
							std::string version;
							if(readText(file.path + ".json", &json))
								readDetails(json, &name, &version);
							details.insert(QString::fromStdString(file.path),
								{ QString::fromStdString(name), QString::fromStdString(version) });
						}
					}
					entries = inside;
				}
				std::string starts;
				if(exists && !folder.configPath.empty())
					readText(folder.configPath, &starts);
				QSet<QString> markers;
				for(const FtpEntry &entry : entries)
					if(!entry.isDirectory && endsWith(entry.name, ".auto_start"))
						markers.insert(QString::fromStdString(entry.name));

				QVariantList files;
				for(const FtpEntry &entry : entries)
				{
					if(entry.isDirectory || entry.name == "." || entry.name == ".."
						|| endsWith(entry.name, ".auto_start") || entry.path == folder.configPath)
						continue;
					bool autoStart = false;
					switch(folder.autoStart)
					{
						case AutoStart::Marker:
							autoStart = markers.contains(QString::fromStdString(entry.name + ".auto_start"));
							break;
						case AutoStart::List:
							autoStart = inSlots
								? slotListed(starts, parentOf(entry.path).substr(folder.path.size() + 1), entry.path)
								: autoloadListed(starts, entry.name);
							break;
						case AutoStart::Ini: autoStart = pluginEnabled(starts, entry.path); break;
						case AutoStart::None: break;
					}
					QVariantMap file;
					file[QStringLiteral("name")] = QString::fromStdString(entry.name);
					file[QStringLiteral("path")] = QString::fromStdString(entry.path);
					file[QStringLiteral("size")] = static_cast<double>(entry.size);
					file[QStringLiteral("autoStart")] = autoStart;
					file[QStringLiteral("sendable")] = sendable(kind, entry.name);
					file[QStringLiteral("critical")] = !folder.criticalFile.empty() && entry.name == folder.criticalFile;
					file[QStringLiteral("port")] = loaderPort(kind, entry.name);
					const auto said = details.constFind(QString::fromStdString(entry.path));
					file[QStringLiteral("detailsName")] = said == details.constEnd() ? QString() : said->first;
					file[QStringLiteral("version")] = said == details.constEnd() ? QString() : said->second;
					files << file;
				}
				std::sort(files.begin(), files.end(), [](const QVariant &a, const QVariant &b) {
					return a.toMap().value(QStringLiteral("name")).toString().compare(
							   b.toMap().value(QStringLiteral("name")).toString(), Qt::CaseInsensitive) < 0;
				});
				QVariantMap item;
				item[QStringLiteral("id")] = QString::fromStdString(folder.id);
				item[QStringLiteral("path")] = QString::fromStdString(folder.path);
				item[QStringLiteral("exists")] = exists;
				item[QStringLiteral("autoStart")] = autoStartName(folder.autoStart);
				item[QStringLiteral("configPath")] = QString::fromStdString(folder.configPath);
				item[QStringLiteral("files")] = files;
				QStringList extensions;
				for(const std::string &extension : folder.extensions)
					extensions << QString::fromStdString(extension);
				item[QStringLiteral("extensions")] = extensions;
				item[QStringLiteral("enabler")] = QString::fromStdString(folder.enabler);
				item[QStringLiteral("readOnly")] = inSlots;
				folders << item;
			}
			for(const ConfigFile &file : configFiles(kind))
			{
				if(!kept.empty() && startsWith(file.path, kept))
					continue;
				int64_t size = -1;
				QVariantMap item;
				item[QStringLiteral("path")] = QString::fromStdString(file.path);
				item[QStringLiteral("name")] = QString::fromStdString(nameOf(file.path));
				item[QStringLiteral("enabler")] = QString::fromStdString(file.enabler);
				item[QStringLiteral("exists")] = read(file.path, [&] { return ftp.remoteSize(file.path, &size); });
				configs << item;
			}
			if(!cut.ok)
			{
				// After a job that went well too: the list shown is the one before it.
				if(job && message.isEmpty())
					message = tr("Done.");
				message += (message.isEmpty() ? QString() : QStringLiteral(" "))
					+ tr("The payloads' folders could not be read: %1").arg(translateMessage(cut.message));
				error = true;
			}
		}

		QMetaObject::invokeMethod(this, [this, message, error, rescan, whole = cut.ok, folders, configs, shown, shownKind]() {
			busy_ = false;
			status_.clear();
			// Another console was picked meanwhile, or this one turned out to be a PS5: this reading is not its.
			if(rescan && shown == target() && shownKind == this->kind())
			{
				if(whole)
				{
					folders_ = folders;
					configs_ = configs;
				}
				scanned_ = true; // else the page would ask again and again
				describeFiles();
				emit foldersChanged();
			}
			emit busyChanged();
			if(!message.isEmpty())
				emit finished(message, error);
		}, Qt::QueuedConnection);
	});
}

void PayloadsController::refresh()
{
	if(target().isEmpty() || !online() || kind().isEmpty())
		return;
	run(tr("Reading the console's payloads…"), nullptr, true);
}

void PayloadsController::upload(const QString &folderId, const QStringList &files)
{
	std::vector<Folder> all = payloads::folders(consoleKind());
	const auto found = std::find_if(all.begin(), all.end(),
		[&folderId](const Folder &f) { return f.id == folderId.toStdString(); });
	if(found == all.end() || files.isEmpty())
		return;
	const std::string folder = found->path;
	const bool nested = found->nested;
	QStringList locals;
	for(const QString &file : files)
		locals << localPathOf(file);
	run(tr("Sending to the console…"), [folder, nested, locals](FtpClient &ftp, bool *error) {
		ftp.makeDirectory(parentOf(folder));
		ftp.makeDirectory(folder);
		int sent = 0;
		QString problem;
		for(const QString &local : locals)
		{
			// PLDMGR keeps each payload in a folder of its own name.
			std::string into = folder;
			if(nested)
			{
				into = folder + "/" + folderNameOf(QFileInfo(local).completeBaseName().toStdString());
				ftp.makeDirectory(into);
			}
			const std::string remote = into + "/" + QFileInfo(local).fileName().toStdString();
			const FtpResult result = ftp.replaceFile(local.toStdString(), remote);
			if(result.ok)
				++sent;
			else
				problem = translateMessage(result.message);
		}
		*error = !problem.isEmpty();
		return problem.isEmpty()
			? tr("%n file(s) sent to %1.", "", sent).arg(QString::fromStdString(folder))
			: tr("Not everything went: %1").arg(problem);
	}, true, folder);
}

void PayloadsController::remove(const QString &path)
{
	std::vector<Folder> all = payloads::folders(consoleKind());
	const Folder *folder = folderOf(path.toStdString(), all);
	if(!folder)
		return; // not in a folder of this kind of console
	const Folder copy = *folder;
	const std::string remote = path.toStdString();
	run(tr("Deleting…"), [copy, remote](FtpClient &ftp, bool *error) {
		const FtpResult removed = ftp.removeFile(remote);
		if(!removed.ok)
		{
			*error = true;
			return tr("Could not delete %1: %2").arg(QString::fromStdString(nameOf(remote)),
				translateMessage(removed.message));
		}
		// Nothing is left pointing at it.
		if(copy.autoStart == AutoStart::Marker)
			ftp.removeFile(remote + ".auto_start");
		if(copy.nested)
		{
			// Its PLDMGR details, and its folder once empty.
			ftp.removeFile(remote + ".json");
			ftp.removeDirectory(parentOf(remote));
		}
		if(copy.autoStart == AutoStart::List || copy.autoStart == AutoStart::Ini)
			if(const FtpResult listed = ftp.editText(copy.configPath, [&](const std::string &text) {
				return copy.autoStart == AutoStart::List ? autoloadSet(text, nameOf(remote), false)
														 : pluginRemove(text, remote);
			}); !listed.ok)
			{
				*error = true;
				return listUnchanged(listed);
			}
		return tr("%1 deleted.").arg(QString::fromStdString(nameOf(remote)));
	}, true, remote);
}

void PayloadsController::rename(const QString &path, const QString &newName)
{
	const QString name = newName.trimmed();
	if(name.isEmpty() || name.contains(QLatin1Char('/')) || name == QFileInfo(path).fileName())
		return;
	std::vector<Folder> all = payloads::folders(consoleKind());
	const Folder *folder = folderOf(path.toStdString(), all);
	if(!folder)
		return; // not in a folder of this kind of console
	const Folder copy = *folder;
	const std::string from = path.toStdString();
	const std::string to = parentOf(from) + "/" + name.toStdString();
	run(tr("Renaming…"), [copy, from, to](FtpClient &ftp, bool *error) {
		const FtpResult moved = ftp.rename(from, to);
		if(!moved.ok)
		{
			*error = true;
			return tr("Could not rename %1: %2").arg(QString::fromStdString(nameOf(from)),
				translateMessage(moved.message));
		}
		if(copy.autoStart == AutoStart::Marker)
			ftp.rename(from + ".auto_start", to + ".auto_start");
		if(copy.nested)
			ftp.rename(from + ".json", to + ".json");
		if(copy.autoStart == AutoStart::List || copy.autoStart == AutoStart::Ini)
			if(const FtpResult listed = ftp.editText(copy.configPath, [&](const std::string &text) {
				return copy.autoStart == AutoStart::List ? autoloadRename(text, nameOf(from), nameOf(to))
														 : pluginRename(text, from, to);
			}); !listed.ok)
			{
				*error = true;
				return listUnchanged(listed);
			}
		return copy.enabler == "nexHEN" ? tr("%1 is now %2.").arg(QString::fromStdString(nameOf(from)),
											 QString::fromStdString(nameOf(to))) + QLatin1Char(' ') + nexHenListNote()
										: QString();
	}, true, from);
}

void PayloadsController::setAutoStart(const QString &path, bool on, bool anyway)
{
	std::vector<Folder> all = payloads::folders(consoleKind());
	const Folder *folder = folderOf(path.toStdString(), all);
	if(!folder || folder->autoStart == AutoStart::None)
		return;
	const Folder copy = *folder;
	const std::string remote = path.toStdString();
	const Loader loader = loaderAt(0);
	const bool look = on && !anyway && loader.ps5 && loader.firmware != 0 && isKstuff(nameOf(remote));
	const QString name = QString::fromStdString(nameOf(remote));
	const QString beside = on && !anyway ? kstuffBeside(name, startingIn(QString::fromStdString(copy.id), { path })) : QString();
	run(on ? tr("Turning auto-start on…") : tr("Turning auto-start off…"),
		[this, path, copy, remote, on, look, loader, name, beside](FtpClient &ftp, bool *error) {
			FtpResult result = FtpResult::success();
			QString note = beside;
			if(look)
			{
				std::vector<uint8_t> file;
				result = ftp.read(remote, 0, size_t(64) << 20, &file);
				if(const QString wrong = result.ok ? kstuffNote(name, file, loader) : QString(); !wrong.isEmpty())
					note = beside.isEmpty() ? wrong : wrong + QStringLiteral("\n\n") + beside;
			}
			if(result.ok && !note.isEmpty())
			{
				// Once this has ended: an answer given before would not be taken.
				QMetaObject::invokeMethod(this, [this, name, path, note]() {
					connect(this, &PayloadsController::busyChanged, this,
						[this, name, path, note]() { emit autoStartAsked(name, path, note); }, Qt::SingleShotConnection);
				}, Qt::QueuedConnection);
				return QString();
			}
			if(!result.ok)
			{
				*error = true;
				return tr("Could not change it: %1").arg(translateMessage(result.message));
			}
			if(copy.autoStart == AutoStart::Marker)
				result = on ? writeRemoteText(ftp, remote + ".auto_start", std::string())
							: ftp.removeFile(remote + ".auto_start");
			else
			{
				ftp.makeDirectory(parentOf(copy.configPath));
				result = ftp.editText(copy.configPath, [&](const std::string &text) {
					return copy.autoStart == AutoStart::List ? autoloadSet(text, nameOf(remote), on)
															 : pluginSet(text, remote, on);
				});
			}
			if(result.ok)
				return QString();
			*error = true;
			return tr("Could not change it: %1").arg(translateMessage(result.message));
		}, true, remote);
}

void PayloadsController::download(const QString &path)
{
	const QString dir = app_->defaultDownloadDirectory();
	const std::string remote = path.toStdString();
	run(tr("Downloading…"), [this, dir, remote](FtpClient &ftp, bool *error) {
		QDir().mkpath(dir);
		const QString local = uniqueLocal(dir, localNameOf(remote));
		const FtpResult got = ftp.download(remote, local.toStdString());
		if(!got.ok)
		{
			*error = true;
			return tr("Could not download %1: %2").arg(QString::fromStdString(nameOf(remote)),
				translateMessage(got.message));
		}
		QMetaObject::invokeMethod(this, [this, local]() { app_->openLocalFolder(local); },
			Qt::QueuedConnection);
		return tr("Saved to %1").arg(local);
	}, false);
}

void PayloadsController::loadText(const QString &path)
{
	const std::string remote = path.toStdString();
	const QString from = target();
	run(tr("Reading %1…").arg(QFileInfo(path).fileName()), [this, path, remote, from](FtpClient &ftp, bool *error) {
		std::string text;
		const FtpResult read = ftp.readText(remote, &text);
		if(!read.ok)
		{
			*error = true;
			return tr("Could not read %1: %2").arg(QFileInfo(path).fileName(), translateMessage(read.message));
		}
		// A missing file opens empty: saving makes it.
		const QString content = QString::fromUtf8(text.data(), static_cast<int>(text.size()));
		QMetaObject::invokeMethod(this, [this, path, content, from]() {
			// Saved, it would go on the console in use now.
			if(from == target())
				emit textLoaded(path, content, QString());
			else
				emit finished(tr("%1 was not opened: another console was chosen meanwhile.").arg(QFileInfo(path).fileName()), true);
		}, Qt::QueuedConnection);
		return QString();
	}, false);
}

void PayloadsController::saveText(const QString &path, const QString &text)
{
	const std::string remote = path.toStdString();
	const QByteArray bytes = text.toUtf8();
	const std::string content(bytes.constData(), static_cast<size_t>(bytes.size()));
	run(tr("Saving %1…").arg(QFileInfo(path).fileName()), [path, remote, content](FtpClient &ftp, bool *error) {
		const FtpResult sent = writeRemoteText(ftp, remote, content);
		if(sent.ok)
			return tr("%1 saved on the console.").arg(QFileInfo(path).fileName());
		*error = true;
		return tr("Could not save %1: %2").arg(QFileInfo(path).fileName(), translateMessage(sent.message));
	}, true, remote);
}

void PayloadsController::appendOutput(const QStringList &lines)
{
	loaderAdvice_.clear();
	output_ << lines;
	// The last few hundred lines are plenty to see what a payload said.
	while(output_.size() > 400)
		output_.removeFirst();
	emit outputChanged();
}

void PayloadsController::clearOutput()
{
	output_.clear();
	loaderAdvice_.clear();
	emit outputChanged();
}

PayloadsController::Loader PayloadsController::loaderAt(int port) const
{
	return { port, consoleKind() == Kind::Ps5, kind() == QLatin1String("ps4"), static_cast<uint16_t>(ps5Firmware()), false };
}

QString PayloadsController::kstuffNote(const QString &name, const std::vector<uint8_t> &file, const Loader &loader)
{
	if(!loader.ps5 || !wrongKstuff(name.toStdString(), file, loader.firmware))
		return QString();
	const QString firmware = QString::fromStdString(firmwareText(loader.firmware));
	return loader.firmware >= 0x1400
		? tr("By what is in it, this kstuff is for firmware 13.60 and below, and this PS5 has %1. On 14.00 to 14.42 "
			 "use one made for 14.x (with kstuff-ng 1.06, the file kstuff-14xx.elf). The wrong one may crash the "
			 "console.").arg(firmware)
		: tr("This is kstuff-14xx.elf, the file of kstuff-ng 1.06 for firmware 14.00 to 14.42, and this PS5 has %1: "
			 "on 13.60 and below use its other file, kstuff.elf. The wrong one may crash the console.").arg(firmware);
}

QString PayloadsController::deliver(const std::vector<uint8_t> &payload, const QString &name, const Loader &loader,
	const FtpClient &console, const std::atomic<bool> *cancel, bool *error)
{
	const int port = loader.port;
	const uint16_t knows = loader.ps5 ? newestFirmware(payload) : 0;
	const QString firmware = QString::fromStdString(firmwareText(loader.firmware));
	QStringList asks;
	if(const QString note = activatorNote(name); !loader.ps4 && !note.isEmpty())
		asks << note;
	if(knows != 0 && loader.firmware > knows)
		asks << tr("This file knows firmware up to %1 and this PS5 has %2: it will probably not start.")
					.arg(QString::fromStdString(firmwareText(knows)), firmware);
	if(const QString note = kstuffNote(name, payload, loader); !note.isEmpty())
		asks << note;
	if(loader.anyway) // said yes to these
		asks.clear();
	// Looked at again after that yes: one may have started while the question was there. Who answers comes first: a PS4 that
	// has this address by now takes what it is asked on 9090 for a payload.
	const bool looks = loader.ps5 && !loader.over && isNexHen(name.toStdString());
	if(std::string why; looks && console.config().mayChange && !console.config().mayChange(&why))
	{
		*error = true;
		return tr("%1 did not go: %2 (port %3)").arg(name, translateMessage(why)).arg(port);
	}
	const Loaded runs = looks ? whatRuns(console.config().host, console.config().port) : Loaded();
	if(runs.any())
		asks << (runs.name.empty()
			? tr("Something that may be another enabler answers on this console. nexHEN over one may lock it up: restart the console first.")
			: tr("%1 already runs on this console. nexHEN over it may lock it up: restart the console first.")
				  .arg(QString::fromStdString(runs.name)));
	if(!asks.isEmpty())
	{
		const QString question = asks.join(QStringLiteral("\n\n"));
		QMetaObject::invokeMethod(this, [this, question, unsent = Unsent { payload, name, port,
															 QString::fromStdString(console.config().host), runs.any() }]() {
			unsent_ = unsent;
			sending_ = {};
			appendOutput({ question });
			emit firmwareAsked(unsent.name, question);
		}, Qt::QueuedConnection);
		return QString();
	}
	// A port of its own, closed until now, tells whether it started.
	const uint16_t own = loader.ps5 ? ownPort(name.toStdString()) : 0;
	const bool wasClosed = own != 0 && !tcpProbe(console.config().host, own, 1500);
	PayloadSender::Options options;
	options.mayChange = console.config().mayChange;
	// Long enough for a payload to say it started; the loader goes on
	// running it after the connection closes.
	options.listenMs = 5000;
	options.cancel = cancel;
	options.onLine = [this](const std::string &line) {
		const QString text = QString::fromStdString(line);
		QMetaObject::invokeMethod(this, [this, text]() { appendOutput({ text }); }, Qt::QueuedConnection);
		return true;
	};
	const PayloadSender::Result sent = PayloadSender::send(console.config().host, static_cast<uint16_t>(port), payload, options);
	if(!sent.sent)
	{
		*error = true;
		// The jailbreak may be there all the same, with an ELF loader that
		// listens only inside the console: Payload Manager's page says so.
		if(port == 9021 && sent.error == "The console's payload loader did not answer.")
		{
			const std::string host = console.config().host;
			HttpClient::RequestOptions ask;
			ask.maxBytes = 64u << 10;
			ask.cancel = cancel;
			const HttpResponse info = HttpClient(3000).get("http://" + host + ":8084/api/v1/info", ask);
			const bool manager = info.transportOk && info.status == 200 && isManagerInfo(info.body);
			QMetaObject::invokeMethod(this, [this, host, manager]() {
				if(host != target().toStdString())
					return;
				loaderAdvice_ = enabler() == QLatin1String("nexHEN") ? QStringLiteral("nexhen")
					: manager ? QStringLiteral("manager") : QString();
				emit outputChanged();
			}, Qt::QueuedConnection);
		}
		return tr("%1 did not go: %2 (port %3)").arg(name, translateMessage(sent.error)).arg(port);
	}
	logInfo("Payloads: " + name.toStdString() + " sent to port " + std::to_string(port) + ".");
	if(loader.ps5 && isPs5Enabler(name.toStdString()))
		QMetaObject::invokeMethod(this, [this, name, address = QString::fromStdString(console.config().host)]() {
			enablerSent_[address] = { name, QDeadlineTimer(30000) };
		}, Qt::QueuedConnection);
	if(!loader.ps5)
		return tr("%1 sent to the console.").arg(name);
	// Payload Manager can take several seconds to open its port.
	QElapsedTimer waiting;
	waiting.start();
	while(wasClosed && !cancel->load() && !waiting.hasExpired(10000))
	{
		if(tcpProbe(console.config().host, own, 1000))
			return tr("%1 started on the console (port %2).").arg(name).arg(own);
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
	}
	if(!wasClosed || cancel->load())
		return tr("%1 was sent. This app cannot see whether it started.").arg(name);
	*error = true;
	logWarning("Payloads: " + name.toStdString() + " may not have started: port " + std::to_string(own) + " stays closed.");
	const QString closed = tr("%1 was sent, but it seems not to have started: nothing answers on its port, %2.").arg(name).arg(own);
	if(knows != 0 && loader.firmware != 0 && loader.firmware <= knows)
		return closed; // not for its firmware
	return closed + QLatin1Char(' ')
		+ (firmware.isEmpty() ? tr("This version may not know this PS5's firmware: look for a newer one.")
							  : tr("This version may not know this PS5's firmware (%1): look for a newer one.").arg(firmware));
}

bool PayloadsController::takesOne(const QString &file, const QString &address)
{
	const std::pair asked { file, address };
	if(sending_.first.isEmpty())
	{
		sending_ = asked;
		return true;
	}
	if(sending_ != asked) // else the button pressed twice
		emit finished(tr("Another action is still running on the console: try again once it is done."), true);
	return false;
}

bool PayloadsController::hold(bool take)
{
	static const QString nova = QStringLiteral("NOVA");
	if(take && !sending_.first.isEmpty())
		return false;
	if(take || sending_.first == nova)
		sending_ = { take ? nova : QString(), QString() };
	return true;
}

void PayloadsController::sendWhenFree(const QString &file, const QString &address, std::function<void()> send)
{
	if(busy_)
	{
		connect(this, &PayloadsController::busyChanged, this,
			[this, file, address, send]() { sendWhenFree(file, address, send); }, Qt::SingleShotConnection);
		return;
	}
	sending_ = {};
	if(address != target())
	{
		emit finished(tr("%1 was not sent: another console was chosen meanwhile.").arg(QFileInfo(file).fileName()), true);
		return;
	}
	send();
	sending_ = { file, address };
	connect(this, &PayloadsController::busyChanged, this, [this]() { sending_ = {}; }, Qt::SingleShotConnection);
}

void PayloadsController::sendAnyway()
{
	if(unsent_.payload.empty() || !takesOne(unsent_.name, unsent_.address))
		return;
	const Unsent unsent = std::exchange(unsent_, {});
	// The page may have begun to read the folders while the question was open.
	sendWhenFree(unsent.name, unsent.address, [this, unsent]() {
		Loader loader = loaderAt(unsent.port);
		loader.anyway = true;
		loader.over = unsent.over;
		appendOutput({ tr("→ %1 to %2:%3").arg(unsent.name, unsent.address).arg(unsent.port) });
		run(tr("Sending %1…").arg(unsent.name), [this, unsent, loader, cancel = cancel_](FtpClient &ftp, bool *error) {
			return deliver(unsent.payload, unsent.name, loader, ftp, cancel.get(), error);
		}, false);
	});
}

void PayloadsController::sendToTheOneInUse(const QString &path, bool onConsole)
{
	const QString inUse = QString::fromStdString(app_->settings().consoleAddress);
	if(!sending_.first.isEmpty())
	{
		takesOne(path, inUse); // refused, and the page stays where it is
		return;
	}
	setTarget(inUse);
	emit finished(tr("Sending %1…").arg(QFileInfo(path).fileName()), false); // the other page shows nothing else of it
	if(onConsole)
		sendFromConsole(path, 0);
	else
		sendFromPc(path, 0);
}

void PayloadsController::sendFromConsole(const QString &path, int port)
{
	if(!takesOne(path, target()))
		return;
	sendWhenFree(path, target(), [this, path, name = QFileInfo(path).fileName(), port]() {
		const int chosen = port > 0 ? port : portFor(name);
		const std::string remote = path.toStdString();
		appendOutput({ tr("→ %1 to %2:%3").arg(name, target()).arg(chosen) });
		run(tr("Sending %1…").arg(name), [this, name, loader = loaderAt(chosen), remote, cancel = cancel_](FtpClient &ftp, bool *error) {
			const QString local = scratchFile(name);
			const FtpResult got = ftp.download(remote, local.toStdString());
			const std::vector<uint8_t> payload = got.ok ? bytesOf(readLocal(local)) : std::vector<uint8_t>();
			QFile::remove(local);
			if(!got.ok)
			{
				*error = true;
				return tr("Could not read %1 from the console: %2").arg(name, translateMessage(got.message));
			}
			return deliver(payload, name, loader, ftp, cancel.get(), error);
		}, false);
	});
}

void PayloadsController::sendFromPc(const QString &file, int port)
{
	const QString local = localPathOf(file);
	if(!takesOne(local, target()))
		return;
	sendWhenFree(local, target(), [this, local, name = QFileInfo(local).fileName(), port]() {
		const int chosen = port > 0 ? port : portFor(name);
		appendOutput({ tr("→ %1 to %2:%3").arg(name, target()).arg(chosen) });
		run(tr("Sending %1…").arg(name), [this, local, name, loader = loaderAt(chosen), cancel = cancel_](FtpClient &ftp, bool *error) {
			const std::vector<uint8_t> payload = bytesOf(readLocal(local));
			if(payload.empty())
			{
				*error = true;
				return tr("Could not read %1 on this PC.").arg(name);
			}
			if(loader.ps5 && isNexHen(name.toStdString()))
				QMetaObject::invokeMethod(this, [this, local]() {
					app_->updateSettings([&local](Settings &s) { s.nexHenFile = local.toStdString(); });
				}, Qt::QueuedConnection);
			return deliver(payload, name, loader, ftp, cancel.get(), error);
		}, false);
	});
}

// ───────────────────────────── nexHEN, for the installs that wait for it

QVariantMap PayloadsController::nexHenQuestion() const { return nexHenQuestion_; }

void PayloadsController::offerNexHen(const QString &address)
{
	if(const auto sent = enablerSent_.value(address); !sent.second.hasExpired()) // and asked about after that, if it did not start
		emit finished(tr("%1 was sent to %2 a moment ago: give it time to start.").arg(sent.first, consoleName(address)), false);
	if(!nexHenFor_.contains(address))
		nexHenFor_ << address;
	if(nexHenFor_.size() == 1 && !nexHenLooking_ && nexHenQuestion_.isEmpty())
		lookForNexHen();
}

void PayloadsController::nextNexHen()
{
	nexHenFor_.removeFirst();
	nexHenQuestion_.clear();
	emit nexHenQuestionChanged();
	if(!nexHenFor_.isEmpty()) // once the question before has left the screen
		QTimer::singleShot(1000, this, [this]() {
			if(!nexHenFor_.isEmpty() && !nexHenLooking_ && nexHenQuestion_.isEmpty())
				lookForNexHen();
		});
}

bool PayloadsController::nexHenWaits(const QString &address) const
{
	return !sending_.first.isEmpty() || !enablerSent_.value(address).second.hasExpired();
}

QString PayloadsController::consoleName(const QString &address) const
{
	for(const ConsoleEntry &console : app_->settings().consoles)
		if(console.address == address.toStdString() && !console.name.empty())
			return QString::fromStdString(console.name);
	return address;
}

void PayloadsController::lookForNexHen()
{
	nexHenLooking_ = true;
	const QString address = nexHenFor_.first();
	if(nexHenWaits(address)) // shortcut: the consoles behind it wait too, half a minute at most
	{
		QTimer::singleShot(250, this, &PayloadsController::lookForNexHen);
		return;
	}
	if(nexHenThread_.joinable())
		nexHenThread_.join();
	nexHenThread_ = std::thread([this, address, config = app_->ftpClientConfigFor(address.toStdString())]() mutable {
		endThisThreadsWorkWhen(cancel_.get());
		NexHenLook seen;
		const bool its = !config.mayChange || config.mayChange(&seen.another);
		seen.loader = its && tcpProbe(config.host, static_cast<uint16_t>(loaderPort(Kind::Ps5, "nexHEN.elf")), 3000);
		const Loaded loaded = seen.loader ? whatRuns(config.host, config.port) : Loaded();
		seen.runs = loaded.any();
		if(!seen.runs && loaded.ftpPort == config.port) // what reads the copy when it goes asks on the set port
		{
			// Somebody waits for the question: a server that stops answering is not waited for.
			config.connectTimeoutSeconds = 3;
			config.idleTimeoutSeconds = 5;
			config.maxRetries = 0;
			FtpClient ftp(config);
			for(const Folder &folder : payloads::folders(Kind::Ps5))
			{
				std::vector<FtpEntry> files;
				// shortcut: not the ones Payload Manager keeps a folder each for; read them too when somebody has it there
				if(const FtpResult read = ftp.list(folder.path, &files); !read.ok && !read.refused)
					break;
				for(const FtpEntry &file : files)
					if(seen.onConsole.isEmpty() && !file.isDirectory && isNexHen(file.name))
						seen.onConsole = QString::fromStdString(folder.path + "/" + file.name);
			}
		}
		QMetaObject::invokeMethod(this, [this, address, seen]() { nexHenSeen(address, seen); }, Qt::QueuedConnection);
	});
}

void PayloadsController::nexHenSeen(const QString &address, const NexHenLook &seen, int waited)
{
	if(nexHenWaits(address)) // something began to go meanwhile, and may bring a question of its own
	{
		lookForNexHen();
		return;
	}
	if(!seen.another.empty())
	{
		nexHenLooking_ = false;
		nextNexHen();
		if(address.toStdString() != app_->settings().consoleAddress) // the one in use is told once, and the queue's button asks again
			app_->helpNotSaid(address.toStdString());
		emit finished(translateMessage(seen.another), true);
		return;
	}
	if(seen.loader)
		app_->loaderAnswers(address.toStdString());
	const Settings &settings = app_->settings();
	const QString onPc = QString::fromStdString(settings.nexHenFile);
	const bool silent = app_->installerSilent(address.toStdString());
	const bool wanted = silent && seen.loader && !seen.runs && app_->goesByNexHen(address.toStdString());
	const bool has = !seen.onConsole.isEmpty() || startsAsElf(onPc);
	const CatalogPayload *author = nullptr;
#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
	if(wanted && !has)
	{
		if(waited == 0)
			openCatalog();
		if(catalogLoading_ && waited < 20) // five seconds; then with the list there is
		{
			QTimer::singleShot(250, this, [this, address, seen, waited]() { nexHenSeen(address, seen, waited + 1); });
			return;
		}
		author = catalogEntry(QStringLiteral("nexHEN"));
	}
#endif
	nexHenLooking_ = false;
	if(!wanted || (!has && !author))
	{
		nextNexHen();
		if(silent && address.toStdString() == settings.consoleAddress)
			app_->sayInstallerHelp(seen.loader ? std::string() : address.toStdString());
		else if(silent)
			app_->helpNotSaid(address.toStdString());
		return;
	}
	QString from;
	std::string version;
	if(has)
	{
		const QString path = seen.onConsole.isEmpty() ? onPc : seen.onConsole;
		nexHenSource_ = (seen.onConsole.isEmpty() ? QStringLiteral("pc:") : QStringLiteral("console:")) + path;
		version = versionInName("nexHEN", QFileInfo(path).fileName().toStdString());
		from = (seen.onConsole.isEmpty() ? tr("It is the one on this PC: %1") : tr("It is the one on the console: %1")).arg(path);
	}
	else
	{
		nexHenSource_ = QStringLiteral("author:") + QString::fromStdString(author->tag);
		version = author->version;
		from = tr("It comes from its author's release on GitHub (%1, licence %2), and is checked before it goes.")
				   .arg(QString::fromStdString(author->version), QString::fromStdString(author->licence));
	}
	// shortcut: an etaHEN with its FTP and its package installer off answers nowhere, and only a NOVA this PC is logged in to sees it: so the person is told
	QStringList text { tr("nexHEN's package server does not answer there. Once nexHEN runs, packages can be installed there, and "
						  "those in the queue go on by themselves."),
		tr("If nexHEN, etaHEN, OnionHEN or HyperHEN is already loaded, choose Not now: nexHEN over it may lock the "
		   "console up."), from };
	const uint16_t firmware = ps5FirmwareOf(settings, address.toStdString());
	if((firmware == 0 || (firmware >= 0x1400 && firmware <= 0x1442)) && nexHenNeedsKstuff14(version))
		text << tr("On firmware 14.00 to 14.42, nexHEN 1.50 and older lack the kstuff for it: kstuff-14xx.elf has to be "
				   "loaded too, in Payloads.");
	nexHenQuestion_ = { { QStringLiteral("address"), address }, { QStringLiteral("name"), consoleName(address) },
		{ QStringLiteral("text"), text.join(QStringLiteral("\n\n")) } };
	emit nexHenQuestionChanged();
}

void PayloadsController::answerNexHen(const QString &address, bool send)
{
	if(nexHenQuestion_.isEmpty() || nexHenQuestion_.value(QStringLiteral("address")).toString() != address)
		return;
	const QString source = nexHenSource_;
	nextNexHen();
	if(!send)
		return;
	// Not busy_: a reading of the folders, which choosing the console starts, is waited for.
	if(nexHenWaits(address)) // also one sent while this question was behind another
	{
		if(!sending_.first.isEmpty())
			emit finished(tr("Another action is still running on the console: try again once it is done."), true);
		offerNexHen(address);
		return;
	}
	setTarget(address);
	if(target() != address || kind() != QLatin1String("ps5"))
	{
		emit finished(tr("nexHEN was not sent: that console is no longer in the list."), true);
		return;
	}
	const QString what = source.section(QLatin1Char(':'), 1);
	const bool author = source.startsWith(QLatin1String("author:"));
	const CatalogPayload *newest = author ? catalogEntry(QStringLiteral("nexHEN")) : nullptr;
	if(author && (!newest || QString::fromStdString(newest->tag) != what)) // a newer one came out meanwhile
	{
		offerNexHen(address);
		return;
	}
	if(source.startsWith(QLatin1String("console:")))
		sendFromConsole(what, 0);
	else if(!author)
		sendFromPc(what, 0);
	else
	{
		agreeToFetch(QStringLiteral("nexHEN"), what);
		runFromCatalog(QStringLiteral("nexHEN"));
	}
}

// ───────────────────────────── the library

QString PayloadsController::cacheRoot()
{
	return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).filePath(QStringLiteral("payloads"));
}

QString PayloadsController::mirrorMark(const CatalogPayload &payload)
{
	return cacheRoot() + QStringLiteral("/files/") + QString::fromStdString(payload.filename) + QStringLiteral(".mirror");
}

std::vector<CatalogPayload> PayloadsController::keptCatalog(const AuthorAsker &asker)
{
	std::vector<CatalogPayload> list = parseCatalog(textFrom(readLocal(QDir(cacheRoot()).filePath(QStringLiteral("catalog.json")))), nullptr);
	for(CatalogPayload &payload : list)
	{
		CatalogPayload newer;
		const std::string release = latestReleaseUrl(payload);
		if(!release.empty() && newerFromAuthor(payload, asker.keptBody(release), &newer, nullptr))
			payload = newer;
	}
#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
	for(const OfficialTool *tool : kOfficialTools)
	{
		const std::string latest = asker.keptBody(tool->latest);
		const std::string release = latest.empty() ? asker.keptBody(tool->newest) : latest;
		CatalogPayload payload;
		if(fromRelease(*tool, release, asker.keptBody(checksumsUrl(*tool, release)), &payload, nullptr))
			addTool(&list, payload);
	}
#endif
	return list;
}

QHash<QString, QString> PayloadsController::keptPictures()
{
	QHash<QString, QString> pictures;
	for(const QFileInfo &file : QDir(cacheRoot() + QStringLiteral("/pictures")).entryInfoList({ QStringLiteral("*.png") }, QDir::Files))
		pictures[file.completeBaseName()] = QUrl::fromLocalFile(file.filePath()).toString();
	return pictures;
}

QHash<QString, QString> PayloadsController::picturesByName() const
{
	QHash<QString, QString> byName;
	const QHash<QString, QString> kept = keptPictures();
	if(consoleKind() != Kind::Ps5 || kept.isEmpty())
		return byName;
	const auto add = [&byName, &kept](const std::string &picture, std::initializer_list<std::string> names) {
		const QString address = kept.value(QString::fromStdString(picture));
		for(const std::string &name : names)
			if(const std::string key = payloadKey(name); !address.isEmpty() && !key.empty() && key != "kstuff") // any of them
				byName[QString::fromStdString(key)] = address;
	};
	// Before the library is opened, the list kept.
	const std::vector<CatalogPayload> list = !catalogList_.empty() ? catalogList_
		: parseCatalog(textFrom(readLocal(QDir(cacheRoot()).filePath(QStringLiteral("catalog.json")))), nullptr);
	for(const CatalogPayload &payload : list)
		add(payload.picture, { payload.name, payload.filename });
#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
	for(const OfficialTool *tool : kOfficialTools)
		add(pictureKey(*tool), { tool->name, tool->file });
#endif
	return byName;
}

void PayloadsController::fetchPictures(const std::vector<CatalogPayload> &list, const std::atomic<bool> *cancel)
{
	const QDir folder(cacheRoot() + QStringLiteral("/pictures"));
	const auto pathOf = [&folder](const std::string &key) { return folder.filePath(QString::fromStdString(key) + QStringLiteral(".png")); };
	const auto keep = [&pathOf](const std::string &key, const QByteArray &bytes, const QRect &part) {
		const QImage picture = payloadPicture(bytes, part);
		QByteArray png;
		QBuffer buffer(&png);
		buffer.open(QIODevice::WriteOnly);
		if(picture.isNull() || !picture.save(&buffer, "PNG") || !keepLocal(pathOf(key), png))
			logInfo("Payloads: the picture " + key + " could not be used.");
	};
	HttpClient http(15000);
	HttpClient::FetchOptions options;
	options.cancel = cancel;
	options.httpsRedirectsOnly = true;
	std::vector<std::string> missing;
	QSet<QString> wanted;
	for(const CatalogPayload &payload : list)
	{
		wanted << pathOf(payload.picture);
		if(payload.origin.empty() && !payload.picture.empty() && !QFileInfo::exists(pathOf(payload.picture)))
			missing.push_back(payload.picture);
	}
	if(!missing.empty())
	{
		options.maxBytes = kMaxIcons;
		const HttpResponse icons = http.fetch(kIconsUrl, options);
		if(!icons.transportOk || icons.status != 200)
			logInfo("Payloads: the list's pictures could not be read ("
				+ (icons.transportOk ? "HTTP " + std::to_string(icons.status) : icons.error) + ").");
		else
			for(const auto &picture : picturesOf(icons.body, missing))
				keep(picture.first, QByteArray::fromBase64(bytesFrom(picture.second)), QRect());
	}
#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
	options.maxBytes = kMaxPicture;
	for(const OfficialTool *tool : kOfficialTools)
	{
		const std::string key = pictureKey(*tool);
		wanted << pathOf(key);
		if(key.empty() || QFileInfo::exists(pathOf(key)) || cancel->load())
			continue;
		// shortcut: kept for good by its address, so a picture its author changes is not seen until the address changes too.
		const HttpResponse picture = http.fetch(tool->picture, options);
		if(!picture.transportOk)
			break; // the others are in the same place: asked for the next time
		if(picture.status == 200)
			keep(key, bytesFrom(picture.body), QRect(tool->pictureX, tool->pictureY, tool->pictureSide, tool->pictureSide));
	}
#endif
	for(const QFileInfo &file : folder.entryInfoList({ QStringLiteral("*.png") }, QDir::Files))
		if(!wanted.contains(file.filePath()))
			QFile::remove(file.filePath());
}

void PayloadsController::openCatalog()
{
	const qint64 since = QDateTime::currentMSecsSinceEpoch() - catalogReadAt_;
	if(catalogList_.empty() || since < 0 || since > 3600 * 1000)
		refreshCatalog();
}

void PayloadsController::refreshCatalog()
{
	if(catalogLoading_)
		return;
	if(catalogThread_.joinable())
		catalogThread_.join();
	catalogLoading_ = true;
	catalogError_.clear();
	emit catalogChanged();

	const QString kept = QDir(cacheRoot()).filePath(QStringLiteral("catalog.json"));
	const QString answers = QDir(cacheRoot()).filePath(QStringLiteral("releases.json"));
	const auto cancel = cancel_;
	catalogThread_ = std::thread([this, kept, answers, cancel, before = catalogList_]() mutable {
		HttpClient::FetchOptions options;
		options.cancel = cancel.get();
		HttpClient github(15000);
		QElapsedTimer asking;
		AuthorAsker asker([&](const std::string &url, bool follow) {
			if(asking.hasExpired(20000))
			{
				HttpResponse late;
				late.error = "20 seconds have gone by";
				return late;
			}
			HttpClient::FetchOptions author = options;
			author.followRedirects = follow;
			author.httpsRedirectsOnly = true;
			author.maxBytes = 4u << 20;
			return github.fetch(url, author);
		}, readKeptAnswers(textFrom(readLocal(answers))), QDateTime::currentSecsSinceEpoch());
		const auto show = [this](const std::vector<CatalogPayload> &list, qint64 madeAt) {
			QMetaObject::invokeMethod(this, [this, list, madeAt]() {
				catalogList_ = list;
				catalogOffline_ = false;
				catalogMadeAt_ = madeAt;
				publishCatalog();
			}, Qt::QueuedConnection);
		};
		// At once, what was known.
		if(before.empty())
		{
			before = keptCatalog(asker);
			if(!before.empty())
				show(before, -1);
		}
		HttpClient http(20000);
		const HttpResponse reply = http.fetch(kCatalogUrl, options);
		std::string why;
		std::vector<CatalogPayload> list;
		if(reply.transportOk && reply.status == 200)
			list = parseCatalog(reply.body, &why);
		bool offline = false;
		const qint64 madeAt = reply.modified;
		QString error;
		if(!list.empty())
			keepLocal(kept, bytesFrom(reply.body));
		else
		{
			// The list from last time, said to be so.
			list = parseCatalog(textFrom(readLocal(kept)), nullptr);
			offline = !list.empty();
			const QString reason = !reply.transportOk ? translateMessage(reply.error)
				: reply.status != 200 ? tr("the site answered %1").arg(reply.status)
				: QString::fromStdString(why);
			error = tr("The payload list could not be read: %1").arg(reason);
			logWarning("Payloads: the payload list could not be read: " + reason.toStdString());
			keepNewer(&list, before);
		}
		QStringList notes;
		bool allAsked = true;
		if(!offline && !list.empty())
		{
			// Shown while its payloads' authors are asked, with the tools of
			// before, asked for after them.
			std::vector<CatalogPayload> meanwhile = list;
			keepNewer(&meanwhile, before);
			for(const CatalogPayload &payload : before)
				if(!payload.origin.empty())
					addTool(&meanwhile, payload);
			show(meanwhile, madeAt);
			asking.start();
			const std::vector<std::string> notTaken = takeNewerFromAuthors(&list, std::ref(asker), &allAsked, before);
			logInfo("Payloads: the authors of " + std::to_string(list.size()) + " payloads were asked in "
				+ std::to_string(asking.elapsed() / 1000) + " s.");
			QStringList names;
			for(const std::string &name : notTaken)
				names << QString::fromStdString(name);
			if(!names.isEmpty())
				notes << tr("Other versions at their authors, not offered until the list has them (the list's in brackets): %1.")
							 .arg(names.join(QStringLiteral(", ")));
		}
		// The bypass tools, etaHEN and nexHEN are never taken from the community
		// list: each from its author's own latest release, offered only with a
		// SHA-256 to check it against (its release's checksums file, else
		// GitHub's digest of the file, else one pinned here).
#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
		QStringList unchecked;
		asking.start(); // a time of their own: what one author does not say in it stays as it was
		for(const OfficialTool *tool : kOfficialTools)
		{
			if(cancel->load())
				break;
			asker(std::string(tool->repository) + "/releases/latest", false);
			HttpResponse release = asker(tool->latest, true);
			if(release.transportOk && release.status == 404)
				release = asker(tool->newest, true);
			const bool read = release.transportOk && release.status == 200;
			const std::string sums = read ? checksumsUrl(*tool, release.body) : std::string();
			const HttpResponse checksums = sums.empty() ? HttpResponse() : asker(sums, true);
			CatalogPayload payload;
			std::string why;
			if(read && (sums.empty() || (checksums.transportOk && checksums.status == 200))
				&& fromRelease(*tool, release.body, sums.empty() ? std::string() : checksums.body, &payload, &why))
			{
				addTool(&list, payload);
				logInfo("Payloads: " + payload.name + " " + payload.version + " (" + payload.filename
					+ ") from its release, SHA-256 known.");
				continue;
			}
			// Which step failed: the release, its checksums file, or what they say.
			auto status = [](const HttpResponse &reply) {
				return reply.transportOk ? "HTTP " + std::to_string(reply.status) : "no answer (" + reply.error + ")";
			};
			const std::string what = !read ? "its release: " + status(release)
				: !why.empty() ? why
				: "its SHA256SUMS: " + status(checksums);
			logInfo("Payloads: " + std::string(tool->name) + "'s release could not be used (" + what + ").");
			// Made for some firmwares only: its author's other file is for all of them since.
			if(read && tool->oldestFirmware && why.rfind("the release has no ", 0) == 0)
				continue;
			const auto had = std::find_if(before.begin(), before.end(),
				[tool](const CatalogPayload &payload) { return !payload.origin.empty() && payload.name == tool->name; });
			if(had != before.end() && why.empty() && !(release.transportOk && release.status == 404))
			{
				addTool(&list, *had);
				allAsked = false;
				continue;
			}
			unchecked << QString::fromLatin1(tool->name);
		}
		if(!unchecked.isEmpty())
			notes << tr("Not offered, because what their authors released could not be checked (the log says why): %1.")
						 .arg(unchecked.join(QStringLiteral(", ")));
#endif
		if(cancel->load())
			return;
		if(!allAsked && !offline)
			notes.prepend(tr("GitHub did not say what is newer than this list: refresh it later."));
		keepLocal(answers, bytesFrom(keptAnswersText(asker.kept())));
		if(!offline && !list.empty())
		{
			show(list, madeAt);
			fetchPictures(list, cancel.get());
			if(cancel->load())
				return;
		}
		QMetaObject::invokeMethod(this, [this, list, offline, error, notes, madeAt]() {
			catalogList_ = list;
			catalogMadeAt_ = offline ? -1 : madeAt;
			catalogReadAt_ = offline || list.empty() ? 0 : QDateTime::currentMSecsSinceEpoch();
			catalogLoading_ = false;
			catalogOffline_ = offline;
			catalogError_ = error;
			catalogNote_ = notes.join(QLatin1Char('\n'));
			publishCatalog();
			// The list's words for what is on the console.
			describeFiles();
			emit foldersChanged();
		}, Qt::QueuedConnection);
	});
}

QString PayloadsController::catalogDate() const
{
	return catalogMadeAt_ > 0 ? QLocale().toString(QDateTime::fromSecsSinceEpoch(catalogMadeAt_), QLocale::ShortFormat) : QString();
}

const CatalogPayload *PayloadsController::catalogEntry(const QString &name) const
{
	for(const CatalogPayload &payload : catalogList_)
		if(QString::fromStdString(payload.name) == name)
			return &payload;
	return nullptr;
}

QVariantList PayloadsController::copiesOf(const CatalogPayload &payload) const
{
	QVariantList copies;
	const QString wanted = QString::fromStdString(payload.name);
	const QString latestFile = QString::fromStdString(payload.filename);
	for(const QVariant &f : folders_)
	{
		const QVariantMap folder = f.toMap();
		for(const QVariant &v : folder.value(QStringLiteral("files")).toList())
		{
			const QVariantMap file = v.toMap();
			const QString fileName = file.value(QStringLiteral("name")).toString();
			// What PLDMGR wrote beside it says which it is; else its name.
			const QString detailsName = file.value(QStringLiteral("detailsName")).toString();
			const bool same = detailsName.isEmpty() ? isFileOf(payload, fileName.toStdString())
													: detailsName.compare(wanted, Qt::CaseInsensitive) == 0;
			if(!same)
				continue;
			QString version = file.value(QStringLiteral("version")).toString();
			if(version.isEmpty())
				version = fileName.compare(latestFile, Qt::CaseInsensitive) == 0 ? QString::fromStdString(payload.version)
																				  : QString::fromStdString(versionInName(payload.name, fileName.toStdString()));
			QVariantMap copy;
			copy[QStringLiteral("folder")] = folder.value(QStringLiteral("id"));
			copy[QStringLiteral("path")] = file.value(QStringLiteral("path"));
			copy[QStringLiteral("name")] = fileName;
			copy[QStringLiteral("version")] = version;
			copy[QStringLiteral("autoStart")] = file.value(QStringLiteral("autoStart"));
			copy[QStringLiteral("readOnly")] = folder.value(QStringLiteral("readOnly"));
			copies << copy;
		}
	}
	return copies;
}

// The list's words as it has them; the ones written here (payload_catalog.h), translated.
QString PayloadsController::descriptionOf(const CatalogPayload &payload)
{
	return payload.origin.empty() ? QString::fromStdString(payload.description) : tr(payload.description.c_str());
}

QString PayloadsController::knownDescription(const QString &fileName) const
{
	// The table is in payload_layout.cpp, its texts marked in this class's
	// context.
	const KnownPayload *known = knownPayload(fileName.toStdString());
	return known ? tr(known->text) : QString();
}

QString PayloadsController::activatorNote(const QString &fileName) const
{
	const KnownPayload *known = knownPayload(fileName.toStdString());
	return known && known->asks ? tr(known->asks) : QString();
}

QString PayloadsController::kstuffBeside(const QString &fileName, const QStringList &starting) const
{
	std::vector<std::string> names;
	for(const QString &name : starting)
		names.push_back(name.toStdString());
	QStringList others;
	bool mayNeed = true;
	const auto firmware = static_cast<uint16_t>(ps5Firmware());
	if(consoleKind() == Kind::Ps5)
		for(const std::string &name : otherKstuffs(fileName.toStdString(), names, firmware))
		{
			others << QString::fromStdString(name);
			mayNeed = mayNeed && nexHenMayNeed(fileName.toStdString(), name, firmware);
		}
	return others.isEmpty() ? QString()
		: mayNeed ? tr("Already starting by itself from this folder: %1. On firmware 14.00 to 14.42, nexHEN 1.50 and older need a "
					   "kstuff made for 14.x beside them. nexHEN 2.00 and newer have their own, and only one is to be loaded. "
					   "The name of its file does not say which version it is.").arg(others.join(QStringLiteral(", ")))
		: tr("Already starting by itself from this folder: %1. It loads a kstuff, and so does %2: only one is to be loaded. "
			 "To use %2 in its place, turn the other off first.").arg(others.join(QStringLiteral(", ")), fileName);
}

QStringList PayloadsController::startingIn(const QString &folderId, const QStringList &except) const
{
	QStringList names;
	for(const QVariant &f : folders_)
		if(const QVariantMap folder = f.toMap(); folder.value(QStringLiteral("id")).toString() == folderId)
			for(const QVariant &v : folder.value(QStringLiteral("files")).toList())
				if(const QVariantMap file = v.toMap(); file.value(QStringLiteral("autoStart")).toBool()
					&& !except.contains(file.value(QStringLiteral("path")).toString()))
					names << file.value(QStringLiteral("name")).toString();
	return names;
}

QString PayloadsController::typeDescription(const QString &fileName, const QString &folderId) const
{
	const Kind kind = consoleKind();
	const std::string ext = lowerExtension(fileName.toStdString());
	if(ext == ".prx" || ext == ".sprx")
		return kind == Kind::Ps4 ? tr("A GoldHEN plugin: games load it while it is on.")
								 : tr("A plugin, loaded by the homebrew enabler.");
	if(folderId.contains(QLatin1String("plugin")))
		return tr("A plugin, loaded by the homebrew enabler.");
	const uint16_t port = loaderPort(kind, fileName.toStdString());
	if(ext == ".elf" || ext == ".self")
		return tr("An ELF payload: the ELF loader runs it (port %1).").arg(port);
	if(ext == ".bin")
		return kind == Kind::Ps4 ? tr("A payload: GoldHEN's loader runs it (port %1).").arg(port)
								 : tr("A payload for the jailbreak's loader (port %1).").arg(port);
	if(ext == ".lua" || ext == ".jar" || ext == ".js")
		return tr("A script for its loader (port %1).").arg(port);
	return QString();
}

void PayloadsController::describeFiles()
{
	const QHash<QString, QString> pictures = picturesByName();
	// The list is of PS5 payloads.
	const std::vector<CatalogPayload> list = consoleKind() == Kind::Ps5 ? catalogList_ : std::vector<CatalogPayload>();
	for(QVariant &f : folders_)
	{
		QVariantMap folder = f.toMap();
		const QString folderId = folder.value(QStringLiteral("id")).toString();
		QVariantList files = folder.value(QStringLiteral("files")).toList();
		for(QVariant &v : files)
		{
			QVariantMap file = v.toMap();
			const QString name = file.value(QStringLiteral("name")).toString();
			const QString detailsName = file.value(QStringLiteral("detailsName")).toString();
			QString description;
			// The payload list's words, for the one it is.
			for(const CatalogPayload &payload : list)
			{
				const bool same = detailsName.isEmpty() ? isFileOf(payload, name.toStdString())
					: detailsName.compare(QString::fromStdString(payload.name), Qt::CaseInsensitive) == 0;
				if(same && !payload.description.empty())
				{
					description = descriptionOf(payload);
					break;
				}
			}
			if(description.isEmpty())
				description = knownDescription(name);
			file[QStringLiteral("description")] = description;
			file[QStringLiteral("picture")] = pictures.value(QString::fromStdString(
				payloadKey(detailsName.isEmpty() ? name.toStdString() : detailsName.toStdString())));
			// Its authors' page, where it is known (never a download).
			const KnownPayload *known = knownPayload(name.toStdString());
			file[QStringLiteral("source")] = known ? QString::fromLatin1(known->source) : QString();
			// Nothing known of it: at least what kind of file it is.
			file[QStringLiteral("typeNote")] = description.isEmpty() ? typeDescription(name, folderId) : QString();
			v = file;
		}
		folder[QStringLiteral("files")] = files;
		f = folder;
	}
}

void PayloadsController::publishCatalog()
{
	QVariantList items;
	const Kind kind = consoleKind();
	const QHash<QString, QString> pictures = keptPictures();
	for(const CatalogPayload &payload : catalogList_)
	{
		const QVariantList copies = copiesOf(payload);
		QString installedVersion;
		// A copy the library's is newer than; one that is newer, or that cannot be told.
		bool update = false, differs = false;
		for(const QVariant &c : copies)
		{
			const QString version = c.toMap().value(QStringLiteral("version")).toString();
			// One in Payload Manager's slots is updated on its page, not from here.
			if(version.isEmpty() || c.toMap().value(QStringLiteral("readOnly")).toBool())
				continue;
			const std::optional<int> order = versionOrder(payload.version, version.toStdString());
			if(installedVersion.isEmpty() || (order == 1 && !update) || (order != 0 && !update && !differs))
				installedVersion = version;
			if(order == 1)
				update = true;
			else if(order != 0)
				differs = true;
		}
		QVariantMap item;
		item[QStringLiteral("name")] = QString::fromStdString(payload.name);
		item[QStringLiteral("version")] = QString::fromStdString(payload.version);
		item[QStringLiteral("category")] = QString::fromStdString(payload.category);
		item[QStringLiteral("description")] = descriptionOf(payload);
		item[QStringLiteral("picture")] = pictures.value(QString::fromStdString(payload.picture));
		item[QStringLiteral("lastUpdate")] = QString::fromStdString(payload.lastUpdate);
		item[QStringLiteral("newerThanList")] = payload.newerThanList;
		// A tool's row names its author's page.
		item[QStringLiteral("from")] = !payload.origin.empty() ? QString()
			: payload.newerThanList ? tr("from its author, newer than the list")
			: authorHasIt(payload) && textFrom(readLocal(mirrorMark(payload))) != payload.checksum ? tr("from its author")
																								   : tr("from the list's mirror");
		item[QStringLiteral("source")] = QString::fromStdString(pageOf(payload));
		item[QStringLiteral("filename")] = QString::fromStdString(payload.filename);
		item[QStringLiteral("port")] = loaderPort(kind, payload.filename);
		item[QStringLiteral("sendable")] = sendable(kind, payload.filename);
		item[QStringLiteral("installed")] = !copies.isEmpty();
		item[QStringLiteral("installedVersion")] = installedVersion;
		item[QStringLiteral("update")] = update;
		item[QStringLiteral("differs")] = differs && !update;
		item[QStringLiteral("copies")] = copies;
		if(!payload.origin.empty())
		{
			const auto [agreedTag, autoUpdate] = fetchConsent(app_->settings(), payload.name);
			item[QStringLiteral("origin")] = QString::fromStdString(payload.origin);
			item[QStringLiteral("licence")] = QString::fromStdString(payload.licence);
			item[QStringLiteral("agreed")] = !agreedTag.empty();
			item[QStringLiteral("autoUpdate")] = autoUpdate;
			item[QStringLiteral("newestFirmware")] = payload.newestFirmware;
			item[QStringLiteral("oldestFirmware")] = payload.oldestFirmware;
			item[QStringLiteral("tag")] = QString::fromStdString(payload.tag);
			item[QStringLiteral("askFirst")] = !fetchAgreed(agreedTag, autoUpdate, payload.tag);
		}
		items << item;
	}
	catalog_ = items;
	emit catalogChanged();
}

bool PayloadsController::fetchPayload(const CatalogPayload &payload, const std::atomic<bool> *cancel,
	std::vector<uint8_t> *bytes, QString *error)
{
	// Without a checksum to tell versions apart, the copy kept is named after
	// the address and version it came from: an update under the same file
	// name is downloaded again.
	const QString prefix = payload.checksum.empty()
		? QString::fromStdString(sha256Hex(payload.url + "\n" + payload.version).substr(0, 12)) + QLatin1Char('-')
		: QString();
	const QString kept = QDir(cacheRoot()).filePath(
		QStringLiteral("files/%1%2").arg(prefix, QString::fromStdString(payload.filename)));
	QByteArray data = readLocal(kept);
	if(data.isEmpty() || !matchesChecksum(payload, textFrom(data), nullptr))
	{
		std::string why;
		std::string from;
		const HttpResponse reply = downloadPayload(payload, [cancel, &from](const std::string &url) {
			from = url;
			HttpClient::FetchOptions options;
			options.cancel = cancel;
			options.maxBytes = 256u << 20;
			options.httpsRedirectsOnly = true;
			options.silenceSeconds = 20;
			return HttpClient().fetch(url, options);
		}, &why);
		if(why.empty() && (!reply.transportOk || reply.status != 200 || reply.body.empty()))
		{
			*error = !reply.transportOk ? translateMessage(reply.error) : tr("the site answered %1").arg(reply.status);
			return false;
		}
		if(!why.empty())
		{
			logWarning("Payloads: " + why + "; not used.");
			*error = payload.origin.empty()
				? tr("it is not the file the list vouches for (its checksum differs)")
				: tr("its SHA-256 is not the one its release at %1 gives, so it was not used. Nothing was sent.")
					  .arg(QString::fromStdString(payload.origin));
			return false;
		}
		data = bytesFrom(reply.body);
		keepLocal(kept, data);
		if(authorHasIt(payload) && from == payload.url)
			keepLocal(mirrorMark(payload), bytesFrom(payload.checksum));
		else
			QFile::remove(mirrorMark(payload));
	}
	*bytes = bytesOf(data);
	return true;
}

bool PayloadsController::fetchFromLibrary(const QString &name, const std::atomic<bool> *cancel,
	std::vector<uint8_t> *bytes, QString *fileName, QString *error, bool pinned)
{
	const auto find = [&name](const std::vector<CatalogPayload> &list) -> const CatalogPayload * {
		for(const CatalogPayload &payload : list)
			if(QString::fromStdString(payload.name).compare(name, Qt::CaseInsensitive) == 0)
				return &payload;
		return nullptr;
	};
	const QByteArray kept = readLocal(QDir(cacheRoot()).filePath(QStringLiteral("catalog.json")));
	std::vector<CatalogPayload> list = parseCatalog(std::string(kept.constData(), static_cast<size_t>(kept.size())), nullptr);
	if(!find(list))
	{
		HttpClient http(20000);
		HttpClient::FetchOptions options;
		options.cancel = cancel;
		const HttpResponse reply = http.fetch(kCatalogUrl, options);
		if(reply.transportOk && reply.status == 200)
			list = parseCatalog(reply.body, nullptr);
	}
	const CatalogPayload *payload = find(list);
	if(!payload)
	{
		*error = tr("%1 is not in the payload list.").arg(name);
		return false;
	}
	if(pinned && payload->checksum.empty())
	{
		*error = tr("the payload list gives no SHA-256 for %1, so it is not downloaded.").arg(name);
		return false;
	}
	if(fileName)
		*fileName = QString::fromStdString(payload->filename);
	return fetchPayload(*payload, cancel, bytes, error);
}

bool PayloadsController::mayFetch(const CatalogPayload &payload)
{
	// A release whose file changed since it was first downloaded: refused,
	// whatever the user agreed to, with no way around it.
	std::string why;
	if(!keepsItsPin(app_->settings().payloadPins, payload, &why))
	{
		logWarning("Payloads: " + why + "; not used.");
		emit finished(tr("%1 %2 was not used: the file published for this version changed since you first "
						 "downloaded it, which a release should never do. Nothing was sent.")
						  .arg(QString::fromStdString(payload.name), QString::fromStdString(payload.version)),
			true);
		return false;
	}
	const auto [agreed, autoUpdate] = fetchConsent(app_->settings(), payload.name);
	if(payload.origin.empty() || fetchAgreed(agreed, autoUpdate, payload.tag))
		return true;
	emit finished(tr("%1 %2 is downloaded only once you agree to it.")
					  .arg(QString::fromStdString(payload.name), QString::fromStdString(payload.version)),
		true);
	return false;
}

void PayloadsController::keepPin(const CatalogPayload &payload)
{
	QMetaObject::invokeMethod(this, [this, payload]() {
		if(payload.origin.empty())
			return publishCatalog(); // its row says where it came from
		app_->updateSettings([&payload](Settings &s) { pinOnFirstUse(&s.payloadPins, payload); });
	}, Qt::QueuedConnection);
}

void PayloadsController::agreeToFetch(const QString &name, const QString &tag)
{
	const CatalogPayload *found = catalogEntry(name);
	// Only the release (its exact tag) shown when the user was asked.
	if(!found || found->origin.empty() || found->tag != tag.toStdString())
		return;
	const std::string tool = found->name;
	const std::string agreed = found->tag;
	app_->updateSettings([&tool, &agreed](Settings &s) { s.payloadFetchAgreed[tool] = agreed; });
	logInfo("Payloads: the user agreed to download " + tool + " " + agreed + ".");
	publishCatalog();
}

void PayloadsController::setAutoUpdate(const QString &name, bool on)
{
	const CatalogPayload *found = catalogEntry(name);
	if(!found || found->origin.empty())
		return;
	const std::string tool = found->name;
	app_->updateSettings([&tool, on](Settings &s) {
		if(on)
			s.payloadAutoUpdate[tool] = true;
		else
			s.payloadAutoUpdate.erase(tool);
	});
	publishCatalog();
}

void PayloadsController::runFromCatalog(const QString &name)
{
	const CatalogPayload *found = catalogEntry(name);
	if(!found || target().isEmpty() || !mayFetch(*found))
		return;
	const CatalogPayload payload = *found;
	const QString file = QString::fromStdString(payload.filename);
	if(!takesOne(file, target()))
		return;
	sendWhenFree(file, target(), [this, payload, name, file]() {
		const int port = loaderPort(consoleKind(), payload.filename);
		appendOutput({ tr("→ %1 to %2:%3").arg(file, target()).arg(port) });
		run(tr("Sending %1…").arg(file), [this, payload, name, file, loader = loaderAt(port), cancel = cancel_](FtpClient &ftp, bool *error) {
			std::vector<uint8_t> bytes;
			QString why;
			if(!fetchPayload(payload, cancel.get(), &bytes, &why))
			{
				*error = true;
				return tr("%1 could not be downloaded: %2").arg(name, why);
			}
			keepPin(payload);
			return deliver(bytes, file, loader, ftp, cancel.get(), error);
		}, false);
	});
}

void PayloadsController::installFromCatalog(const QString &name, const QString &folderId, const QString &seenThere,
	const QString &seenVersion, bool anyway)
{
	const CatalogPayload *found = catalogEntry(name);
	const std::vector<Folder> all = payloads::folders(consoleKind());
	const auto folder = std::find_if(all.begin(), all.end(),
		[&folderId](const Folder &f) { return f.id == folderId.toStdString(); });
	if(!found || folder == all.end() || !mayFetch(*found))
		return;
	const CatalogPayload payload = *found;
	const Folder into = *folder;

	// The copies already in that folder make way for this one, and whether
	// they started by themselves carries over.
	struct Older
	{
		std::string path;
		bool autoStart = false;
	};
	std::vector<Older> older;
	QStringList there, paths;
	for(const QVariant &c : copiesOf(payload))
	{
		const QVariantMap copy = c.toMap();
		if(copy.value(QStringLiteral("folder")).toString() != folderId)
			continue;
		paths << copy.value(QStringLiteral("path")).toString();
		older.push_back({ copy.value(QStringLiteral("path")).toString().toStdString(),
			copy.value(QStringLiteral("autoStart")).toBool() });
		const QString version = copy.value(QStringLiteral("version")).toString();
		if(versionOrder(payload.version, version.toStdString()).value_or(-1) < 0)
			there << (version.isEmpty() ? copy.value(QStringLiteral("name")).toString() : version);
	}
	// The versions come after it: seen, this was asked.
	const QString file = QString::fromStdString(payload.filename);
	if(const QString beside = anyway || !seenThere.isEmpty() ? QString() : kstuffBeside(file, startingIn(folderId, paths)); !beside.isEmpty())
	{
		const bool starts = std::any_of(older.begin(), older.end(), [](const Older &old) { return old.autoStart; });
		emit autoStartAsked(name, folderId, beside + QStringLiteral("\n\n")
			+ (starts ? tr("Installed now, %1 starts by itself too, as the copy it replaces does.")
					  : tr("Installed now, %1 does not start by itself until you turn it on.")).arg(file));
		return;
	}
	// Never in place of a copy that may be newer, unless the user was shown
	// both versions as they are now.
	const QString version = QString::fromStdString(payload.version);
	if(!there.isEmpty() && (seenThere != there.join(QStringLiteral(", ")) || seenVersion != version))
	{
		emit replaceAsked(name, folderId, there.join(QStringLiteral(", ")), version);
		return;
	}

	const auto cancel = cancel_;
	run(tr("Installing %1…").arg(name), [this, payload, name, into, older, cancel](FtpClient &ftp, bool *error) {
		std::vector<uint8_t> bytes;
		QString why;
		if(!fetchPayload(payload, cancel.get(), &bytes, &why))
		{
			*error = true;
			return tr("%1 could not be downloaded: %2").arg(name, why);
		}
		keepPin(payload);
		// PLDMGR keeps each payload in a folder of its name.
		const std::string dir = into.nested ? into.path + "/" + folderNameOf(payload.name) : into.path;
		const std::string remote = dir + "/" + payload.filename;
		ftp.makeDirectory(parentOf(into.path));
		ftp.makeDirectory(into.path);
		if(into.nested)
			ftp.makeDirectory(dir);
		const QString local = scratchFile(QString::fromStdString(payload.filename));
		{
			QFile file(local);
			if(file.open(QIODevice::WriteOnly | QIODevice::Truncate))
				file.write(reinterpret_cast<const char *>(bytes.data()), static_cast<qint64>(bytes.size()));
		}
		const FtpResult sent = ftp.replaceFile(local.toStdString(), remote);
		QFile::remove(local);
		if(!sent.ok)
		{
			*error = true;
			return tr("Could not copy %1 to the console: %2").arg(name, translateMessage(sent.message));
		}
		// What PLDMGR itself writes beside the payloads it installs.
		if(into.nested)
			writeRemoteText(ftp, remote + ".json",
				detailsJson(payload, QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString()));

		bool autoStart = false;
		std::vector<std::string> replaced;
		for(const Older &old : older)
		{
			autoStart = autoStart || old.autoStart;
			if(old.path == remote)
				continue;
			replaced.push_back(nameOf(old.path));
			ftp.removeFile(old.path);
			if(into.autoStart == AutoStart::Marker)
				ftp.removeFile(old.path + ".auto_start");
			if(into.nested)
			{
				ftp.removeFile(old.path + ".json");
				if(parentOf(old.path) != dir)
					ftp.removeDirectory(parentOf(old.path));
			}
		}
		if(into.autoStart == AutoStart::Marker && autoStart)
			writeRemoteText(ftp, remote + ".auto_start", std::string());
		if(into.autoStart == AutoStart::List && !replaced.empty())
		{
			// The new file takes the old one's place in the order.
			if(const FtpResult listed = ftp.editText(into.configPath, [&](std::string text) {
				for(const std::string &old : replaced)
					text = autoloadListed(text, payload.filename) ? autoloadSet(text, old, false)
																  : autoloadRename(text, old, payload.filename);
				return text;
			}); !listed.ok)
			{
				*error = true;
				return listUnchanged(listed);
			}
		}
		logInfo("Payloads: " + payload.name + " " + payload.version + " installed in " + dir + ".");
		return autoStart ? tr("%1 %2 is in %3, and still starts by itself.")
							   .arg(name, QString::fromStdString(payload.version), QString::fromStdString(dir))
						 : tr("%1 %2 is in %3.").arg(name, QString::fromStdString(payload.version),
							   QString::fromStdString(dir))
				+ (into.enabler == "nexHEN" && !replaced.empty() ? QLatin1Char(' ') + nexHenListNote() : QString());
	}, true, into.path);
}

QVariantList PayloadsController::autoloadSteps(const QString &text) const
{
	QVariantList steps;
	const QByteArray bytes = text.toUtf8();
	for(const AutoloadStep &step :
		payloads::autoloadSteps(std::string(bytes.constData(), static_cast<size_t>(bytes.size()))))
	{
		QVariantMap item;
		item[QStringLiteral("name")] = QString::fromStdString(step.name);
		item[QStringLiteral("delayMs")] = step.delayMs;
		steps << item;
	}
	return steps;
}

QString PayloadsController::autoloadText(const QVariantList &steps, const QString &previous) const
{
	std::vector<AutoloadStep> list;
	for(const QVariant &v : steps)
	{
		const QVariantMap step = v.toMap();
		list.push_back({ step.value(QStringLiteral("name")).toString().trimmed().toStdString(),
			std::max(0, step.value(QStringLiteral("delayMs")).toInt()) });
	}
	const QByteArray before = previous.toUtf8();
	const std::string text =
		payloads::autoloadText(list, std::string(before.constData(), static_cast<size_t>(before.size())));
	return QString::fromUtf8(text.data(), static_cast<int>(text.size()));
}

} // namespace orbislink
