// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The PS1/PS2 converter as the window drives it (GamesController), with the app
// written down in tests/games_controller: which packages made before are
// offered, what each disc becomes, and what is left in the output folder.
// Every disc and emulator here is made up.
#include "orbislink/common/installation.h"
#include "orbislink/common/util.h"
#include "orbislink/fpkg/param_sfo.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/converter_tool.h"
#include "orbislink/qt/games_controller.h"
#include "orbislink/update/sha256.h"
#include "disc_image.h"
#include "fpkg_reader.h"
#include "stepped_server.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QThread>
#include <QTranslator>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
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
	void idle() const
	{
		until([this]() { return !games->converting(); });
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
};

using Names = std::vector<std::string>;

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
	rig.choose("Plain", "quality", "");
	CHECK_EQ(rig.offered("Plain"), std::string());
	rig.convert("Plain");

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
	// The card says how it ended a moment after converting() does.
	Rig::until([&rig]() { return rig.games->conversions()[0].toMap()["state"] == "done"; });
	CHECK(rig.output() == Names({ "Plain_SLUS30002.pkg" }));
	CHECK_EQ(fs::file_size(rig.dir / "out/Plain_SLUS30002.pkg"), uintmax_t(3));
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
