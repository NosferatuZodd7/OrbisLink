// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/library_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/remote_move.h"
#include "orbislink/library/console_library.h"
#include "orbislink/library/text.h"
#include "orbislink/net/payload_sender.h"
#include "orbislink/payloads/payload_layout.h"
#include "orbislink/pkg/pkg_inspector.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/games_controller.h"
#include "orbislink/qt/payloads_controller.h"
#include "orbislink/qt/shadowmount_control.h"
#include "orbislink/providers/provider_router.h"
#include "orbislink/qt/translate_message.h"
#include "orbislink/settings/settings_store.h"
#ifdef ORBISLINK_HAS_FPKG
#include "orbislink/fpkg/cue_sheet.h"
#endif

#include <QByteArray>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QStorageInfo>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <map>
#include <set>

namespace orbislink {

using library::Kind;
using library::upper;

namespace {

QString dataUrl(const std::vector<uint8_t> &png)
{
	static const uint8_t magic[] = { 0x89, 'P', 'N', 'G' };
	if(png.size() < 8 || !std::equal(std::begin(magic), std::end(magic), png.begin()))
		return QString();
	const QByteArray bytes(reinterpret_cast<const char *>(png.data()), static_cast<int>(png.size()));
	return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(bytes.toBase64());
}

// The library folders the console has: its memory's, and those on the
// drives plugged in. Each is looked for in the folder above it, so nothing
// is asked of a folder that is not there (a console's server answers
// "denied" to that, and says so in the log every time).
std::vector<std::string> presentLibraryFolders(FtpClient &ftp)
{
	auto holds = [&ftp](const std::string &parent) {
		std::vector<FtpEntry> entries;
		if(!ftp.list(parent, &entries).ok)
			return false;
		for(const FtpEntry &entry : entries)
			if(entry.isDirectory && entry.name == library::kFolderName)
				return true;
		return false;
	};
	std::vector<std::string> found;
	if(holds("/data"))
		found.push_back(std::string("/data/") + library::kFolderName);
	std::vector<FtpEntry> mounts;
	if(ftp.list("/mnt", &mounts).ok)
		for(const FtpEntry &mount : mounts)
		{
			const std::string &name = mount.name;
			const bool drive = mount.isDirectory && name.size() == 4
				&& (name.compare(0, 3, "usb") == 0 || name.compare(0, 3, "ext") == 0)
				&& std::isdigit(static_cast<unsigned char>(name[3]));
			if(drive && holds("/mnt/" + name))
				found.push_back("/mnt/" + name + "/" + library::kFolderName);
		}
	return found;
}

library::BlockReader::Fetch fetchFrom(FtpClient &ftp, const std::string &path)
{
	return [&ftp, path](int64_t offset, size_t length, std::vector<uint8_t> *bytes) {
		return ftp.read(path, offset, length, bytes).ok;
	};
}

std::string stem(const std::string &name)
{
	const size_t dot = name.rfind('.');
	return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

} // namespace

LibraryController::LibraryController(AppController *app, GamesController *games, QObject *parent)
	: QObject(parent), app_(app), games_(games)
{
	// A package put in the library (a converted disc) or installed from it:
	// read it again, a moment later, to show it.
	connect(app_, &AppController::transfersChanged, this, [this]() {
		if(!scanned_ || scanning_)
			return;
		const QSet<QString> now = finishedTasks();
		for(const QString &id : now)
			if(!finishedSeen_.contains(id))
			{
				finishedSeen_ = now;
				QTimer::singleShot(1500, this, [this]() { refresh(); });
				return;
			}
	});
	// Another console in use: what the last one has is not its.
	listedFor_ = app_->settings().consoleAddress;
	connect(app_, &AppController::settingsChanged, this, [this]() {
		if(app_->settings().consoleAddress == listedFor_)
			return;
		listedFor_ = app_->settings().consoleAddress;
		items_.clear();
		scanned_ = false;
		emit itemsChanged();
	});
	loadUnfinishedCopies();
}

QSet<QString> LibraryController::finishedTasks() const
{
	QSet<QString> ids;
	const QVariantMap transfers = app_->transfers();
	for(auto it = transfers.cbegin(); it != transfers.cend(); ++it)
	{
		const QVariantMap transfer = it.value().toMap();
		const QString stage = transfer.value(QStringLiteral("stage")).toString();
		if(stage == QLatin1String("sent") || stage == QLatin1String("installed"))
			ids.insert(transfer.value(QStringLiteral("taskId")).toString());
	}
	return ids;
}

LibraryController::~LibraryController()
{
	if(!savedForGood_)
		saveUnfinishedCopies();
	cancel_ = true;
	{
		std::lock_guard<std::mutex> lock(copyMutex_);
		for(auto &pair : copyCancels_)
			pair.second->store(true);
		for(auto &[console, line] : lines_)
			line.copies.clear();
	}
	copyWake_.notify_all();
	if(scanner_.joinable())
		scanner_.join();
	if(worker_.joinable())
		worker_.join();
	for(auto &[console, line] : lines_)
		line.thread.join();
}

void LibraryController::refresh()
{
	if(scanning_)
		return;
	if(scanner_.joinable())
		scanner_.join();
	const std::string address = app_->settings().consoleAddress;
	if(address.empty() || !app_->canUseFtp())
	{
		emit itemsChanged();
		return;
	}
	scanning_ = true;
	emit itemsChanged();

	const FtpClient::Config config = app_->ftpClientConfigFor(address);
	const bool onPs5 = app_->installsFromConsole();
	const payloads::Kind consoleKind = onPs5 ? payloads::Kind::Ps5 : payloads::Kind::Ps4;
	GamesController *games = games_;
	scanner_ = std::thread([this, address, config, onPs5, consoleKind, games]() {
		FtpClient ftp(config);
		// The folder in the console's memory is made, so it is there to fill.
		ftp.makeDirectory(std::string("/data/") + library::kFolderName);
		// What the console has installed, by title ID: games and apps, and
		// the patches over them.
		std::set<std::string> installed;
		std::set<std::string> patched;
		std::vector<FtpEntry> apps;
		if(ftp.list("/user/app", &apps).ok)
			for(const FtpEntry &app : apps)
				installed.insert(upper(app.name));
		std::vector<FtpEntry> patches;
		if(ftp.list("/user/patch", &patches).ok)
			for(const FtpEntry &patch : patches)
				patched.insert(upper(patch.name));
		// A game's add-ons, by their label, read when one is in the library.
		std::map<std::string, std::set<std::string>> addOns;
		auto addOnInstalled = [&ftp, &addOns](const std::string &titleId, const std::string &contentId) {
			// "UP0000-CUSA00000_00-LABEL…": the label is what follows the "-".
			if(titleId.empty() || contentId.size() <= 20)
				return false;
			auto found = addOns.find(titleId);
			if(found == addOns.end())
			{
				std::set<std::string> labels;
				std::vector<FtpEntry> entries;
				if(ftp.list("/user/addcont/" + titleId, &entries).ok)
					for(const FtpEntry &entry : entries)
						labels.insert(upper(entry.name));
				found = addOns.emplace(titleId, labels).first;
			}
			return found->second.count(upper(contentId.substr(20))) > 0;
		};

		QVariantList items;
		for(const std::string &folder : presentLibraryFolders(ftp))
		{
			if(cancel_)
				return;
			std::vector<FtpEntry> entries;
			if(!ftp.list(folder, &entries).ok)
				continue;

			std::map<std::string, FtpEntry> byName;
			for(const FtpEntry &entry : entries)
				byName[toLower(entry.name)] = entry;
			// A cue sheet's tracks are shown as the cue, not apart.
			std::map<std::string, std::vector<std::string>> tracksOf;
			std::set<std::string> tracks;
#ifdef ORBISLINK_HAS_FPKG
			for(const FtpEntry &entry : entries)
			{
				if(entry.isDirectory || !endsWith(toLower(entry.name), ".cue"))
					continue;
				std::vector<uint8_t> text;
				if(!ftp.read(entry.path, 0, 64 * 1024, &text).ok)
					continue;
				const std::vector<std::string> named = fpkg::cueFileNames(std::string(text.begin(), text.end()));
				if(!named.empty())
					tracksOf[entry.name] = named;
				for(const std::string &track : named)
					tracks.insert(toLower(track));
			}
#endif

			for(const FtpEntry &entry : entries)
			{
				if(cancel_)
					return;
				if(entry.name == "." || entry.name == "..")
					continue;
				const Kind kind = library::kindOf(entry.name, entry.isDirectory, entry.size);
				// (A short track is taken for a payload by its size.)
				if(kind == Kind::Other || (!entry.isDirectory && tracks.count(toLower(entry.name))))
					continue;

				QVariantMap item;
				item[QStringLiteral("path")] = QString::fromStdString(entry.path);
				item[QStringLiteral("name")] = QString::fromStdString(entry.name);
				item[QStringLiteral("folder")] = entry.isDirectory;
				item[QStringLiteral("drive")] = QString::fromStdString(library::driveOf(entry.path));
				item[QStringLiteral("size")] = static_cast<double>(entry.size);
				item[QStringLiteral("sizeText")] = entry.isDirectory ? QString()
																	 : QString::fromStdString(humanBytes(entry.size));
				item[QStringLiteral("kind")] = QString::fromLatin1(library::kindName(kind));
				QString title = QString::fromStdString(stem(entry.name));
				std::string titleId;
				QString platform;
				QString action;
				QString note;
				// What cannot be used as it is goes with the rest.
				QString group = QStringLiteral("other");

				switch(kind)
				{
					case Kind::Package:
					{
						PkgInspector::Options options;
						options.maxIconBytes = 1024 * 1024;
						library::BlockReader reader(fetchFrom(ftp, entry.path), entry.size);
						const PkgInfo info = PkgInspector(options).inspect(entry.path, entry.size,
							[&reader](int64_t offset, void *buffer, size_t size) { return reader.read(offset, buffer, size); });
						if(!info.valid)
						{
							note = tr("Not a package this can read.");
							break;
						}
						title = QString::fromStdString(info.displayTitle());
						titleId = info.titleId;
						platform = info.ps5 ? QStringLiteral("ps5") : QStringLiteral("ps4");
						item[QStringLiteral("version")] = QString::fromStdString(info.appVersion);
						item[QStringLiteral("category")] = QString::fromLatin1(pkgCategoryCode(info.kind));
						item[QStringLiteral("icon")] = dataUrl(info.iconPng);
						switch(info.kind)
						{
							case PkgCategory::Patch:
							case PkgCategory::DeltaPatch:
								group = QStringLiteral("extras");
								item[QStringLiteral("installed")] = patched.count(upper(titleId)) > 0;
								break;
							case PkgCategory::Dlc:
								group = QStringLiteral("extras");
								item[QStringLiteral("installed")] = addOnInstalled(upper(titleId), info.contentId);
								break;
							case PkgCategory::Theme:
								group = QStringLiteral("extras");
								break;
							default:
								group = QStringLiteral("games");
								item[QStringLiteral("installed")] = installed.count(upper(titleId)) > 0;
						}
						if(onPs5)
							action = QStringLiteral("install");
						else
							note = tr("On a PS4 a package on the console installs from Debug Settings → Package "
								"Installer (it lists /data/pkg and USB drives), or drop it on the window from this PC.");
						break;
					}
					case Kind::Disc:
					{
#ifdef ORBISLINK_HAS_FPKG
						std::string imagePath = entry.path;
						std::string imageName = entry.name;
						int64_t imageSize = entry.size;
						const auto cue = tracksOf.find(entry.name);
						if(cue != tracksOf.end())
						{
							// All of them have to be there; the first is the data.
							std::string missing;
							int64_t wholeSize = 0;
							for(const std::string &name : cue->second)
							{
								const auto track = byName.find(toLower(name));
								if(track != byName.end())
									wholeSize += track->second.size;
								else if(missing.empty())
									missing = name;
							}
							if(!missing.empty())
							{
								note = tr("The cue sheet names %1, which is not in the folder.")
									.arg(QString::fromStdString(missing));
								break;
							}
							const FtpEntry &data = byName[toLower(cue->second[0])];
							imagePath = data.path;
							imageName = data.name;
							imageSize = data.size;
							item[QStringLiteral("size")] = static_cast<double>(wholeSize);
							item[QStringLiteral("sizeText")] = QString::fromStdString(humanBytes(wholeSize));
						}
						library::BlockReader reader(fetchFrom(ftp, imagePath), imageSize);
						const fpkg::DiscInfo disc = fpkg::inspectDisc(imageName, static_cast<uint64_t>(imageSize),
							[&reader](uint64_t offset, uint8_t *out, size_t size) {
								return reader.read(static_cast<int64_t>(offset), out, size);
							});
						title = QString::fromStdString(fpkg::titleFromFileName(entry.name));
						if(disc.platform.empty())
						{
							note = tr("Not a PS1/PS2 disc this can read.");
							break;
						}
						platform = QString::fromStdString(disc.platform);
						titleId = disc.titleId;
						const QString known = games ? games->classicTitle(platform, QString::fromStdString(titleId)) : QString();
						if(!known.isEmpty())
							title = known;
						item[QStringLiteral("serial")] = QString::fromStdString(disc.serial);
						item[QStringLiteral("installed")] = !titleId.empty() && installed.count(upper(titleId)) > 0;
						action = QStringLiteral("convert");
						group = QStringLiteral("games");
#else
						note = tr("This build cannot convert discs.");
#endif
						break;
					}
					case Kind::Image:
					{
						titleId = library::titleIdInName(entry.name);
						platform = QStringLiteral("ps5");
						group = QStringLiteral("games");
						item[QStringLiteral("installed")] = !titleId.empty() && installed.count(titleId) > 0;
						if(onPs5)
							action = QStringLiteral("mount");
						else
							note = tr("A PS5 game image: for a PS5 with ShadowMountPlus.");
						break;
					}
					case Kind::Folder:
					{
						// An app or game folder says what it is in sce_sys.
						std::vector<uint8_t> bytes;
						library::AppParams params;
						if(ftp.read(entry.path + "/sce_sys/param.json", 0, 256 * 1024, &bytes).ok)
						{
							params = library::readParamJson(std::string(bytes.begin(), bytes.end()));
							platform = QStringLiteral("ps5");
						}
						if(!params.ok && ftp.read(entry.path + "/sce_sys/param.sfo", 0, 256 * 1024, &bytes).ok)
						{
							params = library::readParamSfo(bytes);
							platform = QStringLiteral("ps4");
						}
						if(!params.ok)
							continue; // a folder of something else
						titleId = params.titleId;
						group = QStringLiteral("games");
						if(!params.title.empty())
							title = QString::fromStdString(params.title);
						item[QStringLiteral("version")] = QString::fromStdString(params.version);
						std::vector<uint8_t> icon;
						if(ftp.read(entry.path + "/sce_sys/icon0.png", 0, 1024 * 1024, &icon).ok)
							item[QStringLiteral("icon")] = dataUrl(icon);
						item[QStringLiteral("installed")] = installed.count(upper(titleId)) > 0;
						if(onPs5)
							action = QStringLiteral("mount");
						else
							note = tr("An app folder: for a PS5 with ShadowMountPlus.");
						break;
					}
					case Kind::Payload:
						action = QStringLiteral("run");
						group = QStringLiteral("payloads");
						item[QStringLiteral("port")] = payloads::loaderPort(consoleKind, entry.name);
						break;
					case Kind::Archive:
						note = tr("An archive: unpack it on the PC first; the console does not open them.");
						break;
					case Kind::Other:
						break;
				}
				item[QStringLiteral("title")] = title;
				item[QStringLiteral("titleId")] = QString::fromStdString(titleId);
				item[QStringLiteral("platform")] = platform;
				item[QStringLiteral("action")] = action;
				item[QStringLiteral("note")] = note;
				item[QStringLiteral("group")] = group;
				if(!item.contains(QStringLiteral("installed")))
					item[QStringLiteral("installed")] = false;
				items << item;
			}
		}
		std::sort(items.begin(), items.end(), [](const QVariant &a, const QVariant &b) {
			return a.toMap().value(QStringLiteral("title")).toString().compare(
					   b.toMap().value(QStringLiteral("title")).toString(), Qt::CaseInsensitive) < 0;
		});
		if(cancel_)
			return;
		QMetaObject::invokeMethod(this, [this, address, items]() {
			scanning_ = false;
			if(address != listedFor_)
			{
				refresh();
				return;
			}
			items_ = items;
			scanned_ = true;
			finishedSeen_ = finishedTasks();
			emit itemsChanged();
		}, Qt::QueuedConnection);
	});
}

QString LibraryController::consoleName() const
{
	const std::string address = app_->settings().consoleAddress;
	for(const ConsoleEntry &console : app_->settings().consoles)
		if(console.address == address)
			return QString::fromStdString(console.name.empty() ? console.address : console.name);
	return QString::fromStdString(address);
}

void LibraryController::runAction(const QString &what, std::function<QString(FtpClient &ftp, bool *error)> job,
	bool rescan, const QVariantMap &item, const QString &kind)
{
	// One action at a time: this one is not lost without a word.
	if(busy_)
	{
		emit finished(tr("Another action is still running on the console: try again once it is done."), true);
		return;
	}
	if(worker_.joinable())
		worker_.join();
	busy_ = true;
	emit busyChanged();
	emit itemsChanged();

	// Its card in the installs panel, beside the packages'.
	QString jobId;
	if(!kind.isEmpty())
	{
		jobId = QStringLiteral("library-%1").arg(nextJob_++);
		QVariantMap card;
		card[QStringLiteral("id")] = jobId;
		card[QStringLiteral("kind")] = kind;
		card[QStringLiteral("name")] = item.value(QStringLiteral("title"));
		card[QStringLiteral("file")] = item.value(QStringLiteral("name"));
		card[QStringLiteral("icon")] = item.value(QStringLiteral("icon"));
		card[QStringLiteral("itemKind")] = item.value(QStringLiteral("kind"));
		card[QStringLiteral("console")] = consoleName();
		card[QStringLiteral("state")] = QStringLiteral("working");
		card[QStringLiteral("stageText")] = what;
		jobs_.prepend(card);
		actionRecipes_[jobId] = { what, job, rescan, item, kind, app_->settings().consoleAddress,
			app_->consoleInUse() };
		emit jobsChanged();
		emit app_->showPanel(QStringLiteral("queue"));
	}

	const FtpClient::Config config = app_->ftpClientConfigFor(app_->settings().consoleAddress);
	worker_ = std::thread([this, config, job, rescan, jobId]() {
		FtpClient ftp(config);
		// Not all of these jobs go by FTP, which asks by itself.
		std::string another;
		bool error = config.mayChange && !config.mayChange(&another);
		const QString message = error ? translateMessage(another) : job(ftp, &error);
		if(cancel_)
			return;
		QMetaObject::invokeMethod(this, [this, message, error, rescan, jobId]() {
			busy_ = false;
			emit busyChanged();
			emit itemsChanged();
			if(!jobId.isEmpty())
			{
				updateJob(jobId, { { QStringLiteral("state"), error ? QStringLiteral("error") : QStringLiteral("done") },
					{ QStringLiteral("message"), message } });
				if(message.isEmpty())
					removeJob(jobId); // it asked something first: nothing was done
			}
			else if(!message.isEmpty())
				emit finished(message, error);
			if(rescan)
				refresh();
		}, Qt::QueuedConnection);
	});
}

void LibraryController::updateJob(const QString &id, const QVariantMap &fields)
{
	for(QVariant &entry : jobs_)
	{
		QVariantMap job = entry.toMap();
		if(job.value(QStringLiteral("id")).toString() != id)
			continue;
		for(auto it = fields.cbegin(); it != fields.cend(); ++it)
			job[it.key()] = it.value();
		entry = job;
		emit jobsChanged();
		return;
	}
}

void LibraryController::removeJob(const QString &id)
{
	for(int i = 0; i < jobs_.size(); ++i)
		if(jobs_[i].toMap().value(QStringLiteral("id")).toString() == id
			&& jobs_[i].toMap().value(QStringLiteral("state")).toString() != QLatin1String("working"))
		{
			jobs_.removeAt(i);
			actionRecipes_.remove(id);
			emit jobsChanged();
			return;
		}
}

void LibraryController::clearFinishedJobs()
{
	QVariantList kept;
	for(const QVariant &entry : jobs_)
	{
		if(entry.toMap().value(QStringLiteral("state")).toString() == QLatin1String("working"))
			kept << entry;
		else
			actionRecipes_.remove(entry.toMap().value(QStringLiteral("id")).toString());
	}
	if(kept.size() == jobs_.size())
		return;
	jobs_ = kept;
	emit jobsChanged();
}

void LibraryController::perform(const QVariantMap &item, const QString &action)
{
	const QString path = item.value(QStringLiteral("path")).toString();
	const QString name = item.value(QStringLiteral("name")).toString();
	const QString title = item.value(QStringLiteral("title")).toString();
	const std::string address = app_->settings().consoleAddress;
	if(path.isEmpty())
		return;

	if(action == QLatin1String("install"))
	{
		app_->installFromConsole(path);
		return;
	}
	if(action == QLatin1String("convert") || action == QLatin1String("convertOnly"))
	{
		games_->convertFromConsole(path, title, item.value(QStringLiteral("platform")).toString(),
			action == QLatin1String("convert"));
		return;
	}
	if(action == QLatin1String("delete"))
	{
		if(item.value(QStringLiteral("folder")).toBool())
			return;
		runAction(tr("Deleting %1…").arg(name), [path, name](FtpClient &ftp, bool *error) {
			const FtpResult removed = ftp.removeFile(path.toStdString());
			if(removed.ok)
				return tr("%1 deleted from the console.").arg(name);
			*error = true;
			return tr("Could not delete %1: %2").arg(name, translateMessage(removed.message));
		}, true);
		return;
	}
	if(action == QLatin1String("mount"))
	{
		runAction(tr("Handing %1 to ShadowMountPlus…").arg(title), [this, path, name, title, address](
				FtpClient &ftp, bool *error) {
			const std::string from = path.toStdString();
			const std::string folder = library::mountFolderFor(from);
			if(folder.empty())
			{
				*error = true;
				return tr("ShadowMountPlus does not look on the drive %1 is on.").arg(name);
			}
			const std::string to = folder + "/" + name.toStdString();
			ftp.makeDirectory(folder);
			// Never over what is already there.
			std::vector<FtpEntry> there;
			if(ftp.list(folder, &there).ok)
				for(const FtpEntry &entry : there)
					if(entry.name == name.toStdString())
					{
						*error = true;
						return tr("%1 is already in %2.").arg(name, QString::fromStdString(folder));
					}
			const FtpResult moved = ftp.rename(from, to);
			if(!moved.ok)
			{
				*error = true;
				return tr("Could not move %1 to %2: %3").arg(name, QString::fromStdString(folder),
					translateMessage(moved.message));
			}
			logInfo("Library: " + from + " moved to " + to + " for ShadowMountPlus.");
			const bool asked = shadowmount::rescan(address);
			app_->noteShadowMountAnswer(address, asked);
			const QString where = QString::fromStdString(folder);
			if(asked)
				return tr("%1 is in %2: ShadowMountPlus puts it on the home screen now.").arg(title, where);
			return tr("%1 is in %2: ShadowMountPlus puts it on the home screen at its next scan, within a minute.")
				.arg(title, where);
		}, true, item, QStringLiteral("mount"));
		return;
	}
	if(action == QLatin1String("run"))
	{
		const int port = item.value(QStringLiteral("port")).toInt();
		const int64_t size = static_cast<int64_t>(item.value(QStringLiteral("size")).toDouble());
		const auto firmware = static_cast<uint16_t>(item.value(QStringLiteral("firmware")).toInt());
		runAction(tr("Sending %1…").arg(name), [this, item, path, name, port, size, address, firmware](FtpClient &ftp, bool *error) {
			std::vector<uint8_t> bytes;
			const FtpResult got = ftp.read(path.toStdString(), 0, static_cast<size_t>(std::max<int64_t>(size, 1)), &bytes);
			if(!got.ok || bytes.empty())
			{
				*error = true;
				return tr("Could not read %1 on the console: %2").arg(name, translateMessage(got.message));
			}
			if(const QString question = PayloadsController::firmwareQuestion(bytes, firmware); !question.isEmpty())
			{
				QMetaObject::invokeMethod(this, [this, item, question]() { emit runAsked(item, question); }, Qt::QueuedConnection);
				return QString();
			}
			PayloadSender::Options options;
			options.mayChange = ftp.config().mayChange;
			options.listenMs = 2000;
			options.cancel = &cancel_;
			const PayloadSender::Result sent = PayloadSender::send(address, static_cast<uint16_t>(port), bytes, options);
			if(!sent.sent)
			{
				*error = true;
				return tr("%1 did not go: %2 (port %3)").arg(name, translateMessage(sent.error)).arg(port);
			}
			return tr("%1 is running on the console.").arg(name);
		}, false, item, QStringLiteral("run"));
	}
}

void LibraryController::uninstall(const QVariantMap &item, bool updateOnly)
{
	const QString titleId = item.value(QStringLiteral("titleId")).toString();
	const QString title = item.value(QStringLiteral("title")).toString();
	if(titleId.isEmpty())
		return;
	const std::shared_ptr<provider::ProviderRouter> installer = app_->installerRouter();
	QStringList addons;
	bool hasUpdate = false;
	for(const QVariant &entry : item.value(QStringLiteral("parts")).toList())
	{
		const QVariantMap part = entry.toMap();
		if(part.value(QStringLiteral("what")).toString() == QLatin1String("addon"))
			addons << part.value(QStringLiteral("path")).toString();
		hasUpdate = hasUpdate || part.value(QStringLiteral("what")).toString() == QLatin1String("update");
	}
	QVariantMap card = item;
	card[QStringLiteral("icon")] = item.value(QStringLiteral("picture"));
	runAction(updateOnly ? tr("Uninstalling the update of %1…").arg(title) : tr("Uninstalling %1…").arg(title),
		[installer, titleId, title, addons, hasUpdate, updateOnly](FtpClient &ftp, bool *error) {
			const std::string id = titleId.toStdString();
			if(updateOnly)
			{
				const InstallerResult removed = installer->uninstallPatch(id);
				if(!removed.ok)
				{
					*error = true;
					return tr("Could not uninstall the update of %1: %2").arg(title, translateMessage(removed.message));
				}
				logInfo("Library: update of " + id + " uninstalled");
				return tr("The update of %1 is off the console.").arg(title);
			}
			// The add-ons first, by the content ID in their package's header.
			for(const QString &path : addons)
			{
				std::vector<uint8_t> header;
				if(!ftp.read(path.toStdString(), 0x40, 36, &header).ok || header.size() < 36)
					continue;
				const std::string contentId(header.begin(), header.begin() + 36);
				const InstallerResult removed = installer->uninstallAdditionalContent(contentId);
				if(!removed.ok)
					logWarning("Library: add-on " + contentId + " not uninstalled — " + removed.message);
			}
			if(hasUpdate)
				installer->uninstallPatch(id);
			const InstallerResult removed = installer->uninstallGame(id);
			if(!removed.ok)
			{
				*error = true;
				return tr("Could not uninstall %1: %2").arg(title, translateMessage(removed.message));
			}
			logInfo("Library: " + id + " uninstalled");
			return tr("%1 is off the console.").arg(title);
		},
		true, card, QStringLiteral("uninstall"));
}

void LibraryController::removeMany(const QStringList &paths)
{
	if(paths.isEmpty())
		return;
	runAction(tr("Deleting %n file(s)…", "", paths.size()), [paths](FtpClient &ftp, bool *error) {
		int deleted = 0;
		QString failed;
		for(const QString &path : paths)
		{
			const FtpResult removed = ftp.removeFile(path.toStdString());
			if(removed.ok)
				++deleted;
			else if(failed.isEmpty())
				failed = tr("%1: %2").arg(QFileInfo(path).fileName(), translateMessage(removed.message));
		}
		if(failed.isEmpty())
			return tr("%n file(s) deleted from the console.", "", deleted);
		*error = true;
		return tr("%1 of %2 deleted. Not deleted: %3").arg(deleted).arg(paths.size()).arg(failed);
	}, true);
}

// ── copies to this PC ───────────────────────────────────────────────────

QVariantMap LibraryController::copyCard(const CopyJob &job, const QString &itemKind, qint64 total) const
{
	QVariantMap card;
	card[QStringLiteral("id")] = job.id;
	card[QStringLiteral("kind")] = QStringLiteral("copy");
	card[QStringLiteral("name")] = job.title;
	card[QStringLiteral("icon")] = job.icon;
	card[QStringLiteral("itemKind")] = itemKind;
	card[QStringLiteral("console")] = consoleName();
	card[QStringLiteral("state")] = QStringLiteral("working");
	// Waiting for the copies before it (one at a time).
	card[QStringLiteral("queued")] = true;
	card[QStringLiteral("stageText")] = tr("Waiting to copy");
	card[QStringLiteral("percent")] = 0.0;
	card[QStringLiteral("amountText")] = total > 0 ? QString::fromStdString(humanBytes(total)) : QString();
	card[QStringLiteral("bytesTotal")] = static_cast<double>(total);
	card[QStringLiteral("bytesLeft")] = static_cast<double>(total);
	card[QStringLiteral("folder")] = job.folder;
	card[QStringLiteral("remote")] = !job.remoteFolder.isEmpty() ? job.remoteFolder
		: job.files.size() == 1 ? job.files.first().remote : QString();
	return card;
}

void LibraryController::goOnTo(const QString &id, const QString &title, const QString &asked, const std::string &console,
	const QStringList &paths, int waited)
{
	const QString target = console.empty() ? asked : QString::fromStdString(app_->addressOf(console));
	QString name;
	bool listed = false;
	for(const QVariant &entry : app_->consoles())
		if(entry.toMap().value(QStringLiteral("address")).toString() == target)
		{
			listed = true;
			name = entry.toMap().value(QStringLiteral("name")).toString();
		}
	if(name.isEmpty())
		name = asked;
	const QString folder = paths.isEmpty() ? QString() : QDir::toNativeSeparators(QFileInfo(paths.first()).absolutePath());
	if(!listed)
	{
		logWarning("Library: \"" + title.toStdString() + "\" was copied for " + asked.toStdString()
			+ ", which is no longer in the list of consoles.");
		updateJob(id, { { QStringLiteral("message"), tr("Not installed: %1 is no longer in the list").arg(name) } });
		emit app_->jobFinished(tr("Copy to another console"),
			tr("%1 is on this PC, in %2; %3 is no longer in the list of consoles, so nothing was installed.")
				.arg(title, folder, name), true);
		return;
	}
	// Not in the middle of transfers or a conversion that sends here:
	// switching the console would cut them, or send what they make to the
	// other one. It goes on once they are over. A Remote Play session is no
	// reason to wait: it keeps its console while another is in use.
	// Nor under an open window: what it asks is about the console in use.
	const bool transfers = app_->queueBusy() || app_->sendsPending();
	if(transfers || AppController::windowOpen())
	{
		if(waited == 0)
		{
			const QString what = transfers ? tr("the transfers here are over") : tr("the open window is closed");
			logInfo("Library: \"" + title.toStdString() + "\" waits for the transfers here to end, or for the open window "
				"to be closed, before it goes on to " + name.toStdString() + ".");
			updateJob(id, { { QStringLiteral("message"), tr("Goes on to %1 once %2").arg(name, what) } });
			emit app_->notify(tr("Copy to another console"),
				tr("%1 is on this PC; it goes on to %2 once %3 (closing OrbisLink before then leaves it in %4, "
				   "to install from there).").arg(title, name, what, folder), false);
		}
		QTimer::singleShot(transfers ? 15000 : 1000, this, [this, id, title, asked, console, paths, waited]() {
			goOnTo(id, title, asked, console, paths, waited + 1);
		});
		return;
	}
	app_->selectConsole(target);
	if(app_->settings().consoleAddress != target.toStdString())
	{
		updateJob(id, { { QStringLiteral("message"), tr("Not installed: %1 could not be chosen").arg(name) } });
		emit app_->jobFinished(tr("Copy to another console"),
			tr("%1 is on this PC, in %2, but %3 could not be made the console in use: choose it and install the "
			   "copy from there.").arg(title, folder, name), true);
		return;
	}
	logInfo("Library: \"" + title.toStdString() + "\" goes on to " + name.toStdString() + " (" + target.toStdString()
		+ "): it is the console in use now, and " + std::to_string(paths.size()) + " package(s) are queued there.");
	app_->addPaths(paths, 0);
	updateJob(id, { { QStringLiteral("message"), tr("Queued on %1").arg(name) } });
	emit app_->jobFinished(tr("Copy to another console"),
		tr("%1 is on this PC; it installs on %2 now, the console in use from here on.").arg(title, name), false);
}

void LibraryController::copyToPc(const QString &title, const QString &icon, const QString &folder,
	const QVector<CopyItem> &files, const QString &thenInstallOn)
{
	if(files.isEmpty() || folder.isEmpty())
		return;
	CopyJob job;
	job.id = QStringLiteral("library-%1").arg(nextJob_++);
	job.title = title;
	job.icon = icon;
	job.folder = folder;
	job.files = files;
	job.thenInstallOn = thenInstallOn;

	qint64 total = 0;
	for(const CopyItem &file : files)
		total += file.size;
	jobs_.prepend(copyCard(job, QStringLiteral("package"), total));
	emit jobsChanged();
	emit app_->showPanel(QStringLiteral("queue"));
	enqueueCopy(job);
}

namespace {

// How a local name is compared with those already given out: some file
// systems do not tell case apart.
QString nameKey(const QString &path)
{
	return QDir::cleanPath(path).toLower();
}

// The two names a copy to `local` writes to.
QSet<QString> keysOf(const QString &local)
{
	return { nameKey(local), nameKey(local + QStringLiteral(".part")) };
}

// `wanted`, or "name (2).ext" and on when something is there already (not
// looked at without `onDisk`) or a copy not finished goes there (`taken`,
// which gets the name given).
QString freeLocalName(const QString &wanted, QSet<QString> *taken, bool onDisk = true)
{
	auto unused = [taken, onDisk](const QString &path) {
		return !(onDisk && QFileInfo::exists(path)) && !taken->intersects(keysOf(path));
	};
	QString chosen = wanted;
	if(!unused(wanted))
	{
		const QFileInfo info(wanted);
		const QString base = info.isDir() ? info.fileName() : info.completeBaseName();
		const QString suffix = info.isDir() || info.suffix().isEmpty() ? QString() : QLatin1Char('.') + info.suffix();
		for(int n = 2; n < 1000; ++n)
		{
			const QString candidate = QDir(info.path()).filePath(QStringLiteral("%1 (%2)%3").arg(base).arg(n).arg(suffix));
			if(unused(candidate))
			{
				chosen = candidate;
				break;
			}
		}
	}
	taken->insert(nameKey(chosen));
	return chosen;
}

} // namespace

void LibraryController::download(const QVariantList &items, const QString &folderIn)
{
	QString folder = folderIn;
	if(folder.startsWith(QStringLiteral("file:")))
		folder = QUrl(folder).toLocalFile();
	if(folder.trimmed().isEmpty())
		folder = app_->defaultDownloadDirectory();
	// Where the copies not finished go: two items of one name (or one still
	// copying) must not write to the same place.
	QSet<QString> taken;
	for(const QVariant &entry : jobs_)
	{
		const QVariantMap card = entry.toMap();
		if(card.value(QStringLiteral("state")).toString() != QLatin1String("working"))
			continue;
		const auto recipe = copyRecipes_.constFind(card.value(QStringLiteral("id")).toString());
		if(recipe == copyRecipes_.cend())
			continue;
		if(!recipe->remoteFolder.isEmpty())
			taken.insert(nameKey(recipe->folder));
		for(const CopyItem &file : recipe->files)
			taken.insert(nameKey(file.local));
	}
	for(const QVariant &value : items)
	{
		const QVariantMap item = value.toMap();
		const QString path = item.value(QStringLiteral("path")).toString();
		QString name = item.value(QStringLiteral("name")).toString();
		if(path.isEmpty())
			continue;
		if(name.isEmpty())
			name = QFileInfo(path).fileName();
		CopyJob job;
		job.id = QStringLiteral("library-%1").arg(nextJob_++);
		job.title = name;
		const bool isFolder = item.value(QStringLiteral("isDirectory")).toBool();
		qint64 total = 0;
		if(isFolder)
		{
			// Into a folder of its own name, never into one already there.
			job.folder = freeLocalName(QDir(folder).filePath(name), &taken);
			job.remoteFolder = path;
		}
		else
		{
			job.folder = folder;
			CopyItem file;
			file.remote = path;
			file.size = static_cast<qint64>(item.value(QStringLiteral("size")).toDouble());
			file.what = QStringLiteral("file");
			// The same file there already (same size) counts as copied; another
			// one with its name is left alone.
			const QString local = QDir(folder).filePath(name);
			const QFileInfo there(local);
			const bool own = there.isFile() && !taken.contains(nameKey(local)), same = own && there.size() == file.size;
			if(own && !same)
				file.there = local;
			file.local = same ? local : freeLocalName(local, &taken);
			taken.insert(nameKey(file.local));
			job.files << file;
			total = file.size;
		}
		jobs_.prepend(copyCard(job, isFolder ? QStringLiteral("folder") : QStringLiteral("file"), total));
		enqueueCopy(job);
	}
	emit jobsChanged();
}

struct LibraryController::Copying
{
	explicit Copying(const CopyJob &asked) : job(asked), files(asked.files.cbegin(), asked.files.cend()) {}

	CopyJob job;
	std::vector<CopyItem> files; // what is copied, which is seen again as it starts: each by one thread
	std::unique_ptr<FtpClient> ftp;
	qint64 total = 0;
	QString disk; // where it goes
	std::atomic<qint64> missing { 0 }; // what it still has to write there
	std::atomic<size_t> next { 0 }; // the first not begun; only whoever begins them changes it

	std::mutex mutex; // of all that follows
	struct Going
	{
		QString name; // on this PC
		qint64 had = 0;
		qint64 got = 0;
		qint64 size = 0;
		QString stage;
	};
	std::map<size_t, Going> going;
	bool allBegun = false;
	qint64 whole = 0; // the bytes of those that are here
	QString why, firstFailed, firstReason; // `why`: no other begins
	int failures = 0;
	bool cancelled = false;
	// The speed over the last seconds, smoothed.
	double speed = 0;
	qint64 brought = 0, meterBytes = 0;
	std::chrono::steady_clock::time_point meterTime, lastByte;
	QElapsedTimer shown;
};

void LibraryController::enqueueCopy(CopyJob job)
{
	// The console in use when it is first queued; a retry, or a copy carried
	// on after a restart, reads that one again.
	if(job.source.isEmpty())
		job.source = QString::fromStdString(app_->settings().consoleAddress);
	job.sourceGone = !locate(&job.source, &job.sourceConsole);
	if(!job.thenInstallOn.isEmpty())
		locate(&job.thenInstallOn, &job.thenConsole);
	copyRecipes_[job.id] = job;
	job.config = app_->ftpCopyConfigFor(job.source.toStdString());
	job.cancel = std::make_shared<std::atomic<bool>>(false);
	Line *line = nullptr;
	{
		std::lock_guard<std::mutex> lock(copyMutex_);
		copyCancels_[job.id] = job.cancel;
		line = &lines_[job.sourceConsole.empty() ? job.source.toStdString() : job.sourceConsole];
		line->copies.push_back(std::make_shared<Copying>(job));
	}
	if(!line->thread.joinable())
		line->thread = std::thread([this, line]() { copyLoop(*line); });
	copyWake_.notify_all();
}

bool LibraryController::locate(QString *address, std::string *console) const
{
	if(console->empty())
	{
		*console = app_->consoleAt(address->toStdString());
		return true;
	}
	const std::string now = app_->addressOf(*console);
	if(now.empty())
		return false;
	*address = QString::fromStdString(now);
	return true;
}

void LibraryController::retryJob(const QString &id)
{
	const auto action = actionRecipes_.constFind(id);
	if(action != actionRecipes_.cend())
	{
		// One thing at a time: while another runs, the card stays as it is.
		if(busy_)
			return;
		const ActionRecipe again = action.value();
		if(again.address != app_->settings().consoleAddress || again.console != app_->consoleInUse())
		{
			emit finished(tr("This was asked for another console. Choose that one first and try again or, if its address changed, ask for it anew."), true);
			return;
		}
		removeJob(id);
		runAction(again.what, again.job, again.rescan, again.item, again.kind);
		return;
	}
	const auto recipe = copyRecipes_.constFind(id);
	if(recipe == copyRecipes_.cend())
		return;
	for(const QVariant &entry : jobs_)
	{
		const QVariantMap card = entry.toMap();
		if(card.value(QStringLiteral("id")).toString() == id
			&& card.value(QStringLiteral("state")).toString() == QLatin1String("working"))
			return;
	}
	updateJob(id, { { QStringLiteral("state"), QStringLiteral("working") }, { QStringLiteral("queued"), true },
		{ QStringLiteral("stageText"), tr("Waiting to copy") }, { QStringLiteral("message"), QString() },
		{ QStringLiteral("interrupted"), false }, { QStringLiteral("percent"), 0.0 } });
	emit app_->showPanel(QStringLiteral("queue"));
	enqueueCopy(recipe.value());
}

namespace {

QString copiesPath()
{
	return QString::fromStdString(joinPath(SettingsStore::defaultDirectory(), "copies.json"));
}

} // namespace

void LibraryController::saveUnfinishedCopies(bool forGood)
{
	savedForGood_ = forGood; // what ends after this is not seen to: it is offered again the next time
	QJsonArray kept;
	for(const QVariant &entry : jobs_)
	{
		const QVariantMap card = entry.toMap();
		const QString id = card.value(QStringLiteral("id")).toString();
		const bool unfinished = card.value(QStringLiteral("state")).toString() == QLatin1String("working")
			|| card.value(QStringLiteral("interrupted")).toBool();
		if(!unfinished || !copyRecipes_.contains(id))
			continue;
		const CopyJob &job = copyRecipes_.value(id);
		QJsonArray files;
		for(const CopyItem &file : job.files)
			files.append(QJsonObject { { QStringLiteral("remote"), file.remote }, { QStringLiteral("local"), file.local },
				{ QStringLiteral("size"), static_cast<double>(file.size) }, { QStringLiteral("what"), file.what } });
		kept.append(QJsonObject { { QStringLiteral("title"), job.title }, { QStringLiteral("icon"), job.icon },
			{ QStringLiteral("folder"), job.folder }, { QStringLiteral("files"), files },
			{ QStringLiteral("remoteFolder"), job.remoteFolder },
			{ QStringLiteral("source"), job.source }, { QStringLiteral("thenInstallOn"), job.thenInstallOn },
			{ QStringLiteral("sourceConsole"), QString::fromStdString(job.sourceConsole) },
			{ QStringLiteral("thenConsole"), QString::fromStdString(job.thenConsole) },
			{ QStringLiteral("itemKind"), card.value(QStringLiteral("itemKind")).toString() } });
	}
	if(kept.isEmpty())
	{
		QFile::remove(copiesPath());
		return;
	}
	QFile out(copiesPath());
	if(out.open(QIODevice::WriteOnly | QIODevice::Truncate))
		out.write(QJsonDocument(kept).toJson(QJsonDocument::Compact));
}

void LibraryController::loadUnfinishedCopies()
{
	QFile in(copiesPath());
	if(!in.open(QIODevice::ReadOnly))
		return;
	const QJsonArray kept = QJsonDocument::fromJson(in.readAll()).array();
	in.close();
	for(const QJsonValue &value : kept)
	{
		const QJsonObject saved = value.toObject();
		CopyJob job;
		job.id = QStringLiteral("library-%1").arg(nextJob_++);
		job.title = saved.value(QStringLiteral("title")).toString();
		job.icon = saved.value(QStringLiteral("icon")).toString();
		job.folder = saved.value(QStringLiteral("folder")).toString();
		job.remoteFolder = saved.value(QStringLiteral("remoteFolder")).toString();
		job.source = saved.value(QStringLiteral("source")).toString();
		job.thenInstallOn = saved.value(QStringLiteral("thenInstallOn")).toString();
		job.sourceConsole = saved.value(QStringLiteral("sourceConsole")).toString().toStdString();
		job.thenConsole = saved.value(QStringLiteral("thenConsole")).toString().toStdString();
		qint64 total = 0;
		for(const QJsonValue &part : saved.value(QStringLiteral("files")).toArray())
		{
			const QJsonObject file = part.toObject();
			CopyItem item;
			item.remote = file.value(QStringLiteral("remote")).toString();
			item.local = file.value(QStringLiteral("local")).toString();
			item.size = static_cast<qint64>(file.value(QStringLiteral("size")).toDouble());
			item.what = file.value(QStringLiteral("what")).toString();
			total += item.size;
			job.files << item;
		}
		if((job.files.isEmpty() && job.remoteFolder.isEmpty()) || job.folder.isEmpty())
			continue;
		// How far it got: whole files there, and the part of the one cut short.
		qint64 already = 0;
		for(const CopyItem &file : job.files)
		{
			const QFileInfo whole(file.local);
			const QFileInfo part(file.local + QStringLiteral(".part"));
			already += whole.exists() && whole.size() == file.size ? file.size
				: part.exists() ? std::min(file.size, part.size()) : 0;
		}
		copyRecipes_[job.id] = job;
		QVariantMap card;
		card[QStringLiteral("id")] = job.id;
		card[QStringLiteral("kind")] = QStringLiteral("copy");
		card[QStringLiteral("name")] = job.title;
		card[QStringLiteral("icon")] = job.icon;
		const QString itemKind = saved.value(QStringLiteral("itemKind")).toString();
		card[QStringLiteral("itemKind")] = itemKind.isEmpty() ? QStringLiteral("package") : itemKind;
		card[QStringLiteral("console")] = consoleName();
		card[QStringLiteral("state")] = QStringLiteral("cancelled");
		card[QStringLiteral("interrupted")] = true;
		card[QStringLiteral("amountText")] = QString::fromStdString(humanBytes(total));
		card[QStringLiteral("percent")] = total > 0 ? 100.0 * double(already) / double(total) : 0.0;
		card[QStringLiteral("folder")] = job.folder;
		card[QStringLiteral("message")] = tr("Stopped when the app closed. ⟲ goes on from where it was.");
		jobs_.append(card);
	}
	QFile::remove(copiesPath());
	if(!jobs_.isEmpty())
		emit jobsChanged();
}

void LibraryController::cancelJob(const QString &id)
{
	std::lock_guard<std::mutex> lock(copyMutex_);
	const auto found = copyCancels_.find(id);
	if(found != copyCancels_.end())
		found->second->store(true);
}

void LibraryController::openJobFolder(const QString &id)
{
	for(const QVariant &entry : jobs_)
	{
		const QVariantMap job = entry.toMap();
		if(job.value(QStringLiteral("id")).toString() == id && !job.value(QStringLiteral("folder")).toString().isEmpty())
		{
			QDesktopServices::openUrl(QUrl::fromLocalFile(job.value(QStringLiteral("folder")).toString()));
			return;
		}
	}
}

void LibraryController::copyLoop(Line &line)
{
	// The number of the first one's console, which is that of them all.
	AtOnce atOnce([this, &line]() {
		std::lock_guard<std::mutex> lock(copyMutex_);
		return line.copies.empty() ? line.most : line.most = FtpClient::filesAtOnce(line.copies.front()->job.config);
	});
	for(;;)
	{
		{
			std::unique_lock<std::mutex> lock(copyMutex_);
			copyWake_.wait(lock, [&]() { return cancel_.load() || !line.copies.empty(); });
		}
		if(cancel_)
			return;
		atOnce.run([&]() { return nextFile(line); });
		// Only a file that another console's copy is writing leaves some: they are looked at again in a moment.
		std::unique_lock<std::mutex> lock(copyMutex_);
		if(!line.copies.empty())
			copyWake_.wait_for(lock, std::chrono::milliseconds(200), [this]() { return cancel_.load(); });
	}
}

// Called by one thread at a time for each line.
AtOnce::Work LibraryController::nextFile(Line &line)
{
	for(;;)
	{
		std::shared_ptr<Copying> copy;
		{
			std::lock_guard<std::mutex> lock(copyMutex_);
			if(cancel_ || line.copies.empty())
				return {};
			copy = line.copies.front();
		}
		const bool going = copy->ftp || prepareCopy(copy);
		while(going && copy->next < copy->files.size())
		{
			{
				std::lock_guard<std::mutex> lock(copy->mutex);
				if(copy->job.cancel->load())
					copy->cancelled = true;
				if(copy->cancelled || !copy->why.isEmpty())
					break;
			}
			const size_t index = copy->next;
			const CopyItem &file = copy->files[index];
			const QSet<QString> keys = keysOf(file.local);
			{
				std::lock_guard<std::mutex> lock(copyMutex_);
				if(writing_.intersects(keys))
					return {};
				writing_.unite(keys);
			}
			const auto notWritten = [&]() {
				std::lock_guard<std::mutex> lock(copyMutex_);
				writing_.subtract(keys);
			};
			const QFileInfo whole(file.local);
			if(whole.exists() && whole.size() == file.size)
			{
				notWritten();
				++copy->next;
				std::lock_guard<std::mutex> lock(copy->mutex);
				copy->whole += file.size;
				continue;
			}
			// Another console may have its address since the file before.
			if(std::string other; copy->job.config.mayChange && !copy->job.config.mayChange(&other))
			{
				notWritten();
				std::lock_guard<std::mutex> lock(copy->mutex);
				copy->why = translateMessage(other);
				break;
			}
			++copy->next;
			const QString what = file.what == QLatin1String("file") ? whole.fileName()
				: file.what == QLatin1String("update") ? tr("the update")
				: file.what == QLatin1String("addon") ? tr("an add-on") : tr("the game");
			const QFileInfo part(file.local + QStringLiteral(".part"));
			QVariantMap stage;
			{
				std::lock_guard<std::mutex> lock(copy->mutex);
				if(copy->going.empty())
				{
					copy->meterBytes = copy->brought;
					copy->meterTime = std::chrono::steady_clock::now();
				}
				copy->going[index] = { whole.fileName(), !file.fresh && part.exists() ? std::min(file.size, part.size()) : 0, 0, file.size,
					copy->files.size() > 1 ? tr("Copying %1 (%2 of %3)").arg(what).arg(index + 1).arg(copy->files.size())
										   : tr("Copying %1").arg(what) };
				stage = howFar(*copy);
			}
			post(*copy, stage);
			return [this, copy, index]() { copyFile(*copy, index); };
		}
		// None of it is left to begin: the next one's do.
		{
			std::lock_guard<std::mutex> lock(copyMutex_);
			if(!line.copies.empty()) // the window closing empties it
				line.copies.pop_front();
		}
		if(!going)
			continue;
		bool over = false;
		{
			std::lock_guard<std::mutex> lock(copy->mutex);
			copy->allBegun = true;
			over = copy->going.empty();
		}
		if(over)
			endCopy(*copy);
	}
}

void LibraryController::post(const Copying &copy, const QVariantMap &fields)
{
	QMetaObject::invokeMethod(this, [this, id = copy.job.id, fields]() { updateJob(id, fields); }, Qt::QueuedConnection);
}

void LibraryController::sayEnded(Copying &copy, const QString &state, const QString &message)
{
	{
		std::lock_guard<std::mutex> lock(copyMutex_);
		copy.missing = 0;
		// Tried again, its card has another by now.
		if(const auto mine = copyCancels_.find(copy.job.id); mine != copyCancels_.end() && mine->second == copy.job.cancel)
			copyCancels_.erase(mine);
	}
	QVariantMap fields { { QStringLiteral("state"), state }, { QStringLiteral("message"), message },
		{ QStringLiteral("queued"), false }, { QStringLiteral("speedText"), QString() }, { QStringLiteral("etaText"), QString() },
		{ QStringLiteral("bytesPerSecond"), 0.0 }, { QStringLiteral("files"), QVariantList() } };
	if(state == QLatin1String("done"))
	{
		fields[QStringLiteral("percent")] = 100.0;
		fields[QStringLiteral("amountText")] = QString::fromStdString(humanBytes(copy.total));
	}
	post(copy, fields);
	if(state == QLatin1String("error"))
		QMetaObject::invokeMethod(this, [this, title = copy.job.title, message]() {
			emit app_->jobFinished(tr("Copy to this PC"), tr("%1: %2").arg(title, message), true);
		}, Qt::QueuedConnection);
}

bool LibraryController::prepareCopy(const std::shared_ptr<Copying> &copying)
{
	Copying &copy = *copying;
	CopyJob &job = copy.job;
	const auto finish = [&](const QString &state, const QString &message) {
		sayEnded(copy, state, message);
		return false;
	};
	if(job.cancel->load())
		return finish(QStringLiteral("cancelled"), tr("Cancelled before it started."));
	post(copy, { { QStringLiteral("queued"), false } });
	// What is here of it goes on only from the console it came from: another one's file would be the rest of it.
	std::string other;
	if(job.sourceGone || (job.config.mayChange && !job.config.mayChange(&other)))
	{
		logWarning("Library: \"" + job.title.toStdString() + "\" was not copied: its console is not at " + job.config.host + " now.");
		return finish(QStringLiteral("error"), job.sourceGone
			? tr("The console it was being copied from is no longer in the list, and another may have its address.")
			: translateMessage(other));
	}

	copy.ftp = std::make_unique<FtpClient>(job.config);
	FtpClient &ftp = *copy.ftp;
	if(const FtpResult ready = ftp.ready([&](int64_t, int64_t) { return !job.cancel->load() && !cancel_.load(); }); !ready.ok)
	{
		return finish(ready.cancelled ? QStringLiteral("cancelled") : QStringLiteral("error"),
			ready.cancelled ? tr("Cancelled before it started.") : translateMessage(ready.message));
	}
	// A folder of the console: what is in it, each file to its place here.
	if(!job.remoteFolder.isEmpty())
	{
		post(copy, { { QStringLiteral("stageText"), tr("Looking inside %1…").arg(job.title) } });
		std::vector<RemoteTreeFile> files;
		std::vector<std::string> folders;
		const FtpResult listed = listTreeOnConsole(ftp, job.remoteFolder.toStdString(), &files, &folders);
		if(!listed.ok)
		{
			return finish(QStringLiteral("error"), tr("Could not read %1 on the console: %2").arg(job.remoteFolder,
				translateMessage(listed.message)));
		}
		for(const std::string &relative : folders)
			QDir().mkpath(QDir(job.folder).filePath(QString::fromStdString(relative)));
		copy.files.clear();
		QSet<QString> names, given;
		for(const std::string &relative : folders)
			given.insert(nameKey(QDir(job.folder).filePath(QString::fromStdString(relative))));
		for(const RemoteTreeFile &file : files)
		{
			CopyItem item;
			item.remote = QString::fromStdString(file.remote);
			item.local = QDir(job.folder).filePath(QString::fromStdString(file.relative));
			item.size = file.size;
			item.what = QStringLiteral("file");
			names.insert(nameKey(item.local));
			copy.files.push_back(item);
		}
		names.unite(given);
		for(CopyItem &file : copy.files)
		{
			// The same name each time, whatever is on the disk: what came of it before goes on.
			if(foldsCase && given.contains(nameKey(file.local)))
				file.local = freeLocalName(file.local, &names, false);
			given.insert(nameKey(file.local));
		}
		for(CopyItem &file : copy.files)
			file.fresh = given.contains(nameKey(file.local + QStringLiteral(".part")));
		// Before the one whose name its part has, which would be written over. One at a time, in the order they always had.
		if(FtpClient::filesAtOnce(job.config) > 1)
			std::stable_sort(copy.files.begin(), copy.files.end(), [](const CopyItem &a, const CopyItem &b) {
				return a.fresh && (!b.fresh || a.local.size() < b.local.size());
			});
	}

	if(job.config.asStored)
	{
		// The Files page may have listed a program with its decrypted size, and a part of one kept by an earlier version is of
		// that: it does not go on from there.
		for(CopyItem &file : copy.files)
		{
			int64_t size = -1;
			if(job.remoteFolder.isEmpty() && ftp.remoteSize(file.remote.toStdString(), &size).ok && size >= 0)
				file.size = size;
			if(!file.there.isEmpty() && QFileInfo(file.there).size() == file.size)
				file.local = file.there;
			std::lock_guard<std::mutex> lock(copyMutex_);
			if(const QString part = file.local + QStringLiteral(".part");
				!writing_.intersects(keysOf(file.local)) && isProgramFile(part.toStdString()))
				QFile::remove(part);
		}
	}
	for(const CopyItem &file : copy.files)
		copy.total += file.size;
	// What is already here: whole files are not copied again, and a part
	// copied before goes on from where it stopped.
	qint64 already = 0;
	for(const CopyItem &file : copy.files)
	{
		const QFileInfo whole(file.local);
		if(whole.exists() && whole.size() == file.size)
			already += file.size;
		else if(!file.fresh && QFileInfo::exists(file.local + QStringLiteral(".part")))
			already += std::min(file.size, QFileInfo(file.local + QStringLiteral(".part")).size());
	}
	if(!QDir().mkpath(job.folder))
	{
		return finish(QStringLiteral("error"), tr("Could not make the folder %1.").arg(QDir::toNativeSeparators(job.folder)));
	}
	const qint64 needs = copy.total - already;
	const qint64 free = freeBytesOn(job.folder.toStdString());
	qint64 room = free;
	copy.disk = QStorageInfo(job.folder).rootPath();
	copy.shown.start();
	{
		// What the others on their way there still have to write is not there for this one.
		std::lock_guard<std::mutex> lock(copyMutex_);
		copying_.erase(std::remove_if(copying_.begin(), copying_.end(), [](const auto &other) { return other.expired(); }),
			copying_.end());
		for(const auto &entry : copying_)
			if(const auto other = entry.lock(); other && other->disk == copy.disk)
				room -= other->missing;
		copy.missing = needs; // none, once it is said to be over
		copying_.push_back(copying);
	}
	if(free > 0 && room < needs)
		return finish(QStringLiteral("error"), tr("Not enough room in %1: it needs %2 and has %3.")
				.arg(QDir::toNativeSeparators(job.folder), QString::fromStdString(humanBytes(needs)),
					QString::fromStdString(humanBytes(std::max<qint64>(0, room)))));
	logInfo("Library: copying \"" + job.title.toStdString() + "\" from the console to " + job.folder.toStdString());
	return true;
}

QVariantMap LibraryController::howFar(Copying &copy) const
{
	qint64 now = copy.whole;
	QVariantList files;
	QString stage = copy.going.empty() ? QString() : copy.going.rbegin()->second.stage;
	for(const auto &[index, file] : copy.going)
	{
		now += file.had + file.got;
		// One still waiting for its turn (the server may take fewer) is not on its way.
		if(file.got == 0)
			continue;
		stage = file.stage;
		files << QVariantMap { { QStringLiteral("name"), file.name },
				{ QStringLiteral("percent"), file.size > 0 ? 100.0 * double(file.had + file.got) / double(file.size) : 0.0 } };
	}
	copy.missing = copy.total - now;
	QVariantMap fields { { QStringLiteral("stageText"), files.size() < 2 ? stage
		: tr("Copying %n file(s) at the same time (%1 of %2)", "", static_cast<int>(files.size()))
			  .arg(copy.next.load()).arg(copy.files.size()) },
		{ QStringLiteral("files"), files.size() < 2 ? QVariantList() : files } };
	if(copy.brought == 0)
		return fields;
	const qint64 left = std::max<qint64>(0, copy.total - now);
	const double speed = copy.speed;
	fields.insert({ { QStringLiteral("percent"), copy.total > 0 ? 100.0 * double(now) / double(copy.total) : 0.0 },
		{ QStringLiteral("speedText"), speed > 1
			? QString::fromStdString(humanBytes(static_cast<int64_t>(speed))) + QStringLiteral("/s")
			: QString() },
		{ QStringLiteral("etaText"), speed > 1
			? QString::fromStdString(humanDuration(static_cast<int64_t>(double(left) / speed + 0.5)))
			: QString() },
		{ QStringLiteral("amountText"), tr("%1 of %2").arg(QString::fromStdString(humanBytes(now)),
			QString::fromStdString(humanBytes(copy.total))) },
		{ QStringLiteral("bytesPerSecond"), speed },
		{ QStringLiteral("bytesLeft"), static_cast<double>(left) },
		{ QStringLiteral("bytesTotal"), static_cast<double>(copy.total) } });
	return fields;
}

void LibraryController::copyFile(Copying &copy, size_t index)
{
	CopyJob &job = copy.job;
	CopyItem &file = copy.files[index];
	FtpClient &ftp = *copy.ftp;
	const QSet<QString> keys = keysOf(file.local);
	const QString part = file.local + QStringLiteral(".part");
	const bool resume = !file.fresh && QFileInfo::exists(part);
	QString failure; // as the card says it
	QString reason;
	const bool several = FtpClient::filesAtOnce(job.config) > 1;
	bool lost = !several; // nothing says that the others would do better; one at a time, the first ends it, as ever
	const FtpResult got = ftp.download(file.remote.toStdString(), QDir::toNativeSeparators(part).toStdString(),
		[&](int64_t done, int64_t) {
			QVariantMap fields;
			{
				std::lock_guard<std::mutex> lock(copy.mutex);
				Copying::Going &mine = copy.going[index];
				const auto clock = std::chrono::steady_clock::now();
				if(done > mine.got)
					copy.lastByte = clock;
				copy.brought += done - mine.got;
				mine.got = done;
				const double elapsed = std::chrono::duration<double>(clock - copy.meterTime).count();
				if(elapsed >= 0.5)
				{
					const double rate = static_cast<double>(copy.brought - copy.meterBytes) / elapsed;
					copy.speed = copy.speed > 0 ? 0.7 * copy.speed + 0.3 * rate : rate;
					copy.meterBytes = copy.brought;
					copy.meterTime = clock;
				}
				if(copy.shown.elapsed() >= 250)
				{
					copy.shown.restart();
					fields = howFar(copy);
				}
			}
			if(!fields.isEmpty())
				post(copy, fields);
			return !job.cancel->load() && !cancel_.load();
		},
		resume);
	const bool cancelled = got.cancelled || job.cancel->load();
	int64_t now = -1;
	if(cancelled)
		logInfo("Library: copy of \"" + job.title.toStdString() + "\" cancelled");
	else if(!got.ok)
	{
		logWarning("Library: copy of " + file.remote.toStdString() + " failed — " + got.message);
		reason = translateMessage(got.message);
		failure = tr("Could not copy %1: %2").arg(QFileInfo(file.remote).fileName(), reason);
		// The console gone, or no room left here, and the others would only fail too. One that lets nobody else in while it
		// sends others is not gone.
		if(several)
		{
			const bool answers = got.final || got.refused || ftp.probe();
			const qint64 free = freeBytesOn(job.folder.toStdString());
			std::lock_guard<std::mutex> lock(copy.mutex);
			lost = (free >= 0 && free < 1024 * 1024)
				|| (!answers && std::chrono::steady_clock::now() - copy.lastByte > std::chrono::seconds(10));
		}
	}
	// It may have changed since it was listed: then it is what the console says now, if all of it came now.
	else if(file.size > 0 && QFileInfo(part).size() != file.size
		&& (resume || !ftp.remoteSize(file.remote.toStdString(), &now).ok || now != QFileInfo(part).size()))
	{
		logWarning("Library: " + file.remote.toStdString() + " is not of the size the console said.");
		QFile::remove(part);
		reason = failure = tr("%1 did not arrive as it was on the console, and was deleted from this PC. Copy it "
			"again.").arg(QFileInfo(file.remote).fileName());
	}
	{
		std::lock_guard<std::mutex> lock(copyMutex_);
		if(!cancelled && failure.isEmpty())
		{
			// Asked for in the Files page, what has its name here now is not its own: the size listed may have been another.
			if(file.what == QLatin1String("file") && job.remoteFolder.isEmpty())
			{
				QSet<QString> others = writing_;
				others.subtract(keys);
				file.local = freeLocalName(file.local, &others);
			}
			else
				QFile::remove(file.local);
			if(!QFile::rename(part, file.local))
				reason = failure = tr("Could not name the copy %1.").arg(QDir::toNativeSeparators(file.local));
		}
		writing_.subtract(keys);
	}
	// At one at a time the connection is kept for the next, as ever; with several, one at rest may keep another out.
	if(FtpClient::filesAtOnce(job.config) > 1 && copy.next == copy.files.size())
		ftp.dropIdleHandles();
	bool over = false;
	QVariantMap fields;
	{
		std::lock_guard<std::mutex> lock(copy.mutex);
		copy.going.erase(index);
		if(cancelled)
			copy.cancelled = true;
		else if(failure.isEmpty())
			copy.whole += file.size;
		else
		{
			if(copy.failures++ == 0)
			{
				copy.firstFailed = failure;
				copy.firstReason = tr("%1: %2").arg(QFileInfo(file.remote).fileName(), reason);
			}
			if(lost && copy.why.isEmpty())
				copy.why = failure;
		}
		over = copy.allBegun && copy.going.empty();
		if(!over && !copy.going.empty())
			fields = howFar(copy);
	}
	if(!fields.isEmpty())
		post(copy, fields);
	if(over)
		endCopy(copy);
}

void LibraryController::endCopy(Copying &copy)
{
	const CopyJob &job = copy.job;
	if(copy.cancelled || job.cancel->load())
	{
		sayEnded(copy, QStringLiteral("cancelled"), tr("Stopped. What was copied is kept: copying it again goes on from there."));
		return;
	}
	if(!copy.why.isEmpty() || copy.failures > 0)
	{
		sayEnded(copy, QStringLiteral("error"), copy.failures == 1 && copy.why.isEmpty() ? copy.firstFailed
			: !copy.why.isEmpty() ? copy.why
			: tr("%n file(s) were not copied. The first, %1", "", copy.failures).arg(copy.firstReason));
		return;
	}
	logInfo("Library: \"" + job.title.toStdString() + "\" copied to " + job.folder.toStdString());
	sayEnded(copy, QStringLiteral("done"), tr("In the folder %1").arg(QDir(job.folder).dirName()));
	if(!job.thenInstallOn.isEmpty())
	{
		// On to the other console: it becomes the one in use, and the copy
		// goes to its queue (the game first, then its update and add-ons).
		QStringList paths;
		for(const CopyItem &file : copy.files)
			paths << file.local;
		QMetaObject::invokeMethod(this, [this, id = job.id, title = job.title, asked = job.thenInstallOn,
											console = job.thenConsole, paths]() {
			goOnTo(id, title, asked, console, paths, 0);
		}, Qt::QueuedConnection);
		return;
	}
	QMetaObject::invokeMethod(this, [this, title = job.title, source = job.source]() {
		emit app_->jobFinished(tr("Copy to this PC"), tr("%1 is on this PC.").arg(title), false);
		emit app_->consoleJobEnded(source, false);
	}, Qt::QueuedConnection);
}

} // namespace orbislink
