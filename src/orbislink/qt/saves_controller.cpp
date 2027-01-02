// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/saves_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/payloads/payload_firmware.h"
#include "orbislink/pkg/pkg_inspector.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/save_database.h"
#include "orbislink/qt/translate_message.h"
#include "orbislink/saves/garlic_helper.h"
#include "orbislink/saves/save_sealed_key.h"
#include "orbislink/saves/save_sfo_params.h"

#include "orbislink/saves/save_decrypted.h"
#include "orbislink/saves/save_platform.h"

#include <QByteArray>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMetaObject>
#include <QQmlContext>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTimer>
#include <QWindow>
#include <qqml.h>

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <set>
#include <utility>

namespace orbislink {

namespace {

// The console's FTP as the vault sees it.
class FtpRemote : public SaveRemote
{
public:
	explicit FtpRemote(FtpClient &ftp) : ftp_(ftp) {}

	bool list(const std::string &dir, std::vector<FtpEntry> *entries, std::string *error) override
	{
		const FtpResult result = ftp_.list(dir, entries);
		if(result.final && ftp_.isMissing(dir))
		{
			entries->clear();
			return true;
		}
		if(!result.ok && error)
			*error = result.message;
		return result.ok;
	}
	bool download(const std::string &remote, const std::string &local, std::string *error) override
	{
		const FtpResult result = ftp_.download(remote, local);
		if(!result.ok && error)
			*error = result.message;
		return result.ok;
	}
	bool upload(const std::string &local, const std::string &remote, std::string *error) override
	{
		const FtpResult result = ftp_.upload(local, remote);
		if(!result.ok && error)
			*error = result.message;
		return result.ok;
	}
	bool makeDirectory(const std::string &dir) override { return ftp_.makeDirectory(dir).ok; }
	bool rename(const std::string &from, const std::string &to, std::string *error) override
	{
		const FtpResult result = ftp_.rename(from, to);
		if(!result.ok && error)
			*error = result.message;
		return result.ok;
	}
	bool removeFile(const std::string &path, std::string *error) override
	{
		const FtpResult result = ftp_.removeFile(path);
		if(!result.ok && error)
			*error = result.message;
		return result.ok;
	}
	bool isThere(const std::string &path) override
	{
		return ftp_.isThere(path);
	}

private:
	FtpClient &ftp_;
};

QString syncName(SaveSync sync)
{
	switch(sync)
	{
		case SaveSync::Same: return QStringLiteral("same");
		case SaveSync::Changed: return QStringLiteral("changed");
		case SaveSync::Older: return QStringLiteral("older");
		case SaveSync::ConsoleOnly: return QStringLiteral("console");
		case SaveSync::VaultOnly: return QStringLiteral("vault");
		case SaveSync::UsbOnly: return QStringLiteral("usb");
	}
	return QString();
}

// The drives of this PC with saves a PS4 copied to them (a PS4/SAVEDATA
// folder at the root): USB drives, mostly.
std::vector<std::string> drivesWithSaves()
{
	std::vector<std::string> drives;
	for(const QStorageInfo &volume : QStorageInfo::mountedVolumes())
	{
		if(!volume.isValid() || !volume.isReady())
			continue;
		const QString root = volume.rootPath();
		if(QFileInfo(QDir(root).filePath(QStringLiteral("PS4/SAVEDATA"))).isDir())
			drives.push_back(QDir::fromNativeSeparators(root).toStdString());
	}
	return drives;
}

// The save's account in base64, the form the app keeps Account IDs in, and
// the name it has in the app if it is one of them (either byte order).
QString psidOf(const std::string &hex)
{
	if(hex.size() != 16)
		return QString();
	return QString::fromLatin1(QByteArray::fromHex(QByteArray::fromStdString(hex)).toBase64());
}

// The PSID as the PS4 names its folders of saves: the 8 bytes of the
// Account ID the other way round, in hex.
QString psidFolderFromBase64(const QString &accountId)
{
	QByteArray bytes = QByteArray::fromBase64(accountId.toLatin1());
	if(bytes.size() != 8)
		return QString();
	std::reverse(bytes.begin(), bytes.end());
	return QString::fromLatin1(bytes.toHex());
}

// And back: the Account ID (base64) of a PSID folder.
QString accountIdFromPsidFolder(const QString &folder)
{
	QByteArray bytes = QByteArray::fromHex(folder.toLatin1());
	if(folder.size() != 16 || bytes.size() != 8)
		return QString();
	std::reverse(bytes.begin(), bytes.end());
	return QString::fromLatin1(bytes.toBase64());
}

// A PSID as a number (as the console's list of saves keeps it) → its folder.
std::string psidFolderOf(int64_t number)
{
	char text[17] = {};
	std::snprintf(text, sizeof(text), "%016" PRIx64, static_cast<uint64_t>(number));
	return text;
}

QString labelOfAccount(const QString &accountId, const Settings &settings)
{
	for(const SavedAccount &account : settings.accounts)
		if(QString::fromStdString(account.accountId) == accountId)
			return accountLabel(account.label);
	return QString();
}

QString psidName(const QString &psid, const Settings &settings)
{
	if(psid.isEmpty())
		return QString();
	QByteArray reversed = QByteArray::fromBase64(psid.toLatin1());
	std::reverse(reversed.begin(), reversed.end());
	const QString other = QString::fromLatin1(reversed.toBase64());
	for(const SavedAccount &account : settings.accounts)
	{
		const QString known = QString::fromStdString(account.accountId);
		if(known == psid || known == other)
			return accountLabel(account.label);
	}
	return QString();
}

QString sizeText(int64_t bytes)
{
	return bytes > 0 ? QString::fromStdString(humanBytes(bytes)) : QString();
}

// The backups kept of a save, for the page to choose from: [{ name, date, size, latest, madeOnPc, fromConsole, onConsole }].
QVariantList copyItems(const std::vector<SaveVersion> &copies)
{
	QVariantList items;
	// With the seconds: two kept in the same minute are told apart.
	const QString format = QLocale().dateTimeFormat(QLocale::ShortFormat)
		.replace(QRegularExpression(QStringLiteral("([.:])mm(?!.*ss)")), QStringLiteral("\\1mm\\1ss"));
	for(const SaveVersion &copy : copies)
	{
		const QString stamp = QString::fromStdString(copy.stamp);
		const QDateTime made = QDateTime::fromString(stamp.left(15), QStringLiteral("yyyyMMdd-HHmmss"));
		const QString date = made.isValid() ? QLocale().toString(made, format) : stamp;
		items << QVariantMap { { QStringLiteral("name"), QString::fromStdString(copy.name) },
			{ QStringLiteral("date"), stamp.contains(QLatin1String("-before")) ? SavesController::tr("before %1").arg(date) : date },
			{ QStringLiteral("size"), sizeText(copy.size) }, { QStringLiteral("latest"), copy.name.empty() },
			{ QStringLiteral("madeOnPc"), stamp.contains(QLatin1String("-pc")) },
			{ QStringLiteral("fromConsole"), copy.fromConsole }, { QStringLiteral("onConsole"), copy.onConsole } };
	}
	return items;
}

} // namespace

SavesController::SavesController(AppController *app, QObject *parent) : QObject(parent), app_(app)
{
	connect(app_, &AppController::settingsChanged, this, &SavesController::vaultFolderChanged);
	// Which consoles there are, and whose FTP answers.
	connect(app_, &AppController::settingsChanged, this, &SavesController::consolesChanged);
	connect(app_, &AppController::statusChanged, this, &SavesController::consolesChanged);
	connect(app_, &AppController::ftpReachableChanged, this, &SavesController::consolesChanged);
	connect(this, &SavesController::consolesChanged, this, &SavesController::followSource);
	listedFor_ = listOf();
	// The automatic backup: a moment after the console's FTP answers (the
	// start's checks settle first), and every half hour after that.
	connect(app_, &AppController::ftpReachableChanged, this, [this]() {
		QTimer::singleShot(5000, this, &SavesController::maybeAutoBackup);
	});
	// …and a moment after the setting is turned on (or the console in use
	// changes), with the FTP already answering.
	connect(app_, &AppController::settingsChanged, this, [this]() {
		QTimer::singleShot(5000, this, &SavesController::maybeAutoBackup);
	});
	windowWait_.setSingleShot(true);
	connect(&windowWait_, &QTimer::timeout, this, &SavesController::maybeAutoBackup);
	auto *again = new QTimer(this);
	again->setInterval(30 * 60 * 1000);
	connect(again, &QTimer::timeout, this, &SavesController::maybeAutoBackup);
	again->start();
}

namespace {

constexpr qint64 kAutoBackupEvery = 6ll * 60 * 60 * 1000;
// Less than the half hour between looks: the one after next would do it otherwise.
constexpr qint64 kAutoBackupAgain = 25ll * 60 * 1000;

QString lastAutoBackupPath()
{
	return QDir(QString::fromStdString(SettingsStore::defaultDirectory())).filePath(QStringLiteral("auto-save-backup.json"));
}

} // namespace

void SavesController::saveLastAutoBackup() const
{
	QJsonObject times;
	for(auto it = lastAutoBackup_.constBegin(); it != lastAutoBackup_.constEnd(); ++it)
		times.insert(it.key(), static_cast<double>(it.value()));
	QSaveFile out(lastAutoBackupPath());
	if(out.open(QIODevice::WriteOnly))
	{
		out.write(QJsonDocument(times).toJson(QJsonDocument::Compact));
		out.commit();
	}
}

void SavesController::noteAutoBackup(const QString &address, bool whole)
{
	QMetaObject::invokeMethod(this, [this, address, whole]() {
		lastAutoBackup_.insert(address,
			QDateTime::currentMSecsSinceEpoch() - (whole ? 0 : kAutoBackupEvery - kAutoBackupAgain));
		saveLastAutoBackup();
	}, Qt::QueuedConnection);
}

void SavesController::noteOpenGame()
{
	QString game;
	// The window's own `stream`, which SavesView.qml reads too: nothing here knows Remote Play's controller.
	for(QWindow *window : QGuiApplication::allWindows())
		if(const QQmlContext *context = qmlContext(window))
			if(const QObject *stream = context->contextProperty(QStringLiteral("stream")).value<QObject *>();
				stream && stream->property("address").toString() == source())
				game = stream->property("runningAppTitleId").toString();
	std::lock_guard<std::mutex> lock(mutex_);
	openGame_ = game.toStdString();
}

void SavesController::maybeAutoBackup()
{
	backupWaits_ = busy_;
	if(!app_->settings().autoSaveBackup || busy_ || !online())
		return;
	// The console in use only (the setting says so), and not while its
	// network is busy: a Remote Play session on it or its queue at work.
	const QString address = source();
	if(address != QString::fromStdString(app_->settings().consoleAddress) || app_->streamingOn(address)
		|| app_->queueBusy())
		return;
	if(!lastAutoBackupRead_)
	{
		lastAutoBackupRead_ = true;
		QFile in(lastAutoBackupPath());
		if(in.open(QIODevice::ReadOnly))
		{
			const QJsonObject times = QJsonDocument::fromJson(in.readAll()).object();
			for(auto it = times.constBegin(); it != times.constEnd(); ++it)
				lastAutoBackup_.insert(it.key(), static_cast<qint64>(it.value().toDouble()));
		}
	}
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	// One in the future is of a clock that was wrong: it says nothing.
	const qint64 last = lastAutoBackup_.value(address);
	if(last <= now && now - last < kAutoBackupEvery)
		return;
	// Not under a question: its answer would find this at work, and be lost.
	if(AppController::windowOpen())
	{
		windowWait_.start(5000);
		return;
	}
	const QString name = sourceName();
	noteOpenGame();
	logInfo("Saves: backing up what is new or changed on " + name.toStdString() + " (automatic).");
	run(tr("Backing up the saves by themselves…"), [this, name, address](SaveRemote &remote, SaveVault &vault,
							   std::vector<SaveInfo> &, bool *error) -> QString {
		std::string scanError;
		const std::vector<SaveInfo> list = vault.scan(remote, &scanError, [this](const std::string &title, double f) {
			setProgress(tr("Reading the console's saves… %1").arg(QString::fromStdString(title)), f / 2);
		});
		if(!scanError.empty())
		{
			// Quiet: tried again in half an hour.
			noteAutoBackup(address, false);
			logWarning("Saves: automatic backup — the console could not be read: " + scanError);
			return QString();
		}
		// What is new or changed; never an earlier copy over a newer backup.
		std::vector<SaveInfo> chosen;
		// One with no PSID known cannot be copied until a person links its user, which the page says.
		for(const SaveInfo &save : list)
			if(save.onConsole && !save.psid.empty()
				&& (save.sync() == SaveSync::Changed || save.sync() == SaveSync::ConsoleOnly))
				chosen.push_back(save);
		const int unread = vault.unread();
		int done = 0;
		int open = 0;
		QStringList failed;
		for(size_t i = 0; i < chosen.size(); ++i)
		{
			// The application closing: it stops between saves, and the time
			// is not noted, so it goes on at the next start.
			if(autoStop_.load())
			{
				logInfo("Saves: automatic backup stopped, the application is closing.");
				return QString();
			}
			setProgress(tr("Backing up %1 (%2 of %3)…")
					.arg(QString::fromStdString(chosen[i].saveTitle.empty() ? chosen[i].dir : chosen[i].saveTitle))
					.arg(i + 1).arg(chosen.size()),
				0.5 + 0.5 * static_cast<double>(i) / chosen.size());
			// Copied while its game writes it, a save comes out corrupted.
			{
				std::lock_guard<std::mutex> lock(mutex_);
				if(chosen[i].titleId == openGame_)
				{
					++open;
					continue;
				}
			}
			std::string why;
			if(vault.backup(remote, chosen[i], &why))
				++done;
			else
				failed << QString::fromStdString(chosen[i].key() + ": ") + translateMessage(why);
		}
		// The time is noted (and kept): the next one in six hours, or soon when anything was left.
		noteAutoBackup(address, failed.isEmpty() && open == 0 && unread == 0);
		logInfo("Saves: automatic backup of " + name.toStdString() + " — " + std::to_string(done) + " of "
			+ std::to_string(chosen.size()) + " new or changed save(s) copied, " + std::to_string(open)
			+ " of the game that is open, " + std::to_string(unread) + " folder(s) not read"
			+ (failed.isEmpty() ? std::string() : "; not done: " + failed.join(QStringLiteral("; ")).toStdString()) + ".");
		const QString before = std::exchange(autoFailed_, failed.join(QStringLiteral("; ")));
		if(done == 0 && (failed.isEmpty() || autoFailed_ == before))
			return QString();
		*error = !failed.isEmpty();
		if(!failed.isEmpty())
			return tr("Automatic backup: %1 of %2 saves copied. Not done: %3").arg(done).arg(chosen.size())
				.arg(failed.join(QStringLiteral("; ")));
		return tr("%n save(s) backed up to the PC by themselves.", "", done);
	}, true);
}

SavesController::~SavesController()
{
	lifeline_->cut();
	autoStop_ = true;
	if(worker_.joinable())
		worker_.join();
	if(inspector_.joinable())
		inspector_.join();
	if(detailsWorker_.joinable())
		detailsWorker_.join();
	if(decryptedWorker_.joinable())
		decryptedWorker_.join();
}

QString SavesController::vaultFolder() const
{
	const QString chosen = QString::fromStdString(app_->settings().saveVaultFolder);
	if(!chosen.isEmpty())
		return chosen;
	return QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
		.filePath(QStringLiteral("OrbisLink/Saves"));
}

QUrl SavesController::vaultUrl() const { return QUrl::fromLocalFile(vaultFolder()); }

void SavesController::setVaultFolder(const QString &folder)
{
	const QUrl url(folder);
	const QString path = url.isLocalFile() ? QDir::cleanPath(url.toLocalFile()) : QDir::cleanPath(folder);
	if(path.isEmpty())
		return;
	app_->updateSettings([&](Settings &s) { s.saveVaultFolder = path.toStdString(); });
	emit vaultFolderChanged();
	refresh();
}

void SavesController::openVaultFolder() const
{
	QDir().mkpath(vaultFolder());
	QDesktopServices::openUrl(vaultUrl());
}

QVariantList SavesController::consoles() const
{
	QVariantList items;
	const Settings &settings = app_->settings();
	const QString shown = source();
	for(const ConsoleEntry &console : settings.consoles)
	{
		const QString address = QString::fromStdString(console.address);
		const bool active = console.address == settings.consoleAddress;
		QVariantMap item;
		item[QStringLiteral("address")] = address;
		item[QStringLiteral("name")] = QString::fromStdString(console.name.empty() ? console.address : console.name);
		item[QStringLiteral("type")] = QString::fromStdString(console.type);
		item[QStringLiteral("active")] = active;
		item[QStringLiteral("ftp")] = app_->ftpAnswers(console.address);
		item[QStringLiteral("source")] = address == shown;
		items << item;
	}
	return items;
}

QString SavesController::source() const
{
	const Settings &settings = app_->settings();
	if(!source_.isEmpty())
		for(const ConsoleEntry &console : settings.consoles)
			if(QString::fromStdString(console.address) == source_)
				return source_;
	return QString::fromStdString(settings.consoleAddress);
}

QString SavesController::sourceName() const { return consoleAt(source()).name; }

bool SavesController::online() const { return app_->ftpAnswers(source().toStdString()); }

void SavesController::setSource(const QString &address)
{
	const QString chosen = address.trimmed();
	const QString active = QString::fromStdString(app_->settings().consoleAddress);
	const QString next = chosen == active ? QString() : chosen;
	if(next == source_)
		return;
	source_ = next;
	emit consolesChanged();
}

// The list is never another console's, nor of another folder of this PC:
// emptied as soon as one of them changes, here or in the app.
void SavesController::followSource()
{
	if(listOf() == listedFor_)
		return;
	listedFor_ = listOf();
	{
		std::lock_guard<std::mutex> lock(mutex_);
		current_.clear();
	}
	saves_.clear();
	unread_ = 0;
	asides_.clear();
	users_.clear();
	scanned_ = false;
	emit savesChanged();
	emit readWanted();
}

SavesController::Console SavesController::consoleAt(const QString &address) const
{
	const Settings &settings = app_->settings();
	Console console;
	console.address = address.isEmpty() ? source() : address;
	console.name = console.address;
	for(const ConsoleEntry &entry : settings.consoles)
		if(QString::fromStdString(entry.address) == console.address)
		{
			if(!entry.name.empty())
				console.name = QString::fromStdString(entry.name);
			console.type = QString::fromStdString(entry.type);
		}
	FtpClient::Config config = app_->ftpClientConfigFor(console.address.toStdString());
	// This connection only ever writes where saves live and the console's
	// list of saves (/system_data/savedata/<user>/db/user/savedata.db), both
	// chosen here and never typed in: the guard on system folders, meant for
	// the file browser, does not apply to it.
	config.advancedMode = true;
	console.config = config;
	console.ps5Firmware = ps5FirmwareOf(settings, console.address.toStdString());
	return console;
}

std::map<std::string, std::string> SavesController::links() const
{
	std::map<std::string, std::string> links;
	for(const auto &pair : app_->settings().saveAccountLinks)
	{
		const QString folder = psidFolderFromBase64(QString::fromStdString(pair.second));
		if(!folder.isEmpty())
			links[pair.first] = folder.toStdString();
	}
	return links;
}

std::map<std::string, std::string> SavesController::learnOwners(SaveRemote &remote, std::vector<ConsoleUser> &users,
	const QString &type, const QString &scratch)
{
	std::map<std::string, std::string> found;
	QDir().mkpath(scratch);
	for(ConsoleUser &user : users)
	{
		if(!user.psid.empty())
			continue;
		// Its list of PS4 saves (a PS5 keeps one too), else a PS5's own.
		std::vector<std::string> lists = { SaveVault::saveDbPath(user.folder) };
		if(type != QLatin1String("ps4"))
			lists.push_back("/system_data/savedata_prospero/" + user.folder + "/db/user/savedata.db");
		for(const std::string &path : lists)
		{
			const QString local = QDir(scratch).filePath(QString::fromStdString(user.folder) + QStringLiteral(".db"));
			std::string why;
			const int64_t owner = remote.download(path, local.toStdString(), &why) ? SaveDatabase::owner(local) : 0;
			QFile::remove(local);
			if(owner != 0)
			{
				user.psid = psidFolderOf(owner);
				found[user.folder] = user.psid;
				break;
			}
		}
	}
	if(found.empty())
		return found;
	// Kept: the same link the user would make by hand, never over one made.
	QMetaObject::invokeMethod(this, [this, found]() {
		app_->updateSettings([&found](Settings &s) {
			for(const auto &pair : found)
			{
				const QString accountId = accountIdFromPsidFolder(QString::fromStdString(pair.second));
				if(!accountId.isEmpty() && !s.saveAccountLinks.count(pair.first))
					s.saveAccountLinks[pair.first] = accountId.toStdString();
			}
		});
	}, Qt::QueuedConnection);
	for(const auto &pair : found)
		logInfo("Saves: console user " + pair.first + " is PSID " + pair.second + ", from its list of saves.");
	return found;
}

QVariantList SavesController::userItems(const std::vector<ConsoleUser> &users) const
{
	QVariantList items;
	for(const ConsoleUser &user : users)
	{
		QVariantMap item;
		item[QStringLiteral("user")] = QString::fromStdString(user.folder);
		item[QStringLiteral("name")] = QString::fromStdString(user.name);
		item[QStringLiteral("psidFolder")] = QString::fromStdString(user.psid);
		item[QStringLiteral("linked")] = user.linked;
		items << item;
	}
	return items;
}

void SavesController::setProgress(const QString &status, double progress)
{
	QMetaObject::invokeMethod(this, [this, status, progress]() {
		status_ = status;
		progress_ = progress;
		noteOpenGame(); // the automatic backup sets one before each save: a game may have been opened meanwhile
		emit busyChanged();
	}, Qt::QueuedConnection);
}

std::vector<SaveInfo> SavesController::pick(const QStringList &keys) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	std::vector<SaveInfo> picked;
	const std::set<QString> wanted(keys.begin(), keys.end());
	for(const SaveInfo &save : current_)
		if(wanted.count(QString::fromStdString(save.key())))
			picked.push_back(save);
	return picked;
}

void SavesController::publish(const std::vector<SaveInfo> &list, SaveVault &vault, SaveRemote *remote,
	const QString &of)
{
	QVariantList items;
	std::map<std::string, std::string> gameIcons;
	std::map<std::string, std::string> userNames;
	if(remote)
		for(const ConsoleUser &user : vault.users())
			userNames[user.folder] = user.name;
	for(const SaveInfo &save : list)
	{
		if(!gameIcons.count(save.titleId))
			gameIcons[save.titleId] = vault.gameIcon(remote, save.titleId);
		QVariantMap item;
		item[QStringLiteral("key")] = QString::fromStdString(save.key());
		item[QStringLiteral("account")] = QString::fromStdString(save.account);
		item[QStringLiteral("titleId")] = QString::fromStdString(save.titleId);
		item[QStringLiteral("dir")] = QString::fromStdString(save.dir);
		// Which console's game it is a save of: a PS5 game's only goes back
		// over the same save on a PS5, and the PS5's helper cannot re-sign it.
		item[QStringLiteral("platform")] = save.isPs5() ? QStringLiteral("ps5") : QStringLiteral("ps4");
		item[QStringLiteral("gameTitle")] = QString::fromStdString(
			save.gameTitle.empty() ? save.titleId : save.gameTitle);
		item[QStringLiteral("saveTitle")] = QString::fromStdString(
			save.saveTitle.empty() ? save.dir : save.saveTitle);
		item[QStringLiteral("detail")] = QString::fromStdString(save.detail);
		const QString psid = psidOf(save.accountId);
		item[QStringLiteral("psid")] = psid;
		// The PSID its backups are kept under (PS4/SAVEDATA/<PSID>), and the
		// name of that PSN account in the app.
		const QString folder = QString::fromStdString(save.psid);
		item[QStringLiteral("psidFolder")] = folder;
		QString owner = psidName(psid, app_->settings());
		if(owner.isEmpty() && !folder.isEmpty())
			owner = psidName(accountIdFromPsidFolder(folder), app_->settings());
		item[QStringLiteral("psidName")] = owner;
		// Whose console user folder it is: the Account ID linked to it.
		const auto link = app_->settings().saveAccountLinks.find(save.account);
		const QString linked = link == app_->settings().saveAccountLinks.end() ? QString()
			: QString::fromStdString(link->second);
		item[QStringLiteral("userName")] = linked.isEmpty() ? QString() : labelOfAccount(linked, app_->settings());
		item[QStringLiteral("linked")] = !linked.isEmpty();
		// The console's name for the user it is in (or would go to).
		const auto named = userNames.find(save.account);
		item[QStringLiteral("consoleUser")] = named == userNames.end() ? QString() : QString::fromStdString(named->second);
		// Saves are grouped by owner: the PSID, or the console user while it
		// is not known.
		item[QStringLiteral("group")] = !folder.isEmpty() ? folder
			: QStringLiteral("user:") + QString::fromStdString(save.account);
		item[QStringLiteral("sync")] = syncName(save.sync());
		// On this console before (what it lost), or never (from another).
		bool wasHere = save.onConsole;
		for(const std::string &user : save.users)
			wasHere = wasHere || userNames.count(user) > 0;
		item[QStringLiteral("wasHere")] = wasHere;
		item[QStringLiteral("onConsole")] = save.onConsole;
		item[QStringLiteral("inVault")] = save.inVault;
		// A copy on a USB drive: the console's, or one plugged into this PC.
		item[QStringLiteral("onUsb")] = save.onUsb;
		item[QStringLiteral("usbOnConsole")] = save.usbOnConsole;
		const int64_t bytes = save.onConsole ? save.consoleBytes() : save.inVault ? save.vaultBytes() : save.usbBytes();
		item[QStringLiteral("size")] = sizeText(bytes);
		// For sorting by size.
		item[QStringLiteral("bytes")] = static_cast<double>(bytes);
		item[QStringLiteral("backedUpAt")] = QString::fromStdString(save.backedUpAt);
		item[QStringLiteral("versions")] = save.versions;
		if(save.versions > 1)
			item[QStringLiteral("copies")] = copyItems(vault.versions(save));
		item[QStringLiteral("icon")] = save.iconPath.empty() ? QUrl()
			: QUrl::fromLocalFile(QString::fromStdString(save.iconPath));
		const std::string &game = gameIcons[save.titleId];
		item[QStringLiteral("gameIcon")] = game.empty() ? QUrl()
			: QUrl::fromLocalFile(QString::fromStdString(game));
		items << item;
	}
	const std::vector<ConsoleUser> users = remote ? vault.users() : std::vector<ConsoleUser>();
	QMetaObject::invokeMethod(this, [this, items, list, users, of]() {
		if(of != listOf())
			return;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			current_ = list;
		}
		saves_ = items;
		users_ = userItems(users);
		// The names the app gives those PSIDs.
		for(QVariant &entry : users_)
		{
			QVariantMap user = entry.toMap();
			user[QStringLiteral("accountLabel")] =
				psidName(accountIdFromPsidFolder(user.value(QStringLiteral("psidFolder")).toString()), app_->settings());
			entry = user;
		}
		emit savesChanged();
	}, Qt::QueuedConnection);
}

void SavesController::run(const QString &what, Job job, bool quiet)
{
	if(busy_)
		return;
	busy_ = true;
	working_ = static_cast<bool>(job);
	status_ = what;
	progress_ = 0.0;
	emit busyChanged();
	if(worker_.joinable())
		worker_.join();

	const bool reachable = online();
	const Console shown = consoleAt(source());
	const QString of = listOf();
	const std::string root = vaultFolder().toStdString();
	const std::map<std::string, std::string> known = links();
	const QString scratch = QDir(vaultFolder()).filePath(QStringLiteral(".cache/owners"));
	worker_ = std::thread([this, job, reachable, shown, root, of, known, scratch, quiet]() {
		FtpClient ftp(shown.config);
		FtpRemote remote(ftp);
		SaveVault vault(root);
		vault.setLinks(known);
		vault.setUsbDrives(drivesWithSaves());
		{
			std::lock_guard<std::mutex> lock(mutex_);
			vault.setMissingMeta(missingMeta_[shown.address]);
		}
		if(reachable)
		{
			// Whose each console user is, first: the saves are filed by it.
			std::string usersError;
			std::vector<ConsoleUser> users = vault.readUsers(remote, &usersError);
			const std::map<std::string, std::string> learned = learnOwners(remote, users, shown.type, scratch);
			if(!learned.empty())
			{
				std::map<std::string, std::string> all = known;
				for(const auto &pair : learned)
					all.emplace(pair.first, pair.second);
				vault.setLinks(all);
			}
		}
		QString message;
		bool error = false;
		std::vector<SaveInfo> list;
		if(job)
			message = job(remote, vault, list, &error);
		// Every action ends with a fresh look at both sides.
		// Not while the application closes: a full walk of the console's
		// folders would hold it open.
		const bool look = reachable && !autoStop_.load();
		std::string scanError;
		if(look)
		{
			list = vault.scan(remote, &scanError, [this](const std::string &title, double fraction) {
				setProgress(tr("Reading the console's saves… %1").arg(QString::fromStdString(title)), fraction);
			});
			if(!scanError.empty())
			{
				logWarning("Saves: the console could not be read: " + scanError);
				list = vault.vaultSaves();
				if(message.isEmpty() && !quiet)
				{
					message = tr("The console's saves could not be read: %1").arg(QString::fromStdString(scanError));
					error = true;
				}
			}
		}
		else
		{
			list = vault.vaultSaves();
		}
		publish(list, vault, look && scanError.empty() ? &remote : nullptr, of);
		{
			std::lock_guard<std::mutex> lock(mutex_);
			missingMeta_[shown.address] = vault.missingMeta();
		}
		const QString address = shown.address;
		const std::vector<SaveAside> asides = vault.asides();
		const int unread = !look ? 0 : scanError.empty() ? vault.unread() : 1;
		QMetaObject::invokeMethod(this, [this, message, error, reachable, address, of, asides, unread]() {
			busy_ = false;
			resigning_ = false;
			preparing_ = false;
			// Else it read the console, or the folder, that was shown before: nothing of it is.
			const bool shownStill = of == listOf();
			if(shownStill)
			{
				asides_ = asides;
				unread_ = unread;
				scanned_ = scanned_ || reachable;
				if(reachable)
				{
					lastScan_.restart();
					lastScanned_ = address;
				}
			}
			status_.clear();
			progress_ = 0.0;
			// Before the page hears that this ended: what waits there for the account goes after the reading.
			if(readWaits_)
			{
				readWaits_ = false;
				refresh();
			}
			emit busyChanged();
			emit savesChanged();
			if(!message.isEmpty())
				emit finished(message, error);
			if(!shownStill)
				emit readWanted();
			if(backupWaits_)
			{
				backupWaits_ = false;
				maybeAutoBackup();
			}
		}, Qt::QueuedConnection);
	});
}

void SavesController::refresh()
{
	asidesAsked_.clear(); // looked at again: asked again
	run(tr("Reading the console's saves…"), nullptr);
}

void SavesController::refreshIfStale()
{
	if(busy_)
		return;
	const bool fresh = scanned_ && lastScan_.isValid() && lastScan_.elapsed() < 60 * 1000
		&& lastScanned_ == consoleAt(source()).address;
	if(!fresh)
		refresh();
}

void SavesController::backup(const QStringList &keys)
{
	std::vector<SaveInfo> chosen;
	if(keys.isEmpty())
	{
		// What is new or changed; never an earlier copy over a newer backup.
		std::lock_guard<std::mutex> lock(mutex_);
		for(const SaveInfo &save : current_)
			if((save.onConsole && (save.sync() == SaveSync::Changed || save.sync() == SaveSync::ConsoleOnly))
				|| save.sync() == SaveSync::UsbOnly)
				chosen.push_back(save);
	}
	else
	{
		chosen = pick(keys);
	}
	const int unread = unread_; // when they were chosen
	run(tr("Backing up to the PC…"), [this, chosen, unread](SaveRemote &remote, SaveVault &vault, std::vector<SaveInfo> &,
							   bool *error) -> QString {
		int done = 0;
		QStringList failed;
		for(size_t i = 0; i < chosen.size(); ++i)
		{
			// The application closing: it stops between saves.
			if(autoStop_.load())
			{
				logInfo("Saves: backup stopped, the application is closing.");
				return QString();
			}
			SaveInfo save = chosen[i];
			if(!save.onConsole && !save.onUsb)
				continue;
			setProgress(tr("Backing up %1 (%2 of %3)…")
					.arg(QString::fromStdString(save.saveTitle.empty() ? save.dir : save.saveTitle))
					.arg(i + 1).arg(chosen.size()),
				static_cast<double>(i) / chosen.size());
			std::string why;
			if(vault.backup(remote, save, &why))
				++done;
			else
				failed << QString::fromStdString(save.key() + ": ") + translateMessage(why);
		}
		*error = !failed.isEmpty() || unread > 0;
		const QString notRead = unread == 0 ? QString()
			: tr("%n folder(s) of saves on the console could not be read: what is in them was not backed up.", "", unread);
		if(chosen.empty())
			return unread > 0 ? notRead : tr("Everything on the console is already on the PC.");
		const QString message = failed.isEmpty() ? tr("%n save(s) backed up to the PC.", "", done)
			: tr("%1 of %2 saves backed up. Not done: %3").arg(done).arg(chosen.size()).arg(failed.join(QStringLiteral("; ")));
		return unread > 0 ? message + QStringLiteral(" ") + notRead : message;
	});
}

void SavesController::send(const QStringList &keys, const QString &address, const QString &copy)
{
	std::vector<SaveInfo> chosen = pick(keys);
	const Console to = consoleAt(address);
	const bool elsewhere = to.address != source();
	const QString scratch = QDir(vaultFolder()).filePath(QStringLiteral(".cache/owners"));
	run(tr("Sending to %1…").arg(to.name), [this, chosen, to, elsewhere, scratch, copy](SaveRemote &here, SaveVault &vault,
												  std::vector<SaveInfo> &, bool *error) mutable -> QString {
		if(!copy.isEmpty() && (chosen.size() != 1 || !vault.choose(chosen.front(), copy.toStdString())))
		{
			*error = true;
			return tr("That copy is no longer whole on the PC: nothing was sent.");
		}
		return sendSaves(here, vault, chosen, to, elsewhere, scratch, error);
	});
}

QString SavesController::sendSaves(SaveRemote &here, SaveVault &vault, const std::vector<SaveInfo> &chosen,
	const Console &to, bool elsewhere, const QString &scratch, bool *error)
{
	{
		// Another console than the one shown: a connection of its own, and
		// its users, by PSID.
		std::unique_ptr<FtpClient> ftp;
		std::unique_ptr<FtpRemote> there;
		SaveRemote *remote = &here;
		std::map<std::string, std::string> psidOfUser;
		if(elsewhere)
		{
			ftp = std::make_unique<FtpClient>(to.config);
			there = std::make_unique<FtpRemote>(*ftp);
			remote = there.get();
			std::string usersError;
			std::vector<ConsoleUser> users = vault.readUsers(*remote, &usersError);
			if(!usersError.empty())
			{
				*error = true;
				return tr("%1 could not be read: %2").arg(to.name, QString::fromStdString(usersError));
			}
			learnOwners(*remote, users, to.type, scratch);
			for(const ConsoleUser &user : users)
				psidOfUser[user.folder] = user.psid;
		}

		int done = 0;
		int noUser = 0;
		int kept = 0;
		QStringList failed;
		// What went to each user, for that user's list of saves afterwards.
		std::map<std::string, std::vector<SaveDbEntry>> sent;
		for(size_t i = 0; i < chosen.size(); ++i)
		{
			// The application closing: it stops between saves; those sent
			// still go in the console's list below.
			if(autoStop_.load())
			{
				logInfo("Saves: sending stopped, the application is closing.");
				break;
			}
			SaveInfo save = chosen[i];
			// Only on a USB drive: into the vault first (the vault folder is
			// where saves are kept), then on to the console.
			if(!save.inVault && save.onUsb)
			{
				std::string why;
				if(!vault.backup(here, save, &why))
				{
					failed << QString::fromStdString(save.dir + ": ") + translateMessage(why);
					continue;
				}
			}
			if(!save.inVault)
				continue;
			std::string user = save.account;
			if(elsewhere)
			{
				// Its user there: the one with its PSID; else one it was on
				// before whose PSID is not known.
				user.clear();
				for(const auto &pair : psidOfUser)
					if(!save.psid.empty() && pair.second == save.psid)
						user = pair.first;
				if(user.empty())
					for(const std::string &been : save.users)
						if(psidOfUser.count(been) && psidOfUser[been].empty())
							user = been;
			}
			if(user.empty())
			{
				++noUser;
				continue;
			}
			setProgress(tr("Sending %1 to %2 (%3 of %4)…")
					.arg(QString::fromStdString(save.saveTitle.empty() ? save.dir : save.saveTitle), to.name)
					.arg(i + 1).arg(chosen.size()),
				static_cast<double>(i) / chosen.size());
			std::string why;
			bool copied = false;
			const bool sentWhole = vault.restore(*remote, save, user, &why, {}, &copied);
			kept += copied;
			if(sentWhole)
			{
				++done;
				// Only a PS4 game's save gets a row in the PS4 list of saves
				// (/system_data/savedata). A PS5 game's save only goes back
				// over the same save, which the console already lists in its
				// own list (/system_data/savedata_prospero).
				if(!save.isPs5())
					sent[user].push_back(vault.dbEntry(save, user));
			}
			else
			{
				failed << QString::fromStdString(save.dir) + QStringLiteral(": ") + translateMessage(why);
			}
		}

		// Each in the console's list of saves: a row for those it does not
		// list (rows it has are left as they are).
		int listed = 0;
		QStringList listProblems;
		for(const auto &pair : sent)
		{
			setProgress(tr("Adding them to the console's list of saves…"), 0.95);
			QString problem;
			int changed = -1;
			std::string taken; // one list for all the user's games: another device may be editing it too
			if(!vault.alone(*remote, "/user/home/" + pair.first + "/savedata", &taken, [&]() {
				   changed = addToConsoleList(*remote, vault, pair.first, pair.second, &problem);
				   return true;
			   }))
				problem = translateMessage(taken);
			if(changed < 0)
				listProblems << problem;
			else
				listed += changed;
		}

		*error = !failed.isEmpty() || noUser > 0 || !listProblems.isEmpty();
		QString message = failed.isEmpty() ? tr("%n save(s) sent to %1.", "", done).arg(to.name)
			: tr("%1 of %2 saves sent to %3. Not done: %4").arg(done).arg(chosen.size()).arg(to.name)
				  .arg(failed.join(QStringLiteral("; ")));
		if(kept > 0)
			message += QStringLiteral(" ") + tr("%n save(s) that the console had are kept on the PC, with the earlier backups.",
				"", kept);
		if(noUser > 0)
			message += QStringLiteral(" ") + tr("%n not sent: no user on %1 has their PSID. Link one first.", "", noUser)
				.arg(to.name);
		if(listed > 0)
			message += QStringLiteral(" ") + tr("%n added to the console's list of saves; if one does not show "
				"yet, restart the console.", "", listed);
		if(!listProblems.isEmpty())
		{
			message += QStringLiteral(" ") + tr("Their files are there, but the console's list of saves could not "
				"be updated: %1").arg(listProblems.join(QStringLiteral("; ")));
			if(to.type == QLatin1String("ps5"))
				message += QStringLiteral(" ") + tr("On a PS5, start the PS4 game once and save, then send again.");
		}
		return message;
	}
}

QVariantMap SavesController::aside() const
{
	for(const SaveAside &file : asides_)
		if(const QString path = QString::fromStdString(file.path); !asidesAsked_.contains(path))
			return { { QStringLiteral("path"), path }, { QStringLiteral("name"), QString::fromStdString(file.name) },
				{ QStringLiteral("size"), sizeText(file.size) },
				{ QStringLiteral("date"), QString::fromStdString(file.modified) } };
	return {};
}

void SavesController::asideAsked(const QString &path)
{
	asidesAsked_ << path;
}

void SavesController::putBack(const QString &path)
{
	const QString name = path.mid(path.lastIndexOf(QLatin1Char('/')) + 1);
	run(tr("Putting the save's file back…"), [path, name](SaveRemote &remote, SaveVault &vault, std::vector<SaveInfo> &,
											bool *error) -> QString {
		std::string why;
		if(vault.putBack(remote, path.toStdString(), &why))
			return tr("The save's file is back in its place on the console.");
		*error = true;
		return tr("%1 could not be put back: %2").arg(name, translateMessage(why));
	});
}

void SavesController::inspectTarget(const QString &address)
{
	const Console to = consoleAt(address);
	QVariantMap pending;
	pending[QStringLiteral("address")] = to.address;
	pending[QStringLiteral("name")] = to.name;
	pending[QStringLiteral("type")] = to.type;
	pending[QStringLiteral("ready")] = false;
	pending[QStringLiteral("ok")] = false;
	pending[QStringLiteral("users")] = QVariantList();
	target_ = pending;
	emit targetChanged();
	// One at a time: the latest asked for is read when the one under way ends.
	if(inspecting_)
	{
		nextInspection_ = to.address;
		return;
	}
	inspecting_ = true;
	if(inspector_.joinable())
		inspector_.join();
	const std::string root = vaultFolder().toStdString();
	const std::map<std::string, std::string> known = links();
	const QString scratch = QDir(vaultFolder()).filePath(QStringLiteral(".cache/owners"));
	inspector_ = std::thread([this, to, pending, root, known, scratch]() {
		FtpClient ftp(to.config);
		FtpRemote remote(ftp);
		SaveVault vault(root);
		vault.setLinks(known);
		std::string error;
		std::vector<ConsoleUser> users = vault.readUsers(remote, &error);
		if(error.empty())
			learnOwners(remote, users, to.type, scratch);
		QVariantMap result = pending;
		result[QStringLiteral("ready")] = true;
		result[QStringLiteral("ok")] = error.empty();
		result[QStringLiteral("error")] = QString::fromStdString(error);
		const QVariantList items = userItems(users);
		QMetaObject::invokeMethod(this, [this, result, items]() mutable {
			inspecting_ = false;
			if(inspector_.joinable())
				inspector_.join();
			if(target_.value(QStringLiteral("address")) == result.value(QStringLiteral("address")))
			{
				QVariantList named = items;
				for(QVariant &entry : named)
				{
					QVariantMap user = entry.toMap();
					user[QStringLiteral("accountLabel")] = psidName(
						accountIdFromPsidFolder(user.value(QStringLiteral("psidFolder")).toString()), app_->settings());
					entry = user;
				}
				result[QStringLiteral("users")] = named;
				target_ = result;
				emit targetChanged();
			}
			if(!nextInspection_.isEmpty())
			{
				const QString next = nextInspection_;
				nextInspection_.clear();
				if(target_.value(QStringLiteral("address")).toString() == next)
					inspectTarget(next);
			}
		}, Qt::QueuedConnection);
	});
}

int SavesController::addToConsoleList(SaveRemote &remote, SaveVault &vault, const std::string &user,
	const std::vector<SaveDbEntry> &entries, QString *problem)
{
	// A copy of the list as the console had it stays on this PC, so nothing
	// done here is without a way back.
	const std::string remotePath = SaveVault::saveDbPath(user);
	const QString folder = QDir(QString::fromStdString(vault.root()))
		.filePath(QStringLiteral(".vault/console-lists/") + QString::fromStdString(user));
	QDir().mkpath(folder);
	const QString original = QDir(folder).filePath(
		QStringLiteral("savedata-%1.db").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
	const QString work = QDir(folder).filePath(QStringLiteral("savedata-edited.db"));
	std::string why;
	if(!remote.download(remotePath, original.toStdString(), &why))
	{
		QFile::remove(original);
		*problem = tr("it could not be read (%1)").arg(QString::fromStdString(why));
		return -1;
	}
	QFile::remove(work);
	if(!QFile::copy(original, work))
	{
		*problem = tr("no room for a copy on this PC");
		return -1;
	}
	const SaveDatabase::Outcome outcome = SaveDatabase::registerSaves(work, entries);
	if(!outcome.ok || !outcome.changed())
	{
		QFile::remove(work);
		// Nothing changed: the copy taken first is not needed either.
		if(outcome.ok)
			QFile::remove(original);
		if(!outcome.ok)
		{
			*problem = outcome.error;
			return -1;
		}
		return 0;
	}

	// Back on the console, whole — or the console's own copy goes back.
	const qint64 size = QFileInfo(work).size();
	if(!remote.upload(work.toStdString(), remotePath, &why))
	{
		QFile::remove(work);
		std::string restoreError;
		remote.upload(original.toStdString(), remotePath, &restoreError);
		*problem = tr("it could not be written back (%1)").arg(QString::fromStdString(why));
		return -1;
	}
	// Read back and compared byte for byte: it is small, and a list of saves
	// that is not exactly the edited one must not stay on the console.
	bool whole = false;
	{
		const QString check = QDir(folder).filePath(QStringLiteral("savedata-check.db"));
		std::string checkError;
		if(remote.download(remotePath, check.toStdString(), &checkError))
		{
			QFile a(work);
			QFile b(check);
			whole = a.open(QIODevice::ReadOnly) && b.open(QIODevice::ReadOnly) && a.size() == size
				&& a.readAll() == b.readAll();
		}
		QFile::remove(check);
	}
	QFile::remove(work);
	if(!whole)
	{
		std::string restoreError;
		remote.upload(original.toStdString(), remotePath, &restoreError);
		logWarning("Saves: the console's list of saves did not go back whole; its own copy was put back.");
		*problem = tr("the edited list did not arrive whole, so the console's own was put back");
		return -1;
	}

	// The last few copies are enough.
	QStringList copies = QDir(folder).entryList({ QStringLiteral("savedata-2*.db") }, QDir::Files, QDir::Name);
	while(copies.size() > SaveVault::kVersionsKept)
		QFile::remove(QDir(folder).filePath(copies.takeFirst()));
	logInfo("Saves: added " + std::to_string(outcome.added) + " row(s) to user " + user
		+ "'s list of saves (" + std::to_string(outcome.repaired) + " no longer marked broken).");
	return outcome.added + outcome.repaired;
}

void SavesController::removeFromVault(const QStringList &keys)
{
	const std::vector<SaveInfo> chosen = pick(keys);
	run(tr("Deleting from the PC…"), [chosen](SaveRemote &, SaveVault &vault, std::vector<SaveInfo> &,
											 bool *error) -> QString {
		int done = 0;
		std::string why;
		for(const SaveInfo &save : chosen)
			if(save.inVault && vault.removeFromVault(save, &why))
				++done;
		*error = !why.empty();
		return why.empty() ? tr("%n save(s) deleted from the PC.", "", done)
						   : tr("Not everything was deleted: %1").arg(QString::fromStdString(why));
	});
}

QVariantList SavesController::resignConsoles() const
{
	QVariantList items;
	const Settings &settings = app_->settings();
	for(const ConsoleEntry &console : settings.consoles)
	{
		if(console.type != "ps5")
			continue;
		QVariantMap item;
		item[QStringLiteral("address")] = QString::fromStdString(console.address);
		item[QStringLiteral("name")] = QString::fromStdString(console.name.empty() ? console.address : console.name);
		item[QStringLiteral("active")] = console.address == settings.consoleAddress;
		item[QStringLiteral("ftp")] = app_->ftpAnswers(console.address);
		// The one in use first: it is the one offered.
		if(console.address == settings.consoleAddress)
			items.prepend(item);
		else
			items << item;
	}
	return items;
}

QString SavesController::helperPath()
{
	return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
		.filePath(QStringLiteral("helpers/") + QString::fromLatin1(garlic::kHelperName));
}

QVariantMap SavesController::resignHelper()
{
	// Checked once (its SHA-256: a quarter of a megabyte), and again before
	// each use.
	if(!helperChecked_)
	{
		helperChecked_ = true;
		const std::string kept = app_->settings().saveHelperFile;
		helperReady_ = !kept.empty() && garlic::helperFileValid(kept);
	}
	QVariantMap helper;
	helper[QStringLiteral("name")] = QString::fromLatin1(garlic::kHelperName);
	helper[QStringLiteral("license")] = QString::fromLatin1(garlic::kHelperLicense);
	helper[QStringLiteral("source")] = QString::fromLatin1(garlic::kHelperSource);
	helper[QStringLiteral("commit")] = QString::fromLatin1(garlic::kHelperCommit);
	helper[QStringLiteral("url")] = QString::fromLatin1(garlic::kHelperUrl);
	helper[QStringLiteral("sha256")] = QString::fromLatin1(garlic::kHelperSha256);
	helper[QStringLiteral("size")] = QString::fromStdString(humanBytes(garlic::kHelperSize));
	helper[QStringLiteral("ready")] = helperReady_;
	return helper;
}

void SavesController::appendResignLog(const QString &line)
{
	QMetaObject::invokeMethod(this, [this, line]() {
		resignLog_ << line;
		// The last lines are what matters; a runaway helper does not fill memory.
		while(resignLog_.size() > 500)
			resignLog_.removeFirst();
		emit resignLogChanged();
	}, Qt::QueuedConnection);
}

void SavesController::cancelResign()
{
	if(resigning_ || preparing_)
	{
		resignCancel_ = true;
		setProgress(tr("Stopping…"), progress_);
	}
}

QString SavesController::startHelperOn(const Console &ps5, const QString &helper, bool ready,
	const std::function<bool()> &stop, const std::function<void(const QString &)> &say)
{
	std::string why;
	if(!ready)
	{
		setProgress(tr("Downloading the save helper…"), 0.0);
		say(tr("Downloading %1 (%2, %3)…").arg(QString::fromLatin1(garlic::kHelperName),
			QString::fromLatin1(garlic::kHelperLicense), QString::fromLatin1(garlic::kHelperSource)));
		if(!garlic::downloadHelper(helper.toStdString(), stop, &why))
			return translateMessage(why);
		say(tr("Its size and SHA-256 are the expected ones."));
		QMetaObject::invokeMethod(this, [this, helper]() {
			app_->updateSettings([&helper](Settings &s) { s.saveHelperFile = helper.toStdString(); });
			helperChecked_ = true;
			helperReady_ = true;
			emit resignHelperChanged();
		}, Qt::QueuedConnection);
	}

	// A firmware it does not know: it would end at once, with no message. One
	// that runs already is used whatever this file says (its greeting may take
	// a moment: startHelper waits for it).
	setProgress(tr("Starting the save helper on %1…").arg(ps5.name), 0.02);
	const std::string host = ps5.address.toStdString();
	std::vector<uint8_t> file;
	const uint16_t knows = garlic::readHelperBytes(helper.toStdString(), &file) ? payloads::newestFirmware(file) : 0;
	const QString upTo = QString::fromStdString(firmwareText(knows));
	if(knows != 0 && ps5.ps5Firmware > knows
		&& !tcpProbe(host, garlic::kHelperPort, 3000) && !stop())
		return tr("This save helper knows firmware up to %1 and this PS5 has %2: it would not start, so it was not sent. "
				  "For now, use garlic-savemgr v2.0.20 or newer on the console (its page is on port 8082).")
			.arg(upTo, QString::fromStdString(firmwareText(ps5.ps5Firmware)));

	// Running on the PS5: sent to its ELF loader when it does not answer.
	bool started = false;
	if(!garlic::startHelper(host, helper.toStdString(), 30000, ps5.config.mayChange, stop,
		   [&say](const std::string &line) { say(QString::fromStdString(line)); }, &started, &why))
		return translateMessage(why) + (started && !stop() && knows != 0 && ps5.ps5Firmware == 0
				? QLatin1Char(' ') + tr("It knows firmware up to %1: on a newer one it does not start.").arg(upTo)
				: QString());
	say(started ? tr("The save helper started on %1.").arg(ps5.name)
				: tr("The save helper was already running on %1.").arg(ps5.name));
	return QString();
}

void SavesController::resign(const QStringList &keys, const QString &accountId, const QString &address, bool download)
{
	if(busy_)
		return;
	// The Account ID as the app keeps it (base64 of its 8 bytes in the
	// order param.sfo stores them) → those bytes in hex.
	const QByteArray bytes = QByteArray::fromBase64(accountId.trimmed().toLatin1());
	const std::string account = bytes.size() == 8 ? QString::fromLatin1(bytes.toHex()).toStdString() : std::string();
	if(!garlic::validAccountHex(account))
	{
		emit finished(tr("Not an Account ID: choose one of the app's or type one."), true);
		return;
	}
	const std::vector<SaveInfo> chosen = pick(keys);
	const Console ps5 = consoleAt(address);
	if(ps5.type != QLatin1String("ps5"))
	{
		emit finished(tr("Re-signing needs a jailbroken PS5 from the app's list."), true);
		return;
	}
	const QString kept = QString::fromStdString(app_->settings().saveHelperFile);
	const bool ready = resignHelper().value(QStringLiteral("ready")).toBool();
	if(!ready && !download)
	{
		emit finished(tr("The save helper is not on this PC yet."), true);
		return;
	}
	const QString helper = ready ? kept : helperPath();
	const QString accountName = psidName(accountId.trimmed(), app_->settings());
	const QString who = accountName.isEmpty() ? QString::fromStdString(SaveVault::psidOfAccountId(account)) : accountName;
	resignLog_.clear();
	emit resignLogChanged();
	resignCancel_ = false;
	resigning_ = true;
	run(tr("Re-signing for %1…").arg(who), [this, chosen, account, ps5, helper, ready, who](SaveRemote &,
		SaveVault &vault, std::vector<SaveInfo> &, bool *error) -> QString {
		const auto stop = [this]() { return resignCancel_.load() || autoStop_.load(); };
		const std::string host = ps5.address.toStdString();
		std::string why;

		// The helper: on this PC, checked (downloaded first when the user
		// agreed to it), and running on the PS5.
		const QString notStarted = startHelperOn(ps5, helper, ready, stop, [this](const QString &line) {
			appendResignLog(line);
		});
		if(!notStarted.isEmpty())
		{
			*error = true;
			return notStarted;
		}

		int done = 0;
		QStringList failed;
		QStringList skipped;
		for(size_t i = 0; i < chosen.size(); ++i)
		{
			if(stop())
				break;
			const SaveInfo &save = chosen[i];
			const QString name = QString::fromStdString(save.saveTitle.empty() ? save.dir : save.saveTitle);
			if(!save.inVault)
			{
				skipped << name;
				continue;
			}
			const double from = static_cast<double>(i) / chosen.size();
			const double span = 1.0 / chosen.size();
			const QString step = tr("Re-signing %1 for %2 (%3 of %4)…").arg(name, who).arg(i + 1).arg(chosen.size());
			setProgress(step, from);
			appendResignLog(step);
			garlic::ClientOptions options;
			options.cancel = stop;
			options.onLog = [this](const std::string &level, const std::string &text) {
				appendResignLog((level == "INFO" ? QString() : QString::fromStdString(level) + QStringLiteral(": "))
					+ QString::fromStdString(text));
			};
			auto shown = std::make_shared<double>(-1.0);
			options.onTransfer = [this, step, from, span, shown](bool sending, uint64_t sent, uint64_t total) {
				// Sending is the first half of the save's share, the result the second.
				const double part = total > 0 ? static_cast<double>(sent) / static_cast<double>(total) : 0.0;
				const double now = from + span * (sending ? part * 0.45 : 0.55 + part * 0.45);
				// Called for every piece: the page hears of each half percent.
				if(now - *shown < 0.005 && sent < total)
					return;
				*shown = now;
				setProgress(step, now);
			};
			const SaveVault::Resigner resigner = [&](const std::string &image, const std::string &key,
													 const std::string &outImage, const std::string &outKey,
													 std::string *problem) {
				const std::string work = joinPath(QFileInfo(QString::fromStdString(outImage)).path().toStdString(), ".work");
				const bool ok = garlic::resignPs4Save(host, garlic::kHelperPort, options, account, save.dir, image, key,
					work, outImage, outKey, problem);
				std::error_code ignored;
				std::filesystem::remove_all(std::filesystem::u8path(work), ignored);
				return ok;
			};
			SaveInfo copy;
			if(vault.resignCopy(save, account, resigner, &copy, &why))
			{
				++done;
				appendResignLog(tr("%1: a copy for %2 is in the vault.").arg(name, who));
			}
			else
			{
				failed << name + QStringLiteral(": ") + translateMessage(why);
				appendResignLog(failed.last());
			}
		}
		if(stop())
		{
			*error = true;
			return tr("Re-signing stopped: %n save(s) re-signed before.", "", done);
		}
		*error = !failed.isEmpty() || !skipped.isEmpty();
		QString message = failed.isEmpty() ? tr("%n save(s) re-signed for %1: they are in the vault under that "
			"account, ready to send to its console.", "", done).arg(who)
			: tr("%1 of %2 saves re-signed for %3. Not done: %4").arg(done).arg(chosen.size()).arg(who)
				  .arg(failed.join(QStringLiteral("; ")));
		if(!skipped.isEmpty())
			message += QStringLiteral(" ") + tr("Not in the vault, back them up first: %1")
				.arg(skipped.join(QStringLiteral(", ")));
		return message;
	});
}

void SavesController::linkAccount(const QString &user, const QString &accountId)
{
	app_->updateSettings([&](Settings &s) {
		if(accountId.isEmpty())
			s.saveAccountLinks.erase(user.toStdString());
		else
			s.saveAccountLinks[user.toStdString()] = accountId.toStdString();
	});
	// The names and PSIDs on the page come from the link.
	readWaits_ = busy_;
	refresh();
}

void SavesController::linkPsid(const QString &user, const QString &psidFolder)
{
	const QString folder = psidFolder.trimmed().toLower();
	const QString accountId = accountIdFromPsidFolder(folder);
	if(accountId.isEmpty() || user.isEmpty())
		return;
	app_->updateSettings([&](Settings &s) { s.saveAccountLinks[user.toStdString()] = accountId.toStdString(); });
	// The console being sent to knows it now.
	QVariantList users = target_.value(QStringLiteral("users")).toList();
	for(QVariant &entry : users)
	{
		QVariantMap item = entry.toMap();
		if(item.value(QStringLiteral("user")).toString() == user)
		{
			item[QStringLiteral("psidFolder")] = folder;
			item[QStringLiteral("linked")] = true;
			item[QStringLiteral("accountLabel")] = psidName(accountId, app_->settings());
			entry = item;
		}
	}
	target_[QStringLiteral("users")] = users;
	emit targetChanged();
	// A user of the console shown: its saves are filed under it now.
	for(const QVariant &entry : users_)
		if(entry.toMap().value(QStringLiteral("user")).toString() == user)
		{
			readWaits_ = busy_;
			refresh();
			break;
		}
}

// ── Details of a save, and the decrypted saves ─────────────────────────────

namespace {

QString detectedPlatformName(DetectedSavePlatform platform)
{
	switch(platform)
	{
		case DetectedSavePlatform::Ps4Confirmed: return QStringLiteral("ps4");
		case DetectedSavePlatform::Ps5Confirmed: return QStringLiteral("ps5");
		case DetectedSavePlatform::Unknown: return QStringLiteral("unknown");
		case DetectedSavePlatform::Ambiguous: return QStringLiteral("ambiguous");
		case DetectedSavePlatform::Corrupted: return QStringLiteral("corrupted");
		case DetectedSavePlatform::UnsupportedFormat: return QStringLiteral("unsupported");
	}
	return QStringLiteral("unknown");
}

QString signName(PlatformSign sign)
{
	switch(sign)
	{
		case PlatformSign::Ps4: return QStringLiteral("ps4");
		case PlatformSign::Ps5: return QStringLiteral("ps5");
		case PlatformSign::Neutral: return QStringLiteral("neutral");
		case PlatformSign::Damaged: return QStringLiteral("damaged");
		case PlatformSign::Unsupported: return QStringLiteral("unsupported");
	}
	return QStringLiteral("neutral");
}

// The detector names where each sign comes from in plain identifiers; these
// are the names the user reads.
QString signSource(const std::string &source)
{
	if(source == "image header")
		return SavesController::tr("Image header");
	if(source == "image size")
		return SavesController::tr("Image size");
	if(source == "sealed key")
		return SavesController::tr("Sealed key in the image");
	if(source == "key file")
		return SavesController::tr("Key file (.bin)");
	if(source == "PS5PARAM")
		return QStringLiteral("PS5PARAM");
	if(source == "param.sfo")
		return QStringLiteral("param.sfo");
	if(source == "param.sfo FORMAT")
		return QStringLiteral("param.sfo FORMAT");
	if(source == "param.sfo ACCOUNT_ID")
		return QStringLiteral("param.sfo ACCOUNT_ID");
	if(source == "title id")
		return SavesController::tr("Title ID");
	if(source == "console folder")
		return SavesController::tr("Folder kind");
	if(source == "chives.json")
		return QStringLiteral("chives.json");
	return QString::fromStdString(source);
}

// What the detector concluded, for QML: { platform, confidence, lean,
// summary, indicators: [{ source, says, strong, detail }] }.
QVariantMap platformItem(const SavePlatformResult &result)
{
	QVariantMap item;
	item[QStringLiteral("platform")] = detectedPlatformName(result.platform);
	item[QStringLiteral("confidence")] = result.confidence;
	item[QStringLiteral("lean")] = signName(result.lean);
	item[QStringLiteral("summary")] = translateMessage(result.summary);
	QVariantList indicators;
	for(const PlatformIndicator &indicator : result.indicators)
	{
		QVariantMap sign;
		sign[QStringLiteral("source")] = signSource(indicator.source);
		sign[QStringLiteral("says")] = signName(indicator.says);
		sign[QStringLiteral("strong")] = indicator.strong;
		sign[QStringLiteral("detail")] = translateMessage(indicator.detail);
		indicators << sign;
	}
	item[QStringLiteral("indicators")] = indicators;
	return item;
}

QString localPath(const QString &pathOrUrl)
{
	const QUrl url(pathOrUrl);
	return QDir::cleanPath(url.isLocalFile() ? url.toLocalFile() : pathOrUrl);
}

std::filesystem::path fsPath(const QString &path)
{
	return std::filesystem::u8path(path.toStdString());
}

// The param.sfo kept with a backup's listing data (its .meta folder), when
// there is one: the first small file there that starts as a param.sfo does.
std::vector<uint8_t> metaParamSfo(const QString &metaFolder)
{
	QDirIterator it(metaFolder, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
	while(it.hasNext())
	{
		const QString path = it.next();
		QFile file(path);
		if(file.size() > 1024 * 1024 || !file.open(QIODevice::ReadOnly))
			continue;
		const QByteArray data = file.readAll();
		if(data.startsWith(QByteArray("\0PSF", 4)))
			return std::vector<uint8_t>(data.begin(), data.end());
	}
	return {};
}

// A backup's stamp, as the vault names the folders of earlier ones.
bool isStamp(const QString &name)
{
	// "<YYYYMMDD-HHMMSS>", "-2"… for more in the same second, "-pc" for one
	// made on this PC (re-signed, or encrypted from a decrypted save).
	static const QRegularExpression pattern(QStringLiteral("^\\d{8}-\\d{6}(-\\d+)?(-pc(-\\d+)?)?$"));
	return pattern.match(name).hasMatch();
}

QString stampText(const QString &stamp)
{
	const QDateTime when = QDateTime::fromString(stamp, QStringLiteral("yyyyMMdd-HHmmss"));
	return when.isValid() ? when.toString(QStringLiteral("yyyy-MM-dd HH:mm")) : stamp;
}

QString latestModified(const std::vector<SaveFile> &files)
{
	std::string latest;
	for(const SaveFile &file : files)
		latest = std::max(latest, file.modified);
	return QString::fromStdString(latest);
}

QVariantMap location(const QString &where, const QString &label, const QString &path)
{
	QVariantMap item;
	item[QStringLiteral("where")] = where;
	item[QStringLiteral("label")] = label;
	item[QStringLiteral("path")] = path;
	return item;
}

// Everything "Details" shows of a save. Reads the start of its image and its
// key (the vault's copy, else the one on a USB drive of this PC).
QVariantMap saveDetails(const SaveInfo &save, const QString &root, const QString &key, const QString &owner)
{
	QVariantMap d;
	d[QStringLiteral("key")] = key;
	d[QStringLiteral("ready")] = true;
	d[QStringLiteral("game")] = QString::fromStdString(save.gameTitle.empty() ? save.titleId : save.gameTitle);
	d[QStringLiteral("titleId")] = QString::fromStdString(save.titleId);
	d[QStringLiteral("dir")] = QString::fromStdString(save.dir);
	d[QStringLiteral("saveTitle")] = QString::fromStdString(save.saveTitle.empty() ? save.dir : save.saveTitle);
	d[QStringLiteral("detail")] = QString::fromStdString(save.detail);
	d[QStringLiteral("platform")] = save.isPs5() ? QStringLiteral("ps5") : QStringLiteral("ps4");
	d[QStringLiteral("accountIdHex")] = QString::fromStdString(save.accountId);
	d[QStringLiteral("accountId")] = psidOf(save.accountId);
	d[QStringLiteral("psidFolder")] = QString::fromStdString(save.psid);
	d[QStringLiteral("owner")] = owner;
	d[QStringLiteral("consoleUser")] = QString::fromStdString(save.account);
	d[QStringLiteral("consoleSize")] = save.onConsole ? sizeText(save.consoleBytes()) : QString();
	d[QStringLiteral("vaultSize")] = save.inVault ? sizeText(save.vaultBytes()) : QString();
	d[QStringLiteral("usbSize")] = save.onUsb ? sizeText(save.usbBytes()) : QString();
	d[QStringLiteral("backedUpAt")] = QString::fromStdString(save.backedUpAt);
	d[QStringLiteral("consoleModified")] = latestModified(save.consoleFiles);
	d[QStringLiteral("versions")] = save.versions;
	// Made from a decrypted save: the console that encrypted it.
	d[QStringLiteral("encryptedBy")] = QString::fromStdString(save.encryptedBy);

	const QString top = save.isPs5() ? QStringLiteral("PS5") : QStringLiteral("PS4");
	const QString psid = QString::fromStdString(save.psid);
	const QString titleId = QString::fromStdString(save.titleId);
	const QString dir = QString::fromStdString(save.dir);
	const QString image = QDir(root).filePath(top + QStringLiteral("/SAVEDATA/") + psid + QLatin1Char('/') + titleId
		+ QLatin1Char('/') + dir);
	QString info = QDir(root).filePath(QStringLiteral(".vault"));
	if(save.isPs5())
		info += QStringLiteral("/PS5");
	info += QLatin1Char('/') + psid + QLatin1Char('/') + titleId + QLatin1Char('/') + dir;

	// The backups kept: the latest, then the earlier ones, newest first.
	QStringList backups;
	if(save.inVault)
	{
		if(!save.stamp.empty())
			backups << stampText(QString::fromStdString(save.stamp));
		else if(!save.backedUpAt.empty())
			backups << QString::fromStdString(save.backedUpAt);
		QStringList names;
		for(const QString &name : QDir(info).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
			if(isStamp(name))
				names << name;
		// Newest first, by when they were made (the "-pc" mark aside).
		std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
			const QString x = QString(a).remove(QStringLiteral("-pc"));
			const QString y = QString(b).remove(QStringLiteral("-pc"));
			return x.left(15) != y.left(15) ? x.left(15) > y.left(15) : x.size() != y.size() ? x.size() > y.size() : x > y;
		});
		for(const QString &name : names)
			backups << (name.contains(QStringLiteral("-pc"))
					? SavesController::tr("%1 (made on this PC)").arg(stampText(name.left(15)))
					: stampText(name.left(15)));
	}
	d[QStringLiteral("backups")] = backups;

	// Where it is.
	QVariantList where;
	if(save.onConsole && !save.account.empty())
	{
		const std::string folder = save.isPs5() ? SaveVault::consoleProsperoDir(save.account, save.titleId)
												: SaveVault::consoleSaveDir(save.account, save.titleId);
		where << location(QStringLiteral("console"), SavesController::tr("On the console"),
			QString::fromStdString(folder) + QStringLiteral("/sdimg_") + dir);
	}
	const bool inVault = save.inVault && !psid.isEmpty() && QFileInfo(image).isFile();
	if(inVault)
		where << location(QStringLiteral("vault"), SavesController::tr("In the vault on this PC"),
			QDir::toNativeSeparators(image));
	if(save.onUsb)
		where << location(QStringLiteral("usb"), save.usbOnConsole ? SavesController::tr("On the console's USB drive")
																   : SavesController::tr("On a USB drive of this PC"),
			QString::fromStdString(save.usbFolder) + QLatin1Char('/') + dir);
	d[QStringLiteral("locations")] = where;

	// What its files say: the vault's copy, else the USB drive's on this PC.
	SavePlatformInputs inputs;
	inputs.titleId = save.titleId;
	inputs.folderKind = save.isPs5() ? SaveFolderKind::SavedataProspero : SaveFolderKind::Savedata;
	QString readFrom;
	if(inVault)
	{
		readFrom = QStringLiteral("vault");
		inputs.imagePath = image.toStdString();
		if(!save.isPs5())
			inputs.companionKeyPath = (image + QStringLiteral(".bin")).toStdString();
	}
	else if(save.onUsb && !save.usbOnConsole)
	{
		const QString usbImage = QDir(QString::fromStdString(save.usbFolder)).filePath(dir);
		if(QFileInfo(usbImage).isFile())
		{
			readFrom = QStringLiteral("usb");
			inputs.imagePath = usbImage.toStdString();
			inputs.companionKeyPath = (usbImage + QStringLiteral(".bin")).toStdString();
		}
	}
	inputs.paramSfo = metaParamSfo(QDir(info).filePath(QStringLiteral(".meta")));
	d[QStringLiteral("readFrom")] = readFrom;
	d[QStringLiteral("hasParamSfo")] = !inputs.paramSfo.empty();
	d[QStringLiteral("detection")] = platformItem(SavePlatformDetector::detect(inputs));

	// The sealed key: the PS4's .bin beside the image, or inside a PS5 image.
	QVariantMap sealed;
	if(!inputs.imagePath.empty())
	{
		SealedKeyInfo keyInfo;
		std::string why;
		const bool ok = save.isPs5() ? readEmbeddedSealedKey(inputs.imagePath, &keyInfo, &why)
									 : readSealedKeyFile(inputs.companionKeyPath, &keyInfo, &why);
		sealed[QStringLiteral("ok")] = ok;
		sealed[QStringLiteral("where")] = save.isPs5() ? SavesController::tr("inside the image, at 0x800")
													   : SavesController::tr("%1.bin, beside the image").arg(dir);
		if(ok)
		{
			sealed[QStringLiteral("keyset")] = keyInfo.keysetVersion;
			sealed[QStringLiteral("minimumFirmware")] = QString::fromStdString(keyInfo.minimumPs4Firmware);
			sealed[QStringLiteral("reservedBytesSet")] = keyInfo.reservedBytesSet;
		}
		else
		{
			sealed[QStringLiteral("error")] = translateMessage(why);
		}
	}
	d[QStringLiteral("sealedKey")] = sealed;
	return d;
}

// Why a folder cannot be called `name` (on any system the vault may be
// copied to); "" when it can.
QString folderNameProblem(const QString &name)
{
	const QString n = name.trimmed();
	if(n.isEmpty())
		return SavesController::tr("Give the folder a name.");
	if(n.size() > 120)
		return SavesController::tr("That name is too long.");
	if(n.startsWith(QLatin1Char('.')) || n.endsWith(QLatin1Char('.')))
		return SavesController::tr("A folder name cannot start or end with a dot.");
	for(const QChar c : n)
		if(c.unicode() < 32 || QStringLiteral("/\\:*?\"<>|").contains(c))
			return SavesController::tr("A folder name cannot hold any of / \\ : * ? \" < > |");
	// The names Windows keeps for devices, with or without an extension.
	static const QRegularExpression reserved(QStringLiteral("^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\\..*)?$"),
		QRegularExpression::CaseInsensitiveOption);
	if(reserved.match(n).hasMatch())
		return SavesController::tr("Windows keeps that name for itself: choose another.");
	return QString();
}

// `base` made into a folder name not yet used in `root`.
QString freeName(const QString &root, const QString &base)
{
	QString name = base.trimmed();
	for(QChar &c : name)
		if(c.unicode() < 32 || QStringLiteral("/\\:*?\"<>|").contains(c))
			c = QLatin1Char('_');
	while(name.startsWith(QLatin1Char('.')))
		name.remove(0, 1);
	while(name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
		name.chop(1);
	if(name.isEmpty() || !folderNameProblem(name).isEmpty())
		name = QStringLiteral("Save");
	name = name.left(100);
	QString candidate = name;
	for(int n = 2; QFileInfo::exists(QDir(root).filePath(candidate)); ++n)
		candidate = QStringLiteral("%1 (%2)").arg(name).arg(n);
	return candidate;
}

// Whether `folder` is one of the folders right inside `root`.
bool directlyIn(const QString &root, const QString &folder)
{
	const QFileInfo info(folder);
	return !info.fileName().isEmpty() && QDir::cleanPath(info.absolutePath()) == QDir::cleanPath(QDir(root).absolutePath());
}

QVariantList listDecryptedIn(const QString &root, const Settings &settings)
{
	QVariantList items;
	QDir dir(root);
	const QStringList names = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks,
		QDir::Name | QDir::IgnoreCase);
	for(const QString &name : names)
	{
		const QString folder = dir.filePath(name);
		QVariantMap item;
		item[QStringLiteral("folder")] = folder;
		item[QStringLiteral("name")] = name;
		item[QStringLiteral("modified")] = QFileInfo(folder).lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
		DecryptedSaveInfo info;
		std::string why;
		const bool ok = inspectDecryptedSave(folder.toStdString(), &info, &why);
		item[QStringLiteral("ok")] = ok;
		item[QStringLiteral("error")] = ok ? QString() : translateMessage(why);
		item[QStringLiteral("titleId")] = QString::fromStdString(info.titleId);
		item[QStringLiteral("title")] = QString::fromStdString(info.mainTitle);
		item[QStringLiteral("subTitle")] = QString::fromStdString(info.subTitle);
		item[QStringLiteral("detail")] = QString::fromStdString(info.detail);
		item[QStringLiteral("saveDirectory")] = QString::fromStdString(info.saveDirectory);
		const QString accountId = psidOf(info.accountIdHex);
		item[QStringLiteral("accountIdHex")] = QString::fromStdString(info.accountIdHex);
		item[QStringLiteral("accountId")] = accountId;
		item[QStringLiteral("accountName")] = psidName(accountId, settings);
		item[QStringLiteral("psidFolder")] = info.accountIdHex.empty() ? QString()
			: QString::fromStdString(SaveVault::psidOfAccountId(info.accountIdHex));
		item[QStringLiteral("accountFormat")] = info.accountFormat == SfoAccountFormat::Ps4Integer ? QStringLiteral("ps4")
			: info.accountFormat == SfoAccountFormat::Ps5Binary ? QStringLiteral("ps5")
			: info.accountFormat == SfoAccountFormat::Missing ? QStringLiteral("missing") : QStringLiteral("unexpected");
		item[QStringLiteral("detection")] = platformItem(info.platform);
		item[QStringLiteral("hasKeystone")] = info.hasKeystone;
		item[QStringLiteral("hasIcon")] = info.hasIcon;
		item[QStringLiteral("hasChivesJson")] = info.hasChivesJson;
		const QString icon = QDir(folder).filePath(QStringLiteral("sce_sys/icon0.png"));
		item[QStringLiteral("icon")] = info.hasIcon ? QUrl::fromLocalFile(icon) : QUrl();
		item[QStringLiteral("size")] = ok ? QString::fromStdString(humanBytes(static_cast<int64_t>(info.totalBytes)))
										  : QString();
		item[QStringLiteral("files")] = static_cast<double>(info.fileCount);
		QStringList notes;
		for(const std::string &note : info.notes)
			notes << translateMessage(note);
		item[QStringLiteral("notes")] = notes;
		// A PS4 save's PARAMS block: the user id and console tie Apollo
		// rewrites. Only then can those be patched too.
		bool hasParams = false;
		QString userId;
		if(ok)
		{
			QFile sfoFile(QDir(folder).filePath(QStringLiteral("sce_sys/param.sfo")));
			if(sfoFile.size() <= 1024 * 1024 && sfoFile.open(QIODevice::ReadOnly))
			{
				const QByteArray data = sfoFile.readAll();
				SfoEditor sfo;
				SaveParamsInfo params;
				if(sfo.load(std::vector<uint8_t>(data.begin(), data.end())) && readSaveParams(sfo, &params))
				{
					hasParams = true;
					userId = QStringLiteral("%1").arg(params.userId, 8, 16, QLatin1Char('0'));
				}
			}
		}
		item[QStringLiteral("hasParams")] = hasParams;
		item[QStringLiteral("userId")] = userId;
		items << item;
	}
	return items;
}

} // namespace

void SavesController::showDetails(const QString &key)
{
	QVariantMap pending;
	pending[QStringLiteral("key")] = key;
	pending[QStringLiteral("ready")] = false;
	details_ = pending;
	emit detailsChanged();
	const std::vector<SaveInfo> picked = pick({ key });
	if(picked.empty())
	{
		details_[QStringLiteral("ready")] = true;
		details_[QStringLiteral("error")] = tr("This save is no longer in the list: read the console again.");
		emit detailsChanged();
		return;
	}
	const SaveInfo save = picked.front();
	// Its owner as the list names it.
	const QString psid = psidOf(save.accountId);
	QString owner = psidName(psid, app_->settings());
	if(owner.isEmpty() && !save.psid.empty())
		owner = psidName(accountIdFromPsidFolder(QString::fromStdString(save.psid)), app_->settings());
	// The previous read only takes the start of two files.
	if(detailsWorker_.joinable())
		detailsWorker_.join();
	const QString root = vaultFolder();
	detailsWorker_ = std::thread([this, life = lifeline_, save, root, key, owner]() {
		const QVariantMap result = saveDetails(save, root, key, owner);
		life->post([this, result]() {
			// Only the save still asked about.
			if(details_.value(QStringLiteral("key")) != result.value(QStringLiteral("key")))
				return;
			details_ = result;
			emit detailsChanged();
		});
	});
}

QString SavesController::decryptedFolder() const
{
	return QDir(vaultFolder()).filePath(QStringLiteral("Decrypted"));
}

void SavesController::runDecrypted(const QString &what, DecryptedJob job)
{
	if(decryptedBusy_)
	{
		if(job)
			emit finished(tr("Another action on the decrypted saves is under way: wait for it to end."), true);
		return;
	}
	decryptedBusy_ = true;
	decryptedStatus_ = what;
	emit decryptedBusyChanged();
	if(decryptedWorker_.joinable())
		decryptedWorker_.join();
	const QString root = decryptedFolder();
	const Settings settings = app_->settings();
	decryptedWorker_ = std::thread([this, life = lifeline_, job, root, settings]() {
		QString message;
		bool error = false;
		if(job)
			message = job(&error);
		const QVariantList list = listDecryptedIn(root, settings);
		life->post([this, list, message, error]() {
			decrypted_ = list;
			decryptedBusy_ = false;
			decryptedStatus_.clear();
			emit decryptedBusyChanged();
			emit decryptedChanged();
			if(!message.isEmpty())
				emit finished(message, error);
		});
	});
}

void SavesController::refreshDecrypted()
{
	runDecrypted(tr("Reading the decrypted saves…"), nullptr);
}

QString SavesController::freeDecryptedName(const QString &base) const
{
	return freeName(decryptedFolder(), base);
}

QString SavesController::decryptedNameProblem(const QString &name) const
{
	const QString problem = folderNameProblem(name);
	if(!problem.isEmpty())
		return problem;
	if(QFileInfo::exists(QDir(decryptedFolder()).filePath(name.trimmed())))
		return tr("A folder of that name is already there.");
	return QString();
}

void SavesController::addDecrypted(const QString &source)
{
	const QString from = localPath(source);
	const QString root = decryptedFolder();
	runDecrypted(tr("Adding a decrypted save…"), [this, from, root](bool *error) -> QString {
		DecryptedSaveInfo info;
		std::string why;
		if(!inspectDecryptedSave(from.toStdString(), &info, &why))
		{
			*error = true;
			return tr("Not added: %1").arg(translateMessage(why));
		}
		QDir().mkpath(root);
		const QString name = freeName(root, QFileInfo(from).fileName());
		DecryptedSaveLimits limits;
		limits.cancel = [this]() { return autoStop_.load(); };
		if(!duplicateDecryptedSave(from.toStdString(), QDir(root).filePath(name).toStdString(), &why, limits))
		{
			*error = true;
			return tr("Not added: %1").arg(translateMessage(why));
		}
		logInfo("Saves: decrypted save added from " + from.toStdString() + " as " + name.toStdString() + ".");
		return tr("Added to the decrypted saves as “%1”. The folder it came from was only read.").arg(name);
	});
}

void SavesController::duplicateDecrypted(const QString &folder, const QString &name)
{
	const QString problem = decryptedNameProblem(name);
	if(!problem.isEmpty())
	{
		emit finished(problem, true);
		return;
	}
	const QString target = QDir(decryptedFolder()).filePath(name.trimmed());
	runDecrypted(tr("Duplicating…"), [this, folder, target](bool *error) -> QString {
		std::string why;
		DecryptedSaveLimits limits;
		limits.cancel = [this]() { return autoStop_.load(); };
		if(!duplicateDecryptedSave(folder.toStdString(), target.toStdString(), &why, limits))
		{
			*error = true;
			return tr("Not duplicated: %1").arg(translateMessage(why));
		}
		return tr("Duplicated as “%1”; the original was not touched.").arg(QFileInfo(target).fileName());
	});
}

void SavesController::resignDecrypted(const QString &folder, const QString &accountId, const QString &name,
	const QVariantMap &options)
{
	// The Account ID as the app keeps it (base64 of its 8 bytes in the order
	// param.sfo stores them) → those bytes in hex.
	const QByteArray bytes = QByteArray::fromBase64(accountId.trimmed().toLatin1());
	if(bytes.size() != 8)
	{
		emit finished(tr("Not an Account ID: choose one of the app's or type one."), true);
		return;
	}
	const QString problem = decryptedNameProblem(name);
	if(!problem.isEmpty())
	{
		emit finished(problem, true);
		return;
	}
	OfflineResignRequest request;
	request.accountIdHex = QString::fromLatin1(bytes.toHex()).toStdString();
	const QString userText = options.value(QStringLiteral("userId")).toString().trimmed();
	if(!userText.isEmpty())
	{
		bool ok = false;
		request.userId = userText.toUInt(&ok, 16);
		if(!ok || request.userId == 0)
		{
			emit finished(tr("Not a console user id: 8 hexadecimal digits are needed (as 1a2b3c4d)."), true);
			return;
		}
	}
	const QString psidText = options.value(QStringLiteral("psid")).toString().trimmed();
	if(!psidText.isEmpty())
	{
		if(!parseOpenPsidHex(psidText.toStdString(), &request.psid))
		{
			emit finished(tr("Not a console ID (OpenPSID): 32 hexadecimal digits are needed."), true);
			return;
		}
		request.setPsid = true;
	}
	request.copyTitleId = options.value(QStringLiteral("copyTitleId")).toBool();
	const QString target = QDir(decryptedFolder()).filePath(name.trimmed());
	const QString who = psidName(accountId.trimmed(), app_->settings());
	runDecrypted(tr("Re-signing the metadata of a decrypted save…"), [this, life = lifeline_, folder, target, request,
		who](bool *error) -> QString {
		DecryptedSaveLimits limits;
		limits.cancel = [this]() { return autoStop_.load(); };
		const OfflineResignResult result = resignDecryptedSaveCopy(folder.toStdString(), target.toStdString(), request,
			limits);
		QVariantMap item;
		item[QStringLiteral("ok")] = result.ok;
		item[QStringLiteral("folder")] = target;
		item[QStringLiteral("name")] = QFileInfo(target).fileName();
		item[QStringLiteral("source")] = QFileInfo(folder).fileName();
		item[QStringLiteral("who")] = who;
		// Never "re-signed" alone: the notice says what was and what was not done.
		item[QStringLiteral("message")] = result.ok ? translateMessage(result.message.empty() ? kOfflineResignNotice
																							  : result.message)
													: QString();
		item[QStringLiteral("fullResign")] = result.fullResign;
		item[QStringLiteral("needsConsoleEncryption")] = result.needsConsoleEncryption;
		item[QStringLiteral("accountBefore")] = QString::fromStdString(result.accountIdBefore);
		item[QStringLiteral("accountAfter")] = QString::fromStdString(result.accountIdAfter);
		QStringList changed;
		for(const std::string &field : result.changed)
			changed << QString::fromStdString(field);
		item[QStringLiteral("changed")] = changed;
		item[QStringLiteral("error")] = result.ok ? QString() : translateMessage(result.error);
		logInfo("Saves: offline re-sign of " + folder.toStdString() + " into " + target.toStdString() + ": "
			+ (result.ok ? "metadata only, done" : "failed: " + result.error) + ".");
		life->post([this, item]() { emit decryptedResigned(item); });
		// The dialog shows the outcome; a notice only for a failure.
		*error = !result.ok;
		return result.ok ? QString() : tr("Not re-signed: %1").arg(translateMessage(result.error));
	});
}

void SavesController::prepareDecrypted(const QString &folder, const QString &accountId, const QString &ps5Address,
	bool download, const QString &sendTo)
{
	if(busy_)
	{
		emit finished(tr("Another action on the saves is under way: wait for it to end."), true);
		return;
	}
	if(decryptedBusy_)
	{
		emit finished(tr("Another action on the decrypted saves is under way: wait for it to end."), true);
		return;
	}
	if(!directlyIn(decryptedFolder(), folder))
		return;
	// The Account ID as the app keeps it (base64 of its 8 bytes in the
	// order param.sfo stores them) → those bytes in hex.
	const QByteArray bytes = QByteArray::fromBase64(accountId.trimmed().toLatin1());
	const std::string account = bytes.size() == 8 ? QString::fromLatin1(bytes.toHex()).toStdString() : std::string();
	if(!garlic::validAccountHex(account))
	{
		emit finished(tr("Not an Account ID: choose one of the app's or type one."), true);
		return;
	}
	// Said before anything starts: without a PS5 there is nothing to encrypt
	// it with, and a PC cannot.
	const Console ps5 = consoleAt(ps5Address);
	if(ps5.type != QLatin1String("ps5"))
	{
		emit finished(tr("Preparing a save for use needs a jailbroken PS5 from the app's list: only a console can "
			"encrypt a save, and a PS4 cannot do it here."), true);
		return;
	}
	const QString kept = QString::fromStdString(app_->settings().saveHelperFile);
	const bool ready = resignHelper().value(QStringLiteral("ready")).toBool();
	if(!ready && !download)
	{
		emit finished(tr("The save helper is not on this PC yet."), true);
		return;
	}
	const QString helper = ready ? kept : helperPath();
	const bool sending = !sendTo.isEmpty();
	const Console to = sending ? consoleAt(sendTo) : Console();
	if(sending && to.address.isEmpty())
	{
		emit finished(tr("That console is not in the app's list."), true);
		return;
	}
	const bool elsewhere = sending && to.address != source();
	const QString scratch = QDir(vaultFolder()).filePath(QStringLiteral(".cache/owners"));
	const QString work = QDir(vaultFolder()).filePath(QStringLiteral(".cache/prepare/")
		+ QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz")));
	const QString accountName = psidName(accountId.trimmed(), app_->settings());
	const QString who = accountName.isEmpty() ? QString::fromStdString(SaveVault::psidOfAccountId(account)) : accountName;
	// Who did the encrypting, as the vault and the notice say it.
	const QString encryptedBy = ps5.name == ps5.address ? ps5.address
		: QStringLiteral("%1 (%2)").arg(ps5.name, ps5.address);

	resignCancel_ = false;
	preparing_ = true;
	prepareStep_ = 0;
	emit prepareStepChanged();
	run(tr("Preparing…"), [this, life = lifeline_, folder, account, ps5, helper, ready, sending, to, elsewhere, scratch,
		work, who, encryptedBy](SaveRemote &here, SaveVault &vault, std::vector<SaveInfo> &, bool *error) -> QString {
		const auto stop = [this]() { return resignCancel_.load() || autoStop_.load(); };
		QVariantMap outcome;
		outcome[QStringLiteral("ok")] = false;
		outcome[QStringLiteral("encryptedBy")] = encryptedBy;
		outcome[QStringLiteral("who")] = who;
		outcome[QStringLiteral("sent")] = false;
		const auto step = [this](int index, const QString &status, double fraction) {
			setProgress(status, fraction);
			QMetaObject::invokeMethod(this, [this, index]() {
				prepareStep_ = index;
				emit prepareStepChanged();
			}, Qt::QueuedConnection);
		};
		// The way out: the work folder goes, the dialog hears how it went.
		// Nothing for the notice: the dialog says it.
		const auto finish = [&](const QString &problem) -> QString {
			std::error_code ignored;
			std::filesystem::remove_all(fsPath(work), ignored);
			// Its parent too, once nothing else is in it.
			std::filesystem::remove(fsPath(work).parent_path(), ignored);
			if(!problem.isEmpty())
			{
				*error = true;
				outcome[QStringLiteral("error")] = problem;
				logWarning("Saves: preparing " + folder.toStdString() + " for use stopped: " + problem.toStdString());
			}
			life->post([this, outcome]() { emit prepared(outcome); });
			return QString();
		};
		const auto say = [](const QString &line) { logInfo("Saves: prepare: " + line.toStdString()); };

		// 1. Preparing: what the folder is, and a copy whose param.sfo names
		// the account (the original folder is only read).
		step(0, tr("Preparing…"), 0.0);
		DecryptedSaveInfo info;
		std::string why;
		if(!inspectDecryptedSave(folder.toStdString(), &info, &why))
			return finish(translateMessage(why));
		const QString title = QString::fromStdString(info.subTitle.empty() ? info.mainTitle : info.subTitle);
		outcome[QStringLiteral("title")] = title.isEmpty() ? QFileInfo(folder).fileName() : title;
		const std::string dir = info.saveDirectory;
		if(dir.empty() || dir.find_first_of("/\\") != std::string::npos || dir.front() == '.')
			return finish(tr("Its param.sfo does not say the save's folder name (SAVEDATA_DIRECTORY): a console "
				"would not know where to put it."));
		if(info.titleId.empty())
			return finish(tr("Its param.sfo does not say which game it is of (TITLE_ID)."));
		// The title id becomes a folder of the vault: only a real one.
		if(!SaveVault::validTitleId(info.titleId))
			return finish(tr("Its param.sfo names the game “%1”, which is not a title id (four capital letters and "
				"five digits, as CUSA00001): it is not used.").arg(QString::fromStdString(info.titleId)));
		// A folder whose own signs disagree, or that is damaged, is not sent
		// to be encrypted: what came back could not be checked against it.
		if(info.platform.platform == DetectedSavePlatform::Corrupted
			|| info.platform.platform == DetectedSavePlatform::Ambiguous)
			return finish(tr("This decrypted save is damaged or its signs disagree on whether it is a PS4 or a PS5 "
				"save (%1): it is not encrypted.").arg(translateMessage(info.platform.summary)));
		const std::string copy = QDir(work).filePath(QStringLiteral("save")).toStdString();
		QDir().mkpath(work);
		OfflineResignRequest request;
		request.accountIdHex = account;
		DecryptedSaveLimits limits;
		limits.cancel = stop;
		const OfflineResignResult resigned = resignDecryptedSaveCopy(folder.toStdString(), copy, request, limits);
		if(!resigned.ok)
			return finish(translateMessage(resigned.error));
		say(QStringLiteral("copy re-signed offline for account %1 (%2).")
				.arg(QString::fromStdString(account), QString::fromStdString(resigned.accountIdBefore)));
		// Its size: param.sfo's SAVEDATA_BLOCKS when it has them (the helper
		// reads them so too, worker.c:1082-1087), else from the files.
		int64_t blocks = 0;
		{
			std::vector<uint8_t> data;
			QFile sfoFile(QDir(QString::fromStdString(copy)).filePath(QStringLiteral("sce_sys/param.sfo")));
			Sfo sfo;
			if(sfoFile.open(QIODevice::ReadOnly) && sfoFile.size() <= 1024 * 1024)
			{
				const QByteArray raw = sfoFile.readAll();
				data.assign(raw.begin(), raw.end());
			}
			if(sfo.parse(data))
				if(const SfoEntry *entry = sfo.find("SAVEDATA_BLOCKS"))
					if(entry->value.size() >= 4)
						blocks = static_cast<int64_t>(entry->value[0]) | (static_cast<int64_t>(entry->value[1]) << 8)
							| (static_cast<int64_t>(entry->value[2]) << 16) | (static_cast<int64_t>(entry->value[3]) << 24);
		}
		if(blocks <= 0)
			blocks = garlic::saveBlocksFor(info.totalBytes);
		say(QStringLiteral("%1/%2, %3 file(s), %4 bytes, %5 blocks asked for.")
				.arg(QString::fromStdString(info.titleId), QString::fromStdString(dir))
				.arg(info.fileCount).arg(info.totalBytes).arg(blocks));
		if(stop())
			return finish(tr("Stopped."));

		// 2. Encrypting, on the PS5: the helper there makes the save.
		step(1, tr("Encrypting…"), 0.05);
		const QString notStarted = startHelperOn(ps5, helper, ready, stop, say);
		if(!notStarted.isEmpty())
			return finish(notStarted);
		setProgress(tr("Encrypting…"), 0.1);
		garlic::ClientOptions options;
		options.cancel = stop;
		auto shown = std::make_shared<double>(-1.0);
		options.onTransfer = [this, shown](bool sendingFiles, uint64_t done, uint64_t total) {
			const double part = total > 0 ? static_cast<double>(done) / static_cast<double>(total) : 0.0;
			const double now = 0.1 + (sendingFiles ? part * 0.35 : 0.4 + part * 0.3);
			if(now - *shown < 0.005 && done < total)
				return;
			*shown = now;
			setProgress(tr("Encrypting…"), now);
		};
		const std::string outDir = QDir(work).filePath(QStringLiteral("encrypted")).toStdString();
		QDir().mkpath(QString::fromStdString(outDir));
		garlic::EncryptedSave encrypted;
		if(!garlic::encryptDecryptedSave(ps5.address.toStdString(), garlic::kHelperPort, options, copy, dir, blocks,
			   account, QDir(work).filePath(QStringLiteral("job")).toStdString(), outDir, &encrypted, &why))
			return finish(stop() ? tr("Stopped.") : translateMessage(why));
		// The helper decides from the save's own param.sfo. What it made must
		// be what the folder is: a confirmed reading of the folder, and the
		// game's title id (CUSA… a PS4 game, PPSA… a PS5 game), must not say
		// the other kind. Otherwise nothing is kept: the files it sent back go
		// with the work folder.
		{
			const char *made = encrypted.ps4 ? "PS4" : "PS5";
			const bool folderDisagrees = (info.platform.isPs4() && !encrypted.ps4)
				|| (info.platform.isPs5() && encrypted.ps4);
			const PlatformSign sign = SavePlatformDetector::titleIdSign(info.titleId);
			const bool titleDisagrees = (sign == PlatformSign::Ps4 && !encrypted.ps4)
				|| (sign == PlatformSign::Ps5 && encrypted.ps4);
			if(folderDisagrees || titleDisagrees)
			{
				logWarning("Saves: " + folder.toStdString() + " is a " + (encrypted.ps4 ? "PS5" : "PS4") + " save by "
					+ (folderDisagrees ? "its own files" : "its title id " + info.titleId) + ", and the helper made a "
					+ made + " one: not kept.");
				return finish(folderDisagrees
						? tr("The PS5's save helper made a %1 save, but this decrypted save is a %2 save by its own "
							 "files: the result was not kept.").arg(QString::fromLatin1(made),
							 QString::fromLatin1(encrypted.ps4 ? "PS5" : "PS4"))
						: tr("The PS5's save helper made a %1 save, but the title id %2 is of a %3 game: the result "
							 "was not kept.").arg(QString::fromLatin1(made), QString::fromStdString(info.titleId),
							 QString::fromLatin1(encrypted.ps4 ? "PS5" : "PS4")));
			}
		}

		// 3. Into the vault, as the latest backup of that save of the account.
		step(2, tr("Keeping it in the vault…"), 0.75);
		SaveVault::EncryptedImport import;
		import.platform = encrypted.ps4 ? SavePlatform::Ps4 : SavePlatform::Ps5;
		import.psid = SaveVault::psidOfAccountId(account);
		import.titleId = info.titleId;
		import.dir = dir;
		import.image = encrypted.image;
		import.key = encrypted.key;
		import.decryptedFolder = copy;
		import.encryptedBy = encryptedBy.toStdString();
		SaveInfo made;
		if(!vault.importEncrypted(import, &made, &why))
			return finish(translateMessage(why));
		outcome[QStringLiteral("ok")] = true;
		outcome[QStringLiteral("platform")] = encrypted.ps4 ? QStringLiteral("ps4") : QStringLiteral("ps5");
		outcome[QStringLiteral("versions")] = made.versions;
		logInfo("Saves: " + folder.toStdString() + " prepared for use: encrypted by " + encryptedBy.toStdString()
			+ ", kept as " + made.key() + ".");

		// 4. Sending, as "Send to" sends a save of the vault.
		if(sending && !stop())
		{
			step(3, tr("Sending…"), 0.85);
			bool sendError = false;
			const QString sent = sendSaves(here, vault, { made }, to, elsewhere, scratch, &sendError);
			outcome[QStringLiteral("sent")] = !sendError;
			outcome[QStringLiteral("sendTo")] = to.name;
			outcome[QStringLiteral("sendMessage")] = sent;
			*error = sendError;
		}
		step(4, QString(), 1.0);
		return finish(QString());
	});
}

void SavesController::renameDecrypted(const QString &folder, const QString &name)
{
	const QString root = decryptedFolder();
	if(!directlyIn(root, folder))
		return;
	const QString problem = decryptedNameProblem(name);
	if(!problem.isEmpty())
	{
		emit finished(problem, true);
		return;
	}
	const QString target = QDir(root).filePath(name.trimmed());
	runDecrypted(tr("Renaming…"), [folder, target](bool *error) -> QString {
		std::error_code why;
		std::filesystem::rename(fsPath(folder), fsPath(target), why);
		*error = static_cast<bool>(why);
		return why ? tr("Not renamed: %1").arg(QString::fromStdString(why.message()))
				   : tr("Renamed to “%1”.").arg(QFileInfo(target).fileName());
	});
}

void SavesController::deleteDecrypted(const QString &folder)
{
	// Only a folder of the Decrypted folder, never anything else.
	if(!directlyIn(decryptedFolder(), folder) || QFileInfo(folder).isSymLink())
		return;
	runDecrypted(tr("Deleting…"), [folder](bool *error) -> QString {
		// remove_all takes a link away without following it.
		std::error_code why;
		std::filesystem::remove_all(fsPath(folder), why);
		*error = static_cast<bool>(why);
		return why ? tr("Not everything was deleted: %1").arg(QString::fromStdString(why.message()))
				   : tr("“%1” deleted from the PC.").arg(QFileInfo(folder).fileName());
	});
}

void SavesController::openDecrypted(const QString &folder) const
{
	const QString path = folder.isEmpty() ? decryptedFolder() : folder;
	QDir().mkpath(path);
	QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void SavesController::exportDecrypted(const QString &folder, const QString &destination)
{
	const QString to = localPath(destination);
	if(to.isEmpty())
		return;
	runDecrypted(tr("Exporting…"), [this, folder, to](bool *error) -> QString {
		const QString target = QDir(to).filePath(freeName(to, QFileInfo(folder).fileName()));
		std::string why;
		DecryptedSaveLimits limits;
		limits.cancel = [this]() { return autoStop_.load(); };
		if(!duplicateDecryptedSave(folder.toStdString(), target.toStdString(), &why, limits))
		{
			*error = true;
			return tr("Not exported: %1").arg(translateMessage(why));
		}
		return tr("Exported to %1.").arg(QDir::toNativeSeparators(target));
	});
}

} // namespace orbislink
