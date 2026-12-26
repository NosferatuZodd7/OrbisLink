// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/games_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/library/console_library.h"
#include "orbislink/library/folder_package.h"
#include "orbislink/net/http_client.h"
#include "orbislink/pkg/pkg_inspector.h"
#include "orbislink/pkg/pkg_parts.h"
#include "orbislink/library/archive_set.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/archive_tool.h"
#include "orbislink/qt/translate_message.h"
#include "orbislink/settings/settings_store.h"

#ifdef ORBISLINK_HAS_FPKG
#include "orbislink/fpkg/classic_converter.h"
#include "orbislink/fpkg/classics_assets.h"
#include "orbislink/fpkg/disc_scanner.h"
#include "orbislink/fpkg/pkg_builder.h"
#endif

#include <QBuffer>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPainter>
#include <QRegularExpression>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <map>
#include <set>
#include <vector>

#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

namespace orbislink {

namespace {

// Where converted games go on the console before they are installed.
constexpr char kConvertedGamesFolder[] = "/data/OrbisLinkFPKG/";

QString sizeText(quint64 bytes)
{
	if(bytes >= 1024ull * 1024 * 1024)
		return QStringLiteral("%1 GB").arg(double(bytes) / (1024.0 * 1024 * 1024), 0, 'f', 2);
	return QStringLiteral("%1 MB").arg(double(bytes) / (1024.0 * 1024), 0, 'f', 0);
}

#ifdef ORBISLINK_HAS_FPKG
fpkg::Bytes png(const QImage &image)
{
	QByteArray data;
	QBuffer buffer(&data);
	buffer.open(QIODevice::WriteOnly);
	image.save(&buffer, "PNG");
	return fpkg::Bytes(data.begin(), data.end());
}

// `passes` box blurs of the given radius, across and down: close to a
// Gaussian blur.
QImage boxBlur(QImage image, int radius, int passes)
{
	image = image.convertToFormat(QImage::Format_RGB32);
	const int w = image.width(), h = image.height();
	std::vector<QRgb> line(static_cast<size_t>(std::max(w, h)));
	auto blurLine = [&](auto get, auto set, int n) {
		for(int i = 0; i < n; ++i)
			line[static_cast<size_t>(i)] = get(i);
		int r = 0, g = 0, b = 0;
		const int span = 2 * radius + 1;
		auto at = [&](int i) { return line[static_cast<size_t>(std::clamp(i, 0, n - 1))]; };
		for(int i = -radius; i <= radius; ++i)
		{
			r += qRed(at(i));
			g += qGreen(at(i));
			b += qBlue(at(i));
		}
		for(int i = 0; i < n; ++i)
		{
			set(i, qRgb(r / span, g / span, b / span));
			const QRgb out = at(i - radius), in = at(i + radius + 1);
			r += qRed(in) - qRed(out);
			g += qGreen(in) - qGreen(out);
			b += qBlue(in) - qBlue(out);
		}
	};
	for(int pass = 0; pass < passes; ++pass)
	{
		for(int y = 0; y < h; ++y)
		{
			auto *row = reinterpret_cast<QRgb *>(image.scanLine(y));
			blurLine([&](int x) { return row[x]; }, [&](int x, QRgb c) { row[x] = c; }, w);
		}
		for(int x = 0; x < w; ++x)
			blurLine([&](int y) { return reinterpret_cast<const QRgb *>(image.constScanLine(y))[x]; },
				[&](int y, QRgb c) { reinterpret_cast<QRgb *>(image.scanLine(y))[x] = c; }, h);
	}
	return image;
}

// The whole cover in the middle, over a blurred and darkened copy of itself
// that fills the rest — as easy-ps2-fpkg composes it.
QImage composeCover(const QImage &cover, int width, int height)
{
	QImage canvas(width, height, QImage::Format_RGB32);
	QImage fill = cover.scaled(width, height, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
	fill = fill.copy((fill.width() - width) / 2, (fill.height() - height) / 2, width, height);
	// A strong, smooth blur (easy-ps2-fpkg's is Gaussian, radius 14): three
	// box blurs on a quarter-size copy, then back to full size.
	fill = boxBlur(fill.scaled(std::max(1, width / 4), std::max(1, height / 4), Qt::IgnoreAspectRatio,
					   Qt::SmoothTransformation),
		4, 3)
			   .scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	QPainter p(&canvas);
	p.drawImage(0, 0, fill);
	p.fillRect(canvas.rect(), QColor(0, 0, 0, 115)); // brightness 0.55
	const QImage front = cover.scaled(width, height, Qt::KeepAspectRatio, Qt::SmoothTransformation);
	p.drawImage((width - front.width()) / 2, (height - front.height()) / 2, front);
	p.end();
	return canvas;
}

// The icon (512×512) and background (1920×1080) from the game's cover, or
// nothing when it has none: the emulator's own art stays then.
bool fetchCover(const std::string &serial, fpkg::Bytes *icon, fpkg::Bytes *background)
{
	// The documentation screenshots fetch no cover art (covers carry logos).
	if(qEnvironmentVariableIsSet("ORBISLINK_NO_COVER_DOWNLOADS"))
		return false;
	HttpClient http(20000);
	HttpClient::FetchOptions options;
	options.headers = {"User-Agent: OrbisLink"};
	const HttpResponse r = http.fetch(QString::fromLatin1(GamesController::kPs2CoverUrl).arg(QString::fromStdString(serial)).toStdString(), options);
	if(!r.transportOk || r.status != 200 || r.body.empty())
		return false;
	const QImage cover = QImage::fromData(reinterpret_cast<const uchar *>(r.body.data()), static_cast<int>(r.body.size()));
	if(cover.isNull())
		return false;
	*icon = png(composeCover(cover, 512, 512));
	*background = png(composeCover(cover, 1920, 1080));
	return true;
}
#endif

} // namespace

struct GamesController::Job
{
	QString id;
	QString title;
	QString platform;
	QString path;
	QString listedPath;
	bool install = false;
	// Sent to the console even when not installed (a disc from there).
	bool sendBack = false;
	// The console it is for (AppController::consoleInUse); empty when it stays on this PC.
	std::string console;
	// A PS4 app folder made into a package, instead of a disc converted.
	QString packFolder;
	// That folder (or image) is a PS5 game, made by Packwright into a
	// package ("pkg") or into an image ShadowMountPlus mounts ("ffpkg").
	bool ps5Pack = false;
	QString ps5Target = QStringLiteral("pkg");
	// A package split into parts: the path of its first part (<name>_0.pkg),
	// joined into one package instead of anything being made.
	QString joinFirst;
	// An archive (its first volume): extracted by 7-Zip, then joined or
	// sent as what it holds. Its password lives here only, never in
	// conversions.json or the log.
	QString archiveFirst;
	QString password;
	// Stopped by the password (none given, or a wrong one): the panel asks
	// for it.
	bool needsPassword = false;
	bool wrongPassword = false;
	// The other packages the archive held, sent after the first (and the
	// queue task each had before, as staleTaskId is for the first).
	QStringList extraPkgs;
	QMap<QString, QString> extraStale;
	QString titleId;
	// The package already in the output folder, sent instead of making it again.
	QString reusePath;
	QString state = QStringLiteral("waiting"); // waiting, converting, done, error, cancelled
	QString stage;
	double percent = 0;
	QString message;
	QString pkgPath;
	// The queue task the package had before this job (an earlier upload or
	// install of the same file): its outcome is not this job's.
	QString staleTaskId;
	// Cut short by the app closing, and brought back stopped.
	bool interrupted = false;
	// A disc on the console: its path there, the folder its package goes
	// back to, and where it was fetched to on this PC (deleted after).
	QString remotePath;
	QString storageFolder;
	QString fetchedFolder;
	// What it is made from, in bytes (the disc, or the folder packed): its
	// weight in the panel's totals.
	uint64_t sourceBytes = 0;
	// Its package was deleted from the output folder once the console had it.
	bool pkgRemoved = false;
	// The settings it runs with (takeSettings), not kept in conversions.json:
	// taken again when it is queued again.
	QString outputFolder;
	QString packwright;
	std::string packwrightChosen;
	QString sevenZip;
	FtpClient::Config ftp;
	std::atomic<bool> cancel { false };
#ifdef ORBISLINK_HAS_FPKG
	fpkg::DiscInfo disc;
#endif

	// How fast the step under way goes through its bytes, and how long it
	// has left (kept under the controller's lock).
	double speed = 0;
	int64_t secondsLeft = 0;
	QString meterStage;
	uint64_t meterDone = 0;
	// The step's bytes: done so far, and all of them.
	uint64_t meterNow = 0;
	uint64_t meterTotal = 0;
	std::chrono::steady_clock::time_point meterTime;

	void measure(uint64_t done, uint64_t total)
	{
		// A step counted in steps, not bytes, has no speed.
		if(total <= 1)
		{
			stopMeter();
			return;
		}
		meterNow = done;
		meterTotal = total;
		const auto now = std::chrono::steady_clock::now();
		if(meterStage != stage || done < meterDone)
		{
			meterStage = stage;
			meterDone = done;
			meterTime = now;
			speed = 0;
			secondsLeft = 0;
			return;
		}
		const double elapsed = std::chrono::duration<double>(now - meterTime).count();
		if(elapsed < 0.5)
			return;
		const double rate = static_cast<double>(done - meterDone) / elapsed;
		speed = speed > 0 ? 0.7 * speed + 0.3 * rate : rate;
		secondsLeft = speed > 1 && total > done
			? static_cast<int64_t>(static_cast<double>(total - done) / speed + 0.5)
			: 0;
		meterDone = done;
		meterTime = now;
	}
	void stopMeter()
	{
		meterStage.clear();
		speed = 0;
		secondsLeft = 0;
		meterNow = 0;
		meterTotal = 0;
	}
};

GamesController::GamesController(AppController *app, QObject *parent) : QObject(parent), app_(app)
{
	connect(app_, &AppController::settingsChanged, this, &GamesController::foldersChanged);
	connect(app_, &AppController::transfersChanged, this, [this]() {
		updateProgress();
		if(dropDeliveredPackages())
			publish();
	});
#ifdef ORBISLINK_HAS_FPKG
	assetsState_ = fpkg::hasClassicsAssets(assetsFolder().toStdString()) ? QStringLiteral("ready")
																		  : QStringLiteral("missing");
#endif
	loadUnfinished();
	dropDeliveredPackages(); // the console may have ended with one as the app closed
	publish();
	worker_ = std::thread([this]() { workerLoop(); });
	if(!gamesFolder().isEmpty())
		rescan();
}

GamesController::~GamesController()
{
	lifeline_->cut();
	if(!savedForGood_)
		saveUnfinished();
	stopping_ = true;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(auto &job : jobs_)
			job->cancel = true;
	}
	wakeup_.notify_all();
	if(worker_.joinable())
		worker_.join();
	if(drivesThread_.joinable())
		drivesThread_.join();
	if(assetsThread_.joinable())
		assetsThread_.join();
}

bool GamesController::available() const
{
#ifdef ORBISLINK_HAS_FPKG
	return true;
#else
	return false;
#endif
}

QString GamesController::gamesFolder() const
{
	return QString::fromStdString(app_->settings().gamesFolder);
}

QString GamesController::assetsFolder() const
{
	const QByteArray given = qgetenv("ORBISLINK_CLASSICS_ASSETS");
	if(!given.isEmpty())
		return QString::fromLocal8Bit(given);
	return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
		.filePath(QStringLiteral("classics"));
}

QString GamesController::outputFolder() const
{
	return QString::fromStdString(app_->settings().convertOutputFolder);
}

bool GamesController::converting() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	for(const auto &job : jobs_)
		if(job->state == QLatin1String("waiting") || job->state == QLatin1String("converting"))
			return true;
	return false;
}

bool GamesController::willSend() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	for(const auto &job : jobs_)
		if((job->install || job->sendBack)
			&& (job->state == QLatin1String("waiting") || job->state == QLatin1String("converting")))
			return true;
	return false;
}

QString GamesController::toLocalPath(const QString &folder) const
{
	const QUrl url(folder);
	if(url.isLocalFile())
		return QDir::cleanPath(url.toLocalFile());
	return folder.isEmpty() ? QString() : QDir::cleanPath(folder);
}

void GamesController::takeSettings(Job &job) const
{
	const Settings &settings = app_->settings();
	job.outputFolder = QString::fromStdString(settings.convertOutputFolder);
	job.packwright = job.ps5Pack || !job.joinFirst.isEmpty() || !job.archiveFirst.isEmpty() ? packwright() : QString();
	job.sevenZip = job.archiveFirst.isEmpty() ? QString() : sevenZip();
	job.packwrightChosen = settings.packwrightPath;
	if(job.install || job.sendBack)
		job.console = app_->consoleInUse();
	job.ftp = app_->ftpClientConfigFor(settings.consoleAddress);
}

void GamesController::setGamesFolder(const QString &folder)
{
	const std::string path = toLocalPath(folder).toStdString();
	app_->updateSettings([&](Settings &s) { s.gamesFolder = path; });
	rescan();
}

void GamesController::setOutputFolder(const QString &folder)
{
	const std::string path = toLocalPath(folder).toStdString();
	app_->updateSettings([&](Settings &s) { s.convertOutputFolder = path; });
}

void GamesController::setPackwrightPath(const QString &program)
{
	const QString local = program.startsWith(QStringLiteral("file:")) ? QUrl(program).toLocalFile() : program;
	const std::string path = QDir::toNativeSeparators(local.trimmed()).toStdString();
	app_->updateSettings([&](Settings &s) { s.packwrightPath = path; });
	emit foldersChanged();
}

QString GamesController::packwright() const
{
	return findPackwright(QString::fromStdString(app_->settings().packwrightPath));
}

QString GamesController::findPackwright(const QString &configured)
{
	auto runnable = [](const QString &path) {
		const QFileInfo file(path);
		return file.isFile() && (file.isExecutable() || path.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)
			|| path.endsWith(QStringLiteral(".cmd"), Qt::CaseInsensitive)
			|| path.endsWith(QStringLiteral(".bat"), Qt::CaseInsensitive));
	};
	if(!configured.isEmpty())
	{
		// A folder: the program in it.
		const QFileInfo chosen(configured);
		if(chosen.isDir())
		{
			for(const QString &name : { QStringLiteral("Packwright.exe"), QStringLiteral("Packwright"),
					 QStringLiteral("packwright") })
				if(runnable(QDir(configured).filePath(name)))
					return QDir::toNativeSeparators(QDir(configured).filePath(name));
		}
		else if(runnable(configured))
			return QDir::toNativeSeparators(configured);
	}
	QStringList places;
#ifdef Q_OS_WIN
	// Its installer: per user (no administrator rights), or for everyone.
	places << QDir(qEnvironmentVariable("LOCALAPPDATA")).filePath(QStringLiteral("Programs/Packwright/Packwright.exe"))
		   << QDir(qEnvironmentVariable("ProgramFiles")).filePath(QStringLiteral("Packwright/Packwright.exe"));
#elif defined(Q_OS_MACOS)
	places << QStringLiteral("/Applications/Packwright.app/Contents/MacOS/Packwright");
#else
	// Its .deb, .rpm and Arch packages.
	places << QStringLiteral("/opt/packwright/Packwright") << QStringLiteral("/usr/bin/packwright");
#endif
	for(const QString &place : places)
		if(runnable(place))
			return QDir::toNativeSeparators(place);
	const QString onPath = QStandardPaths::findExecutable(QStringLiteral("packwright"));
	return onPath.isEmpty() ? QString() : QDir::toNativeSeparators(onPath);
}

QString GamesController::folderOn(const QString &storage)
{
	if(storage == QLatin1String("usb"))
		return QStringLiteral("/mnt/usb0/OrbisLinkFPKG/");
	if(storage == QLatin1String("ext"))
		return QStringLiteral("/mnt/ext0/OrbisLinkFPKG/");
	return QString::fromLatin1(kConvertedGamesFolder);
}

QString GamesController::storage() const { return QString::fromStdString(app_->settings().installStorage); }

QString GamesController::storageFolder() const { return folderOn(storage()); }

void GamesController::setStorage(const QString &storage)
{
	const std::string chosen = storage == QLatin1String("usb") || storage == QLatin1String("ext")
		? storage.toStdString() : std::string("internal");
	app_->updateSettings([&](Settings &s) { s.installStorage = chosen; });
}

void GamesController::checkDrives()
{
	if(drivesThread_.joinable())
		drivesThread_.join();
	const FtpClient::Config config = app_->ftpClientConfigFor(app_->settings().consoleAddress);
	drivesThread_ = std::thread([this, config]() {
		// A drive is there when its mount point lists something; the
		// folder exists, empty, when nothing is plugged in.
		FtpClient ftp(config);
		const auto has = [&ftp](const std::string &path) {
			std::vector<FtpEntry> entries;
			if(!ftp.list(path, &entries).ok)
				return false;
			for(const FtpEntry &entry : entries)
				if(entry.name != "." && entry.name != "..")
					return true;
			return false;
		};
		const bool usb = has("/mnt/usb0");
		const bool ext = !stopping_ && has("/mnt/ext0");
		if(stopping_)
			return;
		QMetaObject::invokeMethod(this, [this, usb, ext]() {
			drives_ = { { QStringLiteral("checked"), true }, { QStringLiteral("usb"), usb },
				{ QStringLiteral("ext"), ext } };
			emit drivesChanged();
		}, Qt::QueuedConnection);
	});
}

void GamesController::setAssets(const QString &state, double percent, const QString &message)
{
	QMetaObject::invokeMethod(this, [this, state, percent, message]() {
		const bool becameReady = state == QLatin1String("ready") && assetsState_ != state;
		assetsState_ = state;
		assetsPercent_ = percent;
		assetsMessage_ = message;
		emit assetsChanged();
		// The emulator's title lists now give the games their names.
		if(becameReady)
			rescan();
	}, Qt::QueuedConnection);
}

bool GamesController::ensureAssets(const std::function<bool(const QString &, double, uint64_t, uint64_t)> &progress,
	QString *error)
{
#ifdef ORBISLINK_HAS_FPKG
	std::lock_guard<std::mutex> lock(assetsMutex_);
	const QString dir = assetsFolder();
	if(fpkg::hasClassicsAssets(dir.toStdString()))
	{
		setAssets(QStringLiteral("ready"), 100);
		return true;
	}
	QDir().mkpath(QFileInfo(dir).absolutePath());
	const QString archive = dir + QStringLiteral(".download");
	const QByteArray url = qEnvironmentVariableIsSet("ORBISLINK_CLASSICS_URL")
		? qgetenv("ORBISLINK_CLASSICS_URL") : QByteArray(fpkg::kClassicsAssetsUrl);
	logInfo("Games: downloading the emulator files from " + url.toStdString());
	setAssets(QStringLiteral("downloading"), 0);
	HttpClient http(30000);
	int lastPercent = -1;
	const HttpClient::DownloadResult got = http.download(url.toStdString(), archive.toStdString(),
		[&](int64_t done, int64_t total) {
			const double percent = total > 0 ? 100.0 * double(done) / double(total) : 0.0;
			if(int(percent) != lastPercent)
			{
				lastPercent = int(percent);
				setAssets(QStringLiteral("downloading"), percent);
			}
			return !progress
				|| progress(QStringLiteral("download"), percent, static_cast<uint64_t>(std::max<int64_t>(0, done)),
					static_cast<uint64_t>(std::max<int64_t>(0, total)));
		});
	QString why;
	if(!got.ok)
		why = got.status >= 400 ? tr("the server answered %1").arg(got.status) : QString::fromStdString(got.error);
	else
	{
		setAssets(QStringLiteral("unpacking"), 0);
		std::string unpackError;
		lastPercent = -1;
		const bool unpacked = fpkg::installClassicsAssets(archive.toStdString(), dir.toStdString(),
			[&](uint64_t read, uint64_t total) {
				const double percent = total > 0 ? 100.0 * double(read) / double(total) : 0.0;
				if(int(percent) != lastPercent)
				{
					lastPercent = int(percent);
					setAssets(QStringLiteral("unpacking"), percent);
				}
				return !progress || progress(QStringLiteral("unpack"), percent, read, total);
			},
			&unpackError);
		if(!unpacked)
			why = QString::fromStdString(unpackError);
	}
	QFile::remove(archive);
	if(!why.isEmpty())
	{
		logWarning("Games: the emulator files could not be fetched — " + why.toStdString());
		setAssets(QStringLiteral("error"), 0, why);
		if(error)
			*error = tr("Could not get the emulator files: %1").arg(why);
		return false;
	}
	logInfo("Games: emulator files ready in " + dir.toStdString());
	setAssets(QStringLiteral("ready"), 100);
	return true;
#else
	Q_UNUSED(progress);
	Q_UNUSED(error);
	return false;
#endif
}

void GamesController::downloadAssets()
{
	if(assetsState_ == QLatin1String("downloading") || assetsState_ == QLatin1String("unpacking"))
		return;
	if(assetsBusy_.exchange(true))
		return;
	if(assetsThread_.joinable())
		assetsThread_.join();
	// Stopped when the app closes: the destructor waits for it.
	assetsThread_ = std::thread([this]() {
		ensureAssets([this](const QString &, double, uint64_t, uint64_t) { return !stopping_.load(); }, nullptr);
		assetsBusy_ = false;
	});
}

void GamesController::rescan()
{
#ifdef ORBISLINK_HAS_FPKG
	const std::string folder = app_->settings().gamesFolder;
	const std::string emulatorFolder = assetsFolder().toStdString();
	const quint64 run = ++scanRun_;
	if(folder.empty())
	{
		games_.clear();
		scanning_ = false;
		scanStatus_.clear();
		emit scanChanged();
		return;
	}
	scanning_ = true;
	scanStatus_ = tr("Looking for games…");
	emit scanChanged();
	std::thread([this, life = lifeline_, run, folder, emulatorFolder]() {
		const fpkg::EmulatorInfo emus = fpkg::findEmulators(emulatorFolder);
		const std::vector<fpkg::DiscInfo> discs = fpkg::scanFolder(folder);
		QVariantList list;
		for(const fpkg::DiscInfo &d : discs)
		{
			QVariantMap m;
			std::string title = fpkg::lookupTitle(d.platform == "ps2" ? emus.titleDatabase : emus.ps1TitleDatabase,
				d.titleId);
			if(title.empty())
				title = d.title;
			m[QStringLiteral("path")] = QString::fromStdString(d.path);
			m[QStringLiteral("listedPath")] = QString::fromStdString(d.listedPath);
			m[QStringLiteral("fileName")] = QString::fromStdString(d.fileName);
			m[QStringLiteral("folder")] = QFileInfo(QString::fromStdString(d.listedPath)).absolutePath();
			m[QStringLiteral("platform")] = QString::fromStdString(d.platform);
			m[QStringLiteral("serial")] = QString::fromStdString(d.serial);
			m[QStringLiteral("titleId")] = QString::fromStdString(d.titleId);
			m[QStringLiteral("region")] = QString::fromStdString(d.region);
			m[QStringLiteral("title")] = QString::fromStdString(title);
			m[QStringLiteral("format")] = QString::fromStdString(d.format);
			m[QStringLiteral("size")] = static_cast<double>(d.size);
			m[QStringLiteral("sizeText")] = sizeText(d.size);
			m[QStringLiteral("disc")] = d.discNumber;
			m[QStringLiteral("convertible")] = d.titleId.size() == 9;
			m[QStringLiteral("bootFile")] = QString::fromStdString(d.bootFile);
			list << m;
		}
		life->post([this, run, list]() {
			if(run != scanRun_)
				return;
			games_ = list;
			scanning_ = false;
			scanStatus_ = list.isEmpty() ? tr("No PS1 or PS2 discs in this folder.")
				: tr("%n game(s)", "", list.size());
			logInfo("Games: " + std::to_string(list.size()) + " disc(s) found");
			emit scanChanged();
			updateProgress();
		});
	}).detach();
#endif
}

QVariantMap GamesController::gameByPath(const QString &path) const
{
	for(const QVariant &v : games_)
	{
		const QVariantMap m = v.toMap();
		if(m.value(QStringLiteral("path")).toString() == path)
			return m;
	}
	return {};
}

QString GamesController::classicTitle(const QString &platform, const QString &titleId) const
{
#ifdef ORBISLINK_HAS_FPKG
	if(titleId.isEmpty())
		return {};
	const fpkg::EmulatorInfo emus = fpkg::findEmulators(assetsFolder().toStdString());
	return QString::fromStdString(fpkg::lookupTitle(
		platform == QLatin1String("ps2") ? emus.titleDatabase : emus.ps1TitleDatabase, titleId.toStdString()));
#else
	Q_UNUSED(platform);
	Q_UNUSED(titleId);
	return {};
#endif
}

QString GamesController::packageNameFor(const QString &path, const QString &title) const
{
#ifdef ORBISLINK_HAS_FPKG
	const QVariantMap game = gameByPath(path);
	return QString::fromStdString(fpkg::packageFileName(title.toStdString(),
		game.value(QStringLiteral("titleId")).toString().toStdString()));
#else
	Q_UNUSED(path);
	Q_UNUSED(title);
	return {};
#endif
}

QString GamesController::existingPackage(const QString &path, const QString &title) const
{
	const QString folder = outputFolder();
	if(folder.isEmpty() || title.trimmed().isEmpty())
		return {};
	const QString name = packageNameFor(path, title.trimmed());
	if(name.isEmpty())
		return {};
	const QString file = QDir(folder).filePath(name);
	const QFileInfo info(file);
	return info.isFile() && info.size() > 0 ? QDir::toNativeSeparators(file) : QString();
}

void GamesController::convert(const QStringList &paths, bool install, const QStringList &titles, bool reuse)
{
#ifdef ORBISLINK_HAS_FPKG
	if(outputFolder().isEmpty())
	{
		emit app_->notify(tr("Convert"), tr("Choose where the packages go first."), true);
		return;
	}
	int added = 0;
	for(int i = 0; i < paths.size(); ++i)
	{
		const QVariantMap game = gameByPath(paths[i]);
		if(game.isEmpty())
			continue;
		auto job = std::make_shared<Job>();
		job->path = paths[i];
		job->listedPath = game.value(QStringLiteral("listedPath")).toString();
		job->platform = game.value(QStringLiteral("platform")).toString();
		job->title = i < titles.size() && !titles[i].trimmed().isEmpty() ? titles[i].trimmed()
			: game.value(QStringLiteral("title")).toString();
		job->install = install;
		if(reuse)
			job->reusePath = existingPackage(job->path, job->title);
		job->disc = fpkg::inspectDisc(job->listedPath.toStdString());
		takeSettings(*job);
		{
			std::lock_guard<std::mutex> lock(mutex_);
			job->id = QString::number(nextId_++);
			jobs_.push_back(job);
		}
		++added;
	}
	if(added == 0)
		return;
	wakeup_.notify_all();
	publish();
	emit app_->showPanel(QStringLiteral("queue"));
#else
	Q_UNUSED(paths);
	Q_UNUSED(install);
	Q_UNUSED(titles);
#endif
}

void GamesController::sendToConsole(const QStringList &paths)
{
	QStringList files;
	for(const QString &path : paths)
	{
		const QVariantMap game = gameByPath(path);
		if(game.isEmpty())
			continue;
		const QString listed = game.value(QStringLiteral("listedPath")).toString();
		// A .cue goes with its .bin: one is useless without the other.
		if(listed != path)
			files << listed;
		files << path;
	}
	if(!files.isEmpty())
		app_->addPaths(files, 1);
}

void GamesController::ensureOutputFolder()
{
	// Somewhere for the package: the user's documents unless chosen.
	if(!outputFolder().isEmpty())
		return;
	const QString fallback = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
		.filePath(QStringLiteral("OrbisLink/Packages"));
	QDir().mkpath(fallback);
	app_->updateSettings([&](Settings &s) { s.convertOutputFolder = QDir::toNativeSeparators(fallback).toStdString(); });
}

namespace {

// The PS1/PS2 discs in `paths`, as discsFound gives them. Any thread.
QVariantList discsIn(const QStringList &paths, const std::string &emulatorFolder)
{
	QVariantList found;
#ifdef ORBISLINK_HAS_FPKG
	const fpkg::EmulatorInfo emus = fpkg::findEmulators(emulatorFolder);
	std::set<std::string> seen; // a .cue and its .bin dropped together are one disc
	auto add = [&](const fpkg::DiscInfo &disc, const QString &dropped) {
		if(!disc.path.empty() && !seen.insert(disc.path).second)
			return;
		QVariantMap item;
		item[QStringLiteral("path")] = disc.listedPath.empty() ? dropped : QString::fromStdString(disc.listedPath);
		item[QStringLiteral("fileName")] = QFileInfo(item.value(QStringLiteral("path")).toString()).fileName();
		item[QStringLiteral("platform")] = QString::fromStdString(disc.platform);
		item[QStringLiteral("titleId")] = QString::fromStdString(disc.titleId);
		const std::string known = fpkg::lookupTitle(
			disc.platform == "ps2" ? emus.titleDatabase : emus.ps1TitleDatabase, disc.titleId);
		item[QStringLiteral("title")] = QString::fromStdString(!known.empty() ? known : disc.title);
		item[QStringLiteral("problem")] = disc.platform.empty()
			? (disc.problem.empty() ? GamesController::tr("Not a PS1/PS2 disc this can convert.")
				: QString::fromStdString(disc.problem))
			: QString();
		found << item;
	};
	for(const QString &path : paths)
	{
		if(QFileInfo(path).isDir())
		{
			for(const fpkg::DiscInfo &disc : fpkg::scanFolder(path.toStdString()))
				if(!disc.platform.empty())
					add(disc, path);
		}
		else
			add(fpkg::inspectDisc(path.toStdString()), path);
	}
#else
	Q_UNUSED(paths);
	Q_UNUSED(emulatorFolder);
#endif
	return found;
}

} // namespace

void GamesController::findDiscs(const QStringList &paths, bool nothingElse)
{
	const quint64 run = ++dropRun_;
	std::thread([this, life = lifeline_, run, paths, nothingElse, emulatorFolder = assetsFolder().toStdString()]() {
		const QVariantList discs = discsIn(paths, emulatorFolder);
		life->post([this, run, discs, nothingElse]() {
			if(run != dropRun_)
				return;
			if(!discs.isEmpty())
				emit discsFound(discs);
			else if(nothingElse)
				app_->setStatusMessage(AppController::tr("None of the dropped files can be used."));
		});
	}).detach();
}

void GamesController::convertFile(const QString &path, bool install)
{
#ifdef ORBISLINK_HAS_FPKG
	ensureOutputFolder();
	const fpkg::DiscInfo disc = fpkg::inspectDisc(path.toStdString());
	if(disc.platform.empty())
	{
		emit app_->notify(tr("Convert"), tr("%1 is not a PS1/PS2 disc this can convert.")
			.arg(QFileInfo(path).fileName()), true);
		return;
	}
	auto job = std::make_shared<Job>();
	job->path = QString::fromStdString(disc.path);
	job->listedPath = QString::fromStdString(disc.listedPath.empty() ? path.toStdString() : disc.listedPath);
	job->platform = QString::fromStdString(disc.platform);
	const QString known = classicTitle(job->platform, QString::fromStdString(disc.titleId));
	job->title = !known.isEmpty() ? known : QString::fromStdString(disc.title);
	job->install = install;
	job->disc = disc;
	takeSettings(*job);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->id = QString::number(nextId_++);
		jobs_.push_back(job);
	}
	wakeup_.notify_all();
	publish();
	emit app_->showPanel(QStringLiteral("queue"));
#else
	Q_UNUSED(path);
	Q_UNUSED(install);
#endif
}

void GamesController::convertFromConsole(const QString &remotePath, const QString &title, const QString &platform,
	bool install)
{
#ifdef ORBISLINK_HAS_FPKG
	ensureOutputFolder();
	auto job = std::make_shared<Job>();
	job->remotePath = remotePath;
	job->path = remotePath;
	job->listedPath = remotePath;
	job->title = title;
	job->platform = platform;
	job->install = install;
	job->sendBack = true;
	// The package goes back where the disc was.
	job->storageFolder = remotePath.left(remotePath.lastIndexOf(QLatin1Char('/')) + 1);
	takeSettings(*job);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->id = QString::number(nextId_++);
		jobs_.push_back(job);
	}
	wakeup_.notify_all();
	publish();
	emit app_->showPanel(QStringLiteral("queue"));
#else
	Q_UNUSED(remotePath);
	Q_UNUSED(title);
	Q_UNUSED(platform);
	Q_UNUSED(install);
#endif
}

bool GamesController::fetchFromConsole(const std::shared_ptr<Job> &job, const std::function<void()> &tick)
{
#ifdef ORBISLINK_HAS_FPKG
	const QString folder = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
		.filePath(QStringLiteral("from-console/%1").arg(job->id));
	QDir(folder).removeRecursively();
	QDir().mkpath(folder);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->fetchedFolder = folder;
		job->stage = QStringLiteral("fetch");
		job->percent = 0;
	}
	tick();
	const auto fail = [&](const QString &why) {
		std::lock_guard<std::mutex> lock(mutex_);
		job->state = job->cancel ? QStringLiteral("cancelled") : QStringLiteral("error");
		job->message = job->cancel ? QString() : why;
		return false;
	};

	FtpClient ftp(job->ftp);
	const std::string remote = job->remotePath.toStdString();
	const std::string remoteFolder = remote.substr(0, remote.find_last_of('/') + 1);
	const auto localFor = [&folder](const std::string &path) {
		return QDir(folder).filePath(QString::fromStdString(path.substr(path.find_last_of('/') + 1)));
	};
	// A cue sheet brings the track it names.
	std::vector<std::string> files = { remote };
	if(endsWith(toLower(remote), ".cue"))
	{
		const QString cue = localFor(remote);
		if(!ftp.download(remote, cue.toStdString()).ok)
			return fail(tr("Could not read %1 on the console.").arg(QString::fromStdString(remote)));
		QFile file(cue);
		const std::string text = file.open(QIODevice::ReadOnly) ? file.readAll().toStdString() : std::string();
		const std::string track = fpkg::cueImageName(text);
		if(track.empty())
			return fail(tr("The cue sheet names no file."));
		files = { remoteFolder + track };
	}
	int64_t total = 0;
	for(const std::string &file : files)
	{
		int64_t size = 0;
		if(ftp.remoteSize(file, &size).ok)
			total += size;
	}
	int64_t before = 0;
	for(const std::string &file : files)
	{
		const FtpResult got = ftp.download(file, localFor(file).toStdString(), [&](int64_t done, int64_t) {
			{
				std::lock_guard<std::mutex> lock(mutex_);
				job->percent = total > 0 ? 100.0 * static_cast<double>(before + done) / static_cast<double>(total) : 0;
				job->measure(static_cast<uint64_t>(std::max<int64_t>(0, before + done)),
					static_cast<uint64_t>(std::max<int64_t>(0, total)));
			}
			tick();
			return !job->cancel.load() && !stopping_.load();
		});
		if(!got.ok)
			return fail(tr("Could not bring %1 from the console: %2")
					.arg(QString::fromStdString(file.substr(file.find_last_of('/') + 1)), translateMessage(got.message)));
		int64_t size = 0;
		if(ftp.remoteSize(file, &size).ok)
			before += size;
	}

	// Now it is read here, as a disc on this PC is.
	const QString listed = localFor(remote);
	const fpkg::DiscInfo disc = fpkg::inspectDisc(listed.toStdString());
	if(!disc.problem.empty() || disc.platform.empty())
		return fail(tr("%1 is not a PS1/PS2 disc this can convert (%2).")
				.arg(QString::fromStdString(disc.fileName), QString::fromStdString(disc.problem)));
	std::lock_guard<std::mutex> lock(mutex_);
	job->disc = disc;
	job->path = QString::fromStdString(disc.path);
	job->listedPath = listed;
	job->platform = QString::fromStdString(disc.platform);
	if(job->title.trimmed().isEmpty())
		job->title = QString::fromStdString(disc.title);
	return true;
#else
	Q_UNUSED(job);
	Q_UNUSED(tick);
	return false;
#endif
}

void GamesController::cancelConversion(const QString &id)
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(auto &job : jobs_)
		{
			if(job->id != id)
				continue;
			job->cancel = true;
			if(job->state == QLatin1String("waiting"))
				job->state = QStringLiteral("cancelled");
		}
	}
	publish();
}

void GamesController::retryConversion(const QString &id)
{
	std::string console;
	QString title;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(const auto &job : jobs_)
			if(job->id == id)
			{
				console = job->console;
				title = job->title;
			}
	}
	if(!app_->mayGoOnHere(console, title))
		return;
	bool again = false;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(auto &job : jobs_)
		{
			if(job->id != id || (job->state != QLatin1String("error") && job->state != QLatin1String("cancelled")))
				continue;
			job->state = QStringLiteral("waiting");
			job->stage.clear();
			job->percent = 0;
			job->message.clear();
			job->pkgPath.clear();
			job->staleTaskId.clear();
			job->interrupted = false;
			job->cancel = false;
			job->stopMeter();
			job->needsPassword = false;
			job->wrongPassword = false;
			job->extraPkgs.clear();
			job->extraStale.clear();
			takeSettings(*job);
			// A disc of the console is brought here again.
			if(!job->remotePath.isEmpty())
			{
				job->path = job->remotePath;
				job->listedPath = job->remotePath;
			}
			again = true;
		}
	}
	if(!again)
		return;
	wakeup_.notify_all();
	publish();
	emit app_->showPanel(QStringLiteral("queue"));
}

namespace {

QString unfinishedPath()
{
	return QString::fromStdString(joinPath(SettingsStore::defaultDirectory(), "conversions.json"));
}

} // namespace

void GamesController::saveUnfinished()
{
	savedForGood_ = true; // nothing that ends after this is seen to: it is offered again the next time
	QJsonArray kept;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(const auto &job : jobs_)
		{
			const bool unfinished = job->state == QLatin1String("waiting") || job->state == QLatin1String("converting")
				|| (job->interrupted && job->state == QLatin1String("cancelled"));
			// Its package goes from the output folder once the console has it: that is seen to the next time.
			QJsonObject packages; // each, with the queue task it had before this job
			bool onTheWay = false;
			const auto keep = [&](const QString &package, const QString &staleTask) {
				packages.insert(package, staleTask);
				const QVariantMap t = transferOf(package);
				const QString stage = t.value(QStringLiteral("stage")).toString();
				onTheWay = onTheWay || (!stage.isEmpty() && stage != QLatin1String("installed") && stage != QLatin1String("sent")
					&& t.value(QStringLiteral("taskId")).toString() != staleTask);
			};
			if(job->state == QLatin1String("done") && (job->install || job->sendBack) && !app_->settings().keepConvertedPackages)
			{
				keep(job->pkgPath, job->staleTaskId);
				for(const QString &extra : job->extraPkgs)
					keep(extra, job->extraStale.value(extra));
			}
			if(!unfinished && !onTheWay)
				continue;
			kept.append(QJsonObject { { QStringLiteral("packages"), packages }, { QStringLiteral("pkgPath"), job->pkgPath },
				{ QStringLiteral("pkgRemoved"), job->pkgRemoved },
				{ QStringLiteral("title"), job->title },
				{ QStringLiteral("platform"), job->platform }, { QStringLiteral("path"), job->path },
				{ QStringLiteral("listedPath"), job->listedPath }, { QStringLiteral("install"), job->install },
				{ QStringLiteral("sendBack"), job->sendBack }, { QStringLiteral("packFolder"), job->packFolder },
				{ QStringLiteral("titleId"), job->titleId }, { QStringLiteral("reusePath"), job->reusePath },
				{ QStringLiteral("remotePath"), job->remotePath },
				{ QStringLiteral("storageFolder"), job->storageFolder }, { QStringLiteral("ps5Pack"), job->ps5Pack },
				{ QStringLiteral("ps5Target"), job->ps5Target }, { QStringLiteral("joinFirst"), job->joinFirst },
				{ QStringLiteral("archiveFirst"), job->archiveFirst },
				{ QStringLiteral("console"), QString::fromStdString(job->console) } });
		}
	}
	if(kept.isEmpty())
	{
		QFile::remove(unfinishedPath());
		return;
	}
	QFile out(unfinishedPath());
	if(out.open(QIODevice::WriteOnly | QIODevice::Truncate))
		out.write(QJsonDocument(kept).toJson(QJsonDocument::Compact));
}

void GamesController::loadUnfinished()
{
#ifdef ORBISLINK_HAS_FPKG
	QFile in(unfinishedPath());
	if(!in.open(QIODevice::ReadOnly))
		return;
	const QJsonArray kept = QJsonDocument::fromJson(in.readAll()).array();
	in.close();
	QFile::remove(unfinishedPath());
	std::lock_guard<std::mutex> lock(mutex_);
	for(const QJsonValue &value : kept)
	{
		const QJsonObject saved = value.toObject();
		auto job = std::make_shared<Job>();
		job->title = saved.value(QStringLiteral("title")).toString();
		job->platform = saved.value(QStringLiteral("platform")).toString();
		job->path = saved.value(QStringLiteral("path")).toString();
		job->listedPath = saved.value(QStringLiteral("listedPath")).toString();
		job->install = saved.value(QStringLiteral("install")).toBool();
		job->sendBack = saved.value(QStringLiteral("sendBack")).toBool();
		job->packFolder = saved.value(QStringLiteral("packFolder")).toString();
		job->titleId = saved.value(QStringLiteral("titleId")).toString();
		job->reusePath = saved.value(QStringLiteral("reusePath")).toString();
		job->remotePath = saved.value(QStringLiteral("remotePath")).toString();
		job->storageFolder = saved.value(QStringLiteral("storageFolder")).toString();
		job->ps5Pack = saved.value(QStringLiteral("ps5Pack")).toBool();
		job->ps5Target = saved.value(QStringLiteral("ps5Target")).toString(QStringLiteral("pkg"));
		job->joinFirst = saved.value(QStringLiteral("joinFirst")).toString();
		job->archiveFirst = saved.value(QStringLiteral("archiveFirst")).toString();
		job->console = saved.value(QStringLiteral("console")).toString().toStdString();
		if(const QJsonObject packages = saved.value(QStringLiteral("packages")).toObject(); !packages.isEmpty())
		{
			job->pkgPath = saved.value(QStringLiteral("pkgPath")).toString();
			job->pkgRemoved = saved.value(QStringLiteral("pkgRemoved")).toBool();
			job->staleTaskId = packages.value(job->pkgPath).toString();
			for(auto it = packages.begin(); it != packages.end(); ++it)
				if(it.key() != job->pkgPath)
				{
					job->extraPkgs << it.key();
					job->extraStale[it.key()] = it.value().toString();
				}
			job->state = QStringLiteral("done");
			job->percent = 100;
			job->id = QString::number(nextId_++);
			jobs_.push_back(job);
			continue;
		}
		if(!job->remotePath.isEmpty())
		{
			job->path = job->remotePath;
			job->listedPath = job->remotePath;
		}
		// A disc or folder of this PC that is not there any more stays behind.
		else if(job->path.isEmpty() || !QFileInfo::exists(job->listedPath.isEmpty() ? job->path : job->listedPath))
			continue;
		else if(job->packFolder.isEmpty())
			job->disc = fpkg::inspectDisc(job->listedPath.toStdString());
		job->state = QStringLiteral("cancelled");
		job->interrupted = true;
		job->id = QString::number(nextId_++);
		jobs_.push_back(job);
	}
#endif
}

void GamesController::clearFinishedConversions()
{
	// A package still on its way to the console keeps its card.
	QSet<QString> travelling;
	for(const QVariant &v : conversions_)
	{
		const QVariantMap m = v.toMap();
		const QVariantMap t = m.value(QStringLiteral("transfer")).toMap();
		const QString stage = t.value(QStringLiteral("stage")).toString();
		if(stage == QLatin1String("sending") || stage == QLatin1String("installing"))
			travelling.insert(m.value(QStringLiteral("id")).toString());
	}
	QStringList packages;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(),
						[&](const std::shared_ptr<Job> &j) {
							const bool gone = j->state != QLatin1String("waiting")
								&& j->state != QLatin1String("converting") && !travelling.contains(j->id);
							if(gone)
								packages << j->pkgPath;
							return gone;
						}),
			jobs_.end());
	}
	for(const QString &pkg : packages)
		app_->removeFinishedTasksOf(pkg);
	publish();
}

QUrl GamesController::folderUrl(const QString &path) const
{
	if(!path.isEmpty() && QFileInfo(path).isDir())
		return QUrl::fromLocalFile(path);
	return QUrl::fromLocalFile(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
}

void GamesController::openOutputFolder() const
{
	if(!outputFolder().isEmpty())
		QDesktopServices::openUrl(QUrl::fromLocalFile(outputFolder()));
}

void GamesController::requestPublish()
{
	constexpr qint64 kEvery = 200;
	if(!published_.isValid() || published_.elapsed() >= kEvery)
	{
		publish();
		return;
	}
	if(!publishTimer_)
	{
		publishTimer_ = new QTimer(this);
		publishTimer_->setSingleShot(true);
		connect(publishTimer_, &QTimer::timeout, this, [this]() { publish(); });
	}
	if(!publishTimer_->isActive())
		publishTimer_->start(static_cast<int>(kEvery - published_.elapsed()));
}

void GamesController::publish()
{
	publishPending_ = false;
	published_.restart();
	if(publishTimer_)
		publishTimer_->stop();
	QVariantList list;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(const auto &job : jobs_)
		{
			QVariantMap m;
			m[QStringLiteral("id")] = job->id;
			m[QStringLiteral("title")] = job->title;
			m[QStringLiteral("platform")] = job->platform;
			m[QStringLiteral("kind")] = !job->archiveFirst.isEmpty() ? QStringLiteral("extract")
				: !job->joinFirst.isEmpty() ? QStringLiteral("join")
				: job->packFolder.isEmpty() ? QStringLiteral("convert") : QStringLiteral("pack");
			// A PS5 image for ShadowMountPlus: sent, not installed.
			m[QStringLiteral("image")] = job->ps5Pack && job->ps5Target != QLatin1String("pkg");
#ifdef ORBISLINK_HAS_FPKG
			m[QStringLiteral("serial")] = job->packFolder.isEmpty() ? QString::fromStdString(job->disc.serial)
																	: job->titleId;
#endif
			m[QStringLiteral("state")] = job->state;
			m[QStringLiteral("stage")] = job->stage;
			m[QStringLiteral("percent")] = job->percent;
			// The speed of the step under way, once it is known.
			const bool moving = job->state == QLatin1String("converting") && job->meterStage == job->stage
				&& job->speed > 1;
			m[QStringLiteral("speedText")] = moving
				? QString::fromStdString(humanBytes(static_cast<int64_t>(job->speed))) + QStringLiteral("/s")
				: QString();
			m[QStringLiteral("etaText")] = moving && job->secondsLeft > 0
				? QString::fromStdString(humanDuration(job->secondsLeft))
				: QString();
			// The same as numbers, for the panel's totals.
			m[QStringLiteral("bytesPerSecond")] = moving ? job->speed : 0.0;
			m[QStringLiteral("bytesLeft")] = moving && job->meterTotal > job->meterNow
				? static_cast<double>(job->meterTotal - job->meterNow) : 0.0;
			m[QStringLiteral("bytesTotal")] = moving ? static_cast<double>(job->meterTotal) : 0.0;
			uint64_t size = job->sourceBytes;
#ifdef ORBISLINK_HAS_FPKG
			if(size == 0)
				size = job->disc.size;
#endif
			m[QStringLiteral("size")] = static_cast<double>(size);
			m[QStringLiteral("message")] = job->message;
			m[QStringLiteral("note")] = job->pkgRemoved
				? (job->ps5Pack && job->ps5Target != QLatin1String("pkg")
					? tr("The image was deleted from the output folder: the console has it.")
					: tr("The package was deleted from the output folder: the console has it."))
				: QString();
			m[QStringLiteral("install")] = job->install;
			m[QStringLiteral("send")] = job->install || job->sendBack;
			m[QStringLiteral("pkgPath")] = job->pkgPath;
			m[QStringLiteral("staleTaskId")] = job->staleTaskId;
			m[QStringLiteral("interrupted")] = job->interrupted;
			m[QStringLiteral("needsPassword")] = job->needsPassword;
			m[QStringLiteral("wrongPassword")] = job->wrongPassword;
			list << m;
		}
	}
	// Once, whole: a list without the package's journey first would turn a
	// card that is sending back to "converted" for an instant — its
	// animation started again and its colour flickered at every tick.
	conversions_ = withTransfers(list);
	emit conversionsChanged();
	updateProgress();
}

bool GamesController::dropDeliveredPackages()
{
	const Settings settings = app_->settings();
	if(settings.keepConvertedPackages || settings.convertOutputFolder.empty())
		return false;
	const QString folder = QFileInfo(QString::fromStdString(settings.convertOutputFolder)).absoluteFilePath();
	QStringList delivered;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(const auto &job : jobs_)
		{
			if(job->state != QLatin1String("done") || job->pkgPath.isEmpty() || !(job->install || job->sendBack))
				continue;
			auto onConsole = [&](const QString &path, const QString &staleTask) {
				const QVariantMap t = transferOf(path);
				// An earlier send of the same file says nothing about this one.
				if(!staleTask.isEmpty() && t.value(QStringLiteral("taskId")).toString() == staleTask)
					return false;
				const QString stage = t.value(QStringLiteral("stage")).toString();
				// Only a package of the output folder: never one of the person's own.
				// One that the console goes on with by itself has its copy there only when installed from it.
				const bool there = t.value(QStringLiteral("goesOn")).toBool() ? t.value(QStringLiteral("fromConsole")).toBool() : !job->install;
				return (stage == QLatin1String("installed") || (stage == QLatin1String("sent") && there))
					&& QFileInfo(path).absolutePath() == folder;
			};
			if(!job->pkgRemoved && onConsole(job->pkgPath, job->staleTaskId))
			{
				job->pkgRemoved = true;
				delivered << job->pkgPath;
			}
			// The rest of what an archive held, each once the console has it.
			for(const QString &extra : QStringList(job->extraPkgs))
				if(onConsole(extra, job->extraStale.value(extra)))
				{
					job->extraPkgs.removeAll(extra);
					delivered << extra;
				}
		}
	}
	for(const QString &path : delivered)
	{
		if(QFile::remove(path))
			logInfo("Games: " + QDir::toNativeSeparators(path).toStdString()
				+ " deleted from the output folder: the console has it");
		else if(QFileInfo::exists(path))
			logWarning("Games: could not delete " + QDir::toNativeSeparators(path).toStdString());
	}
	return !delivered.isEmpty();
}

QVariantMap GamesController::transferOf(const QString &file) const
{
	QVariantMap transfer = app_->transfers().value(AppController::transferKey(file)).toMap();
	if(transfer.value(QStringLiteral("stage")).toString() == QLatin1String("installed")
		&& transfer.value(QStringLiteral("message")).toString() == translateMessage(kGoesOnByItself))
	{
		transfer[QStringLiteral("stage")] = QStringLiteral("sent");
		transfer[QStringLiteral("goesOn")] = true;
	}
	return transfer;
}

QVariantList GamesController::withTransfers(QVariantList conversions) const
{
	for(QVariant &v : conversions)
	{
		QVariantMap m = v.toMap();
		const QString pkg = m.value(QStringLiteral("pkgPath")).toString();
		const QString key = pkg.isEmpty() ? QString() : AppController::transferKey(pkg);
		QVariantMap transfer = key.isEmpty() ? QVariantMap() : transferOf(pkg);
		const QString stale = m.value(QStringLiteral("staleTaskId")).toString();
		if(!stale.isEmpty() && transfer.value(QStringLiteral("taskId")).toString() == stale)
			transfer.clear();
		m[QStringLiteral("pkgKey")] = key;
		m[QStringLiteral("transfer")] = transfer;
		v = m;
	}
	return conversions;
}

void GamesController::updateProgress()
{
	QVariantMap progress;
	QMap<QString, QVariantMap> fromJobs;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(const auto &job : jobs_)
		{
			if(job->state == QLatin1String("done") && !job->pkgPath.isEmpty())
				packageOf_[job->path] = job->pkgPath;
			QVariantMap item;
			if(job->state == QLatin1String("waiting") || job->state == QLatin1String("converting"))
			{
				item[QStringLiteral("stage")] = job->state;
				item[QStringLiteral("step")] = job->stage;
				item[QStringLiteral("percent")] = job->percent;
				if(job->state == QLatin1String("converting") && job->meterStage == job->stage && job->speed > 1)
				{
					item[QStringLiteral("speedText")] =
						QString::fromStdString(humanBytes(static_cast<int64_t>(job->speed))) + QStringLiteral("/s");
					if(job->secondsLeft > 0)
						item[QStringLiteral("etaText")] = QString::fromStdString(humanDuration(job->secondsLeft));
				}
			}
			else if(job->state == QLatin1String("error"))
			{
				item[QStringLiteral("stage")] = QStringLiteral("error");
				item[QStringLiteral("message")] = job->message;
			}
			else if(job->state == QLatin1String("done"))
			{
				item[QStringLiteral("stage")] = QStringLiteral("converted");
				item[QStringLiteral("percent")] = 100.0;
			}
			if(!item.isEmpty())
				fromJobs[job->path] = item; // the newest job of a disc wins
		}
	}
	for(const QVariant &v : games_)
	{
		const QVariantMap game = v.toMap();
		const QString path = game.value(QStringLiteral("path")).toString();
		QVariantMap item = fromJobs.value(path);
		const QString stage = item.value(QStringLiteral("stage")).toString();
		// After the conversion, the package's journey: sending, installing.
		if(stage.isEmpty() || stage == QLatin1String("converted"))
		{
			QVariantMap queued = packageOf_.contains(path) ? transferOf(packageOf_.value(path)) : QVariantMap();
			// The disc file itself, sent as it is.
			if(queued.isEmpty())
				queued = transferOf(path);
			if(!queued.isEmpty() && queued.value(QStringLiteral("stage")) != QLatin1String("cancelled"))
				item = queued;
		}
		if(!item.isEmpty())
			progress[path] = item;
	}
	if(progress != progress_)
	{
		progress_ = progress;
		emit progressChanged();
	}

	// Each conversion's card follows its package to the end: sending,
	// installing, and how that ended.
	const QVariantList conversions = withTransfers(conversions_);
	if(conversions != conversions_)
	{
		conversions_ = conversions;
		emit conversionsChanged();
	}
}

void GamesController::removeConversion(const QString &id)
{
	QStringList packages;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(),
						[&](const std::shared_ptr<Job> &j) {
							const bool gone = j->id == id && j->state != QLatin1String("waiting")
								&& j->state != QLatin1String("converting");
							if(gone)
								packages << j->pkgPath;
							return gone;
						}),
			jobs_.end());
	}
	for(const QString &pkg : packages)
		app_->removeFinishedTasksOf(pkg);
	publish();
}

void GamesController::workerLoop()
{
	while(!stopping_)
	{
		std::shared_ptr<Job> next;
		{
			std::unique_lock<std::mutex> lock(mutex_);
			wakeup_.wait(lock, [&]() {
				if(stopping_)
					return true;
				for(auto &job : jobs_)
					if(job->state == QLatin1String("waiting"))
						return true;
				return false;
			});
			if(stopping_)
				return;
			for(auto &job : jobs_)
			{
				if(job->state == QLatin1String("waiting"))
				{
					next = job;
					next->state = QStringLiteral("converting");
					break;
				}
			}
		}
		if(next)
			runJob(next);
	}
}

void GamesController::runJob(const std::shared_ptr<Job> &job)
{
#ifdef ORBISLINK_HAS_FPKG
	auto schedulePublish = [this]() {
		if(!publishPending_.exchange(true))
			QMetaObject::invokeMethod(this, [this]() { requestPublish(); }, Qt::QueuedConnection);
	};
	schedulePublish();

	// A disc on the console comes to this PC first; the copy goes once the
	// package is made (or the job ends).
	struct Fetched
	{
		std::shared_ptr<Job> job;
		~Fetched()
		{
			if(!job->fetchedFolder.isEmpty())
				QDir(job->fetchedFolder).removeRecursively();
		}
	} fetched { job };
	if(!job->remotePath.isEmpty() && !fetchFromConsole(job, schedulePublish))
	{
		QMetaObject::invokeMethod(this, [this]() { publish(); }, Qt::QueuedConnection);
		return;
	}

	// An archive: extracted (and joined), then on the same way.
	if(!job->archiveFirst.isEmpty())
	{
		std::string extracted;
		std::string extractError;
		QStringList extras;
		const bool extractedOk = runExtract(job, schedulePublish, &extracted, &extras, &extractError);
		{
			std::lock_guard<std::mutex> lock(mutex_);
			job->extraPkgs = extras;
		}
		finishJob(job, extractedOk, extracted, extractError);
		return;
	}

	// A package split into parts: joined into one, then on the same way.
	if(!job->joinFirst.isEmpty())
	{
		std::string joined;
		std::string joinError;
		const bool joinedOk = runJoin(job, job->joinFirst, schedulePublish, &joined, &joinError);
		finishJob(job, joinedOk, joined, joinError);
		return;
	}

	// An app folder: packed as it is, then on the same way as a disc's.
	if(!job->packFolder.isEmpty())
	{
		std::string packed;
		std::string packError;
		const bool packedOk = job->ps5Pack ? runPs5Pack(job, schedulePublish, &packed, &packError)
										   : runPack(job, schedulePublish, &packed, &packError);
		finishJob(job, packedOk, packed, packError);
		return;
	}

	fpkg::ClassicOptions options;
	options.title = job->title.toStdString();
	options.outputDir = job->outputFolder.toStdString();
	options.now = QDateTime::currentSecsSinceEpoch();

	// First use: the emulator files, as easy-ps2-fpkg fetches them.
	QString assetsError;
	if(job->reusePath.isEmpty()
		&& !ensureAssets([&](const QString &stage, double percent, uint64_t done, uint64_t total) {
			   {
				   std::lock_guard<std::mutex> lock(mutex_);
				   job->stage = stage;
				   job->percent = percent;
				   job->measure(done, total);
			   }
			   schedulePublish();
			   return !job->cancel.load() && !stopping_.load();
		   },
			&assetsError))
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			job->state = job->cancel ? QStringLiteral("cancelled") : QStringLiteral("error");
			job->message = job->cancel ? QString() : assetsError;
		}
		QMetaObject::invokeMethod(this, [this]() { publish(); }, Qt::QueuedConnection);
		return;
	}
	const fpkg::EmulatorInfo emus = fpkg::findEmulators(assetsFolder().toStdString());
	// The game's own cover, when the collection has it (PS2 only).
	if(job->reusePath.isEmpty() && job->platform == QLatin1String("ps2") && !job->disc.serial.empty())
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			job->stage = QStringLiteral("cover");
			job->percent = 0;
		}
		schedulePublish();
		if(fetchCover(job->disc.serial, &options.icon, &options.background))
			logInfo("Games: cover art for " + job->disc.serial);
		else
			logInfo("Games: no cover for " + job->disc.serial + "; the emulator's art stays");
	}

	fpkg::ClassicResult result;
	std::string error;
	const QString existing = job->reusePath;
	if(!existing.isEmpty())
		logInfo("Games: using the package already made for \"" + options.title + "\"");
	else
		logInfo("Games: converting \"" + options.title + "\" (" + job->disc.serial + ")");
	if(!existing.isEmpty())
		result.pkgPath = QDir::fromNativeSeparators(existing).toStdString();
	const bool ok = !existing.isEmpty() || fpkg::convertClassic(job->disc, emus, options,
		[&](const std::string &stage, uint64_t done, uint64_t total) {
			{
				std::lock_guard<std::mutex> lock(mutex_);
				job->stage = QString::fromStdString(stage);
				// The image is nearly all the work; the rest gets a sliver.
				const double part = total ? double(done) / double(total) : 0.0;
				job->percent = stage == "prepare" ? 1.0 * part
					: stage == "image" ? 1.0 + 89.0 * part
					: stage == "digest" ? 90.0 + 9.0 * part
					: 99.0 + part;
				job->measure(done, total);
			}
			schedulePublish();
			return !job->cancel.load() && !stopping_.load();
		},
		&result, &error);

	finishJob(job, ok, result.pkgPath, error);
#else
	Q_UNUSED(job);
#endif
}

void GamesController::finishJob(const std::shared_ptr<Job> &job, bool ok, const std::string &pkgPath,
	const std::string &error)
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->stopMeter();
		if(ok)
		{
			job->state = QStringLiteral("done");
			job->percent = 100;
			job->pkgPath = QString::fromStdString(pkgPath);
		}
		else if(job->cancel)
		{
			job->state = QStringLiteral("cancelled");
		}
		else
		{
			job->state = QStringLiteral("error");
			job->message = translateMessage(error);
		}
	}
	if(ok)
		logInfo("Games: " + std::string(job->ps5Pack && job->ps5Target != QLatin1String("pkg") ? "image" : "package")
			+ " ready at " + pkgPath);
	else
		logWarning("Games: " + std::string(!job->archiveFirst.isEmpty() ? "extracting the archive"
				: !job->joinFirst.isEmpty() ? "joining the parts" : job->packFolder.isEmpty()
				? "conversion" : "packing") + " failed — " + error);

	const QString pkg = QString::fromStdString(pkgPath);
	const QString what = !job->archiveFirst.isEmpty() ? tr("Extract")
		: !job->joinFirst.isEmpty() ? tr("Join the parts")
		: job->packFolder.isEmpty() ? tr("Convert")
		: job->ps5Pack && job->ps5Target != QLatin1String("pkg") ? tr("Image") : tr("Pack");
	const QString chosenFolder = job->storageFolder;
	const bool install = job->install;
	const bool send = install || job->sendBack;
	const QString title = job->title;
	const QString message = translateMessage(error);
	const bool cancelled = job->cancel.load();
	const QStringList extras = job->extraPkgs;
	QMetaObject::invokeMethod(this, [this, job, ok, install, send, pkg, chosenFolder, title, message, cancelled, what,
										extras]() {
		// The job's own folder, else the storage chosen in the settings (read
		// here, on the interface's thread).
		const QString sendTo = chosenFolder.isEmpty() ? storageFolder() : chosenFolder;
		// Over FTP into the app's own folder on the console, installed once
		// it lands, and deleted from there after the install; a disc from
		// the console's library has its package put back beside it, installed
		// or not.
		if(ok)
		{
			const QVariantMap transfers = app_->transfers();
			auto taskOf = [&transfers](const QString &path) {
				return transfers.value(AppController::transferKey(path)).toMap().value(QStringLiteral("taskId")).toString();
			};
			std::lock_guard<std::mutex> lock(mutex_);
			job->staleTaskId = taskOf(pkg);
			for(const QString &extra : extras)
				job->extraStale[extra] = taskOf(extra);
		}
		if(ok && send)
		{
			app_->sendTo(pkg, sendTo, install, job->console);
			// The rest of what an archive held (its updates, its extras), after it.
			for(const QString &extra : extras)
				app_->sendTo(extra, sendTo, install, job->console);
		}
		publish();
		if(ok && !send)
		{
			emit app_->notify(what, tr("%1 is ready in the output folder.").arg(title), false);
			emit app_->jobFinished(what, tr("%1 is ready in the output folder.").arg(title), false);
		}
		else if(!ok && !cancelled)
		{
			emit app_->notify(what, tr("%1: %2").arg(title, message), true);
			emit app_->jobFinished(what, tr("%1: %2").arg(title, message), true);
		}
	}, Qt::QueuedConnection);
}

bool GamesController::runPack(const std::shared_ptr<Job> &job, const std::function<void()> &tick,
	std::string *pkgPath, std::string *error)
{
#ifdef ORBISLINK_HAS_FPKG
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->stage = QStringLiteral("prepare");
		job->percent = 0;
	}
	tick();
	const library::PackPlan plan = library::planFolderPackage(job->packFolder.toStdString());
	if(!plan.ok)
	{
		*error = plan.error;
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(!plan.title.empty())
			job->title = QString::fromStdString(plan.title);
		job->titleId = QString::fromStdString(plan.titleId);
		job->sourceBytes = plan.bytes;
	}
	logInfo("Games: packing \"" + plan.title + "\" (" + plan.contentId + ", " + std::to_string(plan.files.size())
		+ " files" + (plan.gp4.empty() ? std::string() : ", as " + plan.gp4 + " says") + ")");

	const QDir output(job->outputFolder);
	output.mkpath(QStringLiteral("."));
	// Room for it, checked before minutes are spent on it.
	const QStorageInfo space(output.absolutePath());
	if(space.isValid() && space.bytesAvailable() > 0
		&& static_cast<uint64_t>(space.bytesAvailable()) < plan.bytes + (32ull << 20))
	{
		*error = "not enough free space in the output folder (needs about " + std::to_string((plan.bytes >> 20) + 32)
			+ " MB, has " + std::to_string(space.bytesAvailable() >> 20) + " MB)";
		return false;
	}

	fpkg::PkgRequest request;
	request.contentId = plan.contentId;
	if(plan.passcode.size() == 32)
		request.passcode = plan.passcode;
	request.volumeTime = QDateTime::currentSecsSinceEpoch();
	request.creationDate = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd")).toStdString();
	for(const library::PackFile &file : plan.files)
	{
		fpkg::PkgSource source;
		source.targetPath = file.target;
		source.sourcePath = file.source;
		request.files.push_back(std::move(source));
	}
	*pkgPath = QDir::toNativeSeparators(output.filePath(QString::fromStdString(
		fpkg::packageFileName(plan.title, plan.titleId)))).toStdString();
	return fpkg::buildFakePkg(request, *pkgPath,
		[&](const std::string &stage, uint64_t done, uint64_t total) {
			{
				std::lock_guard<std::mutex> lock(mutex_);
				job->stage = QString::fromStdString(stage);
				const double part = total ? double(done) / double(total) : 0.0;
				job->percent = stage == "prepare" ? 1.0 * part
					: stage == "image" ? 1.0 + 89.0 * part
					: stage == "digest" ? 90.0 + 9.0 * part
					: 99.0 + part;
				job->measure(done, total);
			}
			tick();
			return !job->cancel.load() && !stopping_.load();
		},
		error);
#else
	Q_UNUSED(job);
	Q_UNUSED(tick);
	Q_UNUSED(pkgPath);
	*error = "this build cannot make packages";
	return false;
#endif
}

void GamesController::joinParts(const QString &firstPart, bool install)
{
#ifdef ORBISLINK_HAS_FPKG
	ensureOutputFolder();
	auto job = std::make_shared<Job>();
	job->joinFirst = firstPart;
	job->path = firstPart;
	job->listedPath = firstPart;
	std::string base;
	int index = -1;
	job->title = parsePkgPartName(QFileInfo(firstPart).fileName().toStdString(), &base, &index)
		? QString::fromStdString(base) : QFileInfo(firstPart).completeBaseName();
	job->platform = QStringLiteral("ps4");
	job->install = install;
	takeSettings(*job);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->id = QString::number(nextId_++);
		jobs_.push_back(job);
	}
	wakeup_.notify_all();
	publish();
	emit app_->showPanel(QStringLiteral("queue"));
#else
	Q_UNUSED(firstPart);
	Q_UNUSED(install);
#endif
}

bool GamesController::runJoin(const std::shared_ptr<Job> &job, const QString &firstPart,
	const std::function<void()> &tick, std::string *pkgPath, std::string *error)
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->stage = QStringLiteral("prepare");
		job->percent = 0;
	}
	tick();
	// The parts checked against their header before anything is written.
	const PkgPartSet set = planPkgParts(firstPart.toStdString());
	if(!set.ok)
	{
		*error = set.error;
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(!set.title.empty())
			job->title = QString::fromStdString(set.title);
		job->sourceBytes = static_cast<uint64_t>(set.totalSize);
		job->platform = set.contentId.size() > 7 && set.contentId.compare(7, 4, "PPSA") == 0 ? QStringLiteral("ps5")
																						   : QStringLiteral("ps4");
	}
	logInfo("Games: joining " + std::to_string(set.parts.size()) + " parts of " + set.base + " ("
		+ humanBytes(set.totalSize) + ")");
	// Into the output folder, under a name nothing there has yet: an
	// earlier join (or anything else) is never written over.
	const QDir output(job->outputFolder);
	output.mkpath(QStringLiteral("."));
	const QString name = QString::fromStdString(joinedPkgName(set));
	QString target = output.filePath(name);
	for(int n = 2; QFileInfo::exists(target) || QFileInfo::exists(target + QStringLiteral(".part")); ++n)
		target = output.filePath(QStringLiteral("%1 (%2).pkg").arg(QFileInfo(name).completeBaseName()).arg(n));
	*pkgPath = QDir::toNativeSeparators(target).toStdString();
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->stage = QStringLiteral("join");
	}
	if(set.ps5)
		return runPs5Join(job, set, target, tick, error);
	return joinPkgParts(set, target.toStdString(),
		[&](uint64_t done, uint64_t total) {
			{
				std::lock_guard<std::mutex> lock(mutex_);
				job->percent = total ? 100.0 * double(done) / double(total) : 100.0;
				job->measure(done, total);
			}
			tick();
			return !job->cancel.load() && !stopping_.load();
		},
		error);
}

QString GamesController::sevenZip() const
{
	return ArchiveTool::find();
}

void GamesController::extractArchive(const QString &firstVolume, const QString &title, bool install,
	const QString &password)
{
#ifdef ORBISLINK_HAS_FPKG
	ensureOutputFolder();
	auto job = std::make_shared<Job>();
	job->archiveFirst = firstVolume;
	job->password = password;
	job->path = firstVolume;
	job->listedPath = firstVolume;
	library::ArchiveVolume volume;
	job->title = !title.isEmpty() ? title
		: library::parseArchiveVolume(QFileInfo(firstVolume).fileName().toStdString(), &volume)
		? QString::fromStdString(volume.base)
		: QFileInfo(firstVolume).completeBaseName();
	job->platform = QStringLiteral("ps4");
	job->install = install;
	takeSettings(*job);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->id = QString::number(nextId_++);
		jobs_.push_back(job);
	}
	wakeup_.notify_all();
	publish();
	emit app_->showPanel(QStringLiteral("queue"));
#else
	Q_UNUSED(firstVolume);
	Q_UNUSED(title);
	Q_UNUSED(install);
	Q_UNUSED(password);
#endif
}

void GamesController::retryWithPassword(const QString &id, const QString &password)
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(auto &job : jobs_)
			if(job->id == id && !job->archiveFirst.isEmpty())
				job->password = password;
	}
	retryConversion(id);
}

bool GamesController::runExtract(const std::shared_ptr<Job> &job, const std::function<void()> &tick,
	std::string *pkgPath, QStringList *extras, std::string *error)
{
	QString password;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->stage = QStringLiteral("prepare");
		job->percent = 0;
		job->needsPassword = false;
		job->wrongPassword = false;
		password = job->password;
	}
	tick();
	auto passwordProblem = [&]() {
		std::lock_guard<std::mutex> lock(mutex_);
		job->needsPassword = true;
		job->wrongPassword = !password.isEmpty();
	};
	const library::ArchiveVolumes volumes = library::findArchiveVolumes(job->archiveFirst.toStdString());
	if(volumes.paths.empty())
	{
		*error = QT_TRANSLATE_NOOP("Messages", "The archive is not there any more.");
		return false;
	}
	if(volumes.missingIndex >= 0)
	{
		*error = std::string(QT_TRANSLATE_NOOP("Messages", "A volume of the archive is missing")) + ": "
			+ volumes.missingName;
		return false;
	}
	if(job->sevenZip.isEmpty())
	{
		*error = QT_TRANSLATE_NOOP("Messages", "7-Zip is not installed: it opens archives (.zip, .7z, .rar). Get it "
			"from 7-zip.org (free), or install OrbisLink again: it comes with it.");
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->sourceBytes = static_cast<uint64_t>(volumes.totalSize);
	}
	// What it holds, and whether it needs a password, before anything is written.
	const library::ArchiveListing listing = ArchiveTool::list(job->sevenZip, job->archiveFirst, password);
	if(listing.entries.empty())
	{
		if(listing.needsPassword || listing.wrongPassword)
			passwordProblem();
		*error = !listing.error.empty() ? listing.error
										: std::string(QT_TRANSLATE_NOOP("Messages", "7-Zip could not open it"));
		return false;
	}
	if(password.isEmpty() && library::contentsEncrypted(listing))
	{
		passwordProblem();
		*error = QT_TRANSLATE_NOOP("Messages", "The archive needs a password.");
		return false;
	}
	uint64_t contents = 0;
	for(const library::ArchiveEntry &entry : listing.entries)
		if(!entry.folder && entry.size > 0)
			contents += static_cast<uint64_t>(entry.size);
	logInfo("Games: extracting " + std::to_string(volumes.paths.size()) + " volume(s) of " + volumes.base + " ("
		+ humanBytes(static_cast<int64_t>(contents)) + " inside" + (password.isEmpty() ? "" : ", with a password")
		+ ")");

	const QDir output(job->outputFolder);
	output.mkpath(QStringLiteral("."));
	// Room for what it holds (and its joined package, when it is in parts).
	const QStorageInfo space(output.absolutePath());
	const bool hasParts = std::any_of(listing.entries.begin(), listing.entries.end(),
		[](const library::ArchiveEntry &entry) {
			std::string base;
			int index = -1;
			return parsePkgPartName(QFileInfo(QString::fromStdString(entry.path)).fileName().toStdString(), &base,
				&index);
		});
	const uint64_t needed = contents * (hasParts ? 2 : 1) + (32ull << 20);
	if(space.isValid() && space.bytesAvailable() > 0 && static_cast<uint64_t>(space.bytesAvailable()) < needed)
	{
		*error = std::string(QT_TRANSLATE_NOOP("Messages", "Not enough free space for the whole package")) + " ("
			+ humanBytes(static_cast<int64_t>(needed)) + ", " + humanBytes(space.bytesAvailable()) + ")";
		return false;
	}

	// Into a folder of its own in the output folder, gone once the job ends
	// (what it held is moved out of it first).
	const QString scratch = output.filePath(QStringLiteral(".orbislink-extract-") + job->id);
	QDir(scratch).removeRecursively();
	if(!QDir().mkpath(scratch))
	{
		*error = "could not make the folder " + scratch.toStdString();
		return false;
	}
	struct Scratch
	{
		QString path;
		~Scratch() { QDir(path).removeRecursively(); }
	} cleanup { scratch };

	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->stage = QStringLiteral("extract");
	}
	tick();
	std::string said;
	const int code = ArchiveTool::extract(job->sevenZip, job->archiveFirst, scratch, password,
		[&]() { return job->cancel.load() || stopping_.load(); },
		[&](double percent) {
			{
				std::lock_guard<std::mutex> lock(mutex_);
				job->percent = std::min(99.0, percent);
				job->measure(static_cast<uint64_t>(double(contents) * percent / 100.0), contents);
			}
			tick();
		},
		&said);
	if(code == ArchiveTool::kStopped)
	{
		*error = "cancelled";
		return false;
	}
	if(code == ArchiveTool::kNotStarted)
	{
		*error = said;
		return false;
	}
	// 1 is a warning (a file it could not set the time of, say): what it
	// extracted is checked below all the same.
	if(code != 0 && code != 1)
	{
		const std::string problem = library::sevenZipProblem(said, code);
		if(said.find("Wrong password") != std::string::npos)
			passwordProblem();
		logWarning("Games: 7-Zip stopped with exit code " + std::to_string(code) + " — " + problem);
		*error = problem;
		return false;
	}

	// The packages it held: a package in parts is joined (into the output
	// folder); the others are moved there as they are.
	struct Found
	{
		QString path;
		qint64 size = 0;
		int order = 0;
	};
	std::map<QString, std::vector<QString>> sets; // folder + base → parts
	std::vector<Found> singles;
	QDirIterator it(scratch, { QStringLiteral("*.pkg"), QStringLiteral("*.PKG"), QStringLiteral("*.Pkg") },
		QDir::Files, QDirIterator::Subdirectories);
	std::vector<QString> pkgs;
	while(it.hasNext())
		pkgs.push_back(it.next());
	std::sort(pkgs.begin(), pkgs.end());
	pkgs.erase(std::unique(pkgs.begin(), pkgs.end()), pkgs.end());
	for(const QString &path : pkgs)
	{
		std::string base;
		int index = -1;
		if(parsePkgPartName(QFileInfo(path).fileName().toStdString(), &base, &index))
			sets[QFileInfo(path).absolutePath() + QLatin1Char('/') + QString::fromStdString(base)].push_back(path);
		else
			singles.push_back({ path, QFileInfo(path).size(), 0 });
	}
	std::vector<QString> firstParts;
	for(auto &[key, parts] : sets)
	{
		QString first;
		for(const QString &part : parts)
		{
			std::string base;
			int index = -1;
			if(parsePkgPartName(QFileInfo(part).fileName().toStdString(), &base, &index) && index == 0)
				first = part;
		}
		// A lone "<name>_1.pkg" is a package of its own.
		if(first.isEmpty() || parts.size() < 2)
		{
			for(const QString &part : parts)
				singles.push_back({ part, QFileInfo(part).size(), 0 });
			continue;
		}
		firstParts.push_back(first);
	}
	if(firstParts.empty() && singles.empty())
	{
		// Kept, beside the output folder's packages: what it held is the user's.
		QString kept = output.filePath(QString::fromStdString(volumes.base));
		for(int n = 2; QFileInfo::exists(kept); ++n)
			kept = output.filePath(QStringLiteral("%1 (%2)").arg(QString::fromStdString(volumes.base)).arg(n));
		QDir().rename(scratch, kept);
		*error = std::string(QT_TRANSLATE_NOOP("Messages", "No package (.pkg) is in the archive; what it holds is in"))
			+ ": " + QDir::toNativeSeparators(kept).toStdString();
		return false;
	}

	std::vector<Found> made;
	for(const QString &first : firstParts)
	{
		std::string joined;
		if(!runJoin(job, first, tick, &joined, error))
			return false;
		const QString path = QString::fromStdString(joined);
		made.push_back({ path, QFileInfo(path).size(), 0 });
	}
	for(const Found &single : singles)
	{
		const QString name = QFileInfo(single.path).fileName();
		QString target = output.filePath(name);
		for(int n = 2; QFileInfo::exists(target); ++n)
			target = output.filePath(QStringLiteral("%1 (%2).pkg").arg(QFileInfo(name).completeBaseName()).arg(n));
		if(!QDir().rename(single.path, target))
		{
			*error = "could not move " + name.toStdString() + " into the output folder";
			return false;
		}
		made.push_back({ QDir::toNativeSeparators(target), single.size, 0 });
	}
	// The game first, then its updates and add-ons (the order they install in).
	for(Found &found : made)
	{
		const PkgInfo info = PkgInspector(PkgInspector::Options { false, 4u * 1024 * 1024, 0 }).inspect(found.path.toStdString());
		found.order = info.valid ? pkgCategoryInstallOrder(info.kind) : 1000;
	}
	std::stable_sort(made.begin(), made.end(), [](const Found &a, const Found &b) {
		return a.order != b.order ? a.order < b.order : a.size > b.size;
	});
	{
		const PkgInfo info = PkgInspector(PkgInspector::Options { false, 4u * 1024 * 1024, 0 }).inspect(made.front().path.toStdString());
		std::lock_guard<std::mutex> lock(mutex_);
		if(info.valid)
		{
			job->title = QString::fromStdString(info.displayTitle());
			job->titleId = QString::fromStdString(info.titleId);
			job->platform = info.ps5 ? QStringLiteral("ps5") : QStringLiteral("ps4");
		}
	}
	*pkgPath = made.front().path.toStdString();
	for(size_t i = 1; i < made.size(); ++i)
		*extras << made[i].path;
	logInfo("Games: extracted " + std::to_string(made.size()) + " package(s) from " + volumes.base);
	return true;
}

void GamesController::packPs5(const QString &source, bool install)
{
#ifdef ORBISLINK_HAS_FPKG
	ensureOutputFolder();
	auto job = std::make_shared<Job>();
	job->packFolder = source;
	job->ps5Pack = true;
	job->path = source;
	job->listedPath = source;
	const QFileInfo info(source);
	job->title = info.isDir() ? info.fileName() : info.completeBaseName();
	job->platform = QStringLiteral("ps5");
	job->install = install;
	takeSettings(*job);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->id = QString::number(nextId_++);
		jobs_.push_back(job);
	}
	wakeup_.notify_all();
	publish();
	emit app_->showPanel(QStringLiteral("queue"));
#else
	Q_UNUSED(source);
	Q_UNUSED(install);
#endif
}

void GamesController::imagePs5(const QString &source, bool send)
{
#ifdef ORBISLINK_HAS_FPKG
	ensureOutputFolder();
	auto job = std::make_shared<Job>();
	job->packFolder = source;
	job->ps5Pack = true;
	job->ps5Target = QStringLiteral("ffpkg");
	job->path = source;
	job->listedPath = source;
	const QFileInfo info(source);
	job->title = info.isDir() ? info.fileName() : info.completeBaseName();
	// A game folder names itself in its param.json.
	QFile params(QDir(source).filePath(QStringLiteral("sce_sys/param.json")));
	if(info.isDir() && params.size() < 1024 * 1024 && params.open(QIODevice::ReadOnly))
	{
		const library::AppParams read = library::readParamJson(params.readAll().toStdString());
		if(read.ok)
		{
			if(!read.title.empty())
				job->title = QString::fromStdString(read.title);
			job->titleId = QString::fromStdString(read.titleId);
		}
	}
	job->platform = QStringLiteral("ps5");
	// Not installed: copied where ShadowMountPlus looks, on the console's
	// own storage.
	job->sendBack = send;
	job->storageFolder = QStringLiteral("/data/homebrew/");
	takeSettings(*job);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->id = QString::number(nextId_++);
		jobs_.push_back(job);
	}
	wakeup_.notify_all();
	publish();
	emit app_->showPanel(QStringLiteral("queue"));
#else
	Q_UNUSED(source);
	Q_UNUSED(send);
#endif
}

bool GamesController::runPs5Join(const std::shared_ptr<Job> &job, const PkgPartSet &set, const QString &target,
	const std::function<void()> &tick, std::string *error)
{
	// Packwright joins a PS5 package's parts and checks what this does not:
	// the container's and the image's digests, before and after.
	const QString program = job->packwright;
	if(program.isEmpty())
	{
		*error = QT_TRANSLATE_NOOP("Messages", "A PS5 package in parts is joined by Packwright, which is not installed. "
			"Get it from github.com/itsmemac/Packwright (free, GPL-3.0), or show where it is in the settings.");
		return false;
	}
	const QStorageInfo space(QFileInfo(target).absolutePath());
	const uint64_t needed = static_cast<uint64_t>(set.totalSize) + (64ull << 20);
	if(space.isValid() && space.bytesAvailable() > 0 && static_cast<uint64_t>(space.bytesAvailable()) < needed)
	{
		*error = std::string(QT_TRANSLATE_NOOP("Messages", "Not enough free space for the whole package")) + ": "
			+ humanBytes(space.bytesAvailable()) + " / " + humanBytes(set.totalSize);
		return false;
	}
	const QStringList arguments { QStringLiteral("merge"), QDir::toNativeSeparators(QString::fromStdString(set.parts.front())),
		QStringLiteral("-o"), QDir::toNativeSeparators(target) };
	logInfo("Games: joining a PS5 package in " + std::to_string(set.parts.size()) + " parts with Packwright ("
		+ program.toStdString() + "): merge \"" + set.parts.front() + "\" -o \"" + target.toStdString() + "\"");
	QStringList said;
	bool crashed = false;
	const int code = runPackwright(job, program, arguments, tick, &said, &crashed, error);
	if(code == kPackwrightNotStarted)
		return false;
	if(code == kPackwrightCancelled || code == 130)
	{
		QFile::remove(target);
		job->cancel.store(true);
		*error = "cancelled";
		return false;
	}
	// What it wrote, read again here too: the size of the parts, and a PS5
	// package's header with the same content ID.
	const QFileInfo made(target);
	if(code == 0 && made.exists())
	{
		const PkgInfo info = PkgInspector(PkgInspector::Options { false, 4u * 1024 * 1024, 0 }).inspect(target.toStdString());
		if(info.valid && info.ps5 && info.contentId == set.contentId && made.size() == set.totalSize)
		{
			logInfo("Games: Packwright joined " + set.base + " (" + humanBytes(made.size()) + ")"
				+ (said.isEmpty() ? std::string() : ": " + said.last().toStdString()));
			std::lock_guard<std::mutex> lock(mutex_);
			job->percent = 100;
			return true;
		}
		logWarning("Games: what Packwright joined does not read back as the package (" + info.error + ", "
			+ std::to_string(made.size()) + " of " + std::to_string(set.totalSize) + " bytes): " + target.toStdString());
		QFile::remove(target);
		*error = QT_TRANSLATE_NOOP("Messages", "The joined package could not be read back");
		return false;
	}
	logWarning("Games: Packwright stopped with exit code " + std::to_string(code) + (crashed ? " (it crashed)" : "")
		+ "; its last lines:");
	for(const QString &line : said)
		logWarning("  Packwright: " + line.toStdString());
	QFile::remove(target);
	*error = "Packwright could not join the parts (exit code " + std::to_string(code) + ")"
		+ (said.isEmpty() ? std::string() : ": " + said.last().toStdString());
	return false;
}

int GamesController::runPackwright(const std::shared_ptr<Job> &job, const QString &program, const QStringList &arguments,
	const std::function<void()> &tick, QStringList *said, bool *crashed, std::string *error)
{
	QProcess process;
	process.setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_UNIX
	// A group of its own: a launcher script's children go with it when it is stopped.
	process.setChildProcessModifier([]() { ::setsid(); });
#endif
	// Stopped with whatever it started (a .cmd's cmd.exe runs Packwright
	// as a child; so may a launcher script).
	auto stopAll = [&process]() {
		if(process.state() == QProcess::NotRunning)
			return;
#ifdef Q_OS_WIN
		QProcess::execute(QStringLiteral("taskkill"), { QStringLiteral("/PID"),
			QString::number(process.processId()), QStringLiteral("/T"), QStringLiteral("/F") });
#elif defined(Q_OS_UNIX)
		if(process.processId() > 0)
			::kill(-static_cast<pid_t>(process.processId()), SIGKILL);
#endif
		process.kill();
		process.waitForFinished(5000);
	};
#ifdef Q_OS_WIN
	if(program.endsWith(QStringLiteral(".cmd"), Qt::CaseInsensitive)
		|| program.endsWith(QStringLiteral(".bat"), Qt::CaseInsensitive))
	{
		// A .cmd runs through cmd.exe, which reads its own command line: /s
		// takes only the outer quotes off, so paths with spaces stay whole.
		QString line = QStringLiteral("/d /s /c \"\"") + program + QLatin1Char('"');
		for(const QString &argument : arguments)
			line += QStringLiteral(" \"") + argument + QLatin1Char('"');
		line += QLatin1Char('"');
		process.setProgram(QStringLiteral("cmd.exe"));
		process.setNativeArguments(line);
		process.start();
	}
	else
#endif
		process.start(program, arguments);
	if(!process.waitForStarted(15000))
	{
		*error = "Packwright did not start (" + process.errorString().toStdString() + ")";
		return kPackwrightNotStarted;
	}
	QByteArray pending;
	while(process.state() != QProcess::NotRunning)
	{
		if(job->cancel.load() || stopping_.load())
		{
			stopAll();
			return kPackwrightCancelled;
		}
		process.waitForReadyRead(250);
		pending += process.readAll();
		// "Stage" lines, and "  42%" on lines of their own (its output is
		// not a terminal), or after a \r.
		pending.replace('\r', '\n');
		int end;
		while((end = pending.indexOf('\n')) >= 0)
		{
			const QString line = QString::fromUtf8(pending.left(end)).trimmed();
			pending.remove(0, end + 1);
			if(line.isEmpty())
				continue;
			const QRegularExpressionMatch percent = QRegularExpression(QStringLiteral("(\\d{1,3})%$")).match(line);
			if(percent.hasMatch())
			{
				std::lock_guard<std::mutex> lock(mutex_);
				job->percent = std::min(99.0, percent.captured(1).toDouble());
			}
			else
			{
				*said << line;
				if(said->size() > 6)
					said->removeFirst();
				logDebug("Packwright: " + line.toStdString());
			}
			tick();
		}
	}
	process.waitForFinished(-1);
	pending += process.readAll();
	for(const QString &line : QString::fromUtf8(pending).split(QLatin1Char('\n'), Qt::SkipEmptyParts))
		*said << line.trimmed();
	if(crashed)
		*crashed = process.exitStatus() == QProcess::CrashExit;
	return process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
}

bool GamesController::runPs5Pack(const std::shared_ptr<Job> &job, const std::function<void()> &tick,
	std::string *pkgPath, std::string *error)
{
	const QString program = job->packwright;
	if(program.isEmpty())
	{
		const std::string &chosen = job->packwrightChosen;
		logWarning("Games: Packwright not found (chosen: " + (chosen.empty() ? std::string("none") : chosen)
			+ "; its install folders and the PATH looked in too).");
		*error = QT_TRANSLATE_NOOP("Messages", "Packwright is not installed: it makes PS5 packages. Get it from "
			"github.com/itsmemac/Packwright (free, GPL-3.0), or show where it is with Choose… in the game's details.");
		return false;
	}
	const QDir output(job->outputFolder);
	output.mkpath(QStringLiteral("."));
	const QFileInfo source(job->packFolder);
	const QString base = source.isDir() ? source.fileName() : source.completeBaseName();
	const QString target = job->ps5Target.isEmpty() ? QStringLiteral("pkg") : job->ps5Target;
	*pkgPath = QDir::toNativeSeparators(output.filePath(base + QLatin1Char('.') + target)).toStdString();
	// What it is made from, for the panel's totals, and room for what is made
	// (about as big), checked before minutes are spent on it.
	uint64_t bytes = 0;
	if(source.isDir())
	{
		QDirIterator files(job->packFolder, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
		while(files.hasNext())
		{
			files.next();
			bytes += static_cast<uint64_t>(std::max<qint64>(0, files.fileInfo().size()));
		}
	}
	else
		bytes = static_cast<uint64_t>(std::max<qint64>(0, source.size()));
	const QStorageInfo space(output.absolutePath());
	const uint64_t needed = bytes + bytes / 20 + (64ull << 20);
	if(space.isValid() && space.bytesAvailable() > 0 && static_cast<uint64_t>(space.bytesAvailable()) < needed)
	{
		*error = "not enough free space in the output folder (needs about " + std::to_string(needed >> 20)
			+ " MB, has " + std::to_string(space.bytesAvailable() >> 20) + " MB)";
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->stage = QStringLiteral("image");
		job->percent = 0;
		job->sourceBytes = bytes;
	}
	tick();

	QStringList arguments { QStringLiteral("convert"), QDir::toNativeSeparators(job->packFolder),
		QStringLiteral("--to"), target, QStringLiteral("-o"), QString::fromStdString(*pkgPath),
		QStringLiteral("--overwrite") };
	logInfo("Games: making a PS5 " + std::string(target == QLatin1String("pkg") ? "package" : "image") + " of \""
		+ job->packFolder.toStdString() + "\" with Packwright ("
		+ program.toStdString() + "): " + [&arguments]() {
			// Each argument as given: quoted when it has a space.
			QStringList shown;
			for(const QString &argument : arguments)
				shown << (argument.contains(QLatin1Char(' ')) ? QLatin1Char('"') + argument + QLatin1Char('"') : argument);
			return shown.join(QLatin1Char(' ')).toStdString();
		}());
	QStringList said;
	bool crashed = false;
	const int code = runPackwright(job, program, arguments, tick, &said, &crashed, error);
	if(code == kPackwrightNotStarted)
		return false;
	if(code == kPackwrightCancelled)
	{
		QFile::remove(QString::fromStdString(*pkgPath));
		*error = "cancelled";
		return false;
	}
	if(code == 0 && QFileInfo::exists(QString::fromStdString(*pkgPath)) && target != QLatin1String("pkg"))
	{
		// An image: its start read back, to be the file system its name says
		// (a UFS2 superblock for .ffpkg) before it goes to the console; the
		// card keeps the folder's name and title ID.
		std::vector<uint8_t> head;
		{
			QFile image(QString::fromStdString(*pkgPath));
			if(image.open(QIODevice::ReadOnly))
			{
				const QByteArray bytes = image.read(static_cast<qint64>(library::kImageHeadBytes));
				head.assign(bytes.constBegin(), bytes.constEnd());
			}
		}
		if(library::checkImageHead("." + target.toStdString(), head) == library::ImageCheck::Differs)
		{
			logWarning("Games: what Packwright made is not a " + target.toStdString()
				+ " image (no such file system at its start); not used: " + *pkgPath);
			QFile::remove(QString::fromStdString(*pkgPath));
			*error = "what Packwright made is not the image it should be (its file system is not there)";
			return false;
		}
		logInfo("Games: Packwright made the image " + *pkgPath + " ("
			+ humanBytes(QFileInfo(QString::fromStdString(*pkgPath)).size()) + ").");
		std::lock_guard<std::mutex> lock(mutex_);
		job->percent = 100;
		return true;
	}
	if(code == 0 && QFileInfo::exists(QString::fromStdString(*pkgPath)))
	{
		// What it made, read back: its title and ID for the card.
		const PkgInfo made = PkgInspector(PkgInspector::Options { false, 4u * 1024 * 1024, 0 }).inspect(*pkgPath);
		if(made.valid)
			logInfo("Games: Packwright made " + made.titleId + " (" + (made.ps5 ? "PS5" : "PS4") + ", "
				+ (made.official ? "official" : "fake") + ", version " + made.appVersion + ", needs firmware "
				+ (made.requiredFirmware ? firmwareText(made.requiredFirmware) : std::string("-")) + ").");
		else
			logWarning("Games: what Packwright made does not read as a package (" + made.error + "): "
				+ *pkgPath);
		std::lock_guard<std::mutex> lock(mutex_);
		if(made.valid)
		{
			job->title = QString::fromStdString(made.displayTitle());
			job->titleId = QString::fromStdString(made.titleId);
		}
		job->percent = 100;
		return true;
	}
	// Its last words, for the log: why it stopped.
	if(code != 130)
	{
		logWarning("Games: Packwright stopped with exit code " + std::to_string(code)
			+ (crashed ? " (it crashed)" : "")
			+ (code == 0 ? " but made no file" : "") + "; its last lines:");
		for(const QString &line : said)
			logWarning("  Packwright: " + line.toStdString());
	}
	QFile::remove(QString::fromStdString(*pkgPath));
	// 130: stopped from outside (its own cancel, a signal): a cancel, not a failure.
	if(code == 130)
		job->cancel.store(true);
	*error = code == 130 ? std::string("cancelled")
		: "Packwright could not make it (exit code " + std::to_string(code) + ")"
			+ (said.isEmpty() ? std::string() : ": " + said.last().toStdString());
	return false;
}

void GamesController::packFolder(const QString &folder, bool install)
{
#ifdef ORBISLINK_HAS_FPKG
	ensureOutputFolder();
	auto job = std::make_shared<Job>();
	job->packFolder = folder;
	job->path = folder;
	job->listedPath = folder;
	job->title = QFileInfo(folder).fileName();
	job->platform = QStringLiteral("ps4");
	job->install = install;
	takeSettings(*job);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->id = QString::number(nextId_++);
		jobs_.push_back(job);
	}
	wakeup_.notify_all();
	publish();
	emit app_->showPanel(QStringLiteral("queue"));
#else
	Q_UNUSED(folder);
	Q_UNUSED(install);
#endif
}

} // namespace orbislink
