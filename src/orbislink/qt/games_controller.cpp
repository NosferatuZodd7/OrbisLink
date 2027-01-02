// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/games_controller.h"

#include "orbislink/common/disk.h"
#include "orbislink/common/installation.h"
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
#include "orbislink/qt/backdrop.h"
#include "orbislink/qt/converter_tool.h"
#include "orbislink/qt/translate_message.h"
#include "orbislink/queue/install_queue.h"
#include "orbislink/settings/settings_store.h"
#include "orbislink/update/sha256.h"

#ifdef ORBISLINK_HAS_FPKG
#include "orbislink/fpkg/classic_converter.h"
#include "orbislink/fpkg/cue_sheet.h"
#include "orbislink/fpkg/classic_settings.h"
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
#include <QSaveFile>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <utility>
#include <vector>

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
	// The middle of it in the canvas's shape. A cover of one line has no side of zero either.
	const QSize middle = canvas.size().scaled(cover.size(), Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
	QImage fill = cover.copy((cover.width() - middle.width()) / 2, (cover.height() - middle.height()) / 2, middle.width(), middle.height());
	// A strong, smooth blur (easy-ps2-fpkg's is Gaussian, radius 14): three
	// box blurs on a quarter-size copy, then back to full size.
	fill = boxBlur(fill.scaled(std::max(1, width / 4), std::max(1, height / 4), Qt::IgnoreAspectRatio,
					   Qt::SmoothTransformation),
		4, 3)
			   .scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	QPainter p(&canvas);
	p.drawImage(0, 0, fill);
	p.fillRect(canvas.rect(), QColor(0, 0, 0, 115)); // brightness 0.55
	const QImage front = cover.scaled(cover.size().scaled(width, height, Qt::KeepAspectRatio).expandedTo(QSize(1, 1)),
		Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	p.drawImage((width - front.width()) / 2, (height - front.height()) / 2, front);
	p.end();
	return canvas;
}

// The icon (512×512) and background (1920×1080) from the game's cover, or
// nothing when it has none: the emulator's own art stays then.
bool fetchCover(const char *collection, const std::string &serial, const std::atomic<bool> &cancel,
	fpkg::Bytes *icon, fpkg::Bytes *background)
{
	// The documentation screenshots fetch no cover art (covers carry logos).
	if(qEnvironmentVariableIsSet("ORBISLINK_NO_COVER_DOWNLOADS"))
		return false;
	HttpClient http(20000);
	HttpClient::FetchOptions options;
	options.headers = {"User-Agent: OrbisLink"};
	options.cancel = &cancel;
	const HttpResponse r = http.fetch(QString::fromLatin1(collection).arg(QString::fromStdString(serial)).toStdString(), options);
	if(!r.transportOk || r.status != 200 || r.body.empty())
		return false;
	const QImage cover = QImage::fromData(reinterpret_cast<const uchar *>(r.body.data()), static_cast<int>(r.body.size()));
	if(cover.isNull())
		return false;
	*icon = png(composeCover(cover, 512, 512));
	*background = png(composeCover(cover, 1920, 1080));
	return true;
}

std::vector<std::string> linesOf(const QString &text)
{
	std::vector<std::string> lines;
	for(const QString &line : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts))
		lines.push_back(line.toStdString());
	return lines;
}

// What PCSX2's collection has for one disc, by its name there
// (fpkg::patchFileName): empty when that is nothing. Kept for some days, a
// "nothing" too. False when it cannot be known now: no copy, and no internet
// or an answer that is something else (the page of a network that asks for a login).
bool fetchPatches(const std::string &name, const std::atomic<bool> *cancel, std::string *text)
{
	constexpr qint64 freshDays = 3;
	text->clear();
	const QString path = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
		.filePath(QStringLiteral("ps2-patches/") + QString::fromStdString(name));
	const QFileInfo kept(path);
	const auto readKept = [&]() {
		QFile in(path);
		if(!in.open(QIODevice::ReadOnly))
			return false;
		*text = in.readAll().toStdString();
		if(text->empty() || fpkg::isPnach(*text))
			return true;
		text->clear();
		return false;
	};
	if(kept.exists() && kept.lastModified().daysTo(QDateTime::currentDateTime()) < freshDays && readKept())
		return true;
	HttpClient http(10000);
	HttpClient::FetchOptions options;
	options.headers = {"User-Agent: OrbisLink"};
	options.httpsRedirectsOnly = true;
	options.maxBytes = fpkg::kMaxPnach;
	options.cancel = cancel;
	const HttpResponse r = http.fetch(qEnvironmentVariable("ORBISLINK_PS2_PATCHES_URL", QString::fromLatin1(GamesController::kPs2PatchesUrl))
		.arg(QString::fromStdString(name)).toStdString(), options);
	if(!r.transportOk || (r.status != 404 && (r.status != 200 || !fpkg::isPnach(r.body))))
		return readKept();
	if(r.status == 200)
		*text = r.body;
	QDir().mkpath(kept.absolutePath());
	QSaveFile out(path);
	if(!out.open(QIODevice::WriteOnly) || out.write(text->data(), static_cast<qint64>(text->size())) < 0 || !out.commit())
		logWarning("Games: could not write " + path.toStdString());
	return true;
}

bool hasKey(const fpkg::DiscInfo &disc)
{
	return disc.libcrypt != 0 || std::any_of(disc.moreDiscs.begin(), disc.moreDiscs.end(), hasKey);
}

// A .sbi or .sub that gives no key.
bool hasUnreadKey(const fpkg::DiscInfo &disc)
{
	return disc.subchannelFile || std::any_of(disc.moreDiscs.begin(), disc.moreDiscs.end(), hasUnreadKey);
}

QString mayStop()
{
	return QLatin1Char(' ') + GamesController::tr("If this game has copy protection, it may stop.");
}

// What there is to say of the copy protection of a PS1 game's discs.
QStringList keyNotes(const fpkg::DiscInfo &disc, const QJsonObject &settings)
{
	QStringList notes;
	if(fpkg::hasOwnKey(linesOf(settings.value(QStringLiteral("lines")).toString())))
		return notes;
	if(fpkg::keysDiffer(disc) && !settings.value(QStringLiteral("apart")).toBool())
		notes << GamesController::tr("The discs of this game have different copy protection keys, and the package changes the key "
			"with the disc. This is not tried on a console yet.");
	for(size_t n = 0; hasKey(disc) && n <= disc.moreDiscs.size(); ++n)
		if(const fpkg::DiscInfo &one = n == 0 ? disc : disc.moreDiscs[n - 1]; one.libcrypt == 0 && !one.subchannelFile)
			notes << GamesController::tr("No .sbi was found for disc %1, and another disc of this game has a copy protection key: "
				"the game may stop on that one.").arg(n + 1);
	return notes;
}

// No internet, a busy server or a file that is not what it should be.
QString patchesNotRead()
{
	return GamesController::tr("PCSX2's collection of patches could not be read now. Try again later.");
}

// A patch as its authors call it, and what it is for in our words and theirs.
QVariantMap patchShown(const fpkg::GamePatch &patch)
{
	using Kind = fpkg::GamePatch::Kind;
	QStringList about {
		patch.kind == Kind::FrameRate ? GamesController::tr("More frames a second: some games then run too fast, or the console cannot keep up.")
		: patch.kind == Kind::Ntsc ? GamesController::tr("Starts the European game in 60 Hz, like the American one.")
		: patch.kind == Kind::Progressive ? GamesController::tr("Draws every line of the picture each time, not every other one.")
		: patch.kind == Kind::Blur ? GamesController::tr("Takes off a blur, a glow or a grain the game adds.")
								   : GamesController::tr("Fills the black bars the game leaves.") };
	// Written by others: not without end.
	const QString says = QString::fromStdString(patch.about).left(300), by = QString::fromStdString(patch.authors).left(200);
	if(!says.isEmpty())
		about << says;
	if(!by.isEmpty())
		about << GamesController::tr("By %1.").arg(by);
	return { { QStringLiteral("name"), QString::fromStdString(patch.name) }, { QStringLiteral("about"), about.join(QLatin1Char(' ')) } };
}

// The archive at kClassicsAssetsUrl, as it has always been: what is packed
// with every game comes out of it, so nothing else is taken for it.
constexpr char kClassicsAssetsSha256[] = "3a23ceb4cf29f0dd93f02a961a1e8624a2724785a8dc29be3933247134d91707";
// The archive (105 MB) and what is unpacked from it (133 MB).
constexpr qint64 kClassicsAssetsRoom = 260ll << 20;

// What a game's settings keep as text ("patches": a name a line), and as yes or no.
constexpr const char *kClassicTexts[] = { "emulator", "displayMode", "quality", "pad", "lines", "icon", "background", "patches",
	"script" };
constexpr const char *kClassicSwitches[] = { "widescreen", "plain", "apart", "sixtyHertz", "skipLogos" };

// The picture the user chose, in the emulator's own options. The PS2 one
// draws at twice the resolution and smooths edges unless told otherwise.
std::vector<std::string> qualityLines(const std::string &platform, const QString &quality)
{
	if(platform != "ps2")
		return quality == QLatin1String("sharp") ? std::vector<std::string>{ "--scale=6" }
			: quality == QLatin1String("original") ? std::vector<std::string>{ "--scale=1" }
												   : std::vector<std::string>{};
	return quality == QLatin1String("sharp") ? std::vector<std::string>{ "--gs-uprender=2x2", "--gs-upscale=point" }
		: quality == QLatin1String("original") ? std::vector<std::string>{ "--gs-uprender=none", "--gs-upscale=none" }
											   : std::vector<std::string>{};
}

// The game's name from the emulator's title list, else from its file. The list
// has a game on several discs once a disc.
QString titleOf(const fpkg::DiscInfo &disc, const fpkg::EmulatorInfo &emulators)
{
	std::string title = fpkg::lookupTitle(
		disc.platform == "ps2" ? emulators.titleDatabase : emulators.ps1TitleDatabase, disc.titleId);
	if(!disc.moreDiscs.empty())
		title = fpkg::titleWithoutDisc(title);
	return QString::fromStdString(title.empty() ? disc.title : title);
}

// What the interface shows of a disc that was dropped.
QVariantMap droppedDisc(const fpkg::DiscInfo &disc, const fpkg::EmulatorInfo &emulators)
{
	QVariantMap item;
	item[QStringLiteral("path")] = QString::fromStdString(disc.listedPath);
	item[QStringLiteral("fileName")] = QFileInfo(QString::fromStdString(disc.listedPath)).fileName();
	item[QStringLiteral("platform")] = QString::fromStdString(disc.platform);
	item[QStringLiteral("titleId")] = QString::fromStdString(disc.titleId);
	item[QStringLiteral("title")] = titleOf(disc, emulators);
	item[QStringLiteral("discs")] = static_cast<int>(1 + disc.moreDiscs.size());
	item[QStringLiteral("problem")] = disc.platform.empty() && disc.problem.empty()
		? GamesController::tr("Not a PS1/PS2 disc this can convert.") : translateMessage(fpkg::whyNotConverted(disc));
	return item;
}

// The discs in dropped paths: a file as it is, a folder searched. A .cue and
// its .bin dropped together are one disc.
std::vector<fpkg::DiscInfo> readDropped(const QStringList &paths)
{
	std::vector<fpkg::DiscInfo> found;
	std::set<std::string> seen;
	auto add = [&](fpkg::DiscInfo disc, const QString &dropped) {
		if(!disc.path.empty() && !seen.insert(disc.path).second)
			return;
		if(disc.listedPath.empty())
			disc.listedPath = dropped.toStdString();
		found.push_back(std::move(disc));
	};
	for(const QString &path : paths)
	{
		if(!QFileInfo(path).isDir())
		{
			add(fpkg::inspectDisc(path.toStdString()), path);
			continue;
		}
		for(fpkg::DiscInfo &disc : fpkg::scanFolder(path.toStdString()))
			if(!disc.platform.empty())
				add(std::move(disc), path);
	}
	return found;
}

// Every file a game is read from, the .cue first; its other discs too.
QStringList filesOf(const fpkg::DiscInfo &disc)
{
	QStringList files;
	auto add = [&files](const std::string &path) {
		const QString file = QString::fromStdString(path);
		if(!file.isEmpty() && !files.contains(file))
			files << file;
	};
	add(disc.listedPath);
	if(disc.parts.empty())
		add(disc.path);
	for(const fpkg::DiscPart &part : disc.parts)
		add(part.path);
	for(const fpkg::DiscInfo &other : disc.moreDiscs)
		files << filesOf(other);
	return files;
}
#endif

// The folder comes from the environment, in the system's own encoding: on
// Windows not UTF-8, which matters for a user name with accents.
QString inDataFolder(const char *name)
{
	return QString::fromLocal8Bit(joinPath(SettingsStore::defaultDirectory(), name).c_str());
}

QString classicSettingsPath()
{
	return inDataFolder("classic-games.json");
}

#ifdef ORBISLINK_HAS_FPKG
// One disc of a game on several, by itself, has a name that says so: the
// package with all of them keeps its own.
QString packageName(const QString &title, const fpkg::DiscInfo &disc)
{
	std::string name = title.toStdString();
	if(disc.moreDiscs.empty() && disc.discNumber > 0 && fpkg::titleWithoutDisc(name) == name)
		name += " (Disc " + std::to_string(disc.discNumber) + ")";
	return QString::fromStdString(fpkg::packageFileName(name, disc.titleId));
}

// What the packages of this version were made of (madeOf), by their digest.
QString madePackagesPath()
{
	return inDataFolder("classic-packages.json");
}

QJsonObject madePackages()
{
	QFile in(madePackagesPath());
	return in.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(in.readAll()).object() : QJsonObject();
}

// The digest in a package's header, which covers all of it.
QString packageDigest(const QString &path)
{
	QFile in(path);
	return in.open(QIODevice::ReadOnly) && in.seek(0xFE0) ? QString::fromLatin1(in.read(32).toHex()) : QString();
}

// The settings that name a file of the person's.
constexpr const char *kClassicFiles[] = { "script", "icon", "background" };

// Raise `made` when the converter makes something else of the same disc and
// settings (the settings known for some games too): the packages made before
// are not offered then.
QJsonObject madeOf(const fpkg::DiscInfo &disc, const QJsonObject &settings)
{
	QJsonArray discs { static_cast<qint64>(disc.size) };
	for(const fpkg::DiscInfo &other : disc.moreDiscs)
		discs.append(static_cast<qint64>(other.size));
	// 2: a PS1 game has its serial in the config, and 16:9 patches are written
	// by the app. Any other PS2 game is made as it was before that.
	const bool ps1 = disc.platform == "ps1";
	const bool changed = ps1 || settings.value(QStringLiteral("widescreen")).toBool();
	QJsonObject of { { QStringLiteral("made"), changed ? 2 : 1 }, { QStringLiteral("discs"), discs },
		{ QStringLiteral("settings"), settings } };
	if(ps1)
	{
		QJsonArray keys { disc.libcrypt };
		for(const fpkg::DiscInfo &other : disc.moreDiscs)
			keys.append(other.libcrypt);
		of[QStringLiteral("keys")] = keys;
	}
	// Changed since, they make another package.
	for(const char *key : kClassicFiles)
		if(const QFileInfo file(settings.value(QLatin1String(key)).toString()); file.exists())
			of[QLatin1String(key) + QStringLiteral("Of")] = file.lastModified().toMSecsSinceEpoch();
	return of;
}

// A file that is gone is no difference: the package has what was in it.
bool sameMade(QJsonObject made, const QJsonObject &now)
{
	for(const char *key : kClassicFiles)
		if(const QString of = QLatin1String(key) + QStringLiteral("Of"); !now.contains(of))
			made.remove(of);
	return made == now;
}

// Only the worker writes it, one package at a time.
void keepMade(const QString &path, const QJsonObject &of)
{
	QJsonObject all = madePackages();
	all[packageDigest(path)] = of;
	QSaveFile out(madePackagesPath());
	if(!out.open(QIODevice::WriteOnly) || out.write(QJsonDocument(all).toJson(QJsonDocument::Compact)) < 0 || !out.commit())
		logWarning("Games: could not write " + madePackagesPath().toStdString());
}
#endif

// Where ps5upload's converter works, in the output folder: a folder of its own,
// as it deletes the half-made files it finds where it writes, whoever's they are.
QString converterWorkFolder(const QString &output)
{
	return QDir(output).filePath(QStringLiteral(".orbislink-converter-%1").arg(QString::fromStdString(installationId())));
}

void removeWorkFolder(const QString &folder)
{
	// A link put under its name goes, and not what it points at.
	const QFileInfo is(folder);
	if(!is.isSymLink() && !is.isJunction())
		QDir(folder).removeRecursively();
	else if(!QFile::remove(folder))
		QDir().rmdir(folder);
}

// `name` in at most `limit` bytes: a longer one ends in a mark of the whole, so that two cut short stay apart.
QString fittingName(QString name, qsizetype limit)
{
	const QByteArray whole = name.toUtf8();
	const QString mark = whole.size() > limit
		? QLatin1Char(' ') + QString::fromStdString(sha256Hex(whole.toStdString()).substr(0, 8)) : QString();
	while(name.toUtf8().size() + mark.size() > limit || name.endsWith(QLatin1Char(' ')))
		name.chop(name.back().isLowSurrogate() ? 2 : 1);
	return name + mark;
}

// What a PS5 game folder says of itself; not ok for an image.
library::AppParams ps5Params(const QString &folder)
{
	QFile params(QDir(folder).filePath(QStringLiteral("sce_sys/param.json")));
	if(params.size() >= 1024 * 1024 || !params.open(QIODevice::ReadOnly))
		return {};
	return library::readParamJson(params.readAll().toStdString());
}

constexpr const char *kConverterUnusable = QT_TRANSLATE_NOOP("Messages", "The converter cannot be used");
constexpr const char *kConverterNotCome = QT_TRANSLATE_NOOP("Messages", "The converter could not be downloaded");
constexpr const char *kChosenConverterGone = QT_TRANSLATE_NOOP("Messages", "The converter you chose is not there; choose it "
	"again, or ps5upload's, in the ⋮ menu of the game's details");

// What a crash left of a package half made, by this app and not by another that keeps its packages in that folder too. Never while one is being made.
void dropHalfMade(const QString &folder)
{
	if(folder.isEmpty())
		return;
	const QString mine = QStringLiteral(".pkg.%1.building").arg(QString::fromStdString(installationId()));
	// The versions before and orbislink-fpkg do not say whose it is: one still written to is being made.
	const QDateTime anHourAgo = QDateTime::currentDateTime().addSecs(-3600);
	for(const QFileInfo &file : QDir(folder).entryInfoList({ QStringLiteral("*.pkg.building"), QLatin1Char('*') + mine }, QDir::Files))
		if(file.fileName().endsWith(mine) || file.lastModified() < anHourAgo)
			QFile::remove(file.filePath());
	removeWorkFolder(converterWorkFolder(folder));
}

// Where the queue has a send that has not ended.
bool onItsWay(const QString &stage) { return stage == QLatin1String("sending") || stage == QLatin1String("installing"); }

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
	// That folder (or image) is a PS5 game, made by a converter into a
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
	// The archive is large and on the same hard disk as the output folder.
	bool oneHardDisk = false;
	// Stopped by the password (none given, or a wrong one): the panel asks
	// for it.
	bool needsPassword = false;
	bool wrongPassword = false;
	// The other packages the archive held, sent after the first, and the send of each (as sendTask is the first's). One that
	// the console has, or that the queue keeps nothing of any more, leaves the list.
	QStringList extraPkgs;
	QMap<QString, QString> extraTasks;
	QString titleId;
	// The package already in the output folder, sent instead of making it again.
	QString reusePath;
	// What the package this job made was made of (madeOf), also when something was left out of it.
	QJsonObject made;
	QString state = QStringLiteral("waiting"); // waiting, converting, done, error, cancelled
	QString stage;
	double percent = 0;
	QString message;
	QString pkgPath;
	// The queue task the package had before this job (an earlier upload or
	// install of the same file): its outcome is not this job's.
	QString staleTaskId;
	// Its own send in the queue: another conversion of the same game may have made, and sent, the same file. "" before it goes.
	QString sendTask;
	// Still to be sent, or sent again, as far as the queue knows: the file is neither deleted nor written over.
	bool toSend = false;
	QString sendStage; // where that send was when last heard of: "sending", "installing", "installed", "sent", "cancelled", "error"
	// Cut short by the app closing, and brought back stopped.
	bool interrupted = false;
	// A disc on the console: its path there, the folder its package goes
	// back to, and where it was fetched to on this PC (deleted after).
	QString remotePath;
	QString storageFolder;
	QString fetchedFolder;
	// Why what is beside it there, for its copy protection, did not come.
	QString keyNote;
	// What it is made from, in bytes (the disc, or the folder packed): its
	// weight in the panel's totals.
	uint64_t sourceBytes = 0;
	// Its package was deleted from the output folder once the console had it.
	bool pkgRemoved = false;
	// A console has the file, by this card's send or another's: it is deleted once no card needs it.
	bool pkgDelivered = false;
	// The file is not this card's to delete: asked for in the folder too, by this card or another (`forFolder`: by this one)…
	bool pkgKept = false;
	bool forFolder = false;
	// … or written over by another conversion, whose it is now.
	bool pkgReplaced = false;
	// The settings it runs with (takeSettings), not kept in conversions.json:
	// taken again when it is queued again.
	QString outputFolder;
	QString converterChosen;
	bool ownConverterFirst = false;
	std::chrono::steady_clock::time_point askedAt;
	QString sevenZip;
	FtpClient::Config ftp;
	std::atomic<bool> cancel { false };
	// The user's choices for every game (classic-games.json), as they were
	// when it was queued.
	QJsonObject classicSettings;
	// Whose choices: the game's title ID, when it is not the disc's own.
	QString settingsId;
	QJsonObject chosen() const
	{
#ifdef ORBISLINK_HAS_FPKG
		return classicSettings.value(settingsId.isEmpty() ? QString::fromStdString(disc.titleId) : settingsId).toObject();
#else
		return {};
#endif
	}
	// Said on the card once it is done (no cover was found).
	QString doneNote;
#ifdef ORBISLINK_HAS_FPKG
	// As it was scanned; the worker reads it again when its turn comes.
	fpkg::DiscInfo disc;
	// The game's other discs, as listed.
	QStringList moreDiscs;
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

	// The bar and the time left while a package is built, for the step in
	// `stage`. The image is written, then read back whole to be signed: about
	// as long again, so both count.
	void packing(uint64_t done, uint64_t total)
	{
		const double part = total ? double(done) / double(total) : 0.0;
		const bool image = stage == QLatin1String("image"), digest = stage == QLatin1String("digest");
		percent = stage == QLatin1String("prepare") ? part
			: image ? 1.0 + 54.0 * part
			: digest ? 55.0 + 44.0 * part
			: 99.0 + part;
		measure(digest ? total + done : done, image || digest ? 2 * total : total);
	}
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
	// It made that file (its transferKey).
	bool isOf(const QString &file) const
	{
		return state == QLatin1String("done") && !pkgPath.isEmpty() && AppController::transferKey(pkgPath) == file;
	}
	bool hasDelivered() const { return pkgDelivered && !pkgRemoved && !pkgKept && !pkgReplaced; }
	// Its send has not ended.
	bool sending() const { return toSend && (sendStage.isEmpty() || onItsWay(sendStage)); }
	// That file is still of use to it.
	bool wants(const QString &file) const
	{
		const auto is = [&file](const QString &path) { return !path.isEmpty() && AppController::transferKey(path) == file; };
		if(state != QLatin1String("done"))
			return is(reusePath);
		return is(pkgPath) && !pkgRemoved && (toSend || forFolder);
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
	QFile chosen(classicSettingsPath());
	if(chosen.open(QIODevice::ReadOnly))
		classicSettings_ = QJsonDocument::fromJson(chosen.readAll()).object();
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
	if(converterLook_.joinable())
		converterLook_.join();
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

bool GamesController::willSendTo(const std::string &console) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	for(const auto &job : jobs_)
		if((job->install || job->sendBack) && job->console == console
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
	job.sevenZip = job.archiveFirst.isEmpty() ? QString() : sevenZip();
	job.converterChosen = QString::fromStdString(settings.packwrightPath);
	job.ownConverterFirst = settings.ownConverterFirst;
	job.askedAt = std::chrono::steady_clock::now();
	if(job.install || job.sendBack)
		job.console = app_->consoleInUse();
	job.ftp = app_->ftpClientConfigFor(settings.consoleAddress);
	job.classicSettings = classicSettings_;
}

void GamesController::queueJob(const std::shared_ptr<Job> &job)
{
	const std::string asked = job->console;
	takeSettings(*job);
	if(!asked.empty())
		job->console = asked; // another one may be in use since
#ifdef ORBISLINK_HAS_FPKG
	job->titleId = QString::fromStdString(job->disc.titleId);
	for(const fpkg::DiscInfo &disc : job->disc.moreDiscs)
		job->moreDiscs << QString::fromStdString(disc.listedPath);
#endif
	std::lock_guard<std::mutex> lock(mutex_);
	job->id = QString::number(nextId_++);
	jobs_.push_back(job);
}

#ifdef ORBISLINK_HAS_FPKG
bool GamesController::discsApart(const fpkg::DiscInfo &disc) const
{
	return !disc.moreDiscs.empty() && classicSettings_.value(QString::fromStdString(disc.titleId)).toObject()
		.value(QStringLiteral("apart")).toBool();
}
#endif

QVariantMap GamesController::classicSettings(const QString &path) const
{
	QVariantMap out;
#ifdef ORBISLINK_HAS_FPKG
	const auto disc = discs_.find(path);
	if(disc == discs_.end() || disc->second->titleId.empty())
		return out;
	const QJsonObject kept = classicSettings_.value(QString::fromStdString(disc->second->titleId)).toObject();
	for(const char *key : kClassicTexts)
		out[QLatin1String(key)] = kept.value(QLatin1String(key)).toString();
	for(const char *key : kClassicSwitches)
		out[QLatin1String(key)] = kept.value(QLatin1String(key)).toBool();
	out[QStringLiteral("platform")] = QString::fromStdString(disc->second->platform);
	fpkg::DiscInfo now = *disc->second;
	fpkg::readKeys(&now);
	// Data of the original a package cannot carry: such a game may stop.
	out[QStringLiteral("subchannel")] = hasUnreadKey(now);
	out[QStringLiteral("video")] = QString::fromStdString(disc->second->video);
	out[QStringLiteral("discs")] = static_cast<int>(1 + disc->second->moreDiscs.size());
	const fpkg::EmulatorInfo emus = fpkg::findEmulators(assetsFolder().toStdString());
	QStringList notices { translateMessage(disc->second->notice) };
	notices << keyNotes(now, kept);
	if(disc->second->platform == "ps1")
		for(const std::string &name : fpkg::unknownOptions(emus.ps1Dir, linesOf(out[QStringLiteral("lines")].toString())))
			notices << tr("This emulator does not know %1: the line does nothing.").arg(QString::fromStdString(name).left(60));
	notices.removeAll(QString());
	out[QStringLiteral("notice")] = notices.join(QLatin1Char('\n'));
	out[QStringLiteral("known")] = fpkg::hasKnownSettings(disc->second->serial);
	QStringList emulators;
	for(const auto &emulator : emus.ps2Dirs)
		emulators << QString::fromStdString(emulator.first);
	out[QStringLiteral("emulators")] = emulators;
#else
	Q_UNUSED(path);
#endif
	return out;
}

QString GamesController::setClassicSettings(const QString &path, const QVariantMap &values)
{
#ifdef ORBISLINK_HAS_FPKG
	const auto disc = discs_.find(path);
	if(disc == discs_.end() || disc->second->titleId.empty())
		return tr("This disc has no serial to keep settings under.");
	QJsonObject kept;
	for(const char *name : kClassicTexts)
	{
		const QString key = QLatin1String(name);
		const QString value = values.value(key).toString().trimmed();
		if(!value.isEmpty())
			kept[key] = value;
	}
	for(const char *name : kClassicSwitches)
		if(values.value(QLatin1String(name)).toBool())
			kept[QLatin1String(name)] = true;

	// Refused here, not in the middle of a conversion.
	fpkg::ClassicOptions options;
	options.configLines = linesOf(kept.value(QStringLiteral("lines")).toString());
	std::vector<std::string> config, leftOut;
	fpkg::PkgRequest request;
	std::string error;
	if(!(disc->second->platform == "ps2"
			? fpkg::applyPs2Settings(*disc->second, fpkg::EmulatorInfo(), options, &config, &request, &error, &leftOut, &leftOut)
			: fpkg::applyPs1Settings(*disc->second, options, &config, &request, &error, &leftOut)))
		return translateMessage(error);
	const QString id = QString::fromStdString(disc->second->titleId);
	const QJsonObject before = classicSettings_.value(id).toObject();
	const std::vector<std::string> had = linesOf(before.value(QStringLiteral("patches")).toString());
	options.widescreen = kept.value(QStringLiteral("widescreen")).toBool();
	options.patches = linesOf(kept.value(QStringLiteral("patches")).toString());
	// Only as one is turned on, as with the script below.
	const auto offered = patches_.find(path);
	if(offered != patches_.end() && ((options.widescreen && !before.value(QStringLiteral("widescreen")).toBool())
		|| std::any_of(options.patches.begin(), options.patches.end(),
			[&](const std::string &name) { return std::find(had.begin(), had.end(), name) == had.end(); })))
	{
		error = fpkg::clashOf(*offered->second, options);
	}
	// Only as it is chosen: one gone since keeps nothing else from being set.
	const QJsonValue script = kept.value(QStringLiteral("script"));
	std::string text;
	if(error.empty() && script.isString() && script != before.value(QStringLiteral("script")))
		fpkg::readUserScript(script.toString().toStdString(), &text, &error);
	if(!error.empty())
		return translateMessage(error);
	QString seen;
	for(const char *name : { "icon", "background" })
	{
		const QString picture = kept.value(QLatin1String(name)).toString();
		if(!picture.isEmpty() && picture != before.value(QLatin1String(name)).toString()
			&& picture != seen && backdrop::read(picture).isNull())
			return tr("This picture cannot be read: %1. It is damaged, too large or of a kind this version does not read. "
				"Save it again as PNG or JPEG, or smaller, and choose that one.")
				.arg(QFileInfo(picture).fileName());
		seen = picture; // most often the same one for both
	}

	if(kept.isEmpty())
		classicSettings_.remove(id);
	else
		classicSettings_[id] = kept;
	QSaveFile out(classicSettingsPath());
	if(!out.open(QIODevice::WriteOnly)
		|| out.write(QJsonDocument(classicSettings_).toJson(QJsonDocument::Compact)) < 0 || !out.commit())
		return tr("The settings could not be saved: %1").arg(out.errorString());
	return {};
#else
	Q_UNUSED(path);
	Q_UNUSED(values);
	return {};
#endif
}

void GamesController::checkWidescreen(const QString &path)
{
#ifdef ORBISLINK_HAS_FPKG
	const auto disc = discs_.find(path);
	if(disc == discs_.end() || disc->second->platform != "ps2")
		return;
	std::thread([this, life = lifeline_, path, disc = disc->second, folder = assetsFolder().toStdString()]() {
		const std::string name = fpkg::patchFileName(*disc);
		std::string pnach;
		const bool known = name.empty() || fetchPatches(name, nullptr, &pnach);
		const std::vector<fpkg::GamePatch> theirs = fpkg::readPnach(pnach);
		const bool wideTheirs = std::any_of(theirs.begin(), theirs.end(),
			[](const fpkg::GamePatch &patch) { return patch.kind == fpkg::GamePatch::Kind::Widescreen; });
		const auto found = std::make_shared<const std::vector<fpkg::GamePatch>>(
			fpkg::discPatches(*disc, fpkg::findEmulators(folder), pnach));
		life->post([this, path, known, named = !name.empty(), wideTheirs, found, id = QString::fromStdString(disc->titleId)]() {
			patches_[path] = found;
			bool available = false;
			QVariantList shown;
			QString note = known ? QString() : patchesNotRead();
			const QJsonObject kept = classicSettings_.value(id).toObject();
			QStringList chosen = kept.value(QStringLiteral("patches")).toString()
				.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
			for(const fpkg::GamePatch &patch : *found)
			{
				if(patch.kind == fpkg::GamePatch::Kind::Widescreen)
				{
					available = true;
					if(wideTheirs)
						note = patch.authors.empty() // who it is from may be in what it says of itself
							? (tr("The 16:9 patch is from PCSX2's collection.") + QLatin1Char(' ')
								+ QString::fromStdString(patch.about).left(300)).trimmed()
							: tr("The 16:9 patch is from PCSX2's collection, by %1.").arg(QString::fromStdString(patch.authors).left(200));
					continue;
				}
				shown << patchShown(patch);
				chosen.removeAll(QString::fromStdString(patch.name));
			}
			if(!available && kept.value(QStringLiteral("widescreen")).toBool())
				note = (note + QLatin1Char(' ')
					+ tr("The 16:9 patch was not found for this disc now: the game would be made without it.")).trimmed();
			if(known && named && std::none_of(found->begin(), found->end(),
				[](const fpkg::GamePatch &patch) { return patch.kind == fpkg::GamePatch::Kind::Blur; }))
				note = (note + QLatin1Char(' ')
					+ tr("No patch this app can use takes off bloom or blur for this disc, and no other setting here does it.")).trimmed();
			// Chosen before and not there now: they can still be turned off.
			for(const QString &gone : std::as_const(chosen))
				shown << QVariantMap { { QStringLiteral("name"), gone },
					{ QStringLiteral("about"), tr("Not found for this disc now: the game would be made without it.") } };
			emit widescreenChecked(path, available, shown, note);
		});
	}).detach();
#else
	Q_UNUSED(path);
#endif
}

std::string GamesController::applyClassicSettings(const Job &job, fpkg::ClassicOptions *options) const
{
#ifdef ORBISLINK_HAS_FPKG
	const QJsonObject kept = job.chosen();
	const auto text = [&kept](const char *key) { return kept.value(QLatin1String(key)).toString(); };
	options->emulator = text("emulator").toStdString();
	options->displayMode = text("displayMode").toStdString();
	options->patches = linesOf(text("patches"));
	options->pad = text("pad").toStdString();
	options->sixtyHertz = kept.value(QStringLiteral("sixtyHertz")).toBool();
	options->skipLogos = kept.value(QStringLiteral("skipLogos")).toBool();
	options->script = text("script").toStdString();
	options->widescreen = kept.value(QStringLiteral("widescreen")).toBool();
	options->knownSettings = !kept.value(QStringLiteral("plain")).toBool();
	options->configLines = qualityLines(job.disc.platform, text("quality"));
	for(const std::string &line : linesOf(text("lines")))
		options->configLines.push_back(line);
	std::string unread;
	const auto picture = [&](const char *key, int width, int height, fpkg::Bytes *out) {
		if(text(key).isEmpty())
			return;
		const QImage image = backdrop::read(text(key));
		if(image.isNull())
			unread = std::string(QT_TRANSLATE_NOOP("Messages", "The picture chosen for this game cannot be read, so nothing was made. "
				"In the game's settings on the PC choose another one, or the cover, and try again")) + ": "
				+ QFileInfo(text(key)).fileName().toStdString();
		else
			*out = png(composeCover(image, width, height));
	};
	picture("icon", 512, 512, &options->icon);
	picture("background", 1920, 1080, &options->background);
	return unread;
#else
	Q_UNUSED(job);
	Q_UNUSED(options);
	return {};
#endif
}

QString GamesController::pictureTypes() const { return backdrop::fileTypes(); }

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
	app_->updateSettings([&](Settings &s) {
		s.packwrightPath = path;
		s.ownConverterFirst = false;
	});
	lookForConverter();
}

void GamesController::useOwnConverter()
{
	app_->updateSettings([](Settings &s) { s.ownConverterFirst = true; });
	lookForConverter();
}

QVariantMap GamesController::converter() const
{
	const QString chosen = QDir::toNativeSeparators(QString::fromStdString(app_->settings().packwrightPath));
	const bool ownFirst = app_->settings().ownConverterFirst;
	const ConverterRelease *fetch = converterLooked_ ? ConverterTool::toFetch(converter_, ownFirst) : nullptr;
	QStringList text;
	if(converter_.chosenGone && converter_.kind == ConverterTool::Kind::None)
		text << translateMessage(std::string(kChosenConverterGone) + ": " + chosen.toStdString()) + QLatin1Char('.');
	else if(converterLooked_ && !chosen.isEmpty() && !ownFirst && !converter_.chosenGone && !converter_.program.startsWith(chosen))
		text << tr("The program chosen is not a converter OrbisLink knows, so it is not used: %1.").arg(chosen);
	if(fetch && !converter_.own)
		text << tr("The first time, OrbisLink downloads ps5upload's converter (%1; free, by phantomptr, GPL-3.0) from its "
				   "author's GitHub, then converts.").arg(sizeText(static_cast<quint64>(fetch->size)));
	else if(converterLooked_ && converter_.kind == ConverterTool::Kind::None && !converter_.chosenGone)
		text << tr("No converter can be downloaded for this system: choose one in the ⋮ menu.");
	text << tr("The game must be decrypted already.");
	return { { QStringLiteral("text"), text.join(QLatin1Char(' ')) },
		{ QStringLiteral("offersOwn"), (converter_.kind == ConverterTool::Kind::Packwright || converter_.chosenGone) && !fetch && !converterReleases().empty() } };
}

void GamesController::lookForConverter()
{
	if(converterLooking_)
	{
		converterLookAgain_ = true;
		return;
	}
	if(converterLook_.joinable())
		converterLook_.join();
	converterLooking_ = true;
	converterLook_ = std::thread([this, chosen = QString::fromStdString(app_->settings().packwrightPath),
									 ownFirst = app_->settings().ownConverterFirst]() {
		const ConverterTool::Found found = ConverterTool::find(chosen, ownFirst, [this]() { return stopping_.load(); });
		QMetaObject::invokeMethod(this, [this, found]() {
			converterLooking_ = false;
			if(std::exchange(converterLookAgain_, false))
				return lookForConverter();
			converter_ = found;
			converterLooked_ = true;
			emit converterChanged();
		}, Qt::QueuedConnection);
	});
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
	const QStorageInfo drive(QFileInfo(dir).absolutePath());
	if(drive.isValid() && drive.bytesAvailable() < kClassicsAssetsRoom)
	{
		const QString full = tr("There is not enough free space for the emulator files (they need %1 in %2).")
			.arg(sizeText(kClassicsAssetsRoom), QDir::toNativeSeparators(QFileInfo(dir).absolutePath()));
		setAssets(QStringLiteral("error"), 0, full);
		if(error)
			*error = full;
		return false;
	}
	const QString archive = dir + QStringLiteral(".download");
	const QByteArray url = qEnvironmentVariableIsSet("ORBISLINK_CLASSICS_URL")
		? qgetenv("ORBISLINK_CLASSICS_URL") : QByteArray(fpkg::kClassicsAssetsUrl);
	logInfo("Games: downloading the emulator files from " + url.toStdString());
	setAssets(QStringLiteral("downloading"), 0);
	HttpClient http(30000);
	// A download cut short goes on from there next time.
	HttpClient::DownloadOptions resuming;
	resuming.resume = true;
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
		},
		resuming);
	QString why;
	if(!got.ok)
		why = got.status >= 400 ? tr("the server answered %1").arg(got.status) : QString::fromStdString(got.error);
	else if(!qEnvironmentVariableIsSet("ORBISLINK_CLASSICS_URL")
		&& sha256File(archive.toStdString()) != kClassicsAssetsSha256)
	{
		why = tr("what came is not the file OrbisLink knows, and it was not used");
		QFile::remove(archive);
	}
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
			why = translateMessage(unpackError);
		QFile::remove(archive);
	}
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
		std::vector<std::string> notYet;
		const std::vector<fpkg::DiscInfo> discs = fpkg::scanFolder(folder, {}, &notYet);
		QVariantList list;
		std::map<QString, std::shared_ptr<const fpkg::DiscInfo>> read;
		// Two cue sheets for one image are one disc: the one that works.
		std::set<std::string> good;
		for(const fpkg::DiscInfo &d : discs)
			if(d.problem.empty())
				good.insert(d.path);
		for(const fpkg::DiscInfo &d : discs)
		{
			auto &kept = read[QString::fromStdString(d.path)];
			if(kept || (!d.problem.empty() && good.count(d.path) > 0))
				continue;
			kept = std::make_shared<const fpkg::DiscInfo>(d);
			QVariantMap m;
			m[QStringLiteral("path")] = QString::fromStdString(d.path);
			m[QStringLiteral("listedPath")] = QString::fromStdString(d.listedPath);
			m[QStringLiteral("fileName")] = QString::fromStdString(d.fileName);
			m[QStringLiteral("folder")] = QFileInfo(QString::fromStdString(d.listedPath)).absolutePath();
			m[QStringLiteral("platform")] = QString::fromStdString(d.platform);
			m[QStringLiteral("serial")] = QString::fromStdString(d.serial);
			m[QStringLiteral("titleId")] = QString::fromStdString(d.titleId);
			m[QStringLiteral("region")] = QString::fromStdString(d.region);
			m[QStringLiteral("title")] = titleOf(d, emus);
			m[QStringLiteral("format")] = QString::fromStdString(d.format);
			quint64 size = d.size;
			for(const fpkg::DiscInfo &other : d.moreDiscs)
				size += other.size;
			m[QStringLiteral("size")] = static_cast<double>(size);
			m[QStringLiteral("sizeText")] = sizeText(size);
			m[QStringLiteral("disc")] = d.discNumber;
			m[QStringLiteral("discs")] = static_cast<int>(1 + d.moreDiscs.size());
			m[QStringLiteral("video")] = QString::fromStdString(d.video);
			const std::string problem = fpkg::whyNotConverted(d);
			m[QStringLiteral("problem")] = translateMessage(problem);
			m[QStringLiteral("convertible")] = problem.empty();
			m[QStringLiteral("bootFile")] = QString::fromStdString(d.bootFile);
			list << m;
		}
		QStringList other;
		for(const std::string &file : notYet)
			other << QFileInfo(QString::fromStdString(file)).fileName();
		life->post([this, run, list, read, other]() {
			if(run != scanRun_)
				return;
			games_ = list;
			discs_ = read;
			scanning_ = false;
			scanStatus_ = list.isEmpty() ? tr("No PS1 or PS2 discs in this folder.")
				: tr("%n game(s)", "", list.size());
			// Said, not left out in silence: they look like discs to the user.
			if(!other.isEmpty())
				scanStatus_ += QStringLiteral(" · ")
					+ tr("%n in a format that cannot be converted yet: %1", "", static_cast<int>(other.size()))
						  .arg(other.size() > 2 ? other.mid(0, 2).join(QStringLiteral(", ")) + QStringLiteral("…")
												: other.join(QStringLiteral(", ")));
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
	const auto disc = discs_.find(path);
	return disc == discs_.end() ? QString() : packageName(title, *disc->second);
#else
	Q_UNUSED(path);
	Q_UNUSED(title);
	return {};
#endif
}

QString GamesController::existingPackage(const QString &path, const QString &title) const
{
#ifdef ORBISLINK_HAS_FPKG
	const QString folder = outputFolder();
	const auto found = discs_.find(path);
	// Not for a game packed a disc at a time.
	if(folder.isEmpty() || title.trimmed().isEmpty() || found == discs_.end() || discsApart(*found->second))
		return {};
	fpkg::DiscInfo disc = *found->second;
	const QString file = QDir(folder).filePath(packageName(title.trimmed(), disc));
	const QFileInfo info(file);
	if(!info.isFile() || info.size() == 0)
		return {};
	// Whole, and of this game: one cut short by a crash is not offered.
	const PkgInfo pkg = PkgInspector(PkgInspector::Options { false }).inspect(file.toStdString());
	if(pkg.declaredSize != static_cast<uint64_t>(info.size()) || pkg.titleId != disc.titleId)
		return {};
	fpkg::readKeys(&disc);
	// As it would be made now. The versions that did not say how made the
	// same as this one of a PS2 game on one disc that needs no settings.
	const QJsonObject settings = classicSettings_.value(QString::fromStdString(disc.titleId)).toObject();
	const QJsonValue made = madePackages().value(packageDigest(file));
	if(made.isObject() ? !sameMade(made.toObject(), madeOf(disc, settings))
					   : disc.platform != "ps2" || !disc.moreDiscs.empty() || !settings.isEmpty()
				|| fpkg::hasKnownSettings(disc.serial))
		return {};
	return QDir::toNativeSeparators(file);
#else
	Q_UNUSED(path);
	Q_UNUSED(title);
	return {};
#endif
}

#ifdef ORBISLINK_HAS_FPKG
std::vector<std::shared_ptr<GamesController::Job>> GamesController::queueDiscs(const fpkg::DiscInfo &disc,
	const QString &title, bool install, const std::string &console, bool reuse)
{
	std::vector<fpkg::DiscInfo> packages { disc };
	if(discsApart(disc))
	{
		packages.insert(packages.end(), disc.moreDiscs.begin(), disc.moreDiscs.end());
		packages.front().moreDiscs.clear();
	}
	std::vector<std::shared_ptr<Job>> jobs;
	for(size_t n = 0; n < packages.size(); ++n)
	{
		auto job = std::make_shared<Job>();
		job->disc = packages[n];
		job->path = QString::fromStdString(job->disc.path);
		job->listedPath = QString::fromStdString(job->disc.listedPath);
		job->platform = QString::fromStdString(job->disc.platform);
		job->title = packages.size() > 1 ? title + QStringLiteral(" (Disc %1)").arg(n + 1) : title;
		job->install = install;
		job->console = console;
		if(reuse && packages.size() == 1)
			job->reusePath = existingPackage(job->path, job->title);
		// The discs packed apart share the choices made for the game.
		job->settingsId = QString::fromStdString(disc.titleId);
		queueJob(job);
		jobs.push_back(job);
	}
	return jobs;
}
#endif

void GamesController::convert(const QStringList &paths, bool install, const QStringList &titles, bool reuse)
{
#ifdef ORBISLINK_HAS_FPKG
	if(outputFolder().isEmpty())
	{
		emit app_->notify(tr("Convert"), tr("Choose where the packages go first."), true);
		return;
	}
	int added = 0;
	qint64 needed = 0;
	for(int i = 0; i < paths.size(); ++i)
	{
		const QVariantMap game = gameByPath(paths[i]);
		const auto disc = discs_.find(paths[i]);
		if(game.isEmpty() || disc == discs_.end())
			continue;
		const QString title = i < titles.size() && !titles[i].trimmed().isEmpty() ? titles[i].trimmed()
			: game.value(QStringLiteral("title")).toString();
		for(const auto &job : queueDiscs(*disc->second, title, install, {}, reuse))
		{
			++added;
			if(job->reusePath.isEmpty())
				for(const QString &file : filesOf(job->disc))
					needed += QFileInfo(file).size();
		}
	}
	if(added == 0)
		return;
	// The packages of a list that stays here must all fit; those that are sent
	// go one by one (each is checked again when its turn comes).
	const QStorageInfo drive(outputFolder());
	if(!install && added > 1 && drive.isValid() && drive.bytesAvailable() < needed)
		emit app_->notify(tr("Convert"), tr("These packages need about %1 and the output folder's drive has %2 "
			"free: the last ones may not fit.").arg(sizeText(static_cast<quint64>(needed)),
				sizeText(static_cast<quint64>(drive.bytesAvailable()))), true);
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
#ifdef ORBISLINK_HAS_FPKG
	// A .cue goes with every track it names: one is useless without the others.
	for(const QString &path : paths)
	{
		const auto disc = discs_.find(path);
		if(disc != discs_.end())
			files << filesOf(*disc->second);
	}
#else
	Q_UNUSED(paths);
#endif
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

void GamesController::findDiscs(const QStringList &paths, bool nothingElse)
{
	const quint64 run = ++dropRun_;
	std::thread([this, life = lifeline_, run, paths, nothingElse, emulatorFolder = assetsFolder().toStdString()]() {
		QVariantList found;
#ifdef ORBISLINK_HAS_FPKG
		const fpkg::EmulatorInfo emus = fpkg::findEmulators(emulatorFolder);
		std::map<QString, std::shared_ptr<const fpkg::DiscInfo>> read;
		for(const fpkg::DiscInfo &disc : readDropped(paths))
		{
			found << droppedDisc(disc, emus);
			read[QString::fromStdString(disc.listedPath)] = std::make_shared<const fpkg::DiscInfo>(disc);
		}
#endif
		life->post([=]() {
			if(run != dropRun_)
				return;
#ifdef ORBISLINK_HAS_FPKG
			dropped_ = read;
#endif
			if(!found.isEmpty())
				emit discsFound(found);
			else if(nothingElse)
				app_->setStatusMessage(AppController::tr("None of the dropped files can be used."));
		});
	}).detach();
}

void GamesController::convertFile(const QString &path, bool install)
{
#ifdef ORBISLINK_HAS_FPKG
	// One that was just dropped comes with the other discs of its game. Any
	// other is this file and no more, read away from the interface's thread.
	const std::string console = install ? app_->consoleInUse() : std::string();
	const auto read = dropped_.find(path);
	if(read != dropped_.end())
	{
		const auto disc = read->second;
		dropped_.erase(read);
		convertDisc(*disc, path, install, console);
		return;
	}
	std::thread([this, life = lifeline_, path, install, console]() {
		const auto disc = std::make_shared<const fpkg::DiscInfo>(fpkg::inspectDisc(path.toStdString()));
		life->post([this, disc, path, install, console]() { convertDisc(*disc, path, install, console); });
	}).detach();
#else
	Q_UNUSED(path);
	Q_UNUSED(install);
#endif
}

#ifdef ORBISLINK_HAS_FPKG
void GamesController::convertDisc(const fpkg::DiscInfo &disc, const QString &path, bool install,
	const std::string &console)
{
	ensureOutputFolder();
	if(disc.platform.empty() || !disc.problem.empty())
	{
		emit app_->notify(tr("Convert"), disc.platform.empty()
			? tr("%1 is not a PS1/PS2 disc this can convert.").arg(QFileInfo(path).fileName())
			: QFileInfo(path).fileName() + QStringLiteral(": ") + translateMessage(disc.problem), true);
		return;
	}
	fpkg::DiscInfo listed = disc;
	if(listed.listedPath.empty())
		listed.listedPath = path.toStdString();
	queueDiscs(listed, titleOf(disc, fpkg::findEmulators(assetsFolder().toStdString())), install, console, false);
	wakeup_.notify_all();
	publish();
	emit app_->showPanel(QStringLiteral("queue"));
}
#endif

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
		job->keyNote.clear();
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
	const auto onwards = [&]() {
		tick();
		return !job->cancel.load() && !stopping_.load();
	};
	const auto notBrought = [](const std::string &name, const FtpResult &got) {
		return tr("Could not bring %1 from the console: %2").arg(QString::fromStdString(name), translateMessage(got.message));
	};
	// A cue sheet brings the tracks it names.
	std::vector<std::string> files = { remote };
	if(endsWith(toLower(remote), ".cue"))
	{
		const QString cue = localFor(remote);
		if(!ftp.download(remote, cue.toStdString()).ok)
			return fail(tr("Could not read %1 on the console.").arg(QString::fromStdString(remote)));
		QFile file(cue);
		const std::string text = file.open(QIODevice::ReadOnly) ? file.readAll().toStdString() : std::string();
		files = fpkg::cueFileNames(text);
		if(files.empty())
			return fail(tr("The cue sheet names no file."));
		for(std::string &file : files)
			file = remoteFolder + file;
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
			return onwards();
		});
		if(!got.ok)
			return fail(notBrought(file.substr(file.find_last_of('/') + 1), got));
		int64_t size = 0;
		if(ftp.remoteSize(file, &size).ok)
			before += size;
	}

	// Now it is read here, as a disc on this PC is.
	const QString listed = localFor(remote);
	fpkg::DiscInfo disc = fpkg::inspectDisc(listed.toStdString());
	if(!disc.problem.empty() || disc.platform.empty())
		return fail(tr("%1 is not a PS1/PS2 disc this can convert (%2).")
				.arg(QString::fromStdString(disc.fileName), translateMessage(disc.problem)));
	// The key of a PS1 disc is in a file beside it: the folder is read, not to ask for files that are not there.
	QString keyNote;
	if(disc.platform == "ps1" && disc.libcrypt == 0)
	{
		std::vector<FtpEntry> beside;
		if(!ftp.list(remoteFolder, &beside).ok)
			keyNote = tr("Could not read %1 on the console.").arg(QString::fromStdString(remoteFolder));
		const std::vector<std::string> names = fpkg::keyFileNames(disc);
		for(const FtpEntry &entry : beside)
		{
			if(entry.isDirectory || std::find(names.begin(), names.end(), toLower(entry.name)) == names.end())
				continue;
			const QString local = localFor(entry.name);
			const FtpResult got = ftp.download(remoteFolder + entry.name, local.toStdString(),
				[&](int64_t, int64_t) { return onwards(); });
			if(got.ok)
				continue;
			if(!onwards())
				return fail(notBrought(entry.name, got));
			QFile::remove(local);
			keyNote = notBrought(entry.name, got);
		}
		fpkg::readKeys(&disc);
	}
	std::lock_guard<std::mutex> lock(mutex_);
	job->disc = disc;
	if(!keyNote.isEmpty() && !hasKey(disc))
		job->keyNote = keyNote + mayStop();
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
			job->sendTask.clear();
			job->interrupted = false;
			job->cancel = false;
			job->stopMeter();
			job->needsPassword = false;
			job->wrongPassword = false;
			job->extraPkgs.clear();
			job->extraTasks.clear();
			job->toSend = job->pkgDelivered = job->pkgKept = job->forFolder = job->pkgReplaced = false;
			job->sendStage.clear();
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
	return inDataFolder("conversions.json");
}

} // namespace

// What it is made of is a file or folder of this PC, and still there.
bool GamesController::sourceHere(const Job &job)
{
	const QString &path = job.listedPath.isEmpty() ? job.path : job.listedPath;
	return !path.isEmpty() && QFileInfo::exists(path);
}

void GamesController::saveUnfinished(bool forGood)
{
	if(savedForGood_)
		return;
	savedForGood_ = forGood; // nothing that ends after that is seen to: it is offered again the next time
	QJsonArray kept;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(const auto &job : jobs_)
		{
			const bool unfinished = job->state == QLatin1String("waiting") || job->state == QLatin1String("converting")
				|| (job->interrupted && job->state == QLatin1String("cancelled"));
			// Its package goes from the output folder once the console has it: that is seen to the next time.
			QJsonObject packages, sends; // each, with the queue task it had before this job, and with its own
			if(job->state == QLatin1String("done") && (job->install || job->sendBack))
			{
				// Copied and not installed, or a PS5 goes on with it by itself: nobody hears of it again.
				if((!job->toSend || job->sendStage == QLatin1String("sent")) && job->extraPkgs.isEmpty())
					continue;
				packages.insert(job->pkgPath, job->staleTaskId);
				sends.insert(job->pkgPath, job->sendTask);
				for(const QString &extra : std::as_const(job->extraPkgs))
				{
					packages.insert(extra, QString());
					sends.insert(extra, job->extraTasks.value(extra));
				}
			}
			else if(!unfinished)
				continue;
			QStringList moreDiscs;
#ifdef ORBISLINK_HAS_FPKG
			moreDiscs = job->moreDiscs;
#endif
			kept.append(QJsonObject { { QStringLiteral("packages"), packages }, { QStringLiteral("sends"), sends },
				{ QStringLiteral("pkgPath"), job->pkgPath }, { QStringLiteral("pkgRemoved"), job->pkgRemoved },
				{ QStringLiteral("pkgDelivered"), job->pkgDelivered }, { QStringLiteral("pkgKept"), job->pkgKept },
				{ QStringLiteral("pkgReplaced"), job->pkgReplaced }, { QStringLiteral("title"), job->title },
				{ QStringLiteral("moreDiscs"), QJsonArray::fromStringList(moreDiscs) },
				{ QStringLiteral("platform"), job->platform }, { QStringLiteral("path"), job->path },
				{ QStringLiteral("listedPath"), job->listedPath }, { QStringLiteral("install"), job->install },
				{ QStringLiteral("sendBack"), job->sendBack }, { QStringLiteral("packFolder"), job->packFolder },
				{ QStringLiteral("titleId"), job->titleId },
				{ QStringLiteral("settingsId"), job->settingsId }, { QStringLiteral("reusePath"), job->reusePath },
				{ QStringLiteral("made"), job->made },
				{ QStringLiteral("remotePath"), job->remotePath },
				{ QStringLiteral("storageFolder"), job->storageFolder }, { QStringLiteral("ps5Pack"), job->ps5Pack },
				{ QStringLiteral("ps5Target"), job->ps5Target }, { QStringLiteral("joinFirst"), job->joinFirst },
				{ QStringLiteral("archiveFirst"), job->archiveFirst }, { QStringLiteral("outputFolder"), job->outputFolder },
				{ QStringLiteral("console"), QString::fromStdString(job->console) } });
		}
	}
	// Written as the list changes, not only on the way out: a crash or a power
	// cut loses none of it.
	const QByteArray json = kept.isEmpty() ? QByteArray() : QJsonDocument(kept).toJson(QJsonDocument::Compact);
	if(json == savedUnfinished_)
		return;
	savedUnfinished_ = json;
	if(json.isEmpty())
	{
		QFile::remove(unfinishedPath());
		return;
	}
	QSaveFile out(unfinishedPath());
	if(out.open(QIODevice::WriteOnly) && out.write(json) >= 0)
		out.commit();
}

void GamesController::loadUnfinished()
{
#ifdef ORBISLINK_HAS_FPKG
	QFile in(unfinishedPath());
	if(!in.open(QIODevice::ReadOnly))
		return;
	savedUnfinished_ = in.readAll();
	QJsonArray kept = QJsonDocument::fromJson(savedUnfinished_).array();
	in.close();
	std::lock_guard<std::mutex> lock(mutex_);
	for(qsizetype i = 0; i < kept.size(); ++i)
	{
		const QJsonObject saved = kept.at(i).toObject();
		auto job = std::make_shared<Job>();
		job->title = saved.value(QStringLiteral("title")).toString();
		job->platform = saved.value(QStringLiteral("platform")).toString();
		job->path = saved.value(QStringLiteral("path")).toString();
		job->listedPath = saved.value(QStringLiteral("listedPath")).toString();
		job->install = saved.value(QStringLiteral("install")).toBool();
		job->sendBack = saved.value(QStringLiteral("sendBack")).toBool();
		job->packFolder = saved.value(QStringLiteral("packFolder")).toString();
		job->titleId = saved.value(QStringLiteral("titleId")).toString();
		job->settingsId = saved.value(QStringLiteral("settingsId")).toString();
		job->reusePath = saved.value(QStringLiteral("reusePath")).toString();
		job->made = saved.value(QStringLiteral("made")).toObject();
		job->remotePath = saved.value(QStringLiteral("remotePath")).toString();
		job->storageFolder = saved.value(QStringLiteral("storageFolder")).toString();
		job->ps5Pack = saved.value(QStringLiteral("ps5Pack")).toBool();
		job->ps5Target = saved.value(QStringLiteral("ps5Target")).toString(QStringLiteral("pkg"));
		job->joinFirst = saved.value(QStringLiteral("joinFirst")).toString();
		job->archiveFirst = saved.value(QStringLiteral("archiveFirst")).toString();
		job->console = saved.value(QStringLiteral("console")).toString().toStdString();
		for(const QJsonValue &disc : saved.value(QStringLiteral("moreDiscs")).toArray())
			job->moreDiscs << disc.toString();
		// The app may have died before its queue was kept (it is written a little later): what no queue has is still to be sent.
		const QJsonObject packages = saved.value(QStringLiteral("packages")).toObject();
		const QJsonValue sends = saved.value(QStringLiteral("sends"));
		const QString first = saved.value(QStringLiteral("pkgPath")).toString();
		const bool delivered = saved.value(QStringLiteral("pkgDelivered")).toBool();
		QStringList lost;
		QMap<QString, QString> tasks;
		for(auto it = packages.begin(); it != packages.end(); ++it)
		{
			QString task = sends[it.key()].toString();
			if(!sends.isObject()) // kept by a version that did not write it down: the file's newest, unless it is from before
			{
				const QVariantMap newest = transferOf(it.key());
				if(newest.value(QStringLiteral("taskId")).toString() != it.value().toString())
					task = newest.value(QStringLiteral("send")).toString();
			}
			if(!app_->transferOfTask(task).isEmpty())
				tasks[it.key()] = task;
			// The queue may keep nothing of one the console has. A card of one package is only kept for a send of its own that
			// did not end well: what is there came from another.
			else if(QFileInfo::exists(it.key()) && !(delivered && it.key() == first && packages.size() > 1))
				lost << it.key();
		}
		const bool gone = !sourceHere(*job);
		if(gone && lost.size() > 1)
		{
			// What an archive that is not there any more held: each package is offered on its own.
			for(const QString &package : std::as_const(lost))
			{
				QJsonObject one = saved;
				one.insert(QStringLiteral("title"), QFileInfo(package).completeBaseName());
				one.insert(QStringLiteral("packages"), QJsonObject { { package, packages.value(package) } });
				kept.append(one);
			}
			continue;
		}
		if(lost.size() == 1 && (gone || packages.size() == 1))
			job->reusePath = lost.first();
		if(!QFileInfo::exists(job->reusePath))
			job->reusePath.clear();
		if(!tasks.isEmpty() && lost.isEmpty())
		{
			job->pkgPath = first;
			job->pkgRemoved = saved.value(QStringLiteral("pkgRemoved")).toBool();
			job->pkgDelivered = delivered;
			job->pkgKept = saved.value(QStringLiteral("pkgKept")).toBool();
			job->pkgReplaced = saved.value(QStringLiteral("pkgReplaced")).toBool();
			job->staleTaskId = packages.value(job->pkgPath).toString();
			job->sendTask = tasks.contains(job->pkgPath) ? tasks.take(job->pkgPath) : sends[job->pkgPath].toString();
			job->extraPkgs = tasks.keys();
			job->extraTasks = tasks;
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
		// A disc or folder of this PC that is not there any more stays behind, unless its package was made.
		else if(gone && job->reusePath.isEmpty())
			continue;
		// Half made in the folder of that time, which may not be today's.
		if(const QString folder = saved.value(QStringLiteral("outputFolder")).toString(); !folder.isEmpty())
			dropHalfMade(folder);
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
	dropCards([&](const Job &job) {
		return !travelling.contains(job.id) && std::none_of(job.extraPkgs.begin(), job.extraPkgs.end(), [&](const QString &extra) {
			return onItsWay(app_->transferOfTask(job.extraTasks.value(extra)).value(QStringLiteral("stage")).toString());
		});
	});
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
	saveUnfinished(false);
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
			QStringList note;
			if(job->pkgRemoved)
				note << (job->ps5Pack && job->ps5Target != QLatin1String("pkg")
						? tr("The image was deleted from the output folder: the console has it.")
						: tr("The package was deleted from the output folder: the console has it."));
			if(job->state == QLatin1String("converting") && job->oneHardDisk)
				note << tr("The archive and the output folder are on the same hard disk. Choosing another disk is faster.");
			if(job->state == QLatin1String("done") && !job->doneNote.isEmpty())
				note << job->doneNote;
			m[QStringLiteral("note")] = note.join(QStringLiteral(" · "));
			// Whose the converter on its way is.
			m[QStringLiteral("about")] = job->state == QLatin1String("converting") && job->stage == QLatin1String("converter")
					&& !converterReleases().empty()
				? tr("From ps5upload, by phantomptr: %1, only this once.")
					.arg(sizeText(static_cast<quint64>(converterReleases().front().size)))
				: QString();
			m[QStringLiteral("install")] = job->install;
			m[QStringLiteral("send")] = job->install || job->sendBack;
			m[QStringLiteral("pkgPath")] = job->pkgPath;
			m[QStringLiteral("staleTaskId")] = job->staleTaskId;
			m[QStringLiteral("sendTask")] = job->sendTask;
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

bool GamesController::dropDeliveredPackages(QStringList delivered)
{
	const Settings settings = app_->settings();
	const bool keeps = settings.keepConvertedPackages || settings.convertOutputFolder.empty();
	const QString folder = QFileInfo(QString::fromStdString(settings.convertOutputFolder)).absoluteFilePath();
	const QVariantMap transfers = app_->transfers();
	std::lock_guard<std::mutex> lock(mutex_); // to the end: the worker takes no name that is about to go
	queued_.clear();
	for(auto it = transfers.begin(); it != transfers.end(); ++it)
	{
		const QVariantMap t = told(it.value().toMap());
		const QString stage = t.value(QStringLiteral("stage")).toString();
		// A PS5 that goes on by itself reads it from here, but for a copy of its own.
		const bool now = onItsWay(stage) || (t.value(QStringLiteral("goesOn")).toBool() && !t.value(QStringLiteral("fromConsole")).toBool());
		const qint64 ended = t.value(QStringLiteral("unfinished")).toLongLong();
		const bool again = stage == QLatin1String("error") || stage == QLatin1String("cancelled")
			|| t.contains(QStringLiteral("unfinished"));
		if(now || (again && (ended <= 0 || ended >= madeAt_.value(it.key()))))
			queued_[it.key()] = now;
	}
	const QStringList waited = std::exchange(toDrop_, {});
	delivered += waited;
	for(const auto &job : jobs_)
	{
		if(job->state != QLatin1String("done") || job->pkgPath.isEmpty() || !(job->install || job->sendBack))
			continue;
		const auto onConsole = [&](const QString &send) {
			const QVariantMap t = told(app_->transferOfTask(send));
			const QString stage = t.value(QStringLiteral("stage")).toString();
			// One that the console goes on with by itself has its copy there only when installed from it.
			const bool there = t.value(QStringLiteral("goesOn")).toBool() ? t.value(QStringLiteral("fromConsole")).toBool() : !job->install;
			return stage == QLatin1String("installed") || (stage == QLatin1String("sent") && there);
		};
		// The queue keeps nothing of it any more: how it ended is not known, and nobody can send it again from there.
		const auto forgotten = [&](const QString &send) { return !send.isEmpty() && app_->transferOfTask(send).isEmpty(); };
		const bool unknown = forgotten(job->sendTask);
		if(!unknown)
			job->sendStage = told(app_->transferOfTask(job->sendTask)).value(QStringLiteral("stage")).toString();
		const bool has = onConsole(job->sendTask);
		job->pkgDelivered = job->pkgDelivered || has;
		job->toSend = !has && !unknown && !job->pkgRemoved;
		if(job->hasDelivered())
			delivered << job->pkgPath;
		// The rest of what an archive held, each once the console has it.
		for(const QString &extra : QStringList(job->extraPkgs))
		{
			const QString send = job->extraTasks.value(extra);
			const bool has = onConsole(send);
			if(has)
				delivered << extra;
			if(has || forgotten(send))
				job->extraPkgs.removeAll(extra);
		}
	}
	bool changed = false;
	delivered.removeDuplicates();
	for(const QString &path : std::as_const(delivered))
	{
		// Only a package of the output folder, never one of the person's own, and only when no other card has a use for it, nor
		// the queue: the same file may have been sent from elsewhere in the app.
		const QString key = AppController::transferKey(path);
		const bool kept = keeps || QFileInfo(path).absolutePath() != folder
			|| std::any_of(jobs_.begin(), jobs_.end(), [&key](const std::shared_ptr<Job> &job) { return job->wants(key); });
		const bool stays = kept || queued_.contains(key);
		if(stays && !kept)
			toDrop_ << path;
		const bool removed = !stays && QFile::remove(path);
		const bool refused = !stays && !removed && QFileInfo::exists(path); // open somewhere: tried again when the queue changes
		for(const auto &job : jobs_)
			if(job->isOf(key))
				(stays || refused ? job->pkgDelivered : job->pkgRemoved) = true;
		if(refused)
			toDrop_ << path;
		if(stays || refused)
		{
			if(refused && !waited.contains(path))
				logWarning("Games: could not delete " + QDir::toNativeSeparators(path).toStdString());
			continue;
		}
		changed = true;
		if(removed)
			logInfo("Games: " + QDir::toNativeSeparators(path).toStdString()
				+ " deleted from the output folder: the console has it");
	}
	return changed;
}

bool GamesController::hasCard(const QString &pkg) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return std::any_of(jobs_.begin(), jobs_.end(), [key = AppController::transferKey(pkg)](const std::shared_ptr<Job> &job) {
		return !job->pkgPath.isEmpty() && AppController::transferKey(job->pkgPath) == key;
	});
}

QVariantMap GamesController::transferOf(const QString &file) const
{
	return told(app_->transfers().value(AppController::transferKey(file)).toMap());
}

QVariantMap GamesController::told(QVariantMap transfer)
{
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
		const QString own = m.value(QStringLiteral("sendTask")).toString();
		QVariantMap transfer = pkg.isEmpty() ? QVariantMap() : own.isEmpty() ? transferOf(pkg) : told(app_->transferOfTask(own));
		const QString stale = m.value(QStringLiteral("staleTaskId")).toString();
		if(own.isEmpty() && !stale.isEmpty() && transfer.value(QStringLiteral("taskId")).toString() == stale)
			transfer.clear();
		// The queue keeps nothing of it any more: all that is known is that it was made.
		m[QStringLiteral("forgotten")] = !own.isEmpty() && transfer.isEmpty();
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
	dropCards([&id](const Job &job) { return job.id == id; });
}

void GamesController::dropCards(const std::function<bool(const Job &)> &which)
{
	QStringList packages, sends, delivered;
	bool interrupted = false;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(),
						[&](const std::shared_ptr<Job> &j) {
							const bool gone = j->state != QLatin1String("waiting") && j->state != QLatin1String("converting")
								&& which(*j);
							if(gone && j->sendTask.isEmpty())
								packages << j->pkgPath;
							else if(gone)
								sends << j->sendTask << j->extraTasks.values();
							if(gone && j->hasDelivered())
								delivered << j->pkgPath;
							interrupted = interrupted || (gone && j->interrupted);
							return gone;
						}),
			jobs_.end());
		// Under the lock: the worker starts none meanwhile.
		if(interrupted && std::none_of(jobs_.begin(), jobs_.end(),
				[](const std::shared_ptr<Job> &j) { return j->state == QLatin1String("converting"); }))
			dropHalfMade(outputFolder());
	}
	for(const QString &send : std::as_const(sends)) // left in the queue, it would show as a row of its own
		app_->removeFinishedSend(send);
	for(const QString &pkg : std::as_const(packages))
		if(!hasCard(pkg)) // another conversion of the same file says from the queue how it ended
			app_->removeFinishedTasksOf(pkg);
	dropDeliveredPackages(delivered); // the card that went may be the one the file was kept for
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
	dropHalfMade(job->outputFolder);

	// It went while this one waited: made again.
	if(!job->reusePath.isEmpty() && !QFileInfo::exists(job->reusePath))
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->reusePath.clear();
	}
	const auto madeWith = [&job]() {
		return job->made.isEmpty() ? madePackages().value(packageDigest(job->reusePath)).toObject() : job->made;
	};
	// Made already, and what it was made of is not on this PC any more, or is an archive: that one may hold other packages,
	// each with its own card (loadUnfinished).
	if(!job->reusePath.isEmpty() && QFileInfo::exists(job->reusePath) && (!job->archiveFirst.isEmpty() || !sourceHere(*job)))
	{
		const QJsonObject made = madeWith();
		{
			std::lock_guard<std::mutex> lock(mutex_);
			QJsonObject now = madeOf({}, job->chosen());
			for(const char *ofDisc : { "made", "discs", "keys" }) // the disc cannot be read
				now[QLatin1String(ofDisc)] = made.value(QLatin1String(ofDisc));
			if(!job->settingsId.isEmpty() && !made.isEmpty() && !sameMade(made, now)) // of a game in an archive it is not known
				job->doneNote = tr("This package was made with the settings the game had before.");
		}
		finishJob(job, true, job->reusePath.toStdString(), {});
		return;
	}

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

	// Read when its turn comes: the files may have changed since the scan, or
	// have been put right since the job failed. (One from the console was
	// read as it was fetched.)
	if(job->remotePath.isEmpty() && (job->reusePath.isEmpty() || job->disc.platform.empty()))
	{
		QStringList others;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			others = job->moreDiscs;
		}
		fpkg::DiscInfo disc = fpkg::inspectDisc(job->listedPath.toStdString());
		for(const QString &other : std::as_const(others))
			disc.moreDiscs.push_back(fpkg::inspectDisc(other.toStdString()));
		const bool another = disc.problem.empty() && !job->titleId.isEmpty()
			&& QString::fromStdString(disc.titleId) != job->titleId;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			job->disc = std::move(disc);
		}
		if(another)
		{
			finishJob(job, false, {}, QT_TRANSLATE_NOOP("Messages",
				"this file is another game now; read the games folder again"));
			return;
		}
	}
	// Said before the emulator files are downloaded for nothing.
	if(!job->disc.problem.empty())
	{
		finishJob(job, false, {}, job->disc.problem);
		return;
	}

	// Brought back by a restart, and tried again with other settings: it is made again.
	if(!job->reusePath.isEmpty())
	{
		fpkg::DiscInfo disc = job->disc;
		fpkg::readKeys(&disc);
		const QJsonObject made = madeWith();
		std::lock_guard<std::mutex> lock(mutex_);
		if(!made.isEmpty() && !sameMade(made, madeOf(disc, job->chosen())))
			job->reusePath.clear();
	}

	fpkg::ClassicOptions options;
	options.title = job->title.toStdString();
	options.outputDir = job->outputFolder.toStdString();
	options.now = QDateTime::currentSecsSinceEpoch();
	options.maker = installationId();
	options.lastFileName = [this, &job]() { return freeName(job, packageName(job->title, job->disc)).toStdString(); };
	options.fileName = options.lastFileName();

	// Before its files are read: one saved again meanwhile is not what the package has.
	const QJsonObject made = madeOf(job->disc, job->chosen());
	// Never the internet's cover in place of the picture of one's own.
	if(job->reusePath.isEmpty())
		if(const std::string unread = applyClassicSettings(*job, &options); !unread.empty())
		{
			finishJob(job, false, {}, unread);
			return;
		}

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
	QString note = translateMessage(job->disc.notice);
	bool patchesKnown = true;
	if(job->reusePath.isEmpty() && job->disc.platform == "ps2" && (options.widescreen || !options.patches.empty()))
	{
		const std::string name = fpkg::patchFileName(job->disc);
		patchesKnown = name.empty() || fetchPatches(name, &job->cancel, &options.pnach);
	}
	// The game's own cover, when the collection has it and the user chose none.
	if(job->reusePath.isEmpty() && options.icon.empty() && !job->disc.serial.empty())
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			job->stage = QStringLiteral("cover");
			job->percent = 0;
		}
		schedulePublish();
		fpkg::Bytes background;
		if(fetchCover(job->disc.platform == "ps2" ? kPs2CoverUrl : kPs1CoverUrl, job->disc.serial, job->cancel,
			   &options.icon, &background))
		{
			logInfo("Games: cover art for " + job->disc.serial);
			if(options.background.empty())
				options.background = std::move(background);
		}
		else
		{
			logInfo("Games: no cover for " + job->disc.serial + "; the emulator's art stays");
			if(note.isEmpty())
				note = tr("No cover was found for this game: the console shows the emulator's picture.");
		}
	}
	if(job->reusePath.isEmpty())
	{
		QStringList notes { note };
		notes << keyNotes(job->disc, job->chosen());
		if(!fpkg::hasOwnKey(options.configLines))
			notes << job->keyNote << (job->disc.platform == "ps1" && hasUnreadKey(job->disc)
				? tr("The .sbi or .sub file beside the disc cannot be read.") + mayStop() : QString());
		if(hasKey(job->disc))
			notes << tr("A game that was already started on the console may keep its old settings there until its application "
				"data is deleted. Its saves may go with it: copy them first.");
		notes.removeAll(QString());
		note = notes.join(QStringLiteral(" · "));
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->doneNote = note;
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
				job->packing(done, total);
			}
			schedulePublish();
			return !job->cancel.load() && !stopping_.load();
		},
		&result, &error);
	const bool asAsked = result.leftOut.empty() && patchesKnown;
	if(!asAsked || !result.notes.empty())
	{
		QStringList notes { note };
		if(!patchesKnown)
			notes << patchesNotRead();
		for(const std::vector<std::string> &said : { result.leftOut, result.notes })
			for(const std::string &left : said)
				notes << translateMessage(left);
		notes.removeAll(QString());
		std::lock_guard<std::mutex> lock(mutex_);
		job->doneNote = notes.join(QStringLiteral(" · "));
	}
	// One without something that was asked for, or with the 16:9 of the emulator
	// files where the collection may have another, is not what the settings say.
	if(ok && existing.isEmpty() && asAsked)
		keepMade(QString::fromStdString(result.pkgPath), made);
	if(ok && existing.isEmpty())
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->made = made;
	}

	finishJob(job, ok, result.pkgPath, error);
#else
	Q_UNUSED(job);
#endif
}

QString GamesController::freeName(const std::shared_ptr<Job> &job, const QString &name) const
{
	const QDir folder(job->outputFolder);
	std::set<QString> taken;
	std::lock_guard<std::mutex> lock(mutex_);
	const auto sameGame = [&job](const Job &other) {
#ifdef ORBISLINK_HAS_FPKG
		if(other.moreDiscs != job->moreDiscs)
			return false;
#endif
		return job->remotePath.isEmpty() ? other.path == job->path : other.remotePath == job->remotePath;
	};
	for(const auto &other : jobs_)
	{
		const bool made = other->state == QLatin1String("done");
		const QString file = made ? other->pkgPath : other->reusePath;
		// A folder packed again is the same again, and as big: there only what is on its way keeps its file.
		const bool needed = job->packFolder.isEmpty() ? other->toSend : other->sending();
		if(other != job && (!made || ((needed || !sameGame(*other)) && !other->pkgRemoved)) && QFileInfo::exists(file))
			taken.insert(AppController::transferKey(file));
	}
	// Nor one sent from elsewhere in the app, which the queue alone knows of.
	const auto isTaken = [&](const QString &file) {
		const QString key = AppController::transferKey(file);
		const auto queued = queued_.constFind(key);
		return taken.count(key) > 0
			|| (queued != queued_.constEnd() && (*queued || job->packFolder.isEmpty()) && QFileInfo::exists(file));
	};
	QString free = name;
	for(int n = 2; isTaken(folder.filePath(free)); ++n)
		free = QStringLiteral("%1 (%2).pkg").arg(QFileInfo(name).completeBaseName()).arg(n);
	return free;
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
			job->toSend = job->install || job->sendBack;
			job->forFolder = !job->toSend;
			// Cards of the same file: when one only asked for it in the folder, none deletes it, though that card may go first.
			const QString key = AppController::transferKey(job->pkgPath);
			toDrop_.removeIf([&key](const QString &file) { return AppController::transferKey(file) == key; });
			const bool usedAgain = !job->reusePath.isEmpty() && AppController::transferKey(job->reusePath) == key;
			if(!usedAgain)
				madeAt_[key] = QDateTime::currentSecsSinceEpoch();
			for(const auto &other : jobs_)
			{
				if(other == job || !other->isOf(key) || other->pkgRemoved)
					continue;
				job->pkgKept = job->pkgKept || other->forFolder || (usedAgain && other->pkgKept);
				other->pkgKept = other->pkgKept || job->forFolder;
				other->pkgReplaced = other->pkgReplaced || !usedAgain;
			}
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
			const QString before = transferOf(pkg).value(QStringLiteral("taskId")).toString();
			std::lock_guard<std::mutex> lock(mutex_);
			job->staleTaskId = before;
		}
		if(ok && send)
		{
			QString refused;
			const QString task = app_->sendTo(pkg, sendTo, install, job->console, &refused);
			// The rest of what an archive held (its updates, its extras), after it.
			QMap<QString, QString> sends;
			for(const QString &extra : extras)
			{
				QString why;
				sends[extra] = app_->sendTo(extra, sendTo, install, job->console, &why);
				if(refused.isEmpty())
					refused = why;
			}
			std::lock_guard<std::mutex> lock(mutex_);
			job->sendTask = task;
			job->extraTasks = sends;
			job->extraPkgs.removeIf([&sends](const QString &extra) { return sends.value(extra).isEmpty(); });
			if(!refused.isEmpty())
				job->message = refused;
			if(task.isEmpty()) // made, and not on its way: the card says why, and waits for nothing
				job->install = job->sendBack = job->toSend = false;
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
	fpkg::PkgRequest request;
	request.contentId = plan.contentId;
	request.maker = installationId();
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
	// Room for it, checked before minutes are spent on it.
	const uint64_t needed = fpkg::packageSpaceNeeded(request);
	const QStorageInfo space(output.absolutePath());
	if(space.isValid() && space.bytesAvailable() > 0
		&& static_cast<uint64_t>(space.bytesAvailable()) < needed)
	{
		*error = "not enough free space in the output folder (needs about " + std::to_string(needed >> 20)
			+ " MB, has " + std::to_string(space.bytesAvailable() >> 20) + " MB)";
		return false;
	}
	// Again once it is whole: the one of that name may be on its way by then.
	request.lastPath = [&]() {
		return *pkgPath = QDir::toNativeSeparators(output.filePath(
			freeName(job, QString::fromStdString(fpkg::packageFileName(plan.title, plan.titleId))))).toStdString();
	};
	return fpkg::buildFakePkg(request, request.lastPath(),
		[&](const std::string &stage, uint64_t done, uint64_t total) {
			{
				std::lock_guard<std::mutex> lock(mutex_);
				job->stage = QString::fromStdString(stage);
				job->packing(done, total);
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

	const Disk from = diskOf(volumes.paths.front()), to = diskOf(scratch.toStdString());
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->stage = QStringLiteral("extract");
		job->oneHardDisk = volumes.totalSize >= (10ll << 30) && sameMechanicalDisk(from, to);
	}
	tick();
	const auto started = std::chrono::steady_clock::now();
	double reached = 0;
	std::string said;
	const int code = ArchiveTool::extract(job->sevenZip, job->archiveFirst, scratch, password,
		[&]() { return job->cancel.load() || stopping_.load(); },
		[&](double percent) {
			reached = percent;
			{
				std::lock_guard<std::mutex> lock(mutex_);
				job->percent = std::min(99.0, percent);
				job->measure(static_cast<uint64_t>(double(contents) * percent / 100.0), contents);
			}
			tick();
		},
		&said);
	const bool whole = code == 0 || code == 1;
	// Said of one given up half way too: that is the one that was slow. Not of one
	// that failed: 7-Zip then says 100% of what it did not unpack.
	if(whole || code == ArchiveTool::kStopped)
	{
		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
		const double bytes = whole ? double(contents) : double(contents) * reached / 100.0;
		logInfo("Games: " + std::string(whole ? "unpacked " : "stopped unpacking ") + volumes.base + ": "
			+ humanBytes(static_cast<int64_t>(bytes)) + " in " + std::to_string(std::llround(seconds)) + " s ("
			+ humanBytes(static_cast<int64_t>(bytes / std::max(seconds, 0.001))) + "/s on average), " + disksInWords(from, to));
	}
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
	if(const library::AppParams read = ps5Params(source); read.ok)
	{
		if(!read.title.empty())
			job->title = QString::fromStdString(read.title);
		job->titleId = QString::fromStdString(read.titleId);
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
	const auto stop = [this, &job]() { return job->cancel.load() || stopping_.load(); };
	QString program = ConverterTool::findPackwright(job->converterChosen);
	if(!program.isEmpty() && ConverterTool::ask(program, stop) == ConverterTool::Kind::Ps5upload)
		program = ConverterTool::findPackwright({});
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
	ConverterTool::Found packwright;
	packwright.kind = ConverterTool::Kind::Packwright;
	packwright.program = program;
	const ConverterTool::End end = runConverter(job, packwright, arguments, tick, &said);
	const int code = end.code;
	if(!end.started)
	{
		*error = "Packwright did not start (" + end.problem.toStdString() + ")";
		return false;
	}
	if(end.stopped || code == 130)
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
	logWarning("Games: Packwright stopped with exit code " + std::to_string(code) + (end.crashed ? " (it crashed)" : "")
		+ "; its last lines:");
	for(const QString &line : said)
		logWarning("  Packwright: " + line.toStdString());
	QFile::remove(target);
	*error = "Packwright could not join the parts (exit code " + std::to_string(code) + ")"
		+ (said.isEmpty() ? std::string() : ": " + said.last().toStdString());
	return false;
}

ConverterTool::End GamesController::runConverter(const std::shared_ptr<Job> &job, const ConverterTool::Found &converter,
	const QStringList &arguments, const std::function<void()> &tick, QStringList *said)
{
	// ps5upload's says what it does in JSON, one event a line, and its log apart;
	// Packwright in "Stage" lines, and "  42%" on lines of their own.
	const bool events = converter.kind == ConverterTool::Kind::Ps5upload;
	QString refusal;
	const ConverterTool::End end = ConverterTool::run(converter.program, arguments, !events,
		[this, &job]() { return job->cancel.load() || stopping_.load(); },
		[&](const QString &line, bool log) {
			double percent = -1;
			if(events && !log)
			{
				const QJsonObject event = QJsonDocument::fromJson(line.toUtf8()).object();
				const QString what = event.value(QStringLiteral("event")).toString();
				if(what == QLatin1String("failed"))
					refusal = event.value(QStringLiteral("error")).toString();
				const double total = event.value(QStringLiteral("total")).toDouble();
				if(what != QLatin1String("progress") || total <= 0)
					return;
				const double stages = std::max(1.0, event.value(QStringLiteral("stage_count")).toDouble(1));
				percent = 100 * (event.value(QStringLiteral("stage_index")).toDouble()
					+ std::clamp(event.value(QStringLiteral("done")).toDouble() / total, 0.0, 1.0)) / stages;
			}
			else if(const auto match = QRegularExpression(QStringLiteral("(\\d{1,3})%$")).match(line); !events && match.hasMatch())
				percent = match.captured(1).toDouble();
			if(percent >= 0)
			{
				std::lock_guard<std::mutex> lock(mutex_);
				job->percent = std::clamp(percent, 0.0, 99.0);
			}
			else
			{
				*said << line;
				if(said->size() > 6)
					said->removeFirst();
				logDebug(std::string(events ? "ps5upload" : "Packwright") + ": " + line.toStdString());
			}
			tick();
		});
	if(!refusal.isEmpty())
		*said << refusal;
	return end;
}

bool GamesController::runPs5Pack(const std::shared_ptr<Job> &job, const std::function<void()> &tick,
	std::string *pkgPath, std::string *error)
{
	const auto stop = [this, &job]() { return job->cancel.load() || stopping_.load(); };
	ConverterTool::Found converter = ConverterTool::find(job->converterChosen, job->ownConverterFirst, stop);
	if(converter.chosenGone && converter.kind == ConverterTool::Kind::None)
	{
		*error = std::string(kChosenConverterGone) + ": " + QDir::toNativeSeparators(job->converterChosen).toStdString();
		return false;
	}
	const ConverterFile own = converter.own ? converterFile(converter.program.toStdString(), *converter.own) : ConverterFile::Right;
	const auto unusable = [&](const char *why) {
		*error = std::string(kConverterUnusable) + ": " + why;
		return false;
	};
	if(own == ConverterFile::Unread)
		return unusable(kConverterInUse);
	if(own == ConverterFile::Missing)
		converter = {};
	const bool changed = own == ConverterFile::Other;
	if(changed)
	{
		logWarning("Games: " + converter.program.toStdString() + " has another SHA-256 than when it was downloaded; deleted, not run.");
		QFile::remove(converter.program);
	}
	const ConverterRelease *newest = changed ? &converterReleases().front() : ConverterTool::toFetch(converter, job->ownConverterFirst);
	// Else the one there, older, will do.
	const bool mustFetch = newest && (changed || !converter.own);
	if(converter.kind == ConverterTool::Kind::None && !newest)
	{
		logWarning("Games: no converter found (chosen: " + (job->converterChosen.isEmpty() ? "none" : job->converterChosen.toStdString())
			+ "; ps5upload's app, Packwright's install folders and the PATH looked in too), and none to download for this system.");
		*error = QT_TRANSLATE_NOOP("Messages", "No converter is on this PC, and none can be downloaded for this system: choose one "
			"in the ⋮ menu of the game's details");
		return false;
	}
	// Downloaded since this was asked for, and it failed, or is gone or changed already: not again and again.
	const bool answered = job->askedAt < converterFetchedAt_;
	if(mustFetch && answered)
	{
		*error = converterAnswer_;
		return false;
	}
	const ConverterRelease *fetch = answered ? nullptr : newest;
	// The start of an image read, to be the file system its name says.
	const auto notTheImage = [](const QString &path, const QString &extension) {
		QFile image(path);
		if(!image.open(QIODevice::ReadOnly))
			return true;
		const QByteArray head = image.read(static_cast<qint64>(library::kImageHeadBytes));
		return library::checkImageHead(extension.toStdString(), { head.constBegin(), head.constEnd() }) == library::ImageCheck::Differs;
	};
	const QFileInfo source(job->packFolder);
	if(fetch && (source.isDir() ? !QFileInfo::exists(QDir(job->packFolder).filePath(QStringLiteral("sce_sys/param.json")))
				: notTheImage(job->packFolder, QLatin1Char('.') + source.suffix().toLower())))
	{
		*error = QT_TRANSLATE_NOOP("Messages", "This is not a whole PS5 game (a folder has sce_sys/param.json in it), so the "
			"converter was not downloaded for it");
		return false;
	}
	const QDir output(job->outputFolder);
	output.mkpath(QStringLiteral("."));
	// What it is made from, for the panel's totals, and room for what is made
	// (about as big) and for the converter, checked before minutes are spent on it.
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
	const uint64_t needed = bytes + bytes / 20 + (64ull << 20) + (mustFetch ? static_cast<uint64_t>(fetch->size) : 0);
	if(space.isValid() && space.bytesAvailable() > 0 && static_cast<uint64_t>(space.bytesAvailable()) < needed)
	{
		*error = std::string(QT_TRANSLATE_NOOP("Messages", "There is not enough free space in the output folder")) + " ("
			+ humanBytes(space.bytesAvailable()) + " / " + humanBytes(static_cast<int64_t>(needed)) + ")";
		return false;
	}
	if(fetch)
	{
		logInfo("Games: ps5upload's converter " + fetch->version + " is downloaded first.");
		const std::string folder = ConverterTool::ownFolder().toStdString();
		const auto progress = [&](int64_t done, int64_t total) {
			{
				std::lock_guard<std::mutex> lock(mutex_);
				job->stage = QStringLiteral("converter");
				job->percent = 100.0 * double(done) / double(total);
				job->measure(static_cast<uint64_t>(done), static_cast<uint64_t>(total));
			}
			tick();
			return !stop();
		};
		progress(0, fetch->size);
		std::string why;
		const bool came = fetchConverter(folder, *fetch, progress, &why);
		if(came || !stop())
		{
			converterFetchedAt_ = std::chrono::steady_clock::now();
			converterAnswer_ = came ? std::string(kConverterUnusable) + ": " + kConverterTaken : std::string(kConverterNotCome) + ": " + why;
		}
		if(came)
			converter = { ConverterTool::Kind::Ps5upload, QDir::toNativeSeparators(QString::fromStdString(converterPath(folder, *fetch))), fetch };
		else if(stop())
		{
			// Kept when the app is closing, or another conversion waits for it.
			std::lock_guard<std::mutex> lock(mutex_);
			if(!stopping_ && std::none_of(jobs_.begin(), jobs_.end(), [](const std::shared_ptr<Job> &other) {
				   return other->ps5Pack && other->state == QLatin1String("waiting"); }))
				QFile::remove(QString::fromStdString(converterPath(folder, *fetch) + ".part"));
			*error = "cancelled";
			return false;
		}
		else if(mustFetch)
		{
			*error = converterAnswer_;
			return false;
		}
		else
			logWarning("Games: the newer converter could not be downloaded, so the one there goes on: " + why);
	}
	const bool ps5upload = converter.kind == ConverterTool::Kind::Ps5upload;
	const std::string maker = ps5upload ? "ps5upload's converter" : "Packwright";
	const QString base = source.isDir() ? source.fileName() : source.completeBaseName();
	const QString target = job->ps5Target.isEmpty() ? QStringLiteral("pkg") : job->ps5Target;
	// Where it mounts an image, ShadowMountPlus has room for 63 bytes of its name; a disk, for 255 with what goes around it.
	const qsizetype limit = ps5upload && target != QLatin1String("pkg") ? 63 : 220;
	// The title ID tells two games in folders of one name apart.
	const library::AppParams params = ps5Params(job->packFolder);
	std::string titleId = library::titleIdInName(base.toStdString());
	if(titleId.empty() && ps5upload)
		titleId = library::titleIdInName(params.titleId);
	const auto numbered = [&](int n) {
		const QString number = n > 1 ? QStringLiteral(" (%1)").arg(n) : QString();
		QString name = fittingName(base, limit - number.size());
		if(!titleId.empty() && library::titleIdInName(name.toStdString()) != titleId)
		{
			const QString id = QStringLiteral(" [%1]").arg(QString::fromStdString(titleId));
			name = fittingName(base, limit - number.size() - id.size()) + id;
		}
		return output.filePath(name + number + QLatin1Char('.') + target);
	};
	const auto beside = [&](const QString &file) { // with mutex_ held
		job->doneNote = (job->doneNote + QLatin1Char(' ') + tr("%1 was not replaced, so this one is %2.")
			.arg(QFileInfo(numbered(1)).fileName(), QFileInfo(file).fileName())).trimmed();
	};
	// Only what is known to be the same game's is replaced: made from it by a card in the list, or a package that says so.
	const auto replaceable = [&](const QString &file) {
		if(!QFileInfo::exists(file) || QFileInfo(file).isDir())
			return !QFileInfo::exists(file);
		{
			bool its = false;
			std::lock_guard<std::mutex> lock(mutex_);
			if(queued_.value(AppController::transferKey(file))) // sent from elsewhere in the app
				return false;
			for(const auto &other : jobs_)
				if(other->state == QLatin1String("done") && !other->pkgRemoved
					&& QFileInfo(other->pkgPath).absoluteFilePath().compare(QFileInfo(file).absoluteFilePath(), Qt::CaseInsensitive) == 0)
				{
					// One whose send failed is written over: it is as big as the game, and the same again.
					if(other->path != job->path || other->sending())
						return false;
					its = true;
				}
			if(its)
				return true;
		}
		if(target != QLatin1String("pkg") || params.titleId.empty() || params.version.empty())
			return false;
		const PkgInfo there = PkgInspector(PkgInspector::Options { false, 4u * 1024 * 1024, 0 }).inspect(file.toStdString());
		return there.valid && there.ps5 && !there.official && !there.backport
			&& there.titleId == params.titleId && there.appVersion == params.version;
	};
	int number = 1;
	while(!replaceable(numbered(number)))
		++number;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		job->stage = QStringLiteral("image");
		job->percent = 0;
		job->sourceBytes = bytes;
		job->doneNote = changed ? tr("The converter had been changed since it was downloaded, so it was deleted and downloaded again.") : QString();
		if(number > 1)
			beside(numbered(number));
	}
	*pkgPath = QDir::toNativeSeparators(numbered(number)).toStdString();
	tick();

	const QString result = QString::fromStdString(*pkgPath);
	// ps5upload's works in a folder of its own, gone whatever its end; what was
	// under the result's name is replaced only once the new one is right.
	struct Work
	{
		QString folder;
		~Work()
		{
			if(!folder.isEmpty())
				removeWorkFolder(folder);
		}
	} work { ps5upload ? converterWorkFolder(job->outputFolder) : QString() };
	const QString made = ps5upload ? QDir(work.folder).filePath(QStringLiteral("game.") + target) : result;
	if(ps5upload)
		removeWorkFolder(work.folder);
	const QStringList arguments = ps5upload
		? QStringList { QStringLiteral("convert"), QStringLiteral("--to"), target, QStringLiteral("--out"),
			  QDir::toNativeSeparators(work.folder), QStringLiteral("--name"), QStringLiteral("game"), QStringLiteral("--json"),
			  QStringLiteral("--"), QDir::toNativeSeparators(job->packFolder) }
		: QStringList { QStringLiteral("convert"), QDir::toNativeSeparators(job->packFolder), QStringLiteral("--to"), target,
			  QStringLiteral("-o"), result, QStringLiteral("--overwrite") };
	logInfo("Games: making a PS5 " + std::string(target == QLatin1String("pkg") ? "package" : "image") + " of \""
		+ job->packFolder.toStdString() + "\" with " + maker + " ("
		+ converter.program.toStdString() + "): " + [&arguments]() {
			// Each argument as given: quoted when it has a space.
			QStringList shown;
			for(const QString &argument : arguments)
				shown << (argument.contains(QLatin1Char(' ')) ? QLatin1Char('"') + argument + QLatin1Char('"') : argument);
			return shown.join(QLatin1Char(' ')).toStdString();
		}());
	QStringList said;
	const ConverterTool::End end = runConverter(job, converter, arguments, tick, &said);
	const int code = end.code;
	if(!end.started)
	{
		if(converter.own && !QFileInfo::exists(converter.program))
			return unusable(kConverterTaken);
		*error = maker + " did not start (" + end.problem.toStdString() + ")";
		return false;
	}
	if(end.stopped)
	{
		QFile::remove(made);
		*error = "cancelled";
		return false;
	}
	const auto put = [&]() {
		if(made == result)
			return true;
#ifdef Q_OS_WIN
		int tries = replaceable(result) ? 20 : 0; // an antivirus, or this PC's own server, lets go of the old one soon
#else
		int tries = replaceable(result) ? 1 : 0; // another file may have come there meanwhile
#endif
		for(std::error_code ec; tries > 0; --tries)
		{
			// Over the old one in one step: it is there until the new one is.
			std::filesystem::rename(std::filesystem::u8path(made.toStdString()), std::filesystem::u8path(result.toStdString()), ec);
			if(!ec)
				return true;
			if(tries > 1)
				QThread::msleep(250);
		}
		// Not thrown away for a name: another one.
		int next = 2;
		while(QFileInfo::exists(numbered(next)))
			++next;
		if(QFile::rename(made, numbered(next)))
		{
			*pkgPath = QDir::toNativeSeparators(numbered(next)).toStdString();
			logWarning("Games: " + result.toStdString() + " could not be replaced; the new one is " + *pkgPath);
			std::lock_guard<std::mutex> lock(mutex_);
			beside(numbered(next));
			return true;
		}
		*error = std::string(QT_TRANSLATE_NOOP("Messages", "What was made could not take its name in the output folder; is the one "
			"there in use?")) + " (" + QFileInfo(result).fileName().toStdString() + ")";
		return false;
	};
	if(code == 0 && QFileInfo::exists(made) && target != QLatin1String("pkg"))
	{
		// An image: its start read back, to be the file system its name says
		// (a UFS2 superblock for .ffpkg) before it goes to the console; the
		// card keeps the folder's name and title ID.
		if(notTheImage(made, QLatin1Char('.') + target))
		{
			logWarning("Games: what " + maker + " made is not a " + target.toStdString()
				+ " image (no such file system at its start); not used: " + *pkgPath);
			QFile::remove(made);
			*error = "what " + maker + " made is not the image it should be (its file system is not there)";
			return false;
		}
		if(!put())
			return false;
		logInfo("Games: " + maker + " made the image " + *pkgPath + " (" + humanBytes(QFileInfo(QString::fromStdString(*pkgPath)).size()) + ").");
		std::lock_guard<std::mutex> lock(mutex_);
		job->percent = 100;
		return true;
	}
	if(code == 0 && QFileInfo::exists(made))
	{
		// What it made, read back: its title and ID for the card.
		const PkgInfo info = PkgInspector(PkgInspector::Options { false, 4u * 1024 * 1024, 0 }).inspect(made.toStdString());
		if(info.valid)
			logInfo("Games: " + maker + " made " + info.titleId + " (" + (info.ps5 ? "PS5" : "PS4") + ", "
				+ (info.official ? "official" : "fake") + ", version " + info.appVersion + ", needs firmware "
				+ (info.requiredFirmware ? firmwareText(info.requiredFirmware) : std::string("-")) + ").");
		else
			logWarning("Games: what " + maker + " made does not read as a package (" + info.error + "): "
				+ *pkgPath);
		if(ps5upload && !(info.valid && info.ps5))
		{
			*error = "what " + maker + " made is not a PS5 package";
			return false;
		}
		if(!put())
			return false;
		std::lock_guard<std::mutex> lock(mutex_);
		if(info.valid)
		{
			job->title = QString::fromStdString(info.displayTitle());
			job->titleId = QString::fromStdString(info.titleId);
		}
		job->percent = 100;
		return true;
	}
	// Its last words, for the log: why it stopped.
	if(code != 130)
	{
		logWarning("Games: " + maker + " stopped with exit code " + std::to_string(code)
			+ (end.crashed ? " (it crashed)" : "")
			+ (code == 0 ? " but made no file" : "") + "; its last lines:");
		for(const QString &line : said)
			logWarning("  " + maker + ": " + line.toStdString());
	}
	QFile::remove(made);
	// 130: stopped from outside (its own cancel, a signal): a cancel, not a failure.
	if(code == 130)
		job->cancel.store(true);
	*error = code == 130 ? std::string("cancelled")
		: ps5upload ? std::string(QT_TRANSLATE_NOOP("Messages", "The converter did not make it, and left nothing behind. What it said"))
			+ ": " + (said.isEmpty() ? "exit code " + std::to_string(code) : said.last().toStdString())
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
