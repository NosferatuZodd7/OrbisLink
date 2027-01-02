// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The PS1/PS2 converter as the window drives it (GamesController), with the app
// written down in tests/games_controller: which packages made before are
// offered, what each disc becomes, and what is left in the output folder.
// Every disc and emulator here is made up.
#include "orbislink/common/disk.h"
#include "orbislink/common/installation.h"
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/fpkg/param_sfo.h"
#include "orbislink/queue/install_queue.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/archive_tool.h"
#include "orbislink/qt/converter_tool.h"
#include "orbislink/qt/games_controller.h"
#include "orbislink/update/sha256.h"
#include "disc_image.h"
#include "fake_ftp_server.h"
#include "fake_http_server.h"
#include "fpkg_reader.h"
#include "stepped_server.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFileInfo>
#include <QGuiApplication>
#include <QBuffer>
#include <QDateTime>
#include <QImage>
#include <QImageReader>
#include <QThread>
#include <QTranslator>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>

using namespace orbislink;
#ifdef __linux__
using orbislink_test::Server, orbislink_test::cut, orbislink_test::held, orbislink_test::rest, orbislink_test::whole;
#endif
namespace fs = std::filesystem;

namespace {

std::string ps2Cnf(const std::string &serial)
{
	return "BOOT2 = cdrom0:\\" + serial + ";1\r\nVER = 1.00\r\nVMODE = NTSC\r\n";
}

struct Rig
{
	fs::path dir = fs::temp_directory_path() / ("orbislink-games-" + randomToken(4));
	AppController app;
	std::unique_ptr<GamesController> games;
	QVariantList dropped;

	Rig()
	{
		for(const char *file : { "Jak v2/eboot.bin", "Jak v2/ps2-emu-compiler.self", "ps1hd/eboot.bin" })
			write(std::string("classics/emus/") + file, { 1, 2, 3 });
		write("classics/emus/Jak v2/sce_sys/param.sfo", sfo("gd"));
		fs::create_directories(dir / "games");
		fs::create_directories(dir / "out");
		qputenv("ORBISLINK_CLASSICS_ASSETS", QByteArray::fromStdString((dir / "classics").u8string()));
		qputenv("ORBISLINK_NO_COVER_DOWNLOADS", "1");
		qputenv("XDG_CACHE_HOME", QByteArray::fromStdString((dir / "cache").u8string()));
		qputenv("ORBISLINK_PS2_PATCHES_URL", "http://127.0.0.1:1/%1"); // nobody there
		for(const char *settings : { "XDG_CONFIG_HOME", "XDG_DATA_HOME", "APPDATA" })
			qputenv(settings, QByteArray::fromStdString((dir / "config").u8string()));
		fs::create_directories(fs::u8path(SettingsStore::defaultDirectory()));
		app.saved.gamesFolder = (dir / "games").u8string();
		app.saved.convertOutputFolder = (dir / "out").u8string();
		app.saved.keepConvertedPackages = true;
	}
	~Rig()
	{
		games.reset();
		std::error_code ec;
		fs::remove_all(dir, ec);
	}
	void write(const std::string &name, const std::vector<uint8_t> &data) const
	{
		const fs::path path = dir / fs::u8path(name);
		fs::create_directories(path.parent_path());
		std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
	}
	void ps2(const std::string &name, const std::string &serial) const
	{
		write("games/" + name, orbislink_test::disc(ps2Cnf(serial), 2048, 0));
	}
	void ps1(const std::string &name) const { write("games/" + name, orbislink_test::disc(orbislink_test::kPs1Cnf)); }
	static std::vector<uint8_t> sfo(const char *category)
	{
		fpkg::ParamSfo sfo;
		sfo.setString("CATEGORY", category, 4);
		sfo.setString("CONTENT_ID", "UP0000-TEST00001_00-0000000000000000", 48);
		sfo.setString("TITLE", "Example App", 128);
		sfo.setString("TITLE_ID", "TEST00001", 12);
		sfo.setString("VERSION", "01.00", 8);
		return sfo.serialize();
	}

	static void until(const std::function<bool()> &done)
	{
		QElapsedTimer waited;
		for(waited.start(); !done() && waited.elapsed() < 20000; QThread::msleep(5))
			QCoreApplication::processEvents();
		CHECK(done());
	}
	// The app opened, or closed and opened again, with its folder read.
	void open()
	{
		games.reset();
		games = std::make_unique<GamesController>(&app);
		QObject::connect(games.get(), &GamesController::discsFound, [this](const QVariantList &discs) { dropped = discs; });
		until([this]() { return !games->scanning(); });
	}
	QVariantMap game(const QString &title) const
	{
		for(const QVariant &g : games->games())
			if(g.toMap()["title"].toString() == title)
				return g.toMap();
		orbislink_test::failCheck("the game " + title.toStdString() + " is listed", __FILE__, __LINE__, "");
		return {};
	}
	// What the dialog does with it; the jobs all end well.
	void convert(const QString &title, bool reuse = false)
	{
		games->convert({ game(title)["path"].toString() }, false, { title }, reuse);
		idle();
	}
	// The cards are told a moment after the work ends.
	bool allDone() const
	{
		const QVariantList cards = games->conversions();
		return !games->converting()
			&& std::all_of(cards.begin(), cards.end(), [](const QVariant &card) { return card.toMap()["state"] == QLatin1String("done"); });
	}
	void idle() const
	{
		// The cards come after the work.
		until([this]() {
			const QVariantList jobs = games->conversions();
			return !games->converting() && std::none_of(jobs.begin(), jobs.end(), [](const QVariant &job) {
				const QString state = job.toMap()["state"].toString();
				// Done a moment before its send is in the queue.
				return state == "waiting" || state == "converting"
					|| (state == "done" && job.toMap()["send"].toBool() && job.toMap()["sendTask"].toString().isEmpty());
			});
		});
		for(const QVariant &job : games->conversions())
			CHECK_EQ(job.toMap()["message"].toString().toStdString(), std::string());
	}
	std::string offered(const QString &title) const
	{
		return fs::u8path(games->existingPackage(game(title)["path"].toString(), title).toStdString()).filename().u8string();
	}
	void choose(const QString &title, const char *key, const QVariant &value) const
	{
		QVariantMap values = games->classicSettings(game(title)["path"].toString());
		values[QLatin1String(key)] = value;
		CHECK_EQ(games->setClassicSettings(game(title)["path"].toString(), values).toStdString(), std::string());
	}
	std::vector<std::string> output() const
	{
		std::vector<std::string> names;
		for(const auto &file : fs::directory_iterator(dir / "out"))
			names.push_back(file.path().filename().u8string());
		std::sort(names.begin(), names.end());
		return names;
	}
	bool holds(const std::string &package, const std::string &file) const
	{
		const fpkg_reader::Package pkg(dir / "out" / fs::u8path(package));
		CHECK_EQ(pkg.problems.text(), std::string());
		return pkg.inner->files.count(file) > 0;
	}
	// A picture of its sce_sys, which a package has outside its files.
	QByteArray picture(const std::string &package, uint32_t id) const
	{
		const fpkg_reader::Package pkg(dir / "out" / fs::u8path(package));
		const fpkg_reader::Entry *found = pkg.entry(id);
		return found ? QByteArray(reinterpret_cast<const char *>(found->data.data()), static_cast<int>(found->data.size())) : QByteArray();
	}
	std::string text(const std::string &package, const std::string &file) const
	{
		const fpkg_reader::Package pkg(dir / "out" / fs::u8path(package));
		const fpkg_reader::FoundFile &found = pkg.inner->files.at(file);
		std::string out(static_cast<size_t>(found.size), '\0');
		pkg.inner->read(found, 0, reinterpret_cast<uint8_t *>(&out[0]), out.size());
		return out;
	}
};

using Names = std::vector<std::string>;

using Sectors = std::vector<std::array<uint8_t, 3>>;
std::vector<uint8_t> sbi(const Sectors &sectors)
{
	std::vector<uint8_t> out { 'S', 'B', 'I', 0 };
	for(const auto &s : sectors)
		out.insert(out.end(), { s[0], s[1], s[2], 2, 0, 0, 0 });
	return out;
}
const Sectors kKeySectors { { 3, 0x08, 0x05 }, { 3, 0x09, 0x56 }, { 3, 0x13, 0x10 }, { 3, 0x14, 0x29 }, { 3, 0x15, 0x24 },
	{ 3, 0x18, 0x49 }, { 3, 0x20, 0x56 }, { 3, 0x21, 0x55 } };
// PS5 games by a converter of its own: a shell script stands in for each, told
// what to do by the file "does", and writes down what it was asked. ps5upload's
// leaves its half-made files there, whatever its end.
std::vector<ConverterRelease> releases;

} // namespace

// What the app downloads and runs here, in place of the real one.
namespace orbislink {
const std::vector<ConverterRelease> &testConverterReleases() { return releases; }
#undef converterReleases
const std::vector<ConverterRelease> &converterReleases();
}

namespace {

#ifdef __linux__
const std::string kPs5upload = R"sh(#!/bin/sh
if [ "$2" = --help ]; then echo "usage: ps5upload-engine convert <source> --to <format>"; exit 0; fi
for a in "$@"; do echo "$a"; done > "$HERE/asked"
while [ "$1" != -- ]; do case "$1" in --to) to=$2;; --out) out=$2;; --name) name=$2;; esac; shift; done
mkdir -p "$out"
[ -e "$2" ] || exit 2
echo "[engine:info] its log" >&2
echo '{"event":"start","job_id":"1","source":"x","to":"y"}'
does=$(cat "$HERE/does")
echo half > "$out/.$name.$to.partial.ps5upload-claim"; echo half > "$out/$name.$to.partial"
case "$does" in
	hang*) sleep 61 & echo $! > "$HERE/child"; echo "{\"event\":\"progress\",\"stage\":\"write\",\"stage_index\":${does#hang},\"stage_count\":5,\"done\":50,\"total\":100}"; wait;;
	failed) echo '{"event":"failed","error":"needs firmware 99: not this one","cancelled":false}'; echo "[engine:info] later" >&2; exit 1;;
	interrupted) echo '{"event":"failed","error":"cancelled","cancelled":true}'; exit 130;;
	killed) kill -9 $$;;
	nothing) echo '{"event":"done","output":"/etc/passwd","bytes":1}'; exit 0;;
	garbage) head -c 3000000 /dev/zero; printf '\377\376{"event":"failed"\n[1,2]\n{"event":"progress","done":"x","total":{}}\n'; exit 1;;
	wrong) echo "not one" > "$out/$name.$to"; exit 0;;
	cut) printf '{"event":"progress","stage":"write","stage_in'; sleep 0.4; printf 'dex":3,"stage_count":5,"done":50,"to'; sleep 0.4; echo 'tal":100}'; sleep 1;;
esac
cp "$HERE/made.$to" "$out/$name.$to"
echo '{"event":"done","output":"ignored","bytes":1,"files":3,"elapsed_ms":1,"verified":"sample"}'
)sh";

const std::string kPackwright = R"sh(#!/bin/sh
if [ "$2" = --help ]; then [ -e "$HERE/chatty" ] && yes; echo "Packwright 1.0 command line"; exit 0; fi
for a in "$@"; do echo "$a"; done > "$HERE/asked-packwright"
echo "  42%"
cp "$HERE/made.$4" "$6"
)sh";

struct ConverterRig : Rig
{
	QString own = ConverterTool::ownFolder() + "/1.0/ps5upload-engine";
	std::string game = "Jogo à é 1.0 [PPSA00001]";

	explicit ConverterRig(bool downloaded = true)
	{
		qputenv("HERE", QByteArray::fromStdString(dir.u8string()));
		write("made.pkg", package("PPSA77777", "01.000.000"));
		std::vector<uint8_t> image(65536 + 2048);
		orbislink_test::putLE32(image, 65536 + 1372, 0x19540119);
		write("made.ffpkg", image);
		releases = { { "1.0", "http://127.0.0.1:1/", sha256Hex(kPs5upload), static_cast<int64_t>(kPs5upload.size()) } };
		if(downloaded)
			program(own, kPs5upload);
		write("dumps/" + game + "/sce_sys/param.json", { '{', '}' });
		does("done");
	}
	static std::string param(const std::string &id, const std::string &version)
	{
		return R"({"titleId":")" + id + R"(","contentId":"UP9999-)" + id + R"(_00-ORBISLINKPS5TEST",)"
			+ (version.empty() ? "" : R"("contentVersion":")" + version + "\",")
			+ R"("localizedParameters":{"defaultLanguage":"en-US","en-US":{"titleName":"Made up"}}})";
	}
	static std::vector<uint8_t> package(const std::string &id, const std::string &version, bool official = false, bool backport = false)
	{
		orbislink_test::PkgOptions options;
		options.contentId = "UP9999-" + id + "_00-ORBISLINKPS5TEST";
		options.includeSfo = false;
		options.paramJson = param(id, version);
		return orbislink_test::buildPs5Pkg(options, official, backport);
	}
	// The game to convert, and what it becomes.
	void dump(const std::string &name, const std::string &id, const std::string &version)
	{
		game = name;
		const std::string text = param(id, version);
		write("dumps/" + game + "/sce_sys/param.json", { text.begin(), text.end() });
		write("made.pkg", package(id, version));
	}
	void serve(const orbislink_test::Server &server) const { releases[0].url = server.address; }
	void does(const std::string &what) const { std::ofstream(dir / "does") << what; }
	static QString program(const QString &path, const std::string &script)
	{
		const fs::path place = fs::u8path(path.toStdString());
		fs::create_directories(place.parent_path());
		std::ofstream(place) << script;
		fs::permissions(place, fs::perms::owner_all);
		return path;
	}
	QString at(const std::string &name) const { return QString::fromStdString((dir / fs::u8path(name)).u8string()); }
	std::string read(const std::string &name) const
	{
		std::ifstream in(dir / fs::u8path(name), std::ios::binary);
		return { std::istreambuf_iterator<char>(in), {} };
	}
	void start(bool image)
	{
		if(image)
			games->imagePs5(at("dumps/" + game), false);
		else
			games->packPs5(at("dumps/" + game), false);
	}
	QVariantMap card() const { return games->conversions().last().toMap(); }
	void ended() const
	{
		// The cards say so a moment after converting() does.
		until([this]() {
			const QVariantList cards = games->conversions();
			return !games->converting() && std::none_of(cards.begin(), cards.end(), [](const QVariant &one) {
				return one.toMap()["state"] == "converting" || one.toMap()["state"] == "waiting";
			});
		});
	}
	// The state it ends in, and what it says.
	std::string make(bool image = false)
	{
		start(image);
		ended();
		return (card()["state"].toString() + ": " + card()["message"].toString()).toStdString();
	}
	std::string converterText()
	{
		bool told = false;
		const auto heard = QObject::connect(games.get(), &GamesController::converterChanged, [&told]() { told = true; });
		games->lookForConverter();
		until([&told]() { return told; });
		QObject::disconnect(heard);
		return games->converter()["text"].toString().toStdString();
	}
};

// A step of the server that waits until all are asked for.
Server::Step once(const std::atomic<bool> &allAsked, const Server::Step &step)
{
	return [&allAsked, step](socket_t client, const std::string &request) {
		while(!allAsked)
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		step(client, request);
	};
}

bool has(const std::string &text, const std::string &part)
{
	if(text.find(part) == std::string::npos)
		std::cerr << "\"" << part << "\" is not in: " << text << "\n";
	return text.find(part) != std::string::npos;
}
#endif

} // namespace

// Older versions made packages without the settings a game needs, its other
// discs or its music: none of those passes for one of today's.
ORBISLINK_TEST(only_a_package_as_it_would_be_made_now_is_offered)
{
	Rig rig;
	rig.ps1("Music.bin");
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.ps2("Rumble.iso", "SLUS_210.67");
	rig.ps2("Set (Disc 1).iso", "SLUS_300.01");
	rig.ps2("Set (Disc 2).iso", "SLUS_300.01");
	rig.open();
	const QStringList all { "Music", "Plain", "Rumble", "Set" };
	for(const QString &title : all)
	{
		CHECK_EQ(rig.offered(title), std::string());
		rig.convert(title);
	}
	rig.open();
	CHECK_EQ(rig.offered("Music"), std::string("Music_SCES01420.pkg"));
	CHECK_EQ(rig.offered("Plain"), std::string("Plain_SLUS30002.pkg"));
	CHECK_EQ(rig.offered("Rumble"), std::string("Rumble_SLUS21067.pkg"));
	CHECK_EQ(rig.offered("Set"), std::string("Set_SLUS30001.pkg"));

	// Another setting, another package: also once the app was closed.
	rig.choose("Plain", "quality", "original");
	CHECK_EQ(rig.offered("Plain"), std::string());
	rig.open();
	CHECK_EQ(rig.offered("Plain"), std::string());
	rig.convert("Plain", true);
	CHECK_EQ(rig.offered("Plain"), std::string("Plain_SLUS30002.pkg"));
	// One that the last version made with such a setting is the same.
	QFile records(QString::fromStdString(SettingsStore::defaultDirectory()) + "/classic-packages.json");
	CHECK(records.open(QIODevice::ReadOnly));
	int found = 0;
	const QJsonObject packages = QJsonDocument::fromJson(records.readAll()).object();
	for(const QJsonValue &package : packages)
		if(package.toObject()["settings"].toObject().contains("quality") && ++found)
			CHECK_EQ(package.toObject()["made"].toInt(), 1);
	CHECK_EQ(found, 1);
	records.close();
	rig.choose("Plain", "quality", "");
	CHECK_EQ(rig.offered("Plain"), std::string());
	rig.convert("Plain");
	// A PS1 game's were made otherwise by the last version.
	int ps1 = 0;
	for(const QJsonValue &package : packages)
		if(package.toObject()["made"].toInt() == 2 && ++ps1)
			CHECK(package.toObject()["keys"].toArray() == QJsonArray({ 0 }));
	CHECK_EQ(ps1, 1);

	// The same files from an app that did not say how it made them: only the
	// one that has always been made so is offered.
	CHECK(fs::remove(fs::u8path(SettingsStore::defaultDirectory()) / "classic-packages.json"));
	CHECK_EQ(rig.offered("Music"), std::string());
	CHECK_EQ(rig.offered("Plain"), std::string("Plain_SLUS30002.pkg"));
	CHECK_EQ(rig.offered("Rumble"), std::string());
	CHECK_EQ(rig.offered("Set"), std::string());
	rig.choose("Plain", "quality", "original");
	CHECK_EQ(rig.offered("Plain"), std::string());
}

// One of orbislink_test::disc()'s, with a file more.
static std::vector<uint8_t> with(std::vector<uint8_t> iso, const std::string &name, const std::string &content)
{
	uint8_t *record = iso.data() + 18 * 2048 + iso[18 * 2048];
	const uint32_t at = 20, size = static_cast<uint32_t>(content.size());
	record[0] = static_cast<uint8_t>(34 + name.size() / 2 * 2);
	std::memcpy(record + 2, &at, 4);
	std::memcpy(record + 10, &size, 4);
	record[32] = static_cast<uint8_t>(name.size());
	std::memcpy(record + 33, name.data(), name.size());
	iso.resize(21 * 2048);
	std::copy(content.begin(), content.end(), iso.begin() + 20 * 2048);
	return iso;
}

// The patches PCSX2's collection has for a disc: looked for once, offered and
// put into the package when chosen. Without them, the package is not taken for
// what was asked for.
ORBISLINK_TEST(the_patches_of_a_disc_are_fetched_offered_and_used)
{
	Rig rig;
	// SYSTEM.CNF and the program, whose words give 0x12345678 (the cache of
	// Windows is the user's: this name is no game's).
	std::vector<uint8_t> disc = with(orbislink_test::disc(ps2Cnf("SLUS_300.02"), 2048, 0), "SLUS_300.02;1",
		"\177ELF\x07\x13\x78\x54");
	rig.write("games/Plain.iso", disc);
	rig.write("classics/ps2-configs/widescreen.dat", with(orbislink_test::disc({}, 2048, 0), "12345678.LUA;1",
		"apiRequest(1.0)\nlocal eeObj = getEEObject()\nlocal emuObj = getEmuObject()\nlocal widescreen = function()\n"
		"eeObj.WriteMem32(0x00200000,0x1)\nend\nemuObj.AddVsyncHook(widescreen)\n"));
	const std::string word = "patch=1,EE,00100000,word,";
	int asked = 0;
	std::function<void()> later;
	std::string page = "<html>Sign in to this network</html>";
	test::FakeHttpServer server;
	server.setHandler([&](const std::string &, const std::string &path, const std::string &) {
		++asked;
		test::FakeHttpServer::Answer answer;
		if(later)
		{
			later();
			later = nullptr;
			answer.body = "[60 FPS]\nauthor=One\n" + word + "1\n";
		}
		else if(path == "/SLUS-30002_1234567B.pnach")
			answer.body = "[Widescreen 16:9]\n" + word + "1\n";
		else if(path == "/SLUS-30002_1234567D.pnach")
			answer.status = 429;
		else if(path == "/SLUS-30002_12345671.pnach")
			answer.body = page;
		else if(path == "/SLUS-30002_12345670.pnach")
			answer.body = "[Widescreen 16:9]\ndescription=Ported by Three.\n" + word + "1\n";
		else if(path != "/SLUS-30002_12345678.pnach")
			answer.status = 404;
		else
			answer.body = "[60 FPS]\nauthor=One\ndescription=May need more.\n" + word + "1\n[Remove Blur]\n" + word
				+ "2\n[Widescreen 16:9]\nauthor=Two\npatch=1,EE,00200000,word,3\n";
		return answer;
	});
	CHECK(server.start());
	rig.open();
	const QString path = rig.game("Plain")["path"].toString();
	QVariantList patches;
	QString note;
	int answers = 0;
	const auto connectLooks = [&]() {
		QObject::connect(rig.games.get(), &GamesController::widescreenChecked,
			[&](const QString &, bool, const QVariantList &found, const QString &said) { patches = found, note = said, ++answers; });
	};
	connectLooks();
	const auto look = [&]() {
		const int before = answers;
		rig.games->checkWidescreen(path);
		Rig::until([&]() { return answers > before; });
	};

	// No answer: said, and what is chosen all the same is not recorded as done.
	look();
	CHECK(patches.isEmpty());
	CHECK(!note.isEmpty());
	const QString notRead = note;
	rig.choose("Plain", "patches", "60 FPS");
	look();
	CHECK_EQ(patches.size(), qsizetype(1)); // it can be turned off
	const auto convert = [&]() {
		rig.games->convert({ path }, false, { "Plain" }, false);
		rig.idle();
		return rig.games->conversions().last().toMap()["note"].toString();
	};
	CHECK(convert().contains("60 FPS"));
	CHECK_EQ(rig.offered("Plain"), std::string());
	CHECK(!rig.holds("Plain_SLUS30002.pkg", "patches/SLUS-30002_config.lua"));

	// Nor the 16:9 of the emulator files, which may not be the one it would have.
	rig.choose("Plain", "patches", "");
	rig.choose("Plain", "widescreen", true);
	CHECK(convert().contains(notRead));
	CHECK(rig.holds("Plain_SLUS30002.pkg", "patches/SLUS-30002_config.lua"));
	CHECK_EQ(rig.offered("Plain"), std::string());
	rig.choose("Plain", "widescreen", false);
	rig.choose("Plain", "patches", "60 FPS");

	// Found: asked for once, and then the copy serves, also without internet.
	qputenv("ORBISLINK_PS2_PATCHES_URL", QByteArray("http://127.0.0.1:") + QByteArray::number(server.port()) + "/%1");
	look();
	CHECK(note.contains("by Two"));
	CHECK(!note.contains("bloom")); // one of them takes the blur off
	CHECK_EQ(patches.size(), qsizetype(2));
	CHECK_EQ(patches[0].toMap()["name"].toString().toStdString(), std::string("60 FPS"));
	CHECK(patches[0].toMap()["about"].toString().endsWith("May need more. By One."));
	qputenv("ORBISLINK_PS2_PATCHES_URL", "http://127.0.0.1:1/%1");
	CHECK(!convert().contains("60 FPS"));
	CHECK_EQ(asked, 1);
	CHECK(rig.holds("Plain_SLUS30002.pkg", "patches/SLUS-30002_config.lua"));
	CHECK_EQ(rig.offered("Plain"), std::string("Plain_SLUS30002.pkg"));
	// Two that change the same place are refused as they are chosen.
	QVariantMap values = rig.games->classicSettings(path);
	values["patches"] = "60 FPS\nRemove Blur";
	CHECK(rig.games->setClassicSettings(path, values).contains("60 FPS, Remove Blur"));
	CHECK_EQ(rig.games->classicSettings(path)["patches"].toString().toStdString(), std::string("60 FPS"));
	// Two chosen before the file changed: everything else can still be set, and one of them turned off.
	rig.games.reset();
	std::ofstream(fs::u8path(SettingsStore::defaultDirectory()) / "classic-games.json")
		<< R"({"SLUS30002":{"patches":"60 FPS\nRemove Blur","widescreen":true}})";
	rig.open();
	connectLooks();
	look();
	rig.choose("Plain", "displayMode", "4:3");
	rig.choose("Plain", "widescreen", false);
	rig.choose("Plain", "patches", "60 FPS");
	rig.choose("Plain", "displayMode", "");

	const auto other = [&](uint8_t change) {
		disc[20 * 2048 + 4] ^= change;
		rig.write("games/Plain.iso", disc);
		rig.open();
		connectLooks();
		qputenv("ORBISLINK_PS2_PATCHES_URL", QByteArray("http://127.0.0.1:") + QByteArray::number(server.port()) + "/%1");
		look();
	};
	// A disc with none: that is remembered too.
	other(1);
	look();
	CHECK_EQ(asked, 2);
	CHECK(note.contains("bloom"));
	CHECK(!note.contains("There is no patch")); // the collection may have one that is not for this app
	CHECK_EQ(patches.size(), qsizetype(1)); // the one chosen before
	// A 16:9 whose author is not named still says where it is from.
	other(2);
	CHECK(note.contains("PCSX2"));
	// Refused is not "no internet": the same words, true for both.
	other(6);
	CHECK_EQ(note.toStdString(), notRead.toStdString());
	CHECK(!note.contains("internet"));
	// A page that is not the file is neither used nor kept.
	other(12);
	CHECK_EQ(note.toStdString(), notRead.toStdString());
	page = "[Widescreen 16:9]\n" + word + "1\n";
	look();
	CHECK(note.contains("patch is from"));
	// One kept by a version that took it for the file is asked for again.
	fs::path kept;
	for(const auto &file : fs::recursive_directory_iterator(rig.dir / "cache"))
		if(file.path().filename() == "SLUS-30002_12345671.pnach")
			kept = file.path();
	if(!kept.empty()) // on Windows the cache is the user's
	{
		std::ofstream(kept) << "<html></html>";
		look();
		CHECK(note.contains("patch is from"));
	}
	// Without an author, what it says of itself has the credit.
	other(1);
	CHECK(note.contains("Ported by Three."));
	// A 16:9 chosen and not there now is said.
	rig.choose("Plain", "widescreen", true);
	other(9);
	CHECK(note.contains("16:9"));
	// A disc whose program cannot be read is not said to have no patch.
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.open();
	connectLooks();
	look();
	CHECK(!note.contains("bloom"));
	// A picture saved again while the package is made is not the one in it: the server holds the conversion meanwhile.
	disc[20 * 2048 + 4] ^= 64;
	rig.write("games/Plain.iso", disc);
	rig.open();
	QImage(8, 8, QImage::Format_RGB32).save(QString::fromStdString((rig.dir / "own.png").u8string()));
	rig.choose("Plain", "widescreen", false);
	rig.choose("Plain", "patches", "60 FPS");
	rig.choose("Plain", "icon", QString::fromStdString((rig.dir / "own.png").u8string()));
	later = [&]() { fs::last_write_time(rig.dir / "own.png", fs::last_write_time(rig.dir / "own.png") + std::chrono::hours(1)); };
	convert();
	CHECK(!later); // it was asked
	CHECK_EQ(rig.offered("Plain"), std::string());
	convert();
	CHECK_EQ(rig.offered("Plain"), std::string("Plain_SLUS30002.pkg"));
}

// A PS1 game whose discs have a LibCrypt key each is one package all the same,
// so that its save goes from disc to disc.
ORBISLINK_TEST(a_set_whose_discs_have_a_key_each_is_one_package)
{
	Rig rig;
	const Sectors first = kKeySectors;
	Sectors second = first;
	second.back() = { 3, 0x35, 0x42 };
	rig.ps1("Set (Disc 1).bin");
	rig.write("games/Set (Disc 2).bin", orbislink_test::disc("BOOT = cdrom:\\SCES_114.20;1\r\n"));
	rig.open();
	const QString path = rig.game("Set")["path"].toString();
	const auto notice = [&]() { return rig.games->classicSettings(path)["notice"].toString(); };
	const auto card = [&]() { return rig.games->conversions().last().toMap()["note"].toString(); };
	rig.convert("Set");
	CHECK_EQ(rig.offered("Set"), std::string("Set_SCES01420.pkg"));
	CHECK(notice().isEmpty());
	CHECK(!card().contains("old settings"));

	// A file put there with the app open counts at once, and the disc that
	// has none is named.
	rig.write("games/Set (Disc 1).sbi", sbi(first));
	CHECK_EQ(rig.offered("Set"), std::string());
	CHECK(notice().contains("disc 2"));
	rig.convert("Set");
	CHECK(rig.text("Set_SCES01420.pkg", "config-title.txt").find("--libcrypt=") != std::string::npos);
	CHECK(card().contains("disc 2"));
	CHECK(card().contains("old settings"));
	CHECK_EQ(rig.offered("Set"), std::string("Set_SCES01420.pkg"));

	// One that is there and not whole is not one that is missing.
	rig.write("games/Set (Disc 2).sbi", { 'S', 'B', 'I', 0, 3 });
	CHECK(!notice().contains("disc 2"));
	CHECK(rig.games->classicSettings(path)["subchannel"].toBool());
	rig.convert("Set");
	CHECK(!card().contains("No .sbi"));
	CHECK(card().contains("cannot be read"));

	rig.write("games/Set (Disc 2).sbi", sbi(second));
	CHECK_EQ(rig.offered("Set"), std::string());
	CHECK_EQ(rig.games->classicSettings(path)["discs"].toInt(), 2);
	CHECK(!rig.games->classicSettings(path)["subchannel"].toBool());
	CHECK(notice().contains("different copy protection keys"));
	rig.convert("Set");
	CHECK(rig.output() == Names({ "Set_SCES01420.pkg" }));
	CHECK(rig.holds("Set_SCES01420.pkg", "scripts/orbislink-libcrypt.lua"));
	CHECK(!card().contains("disc 2"));
	CHECK(!card().contains("cannot be read"));
	CHECK_EQ(rig.offered("Set"), std::string("Set_SCES01420.pkg"));

	// Nothing changes the key with a line of the user's, which is for every disc, nor in a package for each.
	rig.choose("Set", "lines", "--libcrypt=00FF");
	CHECK(!notice().contains("different"));
	rig.convert("Set");
	CHECK(!card().contains("different"));
	rig.choose("Set", "lines", "");
	rig.choose("Set", "apart", true);
	CHECK(!notice().contains("different"));
}

// A disc of the console brings what is beside it there, and asks for no more than the files it finds.
ORBISLINK_TEST(a_ps1_disc_of_the_console_comes_with_its_key)
{
	Rig rig;
	test::FakeFtpServer console;
	CHECK(console.start());
	rig.app.ftp.host = "127.0.0.1";
	rig.app.ftp.port = console.port();
	const auto put = [&console](const std::string &name, const std::vector<uint8_t> &data) {
		const std::string path = "/data/games/" + name;
		console.makeFolder(path.substr(0, path.rfind('/')));
		console.putFile(path, std::string(data.begin(), data.end()));
	};
	std::mutex lock;
	Names asked;
	using Answers = std::function<std::string(const std::string &)>;
	const auto isKey = [](const std::string &line) { return line.find("RETR") == 0 && line.find(".sbi") != std::string::npos; };
	Answers answer;
	const auto say = [&](const Answers &answers) {
		std::lock_guard<std::mutex> held(lock);
		answer = answers;
	};
	test::FakeFtpServer::Faults faults;
	faults.instead = [&](const std::string &line) {
		Answers now;
		{
			std::lock_guard<std::mutex> held(lock);
			asked.push_back(line);
			now = answer;
		}
		return now ? now(line) : std::string();
	};
	console.setFaults(faults);
	rig.open();
	const auto count = [&](const std::string &what) {
		std::lock_guard<std::mutex> held(lock);
		return std::count_if(asked.begin(), asked.end(), [&](const std::string &line) { return line.find(what) != std::string::npos; });
	};
	const auto bring = [&](const char *name) {
		{
			std::lock_guard<std::mutex> held(lock);
			asked.clear();
		}
		rig.games->convertFromConsole(QString("/data/games/") + name, "Old", "ps1", false);
		rig.idle();
		return rig.games->conversions().last().toMap()["note"].toString();
	};
	const auto hasKey = [&rig]() { // the last one made
		const QString made = rig.games->conversions().last().toMap()["pkgPath"].toString();
		return rig.text(fs::u8path(made.toStdString()).filename().u8string(), "config-title.txt").find("--libcrypt=") != std::string::npos;
	};

	const std::string cue = "FILE \"Game (Track 1).bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"FILE \"Game (Track 2).bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n";
	const auto tracks = [&](const std::string &folder, const std::string &beside) {
		put(folder + "/Game (Track 1).bin", orbislink_test::disc(orbislink_test::kPs1Cnf));
		put(folder + "/Game (Track 2).bin", std::vector<uint8_t>(2352 * 200));
		put(folder + "/Game.cue", std::vector<uint8_t>(cue.begin(), cue.end()));
		put(folder + "/" + beside, sbi(kKeySectors));
	};
	// None there: nothing is said of it, and no file is asked for.
	tracks("none", "Another.sbi");
	CHECK(!bring("none/Game.cue").contains("Could not"));
	CHECK_EQ(count("sbi"), 0);
	CHECK(!hasKey());

	// Named like the cue sheet, like its first file or like an image alone, in any case.
	tracks("cue", "GAME.SBI");
	tracks("image", "game (track 1).sbi");
	tracks("music", "Game (Track 2).sbi"); // no data there
	for(const char *name : { "cue/Game.cue", "image/Game.cue" })
	{
		CHECK(bring(name).contains("old settings"));
		CHECK(hasKey());
		CHECK_EQ(count("STOR") + count("DELE") + count("SITE"), 0);
	}
	bring("music/Game.cue");
	CHECK(!hasKey());
	put("Alone.bin", orbislink_test::disc(orbislink_test::kPs1Cnf));
	put("Alone.sbi", sbi(kKeySectors));
	bring("Alone.bin");
	CHECK(hasKey());

	// There and refused, there and not whole, or a folder that is not listed: said.
	say([&](const std::string &line) { return isKey(line) ? std::string("550 no") : std::string(); });
	QString note = bring("Alone.bin");
	CHECK(note.contains("Alone.sbi"));
	CHECK(note.contains("copy protection"));
	CHECK(!hasKey());
	say([](const std::string &line) { return line.find("LIST") == 0 ? std::string("550 no") : std::string(); });
	CHECK(bring("Alone.bin").contains("/data/games/"));
	say(nullptr);
	put("Alone.sbi", { 'S', 'B', 'I', 0, 3 });
	CHECK(bring("Alone.bin").contains("cannot be read"));

	// Cancelled while it comes.
	put("Alone.sbi", sbi(kKeySectors));
	std::atomic<bool> there { false }, go { false };
	say([&](const std::string &line) {
		if(isKey(line))
			for(there = true; !go; QThread::msleep(5)) { }
		return std::string();
	});
	rig.games->convertFromConsole("/data/games/Alone.bin", "Old", "ps1", false);
	Rig::until([&]() { return there.load(); });
	rig.games->cancelConversion(rig.games->conversions().last().toMap()["id"].toString());
	go = true;
	rig.idle();
	CHECK_EQ(rig.games->conversions().last().toMap()["state"].toString().toStdString(), std::string("cancelled"));

	// A PS2 disc has no such key: nothing more than before is asked of the console.
	say(nullptr);
	put("Plain.iso", orbislink_test::disc(ps2Cnf("SLUS_300.02"), 2048, 0));
	put("Plain.sbi", sbi(kKeySectors));
	bring("Plain.iso");
	CHECK_EQ(count("LIST") + count("MLSD") + count("sbi"), 0);
}

// The emulator chosen cannot run the script known for the game: that is said, and the package is still what was asked for.
ORBISLINK_TEST(a_known_script_left_out_does_not_make_the_game_again_each_time)
{
	Rig rig;
	for(const char *file : { "eboot.bin", "ps2-emu-compiler.self" })
		rig.write(std::string("classics/emus/Rogue v1/") + file, { 1, 2, 3 });
	rig.write("classics/emus/Rogue v1/sce_sys/param.sfo", Rig::sfo("gd"));
	rig.ps2("Halo.iso", "SLES_552.80");
	rig.open();
	rig.choose("Halo", "emulator", "Rogue v1");
	rig.convert("Halo");
	CHECK(rig.games->conversions().last().toMap()["note"].toString().contains("Jak v2"));
	CHECK_EQ(rig.offered("Halo"), std::string("Halo_SLES55280.pkg"));
}

// What was said of a package stays on its card once the package is gone.
ORBISLINK_TEST(a_package_deleted_after_its_install_keeps_its_note)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.open();
	rig.choose("Plain", "patches", "60 FPS"); // not found now
	rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, false);
	rig.idle();
	const auto card = [&]() { return rig.games->conversions().last().toMap(); };
	CHECK(card()["note"].toString().contains("60 FPS"));
	rig.app.saved.keepConvertedPackages = false;
	rig.app.says("1", "installed");
	Rig::until([&]() { return rig.output().empty(); });
	Rig::until([&]() { return card()["note"].toString().contains("deleted"); });
	CHECK(card()["note"].toString().contains("60 FPS"));
}

// Whatever picture the person chooses is what the console gets, in the sizes and the format it takes.
ORBISLINK_TEST(a_picture_of_ones_own_is_the_packages)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.open();
	const auto file = [&rig](const char *name) { return QString::fromStdString((rig.dir / name).u8string()); };
	const QColor mine(200, 40, 30);
	const auto filled = [&](int width, int height, QImage::Format format = QImage::Format_RGB32) {
		QImage image(width, height, format);
		image.fill(mine);
		return image;
	};
	const auto alike = [](const QColor &a, const QColor &b) {
		return std::abs(a.red() - b.red()) < 12 && std::abs(a.green() - b.green()) < 12 && std::abs(a.blue() - b.blue()) < 12;
	};
	const std::string package = "Plain_SLUS30002.pkg";
	const auto made = [&](const char *name) {
		rig.choose("Plain", "icon", file(name));
		rig.choose("Plain", "background", file(name));
		rig.convert("Plain");
		CHECK_EQ(rig.games->conversions().last().toMap()["note"].toString().toStdString(), std::string());
		CHECK_EQ(rig.offered("Plain"), package);
		std::vector<QImage> images;
		for(const auto &[id, size] : { std::pair(0x1200u, QSize(512, 512)), { 0x1220u, { 1920, 1080 } }, { 0x1006u, { 1920, 1080 } } })
		{
			const QByteArray png = rig.picture(package, id);
			CHECK(png.startsWith("\x89PNG") && png.size() > 29);
			CHECK_EQ(int(png[24]), 8); // bits
			CHECK_EQ(int(png[25]), 2); // RGB, no alpha
			CHECK_EQ(int(png[28]), 0); // not interlaced
			images.push_back(QImage::fromData(png));
			CHECK(images.back().size() == size);
		}
		return images;
	};
	filled(300, 200).save(file("own.png"));
	filled(200, 300).save(file("own.jpg"), "JPEG", 95);
	QImage clear = filled(400, 400, QImage::Format_ARGB32);
	for(int y = 0; y < 400; ++y)
		for(int x = 0; x < 100; ++x)
			clear.setPixelColor(x, y, QColor(0, 0, 0, 0));
	clear.save(file("clear.png"));
	for(const char *name : { "own.png", "own.jpg", "clear.png" })
		for(const QImage &image : made(name))
			CHECK(alike(image.pixelColor(image.rect().center()), mine));

	// A phone's portrait: its pixels lie on their side, and it says so.
	QImage lying = filled(300, 200);
	for(int y = 0; y < 200; ++y)
		for(int x = 0; x < 150; ++x)
			lying.setPixelColor(x, y, Qt::blue);
	QByteArray phone;
	QBuffer buffer(&phone);
	lying.save(&buffer, "JPEG", 95);
	// EXIF's orientation 6, by hand: Qt's own writer turns the pixels instead.
	phone.insert(2, QByteArray::fromHex("ffe100224578696600004d4d002a00000008000101120003000000010006000000000000"));
	QFile turned(file("phone.jpg"));
	CHECK(turned.open(QIODevice::WriteOnly) && turned.write(phone) == phone.size());
	turned.close();
	const QImage standing = made("phone.jpg").front();
	CHECK(alike(standing.pixelColor(256, 100), Qt::blue));
	CHECK(alike(standing.pixelColor(256, 412), mine));

	// A JPEG larger than Qt reads whole.
	const int limit = QImageReader::allocationLimit();
	filled(6000, 5000).save(file("large.jpg"), "JPEG", 95);
	QImageReader::setAllocationLimit(100);
	CHECK(alike(made("large.jpg").front().pixelColor(256, 256), mine));
	QImageReader::setAllocationLimit(limit);
	// One line is a picture too.
	for(const QSize &line : { QSize(20000, 1), QSize(1, 20000) })
	{
		filled(line.width(), line.height()).save(file("line.png"));
		for(const QImage &image : made("line.png"))
		{
			CHECK(alike(image.pixelColor((image.width() - 1) / 2, (image.height() - 1) / 2), mine));
			CHECK(image.pixelColor(5, 5).red() > 90); // and its blurred copy around it
		}
	}
	made("large.jpg");

	// Gone, it is no difference: the package has it.
	fs::rename(rig.dir / "large.jpg", rig.dir / "away.jpg");
	CHECK_EQ(rig.offered("Plain"), package);
	rig.convert("Plain", true);
	fs::rename(rig.dir / "away.jpg", rig.dir / "large.jpg");
	// Changed since in the same place, it makes another package.
	fs::last_write_time(rig.dir / "large.jpg", fs::last_write_time(rig.dir / "large.jpg") + std::chrono::hours(1));
	CHECK_EQ(rig.offered("Plain"), std::string());

	// One that cannot be read is refused as it is chosen, and the one before stays.
	rig.write("own.webp", { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P' });
	const QString path = rig.game("Plain")["path"].toString();
	QVariantMap values = rig.games->classicSettings(path);
	values["icon"] = file("own.webp");
	CHECK(rig.games->setClassicSettings(path, values).contains("own.webp"));
	CHECK(rig.games->classicSettings(path)["icon"].toString() == file("large.jpg"));
	rig.open(); // read again from the disk
	CHECK(rig.games->classicSettings(path)["icon"].toString() == file("large.jpg"));
	// Gone since: every other setting can still be changed, and nothing is made with a picture that is not theirs.
	const std::string before = rig.picture(package, 0x1200).toStdString();
	fs::remove(rig.dir / "large.jpg");
	rig.choose("Plain", "quality", "sharp");
	rig.games->convert({ path }, true, { "Plain" }, false);
	const auto ended = [&]() { return rig.games->conversions().last().toMap(); };
	Rig::until([&]() { return ended()["state"] == QLatin1String("error"); });
	CHECK(ended()["message"].toString().contains("large.jpg"));
	CHECK(ended()["message"].toString().contains("on the PC")); // the phone shows it too, and has no such settings
	CHECK(rig.picture(package, 0x1200).toStdString() == before);
	CHECK(rig.app.sent.isEmpty());
	// Without the choice, the same card goes on.
	rig.choose("Plain", "icon", "");
	rig.choose("Plain", "background", "");
	rig.games->retryConversion(ended()["id"].toString());
	Rig::until([&]() { return ended()["state"] == QLatin1String("done") && !rig.app.sent.isEmpty(); });
	CHECK(rig.picture(package, 0x1200).isEmpty()); // these emulator files have none of their own

	CHECK(rig.games->pictureTypes().startsWith("*.png *.jpg"));
	CHECK_EQ(rig.games->pictureTypes().contains("webp"), QImageReader::supportedImageFormats().contains("webp"));
}

// The app closed before its package was sent, and the person chose something else meanwhile.
ORBISLINK_TEST(a_package_brought_back_is_made_again_for_other_settings)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.app.saved.keepConvertedPackages = false;
	rig.open();
	rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, false);
	rig.idle();
	const std::string package = "Plain_SLUS30002.pkg";
	for(const bool other : { false, true })
	{
		rig.games.reset();
		rig.app.moved.clear(); // in no queue
		rig.open();
		QImage(8, 8, QImage::Format_RGB32).save(QString::fromStdString((rig.dir / "own.png").u8string()));
		if(other)
			rig.choose("Plain", "icon", QString::fromStdString((rig.dir / "own.png").u8string()));
		const QVariantMap card = rig.games->conversions().last().toMap();
		CHECK(card["interrupted"].toBool());
		rig.games->retryConversion(card["id"].toString());
		rig.idle();
		CHECK_EQ(rig.picture(package, 0x1200).isEmpty(), !other);
	}
}

// The same package for two consoles, which failed on the first: it is deleted once nobody has a use for it.
ORBISLINK_TEST(a_package_stays_while_a_card_has_a_use_for_it)
{
	for(const bool sentAgain : { true, false })
	{
		Rig rig;
		rig.ps2("Plain.iso", "SLUS_300.02");
		rig.app.saved.keepConvertedPackages = false;
		rig.open();
		for(int i = 0; i < 2; ++i)
		{
			rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, true);
			rig.idle();
		}
		const auto card = [&](int i) { return rig.games->conversions().at(i).toMap(); };
		const auto deleted = [&](int i) { return card(i)["note"].toString().contains("deleted"); };
		CHECK_EQ(rig.output().size(), size_t(1));
		rig.app.says("1", "error");
		rig.app.says("2", "installed");
		CHECK_EQ(rig.output().size(), size_t(1));
		CHECK(!deleted(0) && !deleted(1));
		if(sentAgain)
			rig.app.says("1", "installed");
		else
			rig.games->removeConversion(card(0)["id"].toString());
		CHECK(rig.output().empty());
		for(int i = 0; i < rig.games->conversions().size(); ++i)
			CHECK(deleted(i));
	}
}

// Sent from elsewhere in the app as well, and no card says so: the queue does.
ORBISLINK_TEST(a_package_the_queue_still_sends_is_not_deleted)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.app.saved.keepConvertedPackages = false;
	rig.open();
	rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, false);
	rig.idle();
	const auto theOther = [&](const char *stage) {
		rig.app.moved[rig.app.sent.at(0)] = QVariantMap { { "stage", stage }, { "taskId", "x" }, { "send", "x" } };
		emit rig.app.transfersChanged();
		QCoreApplication::processEvents();
	};
	rig.app.moved["1"] = QVariantMap { { "stage", "installed" }, { "taskId", "1" }, { "send", "1" } };
	for(const char *stage : { "sending", "installing", "error", "cancelled" }) // one that ended badly can be tried again
	{
		theOther(stage);
		CHECK_EQ(rig.output().size(), size_t(1));
	}
	// The newest went well, and an older one, to another console, did not.
	rig.app.moved[rig.app.sent.at(0)] = QVariantMap { { "stage", "installed" }, { "unfinished", 0 }, { "taskId", "y" }, { "send", "y" } };
	emit rig.app.transfersChanged();
	CHECK_EQ(rig.output().size(), size_t(1));
	// A PS5 that goes on by itself reads it from this PC.
	rig.app.moved[rig.app.sent.at(0)] =
		QVariantMap { { "stage", "installed" }, { "message", kGoesOnByItself }, { "taskId", "y" }, { "send", "y" } };
	emit rig.app.transfersChanged();
	CHECK_EQ(rig.output().size(), size_t(1));
	rig.games->clearFinishedConversions(); // its card may go first
	CHECK(rig.games->conversions().isEmpty());
	CHECK_EQ(rig.output().size(), size_t(1));
	theOther("installed");
	CHECK(rig.output().empty());
}

// Nor is it written over by the game converted again, of which the queue alone knows.
ORBISLINK_TEST(a_package_sent_by_hand_is_not_written_over)
{
	for(const std::string how : { "listed", "its card closed", "failed" })
	{
		Rig rig;
		rig.ps2("Plain.iso", "SLUS_300.02");
		rig.open();
		rig.convert("Plain", false);
		const QString file = rig.games->conversions().at(0).toMap()["pkgPath"].toString();
		if(how == "its card closed")
			rig.games->clearFinishedConversions();
		rig.app.moved[file] = QVariantMap { { "stage", how == "failed" ? "error" : "installing" }, { "taskId", "x" }, { "send", "x" } };
		emit rig.app.transfersChanged();
		rig.choose("Plain", "quality", "sharp");
		rig.convert("Plain", false);
		CHECK_EQ(rig.output().size(), size_t(2));
		rig.app.moved.remove(file); // over, and forgotten: the name is free again
		emit rig.app.transfersChanged();
		rig.convert("Plain", false);
		CHECK_EQ(rig.output().size(), size_t(2));
	}
}

// Kept for who asked for it in the folder, through each card that uses it again. One written over is the last one's alone.
ORBISLINK_TEST(a_package_goes_by_who_made_what_is_there_now)
{
	const auto make = [](Rig &rig, bool install, bool reuse) {
		rig.games->convert({ rig.game("Plain")["path"].toString() }, install, { "Plain" }, reuse);
		rig.idle();
	};
	const auto close = [](Rig &rig, int i) { rig.games->removeConversion(rig.games->conversions().at(i).toMap()["id"].toString()); };
	const auto keepsNoMore = [](Rig &rig) {
		rig.app.saved.keepConvertedPackages = false;
		emit rig.app.transfersChanged();
		QCoreApplication::processEvents();
	};
	for(const bool openedAgain : { false, true })
	{
		Rig rig;
		rig.ps2("Plain.iso", "SLUS_300.02");
		rig.app.saved.keepConvertedPackages = false;
		rig.open();
		make(rig, false, false);
		make(rig, true, true);
		if(openedAgain)
			rig.open(); // the first one is not kept
		else
		{
			close(rig, 0);
			make(rig, true, true);
			rig.app.says("2", "installed");
			close(rig, 0);
		}
		rig.app.says("1", "installed");
		CHECK_EQ(rig.output().size(), size_t(1));
	}
	{
		Rig rig;
		rig.ps2("Plain.iso", "SLUS_300.02");
		rig.open();
		make(rig, true, false);
		rig.app.says("1", "installed");
		rig.choose("Plain", "quality", "sharp");
		make(rig, true, false); // over the first one
		CHECK_EQ(rig.output().size(), size_t(1));
		rig.app.says("2", "installed");
		make(rig, true, true);
		keepsNoMore(rig);
		CHECK_EQ(rig.output().size(), size_t(1));
		rig.app.says("3", "installed"); // the second one's, used again: whoever had it, the console has it now
		CHECK(rig.output().empty());
	}
	{
		Rig rig;
		rig.ps2("Plain.iso", "SLUS_300.02");
		rig.open();
		make(rig, true, false);
		rig.app.says("1", "installed");
		rig.choose("Plain", "quality", "sharp");
		make(rig, true, false);
		rig.app.says("2", "error");
		close(rig, 1);
		keepsNoMore(rig);
		CHECK_EQ(rig.output().size(), size_t(1)); // no console has it: what the first one sent was written over
	}
	// Made to be installed and refused by the queue: that is not one asked for in the folder.
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.app.saved.keepConvertedPackages = false;
	rig.open();
	rig.app.refuses = "Not a valid package";
	rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, false);
	Rig::until([&]() { return !rig.games->conversions().last().toMap()["message"].toString().isEmpty(); });
	CHECK_EQ(rig.output().size(), size_t(1));
	rig.app.refuses.clear();
	rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, true);
	Rig::until([&]() { return rig.app.sent.size() == 1; });
	CHECK_EQ(rig.output().size(), size_t(1));
	rig.app.says("1", "installed");
	CHECK(rig.output().empty());
}

// "Convert" alone asks for the package in the folder: no install of the same file deletes it, nor the card's going.
ORBISLINK_TEST(a_package_asked_for_in_the_folder_stays_there)
{
	for(const int first : { 0, 1 }) // the one only made, or the one installed
	{
		Rig rig;
		rig.ps2("Plain.iso", "SLUS_300.02");
		rig.app.saved.keepConvertedPackages = false;
		rig.open();
		const auto make = [&](bool install, bool reuse) {
			rig.games->convert({ rig.game("Plain")["path"].toString() }, install, { "Plain" }, reuse);
			rig.idle();
		};
		const auto close = [&](int i) { rig.games->removeConversion(rig.games->conversions().at(i).toMap()["id"].toString()); };
		make(first == 1, false);
		make(first == 0, true);
		if(first == 0)
			rig.app.says("1", "installed");
		close(first);
		rig.app.says("1", "installed");
		CHECK_EQ(rig.output().size(), size_t(1));
		// Written over by one with other settings, it is not the installed card's to delete either.
		rig.choose("Plain", "quality", "sharp");
		make(false, false);
		CHECK_EQ(rig.output().size(), size_t(1));
		close(1);
		close(0);
		CHECK(rig.games->conversions().isEmpty());
		CHECK_EQ(rig.output().size(), size_t(1));
	}
	// Nor is another's, once the settings keep no more.
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.open();
	rig.convert("Plain", false);
	rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, false);
	rig.idle();
	rig.app.says("1", "installed");
	rig.choose("Plain", "quality", "sharp");
	rig.games->convert({ rig.game("Plain")["path"].toString() }, false, { "Plain" }, false);
	rig.idle();
	rig.app.saved.keepConvertedPackages = false;
	emit rig.app.transfersChanged();
	rig.games->removeConversion(rig.games->conversions().last().toMap()["id"].toString());
	CHECK_EQ(rig.output().size(), size_t(1));
}

// One console has it and the send to another failed: whichever card goes last, now or after a restart, it goes with it.
ORBISLINK_TEST(a_package_one_console_has_goes_with_its_last_card)
{
	for(const std::string how : { "cleared", "the installed card first", "opened again", "the queue forgets both" })
	{
		Rig rig;
		rig.ps2("Plain.iso", "SLUS_300.02");
		rig.app.saved.keepConvertedPackages = false;
		rig.open();
		for(int i = 0; i < 2; ++i)
		{
			rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, true);
			rig.idle();
		}
		const auto close = [&](int i) { rig.games->removeConversion(rig.games->conversions().at(i).toMap()["id"].toString()); };
		const auto forgets = [&](const char *send) {
			rig.app.moved.remove(send);
			emit rig.app.transfersChanged();
			QCoreApplication::processEvents();
		};
		rig.app.says("1", "error");
		rig.app.says("2", "installed");
		CHECK_EQ(rig.output().size(), size_t(1));
		if(how == "cleared")
			rig.games->clearFinishedConversions();
		else if(how == "the installed card first")
		{
			close(1);
			CHECK_EQ(rig.output().size(), size_t(1));
			close(0);
		}
		else if(how == "opened again")
		{
			rig.open();
			CHECK_EQ(rig.games->conversions().size(), 1);
			close(0);
		}
		else
		{
			forgets("2");
			CHECK_EQ(rig.output().size(), size_t(1));
			forgets("1"); // nobody can send it again from there
		}
		CHECK(rig.output().empty());
	}
}

// A PS5's package copied to a PS4, or one a PS5 goes on with by itself: nothing more is heard of it.
ORBISLINK_TEST(a_card_that_was_only_copied_does_not_come_back)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.app.saved.keepConvertedPackages = false;
	rig.open();
	rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, false);
	rig.idle();
	rig.app.says("1", "sent");
	CHECK_EQ(rig.games->conversions().size(), 1);
	rig.open();
	CHECK(rig.games->conversions().isEmpty());
	CHECK_EQ(rig.output().size(), size_t(1)); // not installed: it is not known to be needed no more
}

// Brought back stopped, with its package made: that file is neither deleted nor written over by another conversion of the game.
ORBISLINK_TEST(a_package_a_stopped_card_will_send_is_left_to_it)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.app.saved.keepConvertedPackages = false;
	rig.open();
	const auto make = [&](bool reuse) {
		rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, reuse);
		rig.idle();
	};
	make(false);
	rig.games.reset();
	rig.app.moved.clear(); // in no queue
	rig.open();
	CHECK(rig.games->conversions().at(0).toMap()["interrupted"].toBool());
	make(true);
	CHECK_EQ(rig.output().size(), size_t(1));
	rig.app.says("2", "installed");
	CHECK_EQ(rig.output().size(), size_t(1));
	rig.choose("Plain", "quality", "sharp");
	make(false);
	CHECK(rig.output() == Names({ "Plain_SLUS30002 (2).pkg", "Plain_SLUS30002.pkg" }));
	rig.games->removeConversion(rig.games->conversions().at(0).toMap()["id"].toString());
	CHECK(rig.output() == Names({ "Plain_SLUS30002 (2).pkg" }));
}

// A send that ended badly before the package was made was of another file of that name: it keeps nothing. One after, does.
ORBISLINK_TEST(an_old_failure_does_not_keep_the_package_made_now)
{
	for(const bool old : { true, false })
	{
		Rig rig;
		rig.ps2("Plain.iso", "SLUS_300.02");
		rig.app.saved.keepConvertedPackages = false;
		rig.open();
		const qint64 start = QDateTime::currentSecsSinceEpoch();
		rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, false);
		rig.idle();
		rig.app.moved["1"] = rig.app.moved[rig.app.sent.at(0)] = QVariantMap { { "stage", "installed" },
			{ "unfinished", old ? start - 60 : QDateTime::currentSecsSinceEpoch() }, { "taskId", "1" }, { "send", "1" } };
		emit rig.app.transfersChanged();
		CHECK_EQ(rig.output().size(), old ? size_t(0) : size_t(1));
	}
}

// What cannot be deleted at that moment (on Windows, still open somewhere) is tried again, and its card does not say it went.
ORBISLINK_TEST(a_package_that_could_not_be_deleted_is_tried_again)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.app.saved.keepConvertedPackages = false;
	rig.open();
	rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, false);
	rig.idle();
	const fs::path file = fs::u8path(rig.app.sent.at(0).toStdString());
	fs::remove(file);
	fs::create_directories(file / "in the way"); // a folder of that name: no file to delete
	rig.app.says("1", "installed");
	CHECK(!rig.games->conversions().at(0).toMap()["note"].toString().contains("was deleted"));
	rig.games->clearFinishedConversions();
	fs::remove_all(file);
	rig.write("out/" + file.filename().u8string(), { 1 });
	emit rig.app.transfersChanged();
	CHECK(rig.output().empty());
}

// One console has it, this card's own send failed, and the app closed before its queue was kept.
ORBISLINK_TEST(a_package_only_another_card_delivered_is_still_this_ones)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.app.saved.keepConvertedPackages = false;
	rig.open();
	for(const bool reuse : { false, true })
	{
		rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, reuse);
		rig.idle();
	}
	rig.app.says("1", "error");
	rig.app.says("2", "installed");
	rig.games.reset();
	rig.app.moved.clear();
	fs::remove(rig.dir / "games/Plain.iso");
	rig.open();
	CHECK_EQ(rig.games->conversions().size(), 1); // with its package, as the disc is not there
	CHECK_EQ(rig.output().size(), size_t(1));
}

// The package there is sent from elsewhere in the app while the same game is made again: it is not written over at the end.
ORBISLINK_TEST(a_package_sent_while_it_is_made_again_is_not_written_over)
{
	std::atomic<bool> asked { false }, go { false };
	test::FakeHttpServer server;
	server.setHandler([&](const std::string &, const std::string &, const std::string &) {
		for(asked = true; !go; )
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		test::FakeHttpServer::Answer answer;
		answer.status = 503;
		return answer;
	});
	CHECK(server.start());
	Rig rig;
	rig.write("games/Plain.iso", with(orbislink_test::disc(ps2Cnf("SLUS_300.02"), 2048, 0), "SLUS_300.02;1", "\177ELF\x72\x13\x78\x54"));
	rig.open();
	const auto convert = [&]() { rig.games->convert({ rig.game("Plain")["path"].toString() }, false, { "Plain" }, false); };
	convert();
	rig.idle();
	const QString file = rig.games->conversions().at(0).toMap()["pkgPath"].toString();
	qputenv("ORBISLINK_PS2_PATCHES_URL", QByteArray("http://127.0.0.1:") + QByteArray::number(server.port()) + "/%1");
	rig.choose("Plain", "widescreen", true);
	convert();
	Rig::until([&]() { return asked.load(); }); // its name is chosen by now
	rig.app.moved[file] = QVariantMap { { "stage", "installing" }, { "taskId", "x" }, { "send", "x" } };
	emit rig.app.transfersChanged();
	go = true;
	rig.idle();
	qputenv("ORBISLINK_PS2_PATCHES_URL", "http://127.0.0.1:1/%1");
	CHECK(rig.output() == Names({ "Plain_SLUS30002 (2).pkg", "Plain_SLUS30002.pkg" }));
	CHECK(rig.games->conversions().last().toMap()["pkgPath"].toString().endsWith("(2).pkg"));
}

// The same game made with other settings before the first is on the console: each one installs what its settings say.
ORBISLINK_TEST(a_package_on_its_way_is_not_written_over)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.open();
	const auto convert = [&](const char *quality) {
		rig.choose("Plain", "quality", quality);
		rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, false);
		rig.idle();
		return QFileInfo(rig.games->conversions().last().toMap()["pkgPath"].toString()).fileName().toStdString();
	};
	CHECK_EQ(convert("sharp"), std::string("Plain_SLUS30002.pkg"));
	CHECK_EQ(convert("original"), std::string("Plain_SLUS30002 (2).pkg"));
	CHECK(rig.app.sent.at(0) != rig.app.sent.at(1));
	// One that failed may be sent again; one that is there leaves its name.
	rig.app.says("1", "error");
	CHECK_EQ(convert("sharp"), std::string("Plain_SLUS30002 (3).pkg"));
	rig.app.says("1", "installed");
	CHECK_EQ(convert("original"), std::string("Plain_SLUS30002.pkg"));
}

// The app closed with two sends of one file in the queue: the newest says nothing of the other's card.
ORBISLINK_TEST(each_card_comes_back_with_its_own_send)
{
	for(const bool older : { false, true })
	{
		Rig rig;
		rig.ps1("Old.bin");
		rig.app.saved.keepConvertedPackages = false;
		rig.open();
		for(int i = 0; i < 2; ++i)
		{
			rig.games->convert({ rig.game("Old")["path"].toString() }, true, { "Old" }, true);
			rig.idle();
		}
		rig.app.says("1", "installing");
		rig.app.says("2", "installed");
		rig.games.reset();
		QFile kept(QString::fromStdString((fs::u8path(SettingsStore::defaultDirectory()) / "conversions.json").u8string()));
		CHECK(kept.open(QIODevice::ReadOnly));
		QJsonArray cards = QJsonDocument::fromJson(kept.readAll()).array();
		CHECK_EQ(cards.size(), 1); // the other is over
		kept.close();
		if(older) // as v1.4.5-dev.185 wrote it
		{
			QJsonObject card = cards.at(0).toObject();
			card.remove("sends");
			CHECK(kept.open(QIODevice::WriteOnly) && kept.write(QJsonDocument(QJsonArray { card }).toJson()) > 0);
			kept.close();
			rig.app.says("1", "installing"); // the file's newest
		}
		rig.open();
		CHECK_EQ(rig.games->conversions().size(), 1);
		const QVariantMap card = rig.games->conversions().at(0).toMap();
		CHECK_EQ(card["state"].toString().toStdString(), std::string("done"));
		CHECK_EQ(card["transfer"].toMap()["taskId"].toString().toStdString(), std::string("1"));
		CHECK_EQ(card["transfer"].toMap()["stage"].toString().toStdString(), std::string("installing"));
		rig.app.says("1", "installed");
		CHECK(rig.output().empty());
		if(!older)
			continue;
		// The newest is from before that conversion: its own send was lost, and it is offered again.
		rig.games->clearFinishedConversions();
		rig.games->convert({ rig.game("Old")["path"].toString() }, true, { "Old" }, true);
		rig.idle();
		rig.games.reset();
		CHECK(kept.open(QIODevice::ReadOnly));
		cards = QJsonDocument::fromJson(kept.readAll()).array();
		kept.close();
		QJsonObject lost = cards.at(0).toObject();
		lost.remove("sends");
		lost["packages"] = QJsonObject { { lost["pkgPath"].toString(), "3" } };
		CHECK(kept.open(QIODevice::WriteOnly) && kept.write(QJsonDocument(QJsonArray { lost }).toJson()) > 0);
		kept.close();
		rig.app.says("3", "installing");
		rig.open();
		CHECK(rig.games->conversions().at(0).toMap()["interrupted"].toBool());
	}
}

// The package to be sent again went meanwhile: it is made again, and not said to be ready.
ORBISLINK_TEST(a_package_that_went_is_made_again)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.app.saved.keepConvertedPackages = false;
	rig.open();
	rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, false);
	rig.idle();
	rig.games.reset();
	rig.app.moved.clear(); // in no queue
	rig.open();
	const auto card = [&]() { return rig.games->conversions().last().toMap(); };
	CHECK(card()["interrupted"].toBool());
	for(const std::string &file : rig.output())
		fs::remove(rig.dir / "out" / file);
	rig.games->retryConversion(card()["id"].toString());
	rig.idle();
	CHECK_EQ(card()["state"].toString().toStdString(), std::string("done"));
	CHECK_EQ(rig.output().size(), size_t(1));
}

// The same for one that something was left out of, and for one whose disc is gone too: that one goes, and it is said.
ORBISLINK_TEST(a_package_brought_back_knows_what_it_was_made_with)
{
	for(const bool gone : { false, true })
	{
		Rig rig;
		rig.ps2("Plain.iso", "SLUS_300.02");
		rig.app.saved.keepConvertedPackages = false;
		rig.open();
		rig.choose("Plain", "patches", "60 FPS"); // not found now
		rig.games->convert({ rig.game("Plain")["path"].toString() }, true, { "Plain" }, false);
		rig.idle();
		const auto card = [&rig]() { return rig.games->conversions().last().toMap(); };
		const auto back = [&]() {
			rig.app.moved[QString::fromStdString((rig.dir / "out/Plain_SLUS30002.pkg").u8string())] = QVariantMap { { "stage", "waiting" }, { "taskId", "1" } };
			emit rig.app.transfersChanged();
			rig.games.reset();
			rig.app.moved.clear(); // in no queue
			rig.open();
		};
		const auto again = [&]() {
			rig.games->retryConversion(card()["id"].toString());
			rig.idle();
		};
		const auto original = [&rig]() { return rig.text("Plain_SLUS30002.pkg", "config-emu-ps4.txt").find("--gs-upscale=none") != std::string::npos; };
		if(gone)
		{
			// Nothing changed: nothing to say.
			back();
			fs::rename(rig.dir / "games/Plain.iso", rig.dir / "away.iso");
			again();
			CHECK(!card()["note"].toString().contains("before"));
			fs::rename(rig.dir / "away.iso", rig.dir / "games/Plain.iso");
		}
		back();
		rig.choose("Plain", "quality", "original");
		if(gone)
			fs::remove(rig.dir / "games/Plain.iso");
		again();
		CHECK_EQ(original(), !gone);
		CHECK_EQ(card()["note"].toString().contains("the settings the game had before"), gone);
	}
}

// The same game made three times is three sends of one file: each card follows its own, and says how that one ended.
ORBISLINK_TEST(each_conversion_of_a_game_follows_its_own_send)
{
	Rig rig;
	rig.ps1("Old.bin");
	rig.open();
	const auto convert = [&]() {
		rig.games->convert({ rig.game("Old")["path"].toString() }, true, { "Old" }, true);
		rig.idle();
	};
	const auto card = [&](int i) { return rig.games->conversions().at(i).toMap(); };
	const auto stage = [&](int i) { return card(i)["transfer"].toMap()["stage"].toString().toStdString(); };
	const auto queue = [&](const char *task, const char *stage) { rig.app.says(task, stage); };
	convert();
	queue("1", "installing");
	convert();
	convert();
	CHECK_EQ(card(0)["pkgPath"].toString().toStdString(), card(2)["pkgPath"].toString().toStdString());
	queue("2", "sending");
	queue("3", "sending");
	queue("1", "installed");
	queue("2", "error");
	CHECK_EQ(stage(0), std::string("installed"));
	CHECK_EQ(stage(1), std::string("error"));
	CHECK_EQ(stage(2), std::string("sending"));
	// The first card gone: its own send goes with it, and nothing of the others'.
	rig.games->removeConversion(card(0)["id"].toString());
	CHECK(rig.app.forgotten == QStringList { "1" });
	queue("3", "installed");
	rig.app.moved.remove("2"); // the queue keeps so many
	emit rig.app.transfersChanged();
	QCoreApplication::processEvents();
	CHECK(card(0)["forgotten"].toBool());
	CHECK(!card(1)["forgotten"].toBool());
	rig.games->clearFinishedConversions();
	CHECK(rig.app.forgotten == QStringList({ "1", "2", "3" }));
	// One the queue does not take is not "sending next" for ever: it was made, and why it did not go is said.
	rig.app.refuses = "Not a valid package";
	rig.games->convert({ rig.game("Old")["path"].toString() }, true, { "Old" }, false);
	Rig::until([&]() { return !rig.games->conversions().isEmpty() && !card(0)["message"].toString().isEmpty(); });
	CHECK_EQ(card(0)["message"].toString().toStdString(), std::string("Not a valid package"));
	CHECK(!card(0)["send"].toBool());
}

ORBISLINK_TEST(a_ps1_games_own_script_goes_in_and_its_changes_count)
{
	Rig rig;
	rig.ps1("Old.bin");
	rig.write("mine.lua", { 'x', '=', '1' });
	rig.write("not.lua", { 0, 1 });
	const auto file = [&rig](const char *name) { return QString::fromStdString((rig.dir / name).u8string()); };
	rig.open();
	const QString path = rig.game("Old")["path"].toString();
	QVariantMap values = rig.games->classicSettings(path);
	CHECK_EQ(values["video"].toString().toStdString(), std::string("PAL"));
	values["script"] = file("not.lua");
	CHECK(!rig.games->setClassicSettings(path, values).isEmpty());
	rig.choose("Old", "script", file("mine.lua"));
	rig.convert("Old");
	CHECK(rig.holds("Old_SCES01420.pkg", "scripts/SCES01420.lua"));
	CHECK_EQ(rig.offered("Old"), std::string("Old_SCES01420.pkg"));
	fs::last_write_time(rig.dir / "mine.lua", fs::last_write_time(rig.dir / "mine.lua") + std::chrono::hours(1));
	CHECK_EQ(rig.offered("Old"), std::string());
	// Gone: the other settings can still be changed.
	fs::remove(rig.dir / "mine.lua");
	rig.choose("Old", "skipLogos", true);
	rig.choose("Old", "sixtyHertz", true);
	rig.choose("Old", "script", "");
	rig.convert("Old");
	const std::string config = rig.text("Old_SCES01420.pkg", "config-title.txt");
	CHECK(config.find("--bios-hide-sce-osd=1") != std::string::npos);
	CHECK(config.find("--gpu-scanout-fps-override=60") != std::string::npos);

	// What the emulator does not know is said.
	rig.write("classics/emus/ps1hd/eboot.bin", { 'x', 0, '-', '-', 'i', 'm', 'a', 'g', 'e', 0 });
	rig.choose("Old", "lines", "--overclock=2");
	CHECK(rig.games->classicSettings(path)["notice"].toString().contains("--overclock"));
}

ORBISLINK_TEST(one_disc_of_a_set_does_not_take_the_place_of_the_set)
{
	Rig rig;
	rig.ps2("Set (Disc 1).iso", "SLUS_300.01");
	rig.ps2("Set (Disc 2).iso", "SLUS_300.01");
	rig.open();
	rig.convert("Set");
	rig.open();
	for(const char *disc : { "Set (Disc 1).iso", "Set (Disc 2).iso" })
	{
		const int before = static_cast<int>(rig.games->conversions().size());
		rig.games->convertFile(QString::fromStdString((rig.dir / "games" / disc).u8string()), false);
		Rig::until([&]() { return rig.games->conversions().size() > before; });
		rig.idle();
	}
	CHECK(rig.output() == Names({ "Set-Disc-1_SLUS30001.pkg", "Set-Disc-2_SLUS30001.pkg", "Set_SLUS30001.pkg" }));
	CHECK(rig.holds("Set_SLUS30001.pkg", "image/disc02.iso"));
	CHECK(!rig.holds("Set-Disc-1_SLUS30001.pkg", "image/disc02.iso"));
}

ORBISLINK_TEST(a_dropped_game_follows_its_settings_too)
{
	Rig rig;
	rig.ps2("Set (Disc 1).iso", "SLUS_300.01");
	rig.ps2("Set (Disc 2).iso", "SLUS_300.01");
	rig.open();
	const auto drop = [&rig]() {
		rig.dropped.clear();
		rig.games->findDiscs({ QString::fromStdString((rig.dir / "games").u8string()) }, true);
		Rig::until([&rig]() { return !rig.dropped.isEmpty(); });
		CHECK_EQ(rig.dropped.size(), qsizetype(1));
		CHECK_EQ(rig.dropped[0].toMap()["discs"].toInt(), 2);
		rig.games->convertFile(rig.dropped[0].toMap()["path"].toString(), false);
		rig.idle();
	};
	drop();
	CHECK(rig.output() == Names({ "Set_SLUS30001.pkg" }));
	CHECK_EQ(rig.offered("Set"), std::string("Set_SLUS30001.pkg"));
	rig.choose("Set", "apart", true);
	drop();
	CHECK(rig.output() == Names({ "Set-Disc-1_SLUS30001.pkg", "Set-Disc-2_SLUS30001.pkg", "Set_SLUS30001.pkg" }));
}

// What a crash leaves of a package half made can be as big as the disc.
ORBISLINK_TEST(a_package_left_half_made_goes)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	const std::string disc = (rig.dir / "games" / "Plain.iso").generic_u8string();
	const auto old = [&rig](const std::string &name) { // as the versions before named it
		rig.write("out/" + name, { 1, 2, 3 });
		fs::last_write_time(rig.dir / "out" / name, fs::file_time_type::clock::now() - std::chrono::hours(2));
	};
	const auto crashed = [&]() {
		rig.games.reset();
		old("Plain_SLUS30002.pkg.building");
		rig.write("out/Plain_SLUS30002.pkg." + installationId() + ".building", { 1, 2, 3 });
		std::ofstream(fs::u8path(SettingsStore::defaultDirectory()) / "conversions.json")
			<< R"([{"title":"Plain","platform":"ps2","titleId":"SLUS30002","path":")" << disc << R"(","listedPath":")" << disc << "\"}]";
		rig.open();
		CHECK_EQ(rig.games->conversions().size(), qsizetype(1));
	};
	crashed();
	rig.games->removeConversion(rig.games->conversions()[0].toMap()["id"].toString());
	CHECK(rig.output().empty());
	crashed();
	rig.games->clearFinishedConversions();
	CHECK(rig.output().empty());
	// One that another OrbisLink is making there stays, of a version before too.
	const Names others { "Other.pkg.building", "Plain_SLUS30002.pkg.0a0a0a0a.building" };
	for(const std::string &name : others)
		rig.write("out/" + name, { 1, 2, 3 });
	crashed();
	rig.games->clearFinishedConversions();
	CHECK(rig.output() == others);
	for(const std::string &name : others)
		fs::remove(rig.dir / "out" / name);
	// Under another name: it is not the one written over.
	crashed();
	rig.convert("Plain");
	fs::rename(rig.dir / "out/Plain_SLUS30002.pkg", rig.dir / "out/Other.pkg");
	old("Other.pkg.building");
	rig.convert("Plain");
	CHECK(rig.output() == Names({ "Other.pkg", "Plain_SLUS30002.pkg" }));
}

// What is being made says by its name which OrbisLink makes it: with a folder in that name's place, it cannot be.
ORBISLINK_TEST(a_package_being_made_carries_this_installations_name)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.write("app/eboot.bin", { 1, 2, 3 });
	rig.write("app/sce_sys/param.sfo", Rig::sfo("gd"));
	const std::string end = ".pkg." + installationId() + ".building";
	const Names taken { "Example-App_TEST00001" + end, "Plain_SLUS30002" + end };
	for(const std::string &name : taken)
		rig.write("out/" + name + "/file", { 1 });
	rig.open();
	rig.games->convert({ rig.game("Plain")["path"].toString() }, false, { "Plain" }, false);
	rig.games->packFolder(QString::fromStdString((rig.dir / "app").u8string()), false);
	Rig::until([&rig]() { return rig.games->conversions().size() == 2 && !rig.games->converting(); });
	CHECK(rig.output() == taken);
}

// The app died as a conversion ended, before the queue its package went to was kept.
ORBISLINK_TEST(a_package_made_and_in_no_queue_is_offered_and_not_made_again)
{
	Rig rig;
	rig.ps2("Plain.iso", "SLUS_300.02");
	rig.write("out/Plain_SLUS30002.pkg", { 1, 2, 3 }); // no package that converting would make
	const std::string disc = (rig.dir / "games" / "Plain.iso").generic_u8string(), made = (rig.dir / "out/Plain_SLUS30002.pkg").generic_u8string();
	fs::create_directories(fs::u8path(SettingsStore::defaultDirectory()));
	std::ofstream(fs::u8path(SettingsStore::defaultDirectory()) / "conversions.json")
		<< R"([{"title":"Plain","platform":"ps2","titleId":"SLUS30002","install":true,"path":")" << disc << R"(","listedPath":")" << disc
		<< R"(","pkgPath":")" << made << R"(","packages":{")" << made << "\":\"\"}}]";
	rig.open();
	CHECK_EQ(rig.games->conversions().size(), qsizetype(1));
	const QVariantMap card = rig.games->conversions()[0].toMap();
	CHECK_EQ(card["state"].toString().toStdString(), std::string("cancelled"));
	CHECK(card["interrupted"].toBool());
	rig.games->retryConversion(card["id"].toString());
	Rig::until([&rig]() { return rig.allDone(); });
	CHECK(rig.output() == Names({ "Plain_SLUS30002.pkg" }));
	CHECK_EQ(fs::file_size(rig.dir / "out/Plain_SLUS30002.pkg"), uintmax_t(3));
}

// The same with the disc, or the archive, deleted or on a drive that was taken out since.
ORBISLINK_TEST(a_package_made_is_offered_without_what_it_was_made_of)
{
	Rig rig;
	const auto out = [&rig](const char *name) { return (rig.dir / "out" / name).generic_u8string(); };
	for(const char *name : { "Plain_SLUS30002.pkg", "Game.pkg", "Update.pkg", "One.pkg" })
		rig.write(std::string("out/") + name, { 1, 2, 3 });
	const std::string gone = (rig.dir / "games" / "Gone").generic_u8string();
	fs::create_directories(fs::u8path(SettingsStore::defaultDirectory()));
	std::ofstream(fs::u8path(SettingsStore::defaultDirectory()) / "conversions.json")
		<< R"([{"title":"Plain","platform":"ps2","install":true,"path":")" << gone << R"(.iso","listedPath":")" << gone
		<< R"(.iso","pkgPath":")" << out("Plain_SLUS30002.pkg") << R"(","packages":{")" << out("Plain_SLUS30002.pkg") << R"(":""}},)"
		<< R"({"title":"Pack","install":true,"path":")" << gone << R"(.7z","archiveFirst":")" << gone << R"(.7z","packages":{")"
		<< out("Game.pkg") << R"(":"",")" << out("Update.pkg") << R"(":""}},)"
		<< R"({"title":"One","install":true,"made":{"settings":{"quality":"sharp"}},"path":")" << gone << R"(1.7z","archiveFirst":")" << gone << R"(1.7z","packages":{")"
		<< out("One.pkg") << R"(":""}},)"
		<< R"({"title":"Never made","platform":"ps2","path":")" << gone << R"(.iso","reusePath":")" << out("None.pkg") << "\"}]";
	rig.open();
	CHECK_EQ(rig.games->conversions().size(), qsizetype(4));
	// The drive is back, and with it the archives: what they held is not taken out of them again.
	for(const char *back : { "games/Gone.7z", "games/Gone1.7z" })
		rig.write(back, { 1, 2, 3 });
	for(const QVariant &card : rig.games->conversions())
		rig.games->retryConversion(card.toMap()["id"].toString());
	Rig::until([&rig]() { return rig.allDone() && rig.app.sent.size() == 4; });
	QStringList sent;
	for(const QString &path : rig.app.sent)
		sent << path.section(QLatin1Char('/'), -1);
	sent.sort();
	CHECK_EQ(sent.join(QLatin1Char(' ')).toStdString(), std::string("Game.pkg One.pkg Plain_SLUS30002.pkg Update.pkg"));
	// Of a game in an archive, what was chosen since is not known, and not said.
	for(const QVariant &card : rig.games->conversions())
		CHECK(!card.toMap()["note"].toString().contains("the settings the game had before"));
}

ORBISLINK_TEST(a_ps1_disc_without_a_serial_says_what_to_do)
{
	Rig rig;
	rig.write("games/Early.bin", orbislink_test::disc("", 2352, 24, "          Licensed  by          Sony Computer Entertainment Inc."));
	rig.open();
	CHECK(!rig.game("Early")["convertible"].toBool());
	CHECK(rig.game("Early")["problem"].toString().contains("SLUS-12345 Name.bin"));
	rig.games->findDiscs({ QString::fromStdString((rig.dir / "games" / "Early.bin").u8string()) }, true);
	Rig::until([&rig]() { return !rig.dropped.isEmpty(); });
	CHECK(rig.dropped[0].toMap()["problem"].toString().contains("SLUS-12345 Name.bin"));
}

// The converter's changes stay out of the packages made of app folders: no
// console was tried with their trophies anywhere else.
ORBISLINK_TEST(an_app_folder_is_packed_as_before)
{
	Rig rig;
	rig.write("app/eboot.bin", { 1, 2, 3 });
	rig.write("app/sce_sys/param.sfo", Rig::sfo("gd"));
	rig.write("app/sce_sys/trophy/trophy00.trp", { 4, 5, 6 });
	rig.open();
	rig.games->packFolder(QString::fromStdString((rig.dir / "app").u8string()), false);
	rig.idle();
	CHECK(rig.output() == Names({ "Example-App_TEST00001.pkg" }));
	CHECK(rig.holds("Example-App_TEST00001.pkg", "sce_sys/trophy/trophy00.trp"));
}

// Packed again while the first is being sent: that one keeps its file. One whose send failed is made over its own.
ORBISLINK_TEST(a_folder_packed_twice_does_not_write_over_what_is_being_sent)
{
	Rig rig;
	rig.write("app/eboot.bin", { 1, 2, 3 });
	rig.write("app/sce_sys/param.sfo", Rig::sfo("gd"));
	rig.open();
	const auto pack = [&]() {
		rig.games->packFolder(QString::fromStdString((rig.dir / "app").u8string()), true);
		rig.idle();
	};
	pack();
	pack(); // the queue has not said a word of the first one yet
	CHECK(rig.output() == Names({ "Example-App_TEST00001 (2).pkg", "Example-App_TEST00001.pkg" }));
	rig.app.says("1", "error");
	pack();
	CHECK_EQ(rig.output().size(), size_t(2));
	CHECK(rig.app.sent.at(2) == rig.app.sent.at(0));
	rig.app.says("3", "error");
	rig.app.moved[rig.app.sent.at(0)] = QVariantMap { { "stage", "installing" }, { "taskId", "x" }, { "send", "x" } }; // sent by hand too
	emit rig.app.transfersChanged();
	pack();
	CHECK(rig.app.sent.at(3) != rig.app.sent.at(0));
}

#ifndef _WIN32
// An archive's card goes with all its sends; each package goes once its own is on the console.
ORBISLINK_TEST(an_archives_packages_go_with_its_card)
{
	const std::string script = "#!/bin/sh\ncase \"$1\" in\nl) printf 'Path = A.pkg\\nSize = 2\\n\\nPath = B.pkg\\nSize = 2\\n\\n' ;;\n"
		"x) for a; do case \"$a\" in -o*) out=${a#-o} ;; esac; done\necho xxx > \"$out/A.pkg\"; echo y > \"$out/B.pkg\" ;;\n"
		"*) echo 7-Zip ;;\nesac\n";
	const auto archive = [&script](Rig &rig) {
		rig.write("7z", { script.begin(), script.end() });
		fs::permissions(rig.dir / "7z", fs::perms::owner_all);
		qputenv("ORBISLINK_7ZIP", QByteArray::fromStdString((rig.dir / "7z").u8string()));
		rig.write("game.zip", { 1 });
		rig.open();
		rig.games->extractArchive(QString::fromStdString((rig.dir / "game.zip").u8string()), "Game", true);
		rig.idle();
		CHECK_EQ(rig.app.sent.size(), 2);
	};
	{
		// Cleared with one of them still going: the card waits for it.
		Rig rig;
		rig.app.saved.keepConvertedPackages = false;
		archive(rig);
		rig.app.says("1", "installed");
		rig.games->clearFinishedConversions();
		CHECK_EQ(rig.games->conversions().size(), 1);
		// Sent by hand too, it goes when that one has ended.
		const QVariantMap installed { { "stage", "installed" }, { "taskId", "2" }, { "send", "2" } };
		rig.app.moved["2"] = installed;
		rig.app.moved[rig.app.sent.at(1)] = QVariantMap { { "stage", "installing" }, { "taskId", "x" }, { "send", "x" } };
		emit rig.app.transfersChanged();
		CHECK_EQ(rig.output().size(), size_t(1));
		rig.app.moved[rig.app.sent.at(1)] = installed;
		emit rig.app.transfersChanged();
		CHECK(rig.output().empty());
	}
	{
		// The queue keeps nothing of the first one, which the console has; the second one failed. The card still follows that one.
		Rig rig;
		archive(rig);
		rig.app.says("1", "installed");
		rig.app.says("2", "error");
		rig.app.moved.remove("1");
		emit rig.app.transfersChanged();
		QCoreApplication::processEvents();
		rig.open();
		CHECK_EQ(rig.games->conversions().size(), 1);
		CHECK(!rig.games->conversions().at(0).toMap()["interrupted"].toBool());
		CHECK_EQ(rig.output().size(), size_t(2));
	}
	for(const bool both : { true, false })
	{
		Rig rig;
		rig.write("7z", { script.begin(), script.end() });
		fs::permissions(rig.dir / "7z", fs::perms::owner_all);
		qputenv("ORBISLINK_7ZIP", QByteArray::fromStdString((rig.dir / "7z").u8string()));
		rig.write("game.zip", { 1 });
		rig.app.saved.keepConvertedPackages = false;
		rig.open();
		rig.games->extractArchive(QString::fromStdString((rig.dir / "game.zip").u8string()), "Game", true);
		rig.idle();
		CHECK_EQ(rig.app.sent.size(), 2);
		rig.app.says("1", "installed");
		CHECK_EQ(rig.output().size(), size_t(1));
		rig.app.says("2", both ? "installed" : "error");
		CHECK_EQ(rig.output().size(), size_t(both ? 0 : 1));
		if(both)
		{
			rig.open(); // over: it does not come back
			CHECK(rig.games->conversions().isEmpty());
			continue;
		}
		rig.games->clearFinishedConversions();
		CHECK(rig.app.forgotten == QStringList({ "1", "2" }));
	}
}

namespace {

// A 7-Zip that goes on by 1% every `pause` seconds, rewriting its line as the
// real one does (backspaces, or carriage returns on Windows), of an archive
// of 100 MB. The package's name has a percentage too.
void fakeSevenZip(const Rig &rig, const std::string &rewrite, const std::string &pause)
{
	const std::string script = "#!/bin/sh\ncase \"$1\" in\n"
		"l) printf 'Path = Game 50%% off.pkg\\nSize = 104857600\\n\\n' ;;\n"
		"x) for a; do case \"$a\" in -o*) out=${a#-o} ;; esac; done\n"
		"printf ' 87%% 1 Open" + rewrite + "          " + rewrite + " 87%%" + rewrite + "    " + rewrite + "  0%% - Game 50%% off.pkg'\n"
		"for p in 1 2 3 4; do sleep " + pause + "; printf '" + rewrite + "    " + rewrite + "  '$p'%% - Game 50%% off.pkg'; done\n"
		"sleep " + pause + "\n"
		"echo x > \"$out/Game 50% off.pkg\" ;;\n"
		"*) echo 7-Zip ;;\nesac\n";
	rig.write("7z", { script.begin(), script.end() });
	fs::permissions(rig.dir / "7z", fs::perms::owner_all);
	qputenv("ORBISLINK_7ZIP", QByteArray::fromStdString((rig.dir / "7z").u8string()));
}

} // namespace

ORBISLINK_TEST(unpacking_says_each_percentage_once)
{
	for(const char *rewrite : { "\\b\\b\\b\\b", "\\r" })
	{
		Rig rig;
		fakeSevenZip(rig, rewrite, "0.4");
		std::vector<double> told;
		std::string said;
		const int code = ArchiveTool::extract(ArchiveTool::find(), QStringLiteral("game.zip"),
			QString::fromStdString((rig.dir / "out").u8string()), {}, {}, [&told](double percent) { told.push_back(percent); }, &said);
		CHECK_EQ(code, 0);
		CHECK(told == std::vector<double>({ 0, 1, 2, 3, 4 }));
		CHECK_EQ(said.find_first_of("\b\r"), std::string::npos);
	}
}

ORBISLINK_TEST(unpacking_shows_its_true_speed_and_logs_how_it_went)
{
	Rig rig;
	fakeSevenZip(rig, "\\r", "1");
	// A large archive that takes no room.
	const fs::path archive = rig.dir / "game.zip";
	rig.write("game.zip", {});
	fs::resize_file(archive, 11ull << 30);
	rig.open();
	Logger::instance().setLevel(LogLevel::Info);
	std::vector<double> speeds;
	QString note;
	QObject::connect(rig.games.get(), &GamesController::conversionsChanged, [&]() {
		const QVariantMap card = rig.games->conversions()[0].toMap();
		if(card["bytesPerSecond"].toDouble() > 0)
			speeds.push_back(card["bytesPerSecond"].toDouble());
		if(card["stage"].toString() == "extract" && card["state"].toString() == "converting")
			note = card["note"].toString();
	});
	rig.games->extractArchive(QString::fromStdString(archive.u8string()), "Game", false);
	rig.idle();
	Logger::instance().setLevel(LogLevel::Off);
	std::string log;
	for(const std::string &line : Logger::instance().recent(0))
		log += line + "\n";
	CHECK(!speeds.empty());
	for(const double speed : speeds) // 1 MB each second
		CHECK(speed > 0.5 * (1 << 20) && speed < 1.5 * (1 << 20));
	const Disk from = diskOf(archive.u8string()), to = diskOf((rig.dir / "out").u8string());
	CHECK_EQ(note.isEmpty(), !sameMechanicalDisk(from, to));
	CHECK(log.find("Games: unpacked game: 100.0 MB in ") != std::string::npos);
	CHECK(log.find("MB/s on average), " + disksInWords(from, to)) != std::string::npos);
	CHECK(rig.output() == Names({ "Game 50% off.pkg" }));
}

ORBISLINK_TEST(unpacking_given_up_half_way_logs_how_it_went)
{
	Rig rig;
	fakeSevenZip(rig, "\\r", "0.5");
	rig.write("given-up.zip", {});
	rig.open();
	Logger::instance().setLevel(LogLevel::Info);
	rig.games->extractArchive(QString::fromStdString((rig.dir / "given-up.zip").u8string()), "Game", false);
	Rig::until([&rig]() { return rig.games->conversions()[0].toMap()["percent"].toDouble() >= 2; });
	rig.games->cancelConversion(rig.games->conversions()[0].toMap()["id"].toString());
	Rig::until([&rig]() { return !rig.games->converting(); });
	Logger::instance().setLevel(LogLevel::Off);
	std::string log;
	for(const std::string &line : Logger::instance().recent(0))
		log += line + "\n";
	CHECK(log.find("Games: stopped unpacking given-up: 2.0 MB in ") != std::string::npos);
	CHECK(rig.output().empty());
}

ORBISLINK_TEST(unpacking_that_fails_claims_no_speed)
{
	Rig rig;
	const std::string script = "#!/bin/sh\ncase \"$1\" in\n"
		"l) printf 'Path = Game.pkg\\nSize = 104857600\\n\\n' ;;\n"
		"x) printf '100%% - Game.pkg'; exit 2 ;;\n*) echo 7-Zip ;;\nesac\n";
	rig.write("7z", { script.begin(), script.end() });
	fs::permissions(rig.dir / "7z", fs::perms::owner_all);
	qputenv("ORBISLINK_7ZIP", QByteArray::fromStdString((rig.dir / "7z").u8string()));
	rig.write("cut.zip", {});
	rig.open();
	Logger::instance().setLevel(LogLevel::Info);
	rig.games->extractArchive(QString::fromStdString((rig.dir / "cut.zip").u8string()), "Game", false);
	Rig::until([&rig]() { return !rig.games->converting(); });
	Logger::instance().setLevel(LogLevel::Off);
	std::string log;
	for(const std::string &line : Logger::instance().recent(0))
		log += line + "\n";
	CHECK(log.find("exit code 2") != std::string::npos);
	CHECK_EQ(log.find("unpacking cut"), std::string::npos);
}
#endif

#ifdef __linux__
ORBISLINK_TEST(a_ps5_game_is_made_by_the_converter_downloaded_here)
{
	ConverterRig rig;
	rig.open();
	// What is not ours in the output folder stays, half-made names too.
	rig.write("out/Other.pkg.partial", { 1 });
	CHECK_EQ(rig.make(), std::string("done: "));
	CHECK_EQ(rig.card()["title"].toString().toStdString(), std::string("Made up"));
	CHECK_EQ(rig.make(true), std::string("done: "));
	CHECK(rig.output() == Names({ rig.game + ".ffpkg", rig.game + ".pkg", "Other.pkg.partial" }));
	CHECK(rig.read("out/" + rig.game + ".pkg") == rig.read("made.pkg"));
	const std::string work = (rig.dir / "out" / (".orbislink-converter-" + installationId())).u8string();
	CHECK_EQ(rig.read("asked"), "convert\n--to\nffpkg\n--out\n" + work + "\n--name\ngame\n--json\n--\n"
			+ (rig.dir / "dumps" / rig.game).u8string() + "\n");
	CHECK(fs::exists(rig.dir / "dumps" / rig.game / "sce_sys/param.json"));

	CHECK(!fs::exists(work));
}

// Two games never become the same file.
ORBISLINK_TEST(names_that_meet_are_kept_apart)
{
	ConverterRig rig;
	rig.open();
	// ShadowMountPlus mounts no image of a name over 63 bytes: what is cut off may be all that differs.
	const std::string longName = "-" + std::string(52, 'x') + "\u00e9 " + std::string(150, 'y');
	for(const char *end : { " [PPSA00001]", " [PPSA00002]" })
		for(const bool image : { true, false })
		{
			rig.game = longName + end;
			rig.write("dumps/" + rig.game + "/sce_sys/param.json", { '{', '}' });
			CHECK_EQ(rig.make(image), std::string("done: "));
			const std::string name = fs::u8path(rig.card()["pkgPath"].toString().toStdString()).filename().u8string();
			CHECK(name.size() <= (image ? size_t(63 + 6) : size_t(224)));
			CHECK_EQ(name.substr(0, 40), longName.substr(0, 40));
			CHECK(has(name, end)); // by its own name, so after a restart as well
		}
	CHECK_EQ(rig.output().size(), size_t(4));

	// The same name in two places: another game keeps its file, the same one is made again over its own.
	for(const char *name : { "one/Game", "two/Game", "one/Game" })
	{
		rig.game = name;
		rig.write("dumps/" + rig.game + "/sce_sys/param.json", { '{', '}' });
		CHECK_EQ(rig.make(), std::string("done: "));
	}
	CHECK(fs::exists(rig.dir / "out/Game.pkg"));
	CHECK(fs::exists(rig.dir / "out/Game (2).pkg"));
	CHECK_EQ(rig.output().size(), size_t(6));
	// A folder has the name already.
	rig.game = "Folder";
	rig.write("dumps/Folder/sce_sys/param.json", { '{', '}' });
	rig.write("out/Folder.pkg/mine", { 1 });
	CHECK_EQ(rig.make(), std::string("done: "));
	CHECK(fs::exists(rig.dir / "out/Folder (2).pkg"));
}

// After a restart or a cleared list no card tells where a file came from: a package is asked, an image cannot be.
ORBISLINK_TEST(another_game_never_takes_the_place_of_a_file_of_before)
{
	const std::string longName(70, 'x');
	for(const bool restart : { true, false })
		for(const bool image : { true, false })
		{
			ConverterRig rig;
			rig.open();
			const auto make = [&](const std::string &name, const std::string &id, const std::string &version) {
				rig.dump(id + "-" + version + "/" + name, id, version);
				CHECK_EQ(rig.make(image), std::string("done: "));
				const QVariantMap card = rig.card();
				restart ? rig.open() : rig.games->clearFinishedConversions();
				const std::string file = fs::u8path(card["pkgPath"].toString().toStdString()).filename().u8string();
				CHECK_EQ(card["note"].toString().isEmpty(), file.find(" (") == std::string::npos);
				return file.substr(0, file.rfind('.'));
			};
			CHECK_EQ(make("app0", "PPSA11111", "01.000.000"), std::string("app0 [PPSA11111]"));
			CHECK_EQ(make("app0", "PPSA22222", "01.000.000"), std::string("app0 [PPSA22222]"));
			CHECK_EQ(make("app0", "PPSA11111", "01.000.000"), std::string(image ? "app0 [PPSA11111] (2)" : "app0 [PPSA11111]"));
			CHECK_EQ(make("app0", "PPSA11111", "02.000.000"), std::string(image ? "app0 [PPSA11111] (3)" : "app0 [PPSA11111] (2)"));
			CHECK_EQ(rig.output().size(), size_t(image ? 4 : 3));
			const std::string cut = make(longName, "PPSA11111", "01.000.000");
			CHECK(has(cut, " [PPSA11111]"));
			CHECK(!image || cut.size() <= 63);
			CHECK(make(longName, "PPSA22222", "01.000.000") != cut);
		}

	// Somebody else's package under the name it would have: only the same game, made the same way, gives its place up.
	const std::string name = "Game [PPSA00001]", version = "01.000.000";
	const auto fate = [&](const std::vector<uint8_t> &there, const std::string &sourceVersion, bool packwright = false) {
		ConverterRig rig;
		if(packwright)
			rig.app.saved.packwrightPath = ConverterRig::program(rig.at("a/packwright"), kPackwright).toStdString();
		rig.open();
		rig.dump(name, "PPSA00001", sourceVersion);
		rig.write("made.pkg", ConverterRig::package("PPSA00001", sourceVersion));
		rig.write("out/" + name + ".pkg", there);
		CHECK_EQ(rig.make(), std::string("done: "));
		CHECK_EQ(fs::exists(rig.dir / (packwright ? "asked-packwright" : "asked")), true);
		const bool beside = fs::exists(rig.dir / "out" / (name + " (2).pkg"));
		CHECK_EQ(rig.card()["note"].toString().isEmpty(), !beside);
		CHECK(!beside || rig.read("out/" + name + ".pkg") == std::string(there.begin(), there.end()));
		return std::string(beside ? "kept" : "replaced");
	};
	std::vector<uint8_t> same = ConverterRig::package("PPSA00001", version);
	same.push_back(0);
	for(const bool packwright : { false, true })
	{
		CHECK_EQ(fate(same, version, packwright), std::string("replaced"));
		CHECK_EQ(fate(ConverterRig::package("PPSA00001", "02.000.000"), version, packwright), std::string("kept"));
	}
	CHECK_EQ(fate({ 1, 2, 3 }, version), std::string("kept"));
	CHECK_EQ(fate(ConverterRig::package("PPSA00002", version), version), std::string("kept"));
	CHECK_EQ(fate(ConverterRig::package("PPSA00001", version, true), version), std::string("kept"));
	CHECK_EQ(fate(ConverterRig::package("PPSA00001", version, false, true), version), std::string("kept"));
	CHECK_EQ(fate(ConverterRig::package("PPSA00001", ""), ""), std::string("kept")); // no version says nothing

	// One with no title ID to read, and an image: beside what no card here knows, and over its own.
	ConverterRig rig;
	rig.open();
	rig.write("dumps/Plain/sce_sys/param.json", { '{', '"', 't' });
	rig.write("dumps/Image [PPSA00001].exfat", { 1 });
	for(const std::string name : { "Plain", "Image [PPSA00001]" })
	{
		rig.game = name == "Plain" ? name : name + ".exfat";
		rig.write("out/" + name + ".pkg", { 7 });
		for(int n = 0; n < 2; ++n)
		{
			CHECK_EQ(rig.make(), std::string("done: "));
			CHECK_EQ(rig.card()["note"].toString().toStdString(), name + ".pkg was not replaced, so this one is " + name + " (2).pkg.");
		}
		CHECK_EQ(rig.read("out/" + name + ".pkg"), std::string("\7"));
	}
	CHECK_EQ(rig.output().size(), size_t(4));
}

ORBISLINK_TEST(what_was_made_is_kept_when_its_name_cannot_be_had)
{
	ConverterRig rig;
	rig.open();
	rig.does("cut");
	rig.start(false);
	Rig::until([&]() { return rig.card()["percent"].toDouble() == 70; });
	rig.write("out/" + rig.game + ".pkg/mine", { 1 }); // nothing takes the place of a folder
	rig.ended();
	CHECK_EQ(rig.card()["state"].toString().toStdString(), std::string("done"));
	CHECK(has(rig.card()["note"].toString().toStdString(), rig.game + ".pkg was not replaced, so this one is " + rig.game + " (2).pkg."));
	CHECK(has(rig.card()["pkgPath"].toString().toStdString(), rig.game + " (2).pkg"));
	CHECK(rig.read("out/" + rig.game + " (2).pkg") == rig.read("made.pkg"));
	CHECK(fs::exists(rig.dir / "out" / (rig.game + ".pkg") / "mine"));

	// Nor a file that came there meanwhile.
	rig.game = "Other [PPSA00001]";
	rig.write("dumps/" + rig.game + "/sce_sys/param.json", { '{', '}' });
	rig.start(false);
	Rig::until([&]() { return rig.card()["percent"].toDouble() == 70; });
	rig.write("out/" + rig.game + ".pkg", { 7 });
	rig.ended();
	CHECK_EQ(rig.read("out/" + rig.game + ".pkg"), std::string("\7"));
	CHECK(has(rig.card()["pkgPath"].toString().toStdString(), rig.game + " (2).pkg"));
}

// Nothing is deleted through a link, and a folder used before is tidied too.
ORBISLINK_TEST(the_converters_own_folder_goes_and_nothing_else)
{
	ConverterRig rig;
	const std::string name = ".orbislink-converter-" + installationId();
	rig.write("mine/keep", { 1 });
	fs::create_directory_symlink(rig.dir / "mine", rig.dir / "out" / name);
	rig.write("before/" + name + "/game.pkg.partial", { 1 });
	rig.write("before/keep", { 1 });
	std::ofstream(fs::u8path(SettingsStore::defaultDirectory()) / "conversions.json") << R"([{"title":"x","platform":"ps5","ps5Pack":true,"path":")"
		<< rig.at("dumps").toStdString() << R"(","outputFolder":")" << rig.at("before").toStdString() << R"("}])";
	rig.open();
	CHECK(!fs::exists(rig.dir / "before" / name));
	CHECK(fs::exists(rig.dir / "before/keep"));
	CHECK_EQ(rig.make(), std::string("done: "));
	CHECK(fs::exists(rig.dir / "mine/keep"));
	CHECK(rig.output() == Names({ rig.game + ".pkg" }));
}

// The parts of a package are Packwright's work, whatever was chosen.
ORBISLINK_TEST(ps5uploads_converter_joins_no_parts)
{
	ConverterRig rig;
	const std::string whole = rig.read("made.pkg");
	const size_t container = 0x1000;
	const std::vector<uint8_t> bytes(whole.begin(), whole.end());
	rig.write("parts/Game_0.pkg", { bytes.begin(), bytes.begin() + container });
	rig.write("parts/Game_sc.pkg", { bytes.begin() + container, bytes.end() });
	rig.games.reset();
	rig.app.saved.packwrightPath = ConverterRig::program(rig.at("b/convert it"), kPs5upload).toStdString();
	rig.open();
	const auto join = [&rig]() {
		rig.games->joinParts(rig.at("parts/Game_0.pkg"), false);
		rig.ended();
		return rig.card()["message"].toString().toStdString();
	};
	CHECK(has(join(), "joined by Packwright, which is not installed"));
	const QByteArray path = qgetenv("PATH");
	qputenv("PATH", QByteArray::fromStdString((rig.dir / "bin").u8string()) + ":" + path);
	ConverterRig::program(rig.at("bin/packwright"), kPackwright);
	join();
	qputenv("PATH", path);
	CHECK(has(rig.read("asked-packwright"), "merge\n"));
	CHECK(!fs::exists(rig.dir / "asked"));
}

// What ran too long (or said too much) to be known is not "no converter" for good.
ORBISLINK_TEST(a_program_that_was_stopped_is_asked_again)
{
	ConverterRig rig;
	const QString program = ConverterRig::program(rig.at("a/another"), kPackwright);
	rig.write("chatty", {});
	const auto never = []() { return false; };
	CHECK(ConverterTool::ask(program, never) == ConverterTool::Kind::None);
	fs::remove(rig.dir / "chatty");
	CHECK(ConverterTool::ask(program, never) == ConverterTool::Kind::Packwright);
}

ORBISLINK_TEST(a_converter_that_ends_badly_leaves_nothing_and_says_why)
{
	const std::vector<std::pair<const char *, const char *>> ends {
		{ "failed", "error: The converter did not make it, and left nothing behind. What it said: needs firmware 99: not this one" },
		{ "interrupted", "cancelled: " }, { "killed", "error: " }, { "garbage", "error: " }, { "nothing", "error: " },
		{ "wrong", "error: what ps5upload's converter made is not " },
	};
	for(const bool image : { false, true })
	{
		ConverterRig rig;
		rig.open();
		for(const auto &[does, end] : ends)
		{
			// Not even what was there under that name before.
			const Names before { rig.game + (image ? ".ffpkg" : ".pkg") };
			rig.write("out/" + before[0], { 1, 2, 3 });
			rig.does(does);
			CHECK(has(rig.make(image), end));
			CHECK(rig.output() == before);
			CHECK_EQ(rig.read("out/" + before[0]), std::string("\1\2\3"));
		}
	}
}

ORBISLINK_TEST(a_conversion_is_cancelled_at_any_stage)
{
	ConverterRig rig;
	rig.open();
	for(const int stage : { 0, 2, 4 })
	{
		rig.does("hang" + std::to_string(stage));
		rig.start(false);
		// Half of that stage, of five.
		Rig::until([&]() { return rig.card()["percent"].toDouble() == 20 * stage + 10; });
		CHECK_EQ(rig.output().size(), size_t(1));
		rig.games->cancelConversion(rig.card()["id"].toString());
		rig.ended();
		CHECK_EQ(rig.card()["state"].toString().toStdString(), std::string("cancelled"));
		CHECK(rig.output().empty());
		// What it had started ended with it (one nobody waited for is a zombie).
		const std::string child = rig.read("child");
		CHECK(!child.empty());
		Rig::until([&child]() { // the signal is sent: under load it goes a moment later
			std::string status;
			std::getline(std::ifstream("/proc/" + child.substr(0, child.find('\n')) + "/stat"), status);
			return status.empty() || status.find(") Z ") != std::string::npos;
		});
	}
	// An event that comes in pieces is still one.
	rig.does("cut");
	rig.start(false);
	Rig::until([&]() { return rig.card()["percent"].toDouble() == 70; });
	rig.ended();
	CHECK_EQ(rig.card()["state"].toString().toStdString(), std::string("done"));
	// The app closed in the middle; what a crash leaves goes before the next.
	rig.does("hang1");
	rig.start(false);
	Rig::until([&]() { return rig.output().size() == 2; });
	rig.games.reset();
	CHECK_EQ(rig.output().size(), size_t(1));
	rig.write("out/.orbislink-converter-" + installationId() + "/game.pkg.partial", { 1 });
	rig.does("failed");
	rig.open();
	rig.make();
	CHECK_EQ(rig.output().size(), size_t(1));
}

// Whatever changed it, it is not the program that was tried.
ORBISLINK_TEST(a_converter_changed_since_it_was_downloaded_is_not_run_but_downloaded_again)
{
	ConverterRig rig;
	std::string changed = kPs5upload;
	changed.replace(changed.find("its log"), 7, "my  log");
	ConverterRig::program(rig.own, changed);
	rig.open();
	CHECK(has(rig.make(), "error: The converter could not be downloaded: "));
	CHECK(!fs::exists(rig.dir / "asked"));
	CHECK(!QFile::exists(rig.own));
	ConverterRig::program(rig.own, changed);
	Server server({ whole(kPs5upload) });
	rig.serve(server);
	CHECK_EQ(rig.make(), std::string("done: "));
	CHECK(has(rig.card()["note"].toString().toStdString(), "had been changed since it was downloaded"));
	CHECK(rig.read("config/test_games_controller/converter/1.0/ps5upload-engine") == kPs5upload);
	CHECK_EQ(rig.make(), std::string("done: "));
	CHECK(rig.card()["note"].toString().isEmpty());
}

ORBISLINK_TEST(the_converter_chosen_comes_first_then_the_one_downloaded_then_packwright_then_ps5uploads)
{
	ConverterRig rig(false);
	const QByteArray path = qgetenv("PATH");
	qputenv("PATH", QByteArray::fromStdString((rig.dir / "bin").u8string()) + ":" + path);
	Server server({ whole(kPs5upload) });
	rig.serve(server);
	rig.open();
	CHECK(has(rig.converterText(), "The first time, OrbisLink downloads ps5upload's converter ("));
	const std::string plain = "The game must be decrypted already.";
	CHECK(has(rig.converterText(), plain));
	CHECK(!rig.games->converter()["offersOwn"].toBool());

	const auto used = [&rig]() {
		fs::remove(rig.dir / "asked");
		fs::remove(rig.dir / "asked-packwright");
		CHECK_EQ(rig.make(), std::string("done: "));
		return std::string(fs::exists(rig.dir / "asked") ? "ps5upload" : fs::exists(rig.dir / "asked-packwright") ? "packwright" : "");
	};
	// The one of ps5upload's app.
	const QString app = rig.at("config/com.phantomptr.ps5upload/engine/ps5upload-engine");
	ConverterRig::program(app, kPs5upload);
	CHECK_EQ(used(), std::string("ps5upload"));
	CHECK_EQ(rig.converterText(), plain);
	CHECK(!rig.games->converter()["offersOwn"].toBool());

	// Who has Packwright goes on with it, whatever else there is, and nothing is downloaded.
	ConverterRig::program(rig.at("bin/packwright"), kPackwright);
	CHECK_EQ(rig.converterText(), plain);
	CHECK(rig.games->converter()["offersOwn"].toBool());
	CHECK_EQ(used(), std::string("packwright"));
	CHECK_EQ(rig.read("asked-packwright"), "convert\n" + (rig.dir / "dumps" / rig.game).u8string() + "\n--to\npkg\n-o\n"
			+ (rig.dir / "out" / (rig.game + ".pkg")).u8string() + "\n--overwrite\n");
	// One of the app's too old to convert is passed over.
	fs::remove(rig.dir / "bin/packwright");
	ConverterRig::program(app, "#!/bin/sh\necho another version\n");
	CHECK(has(rig.converterText(), "The first time, OrbisLink downloads"));

	// Each chosen by what it says, whatever its name.
	rig.games->setPackwrightPath(ConverterRig::program(rig.at("b/convert it"), kPs5upload));
	CHECK_EQ(used(), std::string("ps5upload"));
	rig.games->setPackwrightPath(ConverterRig::program(rig.at("a/ps5upload-engine"), kPackwright));
	CHECK_EQ(used(), std::string("packwright"));
	CHECK_EQ(server.asked.size(), size_t(0));

	// ps5upload's instead: by the next conversion, and only then.
	rig.converterText();
	CHECK(rig.games->converter()["offersOwn"].toBool());
	rig.games->useOwnConverter();
	CHECK(has(rig.converterText(), "The first time, OrbisLink downloads"));
	CHECK(!rig.games->converter()["offersOwn"].toBool());
	CHECK_EQ(server.asked.size(), size_t(0));
	CHECK_EQ(used(), std::string("ps5upload"));
	CHECK_EQ(server.asked.size(), size_t(1));
	CHECK_EQ(rig.converterText(), plain);
	CHECK_EQ(rig.app.saved.packwrightPath, rig.at("a/ps5upload-engine").toStdString());

	// Chosen after: that one again, and the way back.
	rig.games->setPackwrightPath(rig.at("a/ps5upload-engine"));
	CHECK_EQ(used(), std::string("packwright"));
	rig.converterText();
	CHECK(rig.games->converter()["offersOwn"].toBool());
	rig.games->setPackwrightPath(ConverterRig::program(rig.at("c/anything"), "#!/bin/sh\necho hello\n"));
	CHECK(has(rig.converterText(), "is not a converter OrbisLink knows"));
	CHECK_EQ(used(), std::string("ps5upload"));
	qputenv("PATH", path);
}

ORBISLINK_TEST(one_press_downloads_the_converter_and_converts_with_one_download_for_all)
{
	ConverterRig rig(false);
	Server server({ held(kPs5upload, kPs5upload.size() / 2), rest(kPs5upload) });
	rig.serve(server);
	rig.open();
	rig.start(false);
	rig.start(true);
	rig.start(false);
	const auto card = [&rig](int n) { return rig.games->conversions()[n].toMap(); };
	Rig::until([&]() { return card(0)["stage"] == "converter" && card(0)["percent"].toDouble() > 49; });
	CHECK(card(0)["percent"].toDouble() < 51);
	CHECK_EQ(card(0)["state"].toString().toStdString(), std::string("converting"));
	CHECK_EQ(card(1)["state"].toString().toStdString(), std::string("waiting"));
	CHECK(has(card(0)["about"].toString().toStdString(), "only this once"));
	CHECK(has(card(0)["about"].toString().toStdString(), "phantomptr"));
	// Who started it gives up: the others get what is missing of it, once.
	rig.games->cancelConversion(card(0)["id"].toString());
	rig.ended();
	CHECK_EQ(card(0)["state"].toString().toStdString(), std::string("cancelled"));
	CHECK_EQ(card(1)["state"].toString().toStdString(), std::string("done"));
	CHECK_EQ(card(1)["about"].toString().toStdString(), std::string());
	CHECK_EQ(card(2)["state"].toString().toStdString(), std::string("done"));
	CHECK_EQ(server.asked.size(), size_t(2));
	CHECK(rig.output() == Names({ rig.game + ".ffpkg", rig.game + ".pkg" }));
}

ORBISLINK_TEST(a_converter_half_downloaded_goes_on_from_there)
{
	ConverterRig rig(false);
	const size_t half = kPs5upload.size() / 2;
	Server server({ cut(kPs5upload, half), rest(kPs5upload, true), rest(kPs5upload) });
	rig.serve(server);
	rig.open();
	CHECK(has(rig.make(), "error: The converter could not be downloaded: the connection failed or was cut"));
	// Tried again, and the app closed before more came.
	rig.games->retryConversion(rig.card()["id"].toString());
	Rig::until([&]() { return rig.card()["stage"] == "converter" && server.asked.size() == 2; });
	rig.games.reset();
	CHECK(rig.output().empty());
	CHECK(!QFile::exists(rig.own));
	rig.open();
	CHECK_EQ(rig.make(), std::string("done: "));
	CHECK(has(server.asked[2], "Range: bytes=" + std::to_string(half) + "-"));
}

ORBISLINK_TEST(a_cancelled_download_goes_when_nobody_else_waits_for_it)
{
	ConverterRig rig(false);
	Server server({ held(kPs5upload, 1000), whole(kPs5upload) });
	rig.serve(server);
	rig.open();
	rig.start(false);
	const QString part = rig.own + ".part";
	Rig::until([&]() { return rig.card()["percent"].toDouble() > 0 && QFile::exists(part); });
	rig.games->cancelConversion(rig.card()["id"].toString());
	rig.ended();
	CHECK_EQ(rig.card()["state"].toString().toStdString(), std::string("cancelled"));
	CHECK(!QFile::exists(part));
	CHECK_EQ(rig.make(), std::string("done: "));
}

// An antivirus that takes it each time does not make every game waiting download it again.
ORBISLINK_TEST(a_converter_taken_away_is_downloaded_again_only_when_asked)
{
	ConverterRig rig(false);
	std::atomic<bool> allAsked { false };
	Server server({ once(allAsked, whole(kPs5upload)), whole(kPs5upload) });
	rig.serve(server);
	rig.does("hang1");
	rig.open();
	rig.start(false);
	rig.start(true);
	rig.start(false);
	allAsked = true;
	const auto card = [&rig](int n) { return rig.games->conversions()[n].toMap(); };
	Rig::until([&]() { return card(0)["stage"] == "image" && card(0)["percent"].toDouble() > 0; });
	CHECK(QFile::remove(rig.own));
	rig.does("done");
	rig.games->cancelConversion(card(0)["id"].toString());
	rig.ended();
	for(const int n : { 1, 2 })
		CHECK(has(card(n)["message"].toString().toStdString(), "The converter cannot be used: it was taken away or changed right after it came"));
	CHECK_EQ(server.asked.size(), size_t(1));
	rig.games->retryConversion(card(2)["id"].toString());
	rig.ended();
	CHECK_EQ(card(2)["state"].toString().toStdString(), std::string("done"));
	CHECK_EQ(server.asked.size(), size_t(2));
}

ORBISLINK_TEST(a_download_that_failed_answers_all_who_waited_for_it)
{
	ConverterRig rig(false);
	std::atomic<bool> allAsked { false };
	Server server({ once(allAsked, whole(kPs5upload + "more")), whole(kPs5upload) });
	rig.serve(server);
	rig.open();
	rig.start(false);
	rig.start(true);
	rig.start(false);
	allAsked = true;
	rig.ended();
	for(const QVariant &card : rig.games->conversions())
		CHECK_EQ(card.toMap()["message"].toString().toStdString(),
			std::string("The converter could not be downloaded: what came is not the file OrbisLink knows, so it was not used"));
	CHECK_EQ(server.asked.size(), size_t(1));
	rig.games->retryConversion(rig.card()["id"].toString());
	rig.ended();
	CHECK_EQ(rig.card()["state"].toString().toStdString(), std::string("done"));
	CHECK_EQ(server.asked.size(), size_t(2));
}

// Moved, or its drive is not there: nothing else is put in its place.
ORBISLINK_TEST(a_chosen_converter_that_is_not_there_is_said_so)
{
	for(const bool downloaded : { false, true })
	{
		ConverterRig rig(downloaded);
		Server server({ whole(kPs5upload) });
		rig.serve(server);
		const QString gone = rig.at("gone/Packwright");
		rig.app.saved.packwrightPath = gone.toStdString();
		rig.open();
		const std::string said = "The converter you chose is not there";
		CHECK(has(rig.converterText(), said));
		CHECK(has(rig.converterText(), gone.toStdString()));
		CHECK(!has(rig.converterText(), "The first time"));
		CHECK(rig.games->converter()["offersOwn"].toBool());
		CHECK(has(rig.make(), "error: " + said));
		CHECK_EQ(server.asked.size(), size_t(0));
		// One that is installed does instead, as where parts are joined.
		const QByteArray path = qgetenv("PATH");
		qputenv("PATH", QByteArray::fromStdString((rig.dir / "bin").u8string()) + ":" + path);
		ConverterRig::program(rig.at("bin/packwright"), kPackwright);
		const std::string text = rig.converterText(), made = rig.make();
		qputenv("PATH", path);
		CHECK_EQ(text, std::string("The game must be decrypted already."));
		CHECK_EQ(made, std::string("done: "));
		CHECK(fs::remove(rig.dir / "asked-packwright"));
		// Back again, then ps5upload's instead.
		ConverterRig::program(gone, kPackwright);
		CHECK_EQ(rig.make(), std::string("done: "));
		CHECK(fs::exists(rig.dir / "asked-packwright"));
		QFile::remove(gone);
		rig.games->useOwnConverter();
		CHECK_EQ(rig.make(), std::string("done: "));
		CHECK(fs::exists(rig.dir / "asked"));
		CHECK_EQ(server.asked.size(), size_t(downloaded ? 0 : 1));
	}
}

ORBISLINK_TEST(what_stops_a_conversion_is_said_in_portuguese)
{
	QTranslator portuguese;
	CHECK(portuguese.load(QStringLiteral(PORTUGUESE)));
	QCoreApplication::installTranslator(&portuguese);
	ConverterRig rig(false);
	rig.open();
	QDir().mkpath(rig.own + ".part"); // nothing is written there
	const std::string unwritten = rig.make();
	releases[0].size = std::numeric_limits<int64_t>::max() / 2;
	const std::string full = rig.make();
	QCoreApplication::removeTranslator(&portuguese);
	CHECK(has(unwritten, "error: Não foi possível descarregar o conversor: não foi possível escrevê-lo neste PC; o disco está cheio? ("));
	CHECK(has(full, "error: Não há espaço livre suficiente na pasta de saída ("));
}

ORBISLINK_TEST(a_newer_converter_is_downloaded_by_the_next_conversion_and_the_old_one_does_without_it)
{
	ConverterRig rig;
	const std::string newer = kPs5upload + "# 2.0\n";
	std::string other = newer;
	other.back() = ' ';
	std::atomic<bool> allAsked { false };
	Server server({ once(allAsked, whole(other)), whole(newer) });
	releases.insert(releases.begin(), { "2.0", server.address, sha256Hex(newer), static_cast<int64_t>(newer.size()) });
	rig.open();
	CHECK_EQ(rig.converterText(), std::string("The game must be decrypted already."));
	rig.start(true); // both asked before the answer: once is enough
	rig.start(false);
	allAsked = true;
	rig.ended();
	for(const QVariant &card : rig.games->conversions())
		CHECK_EQ(card.toMap()["state"].toString().toStdString(), std::string("done"));
	CHECK_EQ(server.asked.size(), size_t(1));
	CHECK(QFile::exists(rig.own));
	CHECK_EQ(rig.make(), std::string("done: "));
	CHECK_EQ(server.asked.size(), size_t(2));
	CHECK(!QFile::exists(rig.own));
	CHECK(QFile::exists(ConverterTool::ownFolder() + "/2.0/ps5upload-engine"));
}

ORBISLINK_TEST(no_converter_is_downloaded_for_what_cannot_be_made)
{
	ConverterRig rig(false);
	Server server({ whole(kPs5upload + "more") });
	rig.serve(server);
	rig.open();
	const std::string game = rig.game;
	rig.game = "not a game";
	rig.write("dumps/" + rig.game + "/eboot.bin", { 1 });
	CHECK(has(rig.make(), "error: This is not a whole PS5 game"));
	rig.game = "no image.exfat";
	rig.write("dumps/" + rig.game, { 1 });
	CHECK(has(rig.make(), "error: This is not a whole PS5 game"));
	rig.game = game;
	releases[0].size = std::numeric_limits<int64_t>::max() / 2;
	CHECK(has(rig.make(), "error: There is not enough free space in the output folder ("));
	CHECK(rig.output().empty());
	CHECK_EQ(server.asked.size(), size_t(0));

	// Another file than the one known: never run.
	releases[0].size = static_cast<int64_t>(kPs5upload.size());
	CHECK(has(rig.make(), "what came is not the file OrbisLink knows"));
	CHECK(!fs::exists(rig.dir / "asked"));

	// A system it is not made for.
	releases.clear();
	CHECK(has(rig.converterText(), "No converter can be downloaded for this system: choose one"));
	CHECK(has(rig.make(), "error: No converter is on this PC, and none can be downloaded"));
}

// With ORBISLINK_REAL_CONVERTER (the program of converterReleases() for this system) and ORBISLINK_REAL_GAME (a made-up
// game folder): what to run, without a network, before another version is written there.
ORBISLINK_TEST(the_real_converter)
{
	const QByteArray program = qgetenv("ORBISLINK_REAL_CONVERTER");
	if(program.isEmpty())
		return;
	ConverterRig rig(false);
	releases = { converterReleases().front() };
	const QString own = QString::fromStdString(converterPath(ConverterTool::ownFolder().toStdString(), releases[0]));
	QDir().mkpath(QFileInfo(own).path());
	CHECK(QFile::copy(QString::fromLocal8Bit(program), own));
	rig.open();
	rig.game = "-Jogo à é 1.0 [PPSA00001]";
	fs::copy(fs::u8path(qgetenv("ORBISLINK_REAL_GAME").toStdString()), rig.dir / "dumps" / rig.game, fs::copy_options::recursive);
	for(const bool image : { false, true })
	{
		QElapsedTimer took;
		took.start();
		CHECK_EQ(rig.make(image), std::string("done: "));
		const std::string name = rig.game + (image ? ".ffpkg" : ".pkg");
		std::cout << name << ": " << fs::file_size(rig.dir / "out" / name) << " bytes in " << took.elapsed() << " ms, \""
				  << rig.card()["title"].toString().toStdString() << "\"\n";
		for(const int percent : { 0, 45, 65 }) // over the one there, stopped on the way (a small game may end before)
		{
			rig.start(image);
			Rig::until([&]() {
				return !rig.games->converting() || (rig.output().size() == (image ? 3u : 2u) && rig.card()["percent"].toDouble() >= percent);
			});
			rig.games->cancelConversion(rig.card()["id"].toString());
			rig.ended();
			std::cout << "  again, stopped at " << rig.card()["percent"].toDouble() << "%: " << rig.card()["state"].toString().toStdString() << "\n";
			CHECK_EQ(rig.output().size(), size_t(image ? 2 : 1));
		}
	}
	CHECK(rig.output() == Names({ rig.game + ".ffpkg", rig.game + ".pkg" }));
	// Not a game: its own words.
	rig.game = "empty";
	fs::create_directories(rig.dir / "dumps/empty");
	std::cout << rig.make() << "\n";
}
#endif

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QGuiApplication app(argc, argv);
	return orbislink_test::runAll();
}
