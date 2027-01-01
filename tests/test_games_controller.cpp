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
#include "fake_http_server.h"
#include "fpkg_reader.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QThread>

#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>

using namespace orbislink;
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
		for(waited.start(); !done() && waited.elapsed() < (qEnvironmentVariableIsSet("ORBISLINK_REAL_CONVERTER") ? 240000 : 20000); QThread::msleep(5))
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

#if 1
const std::string kPs5upload = R"sh(#!/bin/sh
if [ "$2" = --help ]; then echo "usage: ps5upload-engine convert <source> --to <format>"; exit 0; fi
for a in "$@"; do echo "$a"; done > "$HERE/asked"
while [ "$1" != -- ]; do case "$1" in --to) to=$2;; --out) out=$2;; --name) name=$2;; esac; shift; done
mkdir -p "$out"
[ -d "$2" ] || exit 2
echo "[engine:info] its log" >&2
echo '{"event":"start","job_id":"1","source":"x","to":"y"}'
does=$(cat "$HERE/does")
echo half > "$out/.$name.$to.partial.ps5upload-claim"; echo half > "$out/$name.$to.partial"
case "$does" in
	hang*) echo "{\"event\":\"progress\",\"stage\":\"write\",\"stage_index\":${does#hang},\"stage_count\":5,\"done\":50,\"total\":100}"; sleep 60;;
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
if [ "$2" = --help ]; then echo "Packwright 1.0 command line"; exit 0; fi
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
		orbislink_test::PkgOptions options;
		options.contentId = "UP9999-PPSA77777_00-ORBISLINKPS5TEST";
		options.includeSfo = false;
		options.paramJson = R"({"titleId":"PPSA77777","contentId":"UP9999-PPSA77777_00-ORBISLINKPS5TEST",)"
							R"("localizedParameters":{"defaultLanguage":"en-US","en-US":{"titleName":"Made up"}}})";
		write("made.pkg", orbislink_test::buildPs5Pkg(options, false));
		std::vector<uint8_t> image(65536 + 2048);
		orbislink_test::putLE32(image, 65536 + 1372, 0x19540119);
		write("made.ffpkg", image);
		releases = { { "1.0", "http://127.0.0.1:1/", sha256Hex(kPs5upload), static_cast<int64_t>(kPs5upload.size()) } };
		if(downloaded)
			program(own, kPs5upload);
		write("dumps/" + game + "/sce_sys/param.json", { '{', '}' });
		does("done");
	}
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
		until([this]() { return !games->converting() && card()["state"] != "converting" && card()["state"] != "waiting"; });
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
	Rig::until([&rig]() { return !rig.games->converting(); });
	CHECK_EQ(rig.games->conversions()[0].toMap()["state"].toString().toStdString(), std::string("done"));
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
	// What is not ours in the output folder stays, half-made names too; an older one of the same name is replaced.
	rig.write("out/Other.pkg.partial", { 1 });
	rig.write("out/" + rig.game + ".pkg", { 1, 2, 3 });
	CHECK_EQ(rig.make(), std::string("done: "));
	CHECK_EQ(rig.card()["title"].toString().toStdString(), std::string("Made up"));
	CHECK_EQ(rig.make(true), std::string("done: "));
	CHECK(rig.output() == Names({ rig.game + ".ffpkg", rig.game + ".pkg", "Other.pkg.partial" }));
	CHECK(rig.read("out/" + rig.game + ".pkg") == rig.read("made.pkg"));
	const std::string work = (rig.dir / "out" / (".orbislink-converter-" + installationId())).u8string();
	CHECK_EQ(rig.read("asked"), "convert\n--to\nffpkg\n--out\n" + work + "\n--name\ngame\n--json\n--\n"
			+ (rig.dir / "dumps" / rig.game).u8string() + "\n");
	CHECK(fs::exists(rig.dir / "dumps" / rig.game / "sce_sys/param.json"));

	// ShadowMountPlus mounts no image of a longer name.
	rig.game = "-" + std::string(61, 'x') + "\u00e9 [PPSA00001]";
	rig.write("dumps/" + rig.game + "/sce_sys/param.json", { '{', '}' });
	CHECK_EQ(rig.make(true), std::string("done: "));
	CHECK(fs::exists(rig.dir / "out" / ("-" + std::string(61, 'x') + ".ffpkg")));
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
ORBISLINK_TEST(a_converter_changed_since_it_was_downloaded_is_not_run)
{
	ConverterRig rig;
	std::string changed = kPs5upload;
	changed.replace(changed.find("its log"), 7, "my  log");
	ConverterRig::program(rig.own, changed);
	rig.open();
	CHECK(has(rig.make(), "error: The converter was changed since it was downloaded"));
	CHECK(!fs::exists(rig.dir / "asked"));
	CHECK(!QFile::exists(rig.own));
	CHECK(has(rig.make(), "error: No converter is on this PC"));
}

ORBISLINK_TEST(the_converter_chosen_comes_first_then_the_one_downloaded_then_ps5uploads_then_packwright)
{
	ConverterRig rig(false);
	const QByteArray path = qgetenv("PATH");
	qputenv("PATH", QByteArray::fromStdString((rig.dir / "bin").u8string()) + ":" + path);
	rig.open();
	CHECK(has(rig.converterText(), "not on this PC yet"));
	CHECK(!rig.games->converter()["found"].toBool());
	CHECK_EQ(rig.games->converter()["button"].toString().toStdString(), std::string("Download the converter"));
	CHECK(has(rig.converterText(), "must be decrypted already"));

	ConverterRig::program(rig.at("bin/packwright"), kPackwright);
	CHECK(has(rig.converterText(), "Made by Packwright: "));
	CHECK(!rig.games->converter()["button"].toString().isEmpty());
	CHECK_EQ(rig.make(), std::string("done: "));
	CHECK_EQ(rig.read("asked-packwright"), "convert\n" + (rig.dir / "dumps" / rig.game).u8string() + "\n--to\npkg\n-o\n"
			+ (rig.dir / "out" / (rig.game + ".pkg")).u8string() + "\n--overwrite\n");

	// The app's; one too old to convert is passed over.
	const QString app = rig.at("config/com.phantomptr.ps5upload/engine/ps5upload-engine");
	ConverterRig::program(app, "#!/bin/sh\necho another version\n");
	CHECK(has(rig.converterText(), "Made by Packwright: "));
	ConverterRig::program(app, kPs5upload);
	CHECK(has(rig.converterText(), "the ps5upload on this PC: "));
	CHECK(rig.games->converter()["button"].toString().isEmpty());

	ConverterRig::program(rig.own, kPs5upload);
	CHECK(has(rig.converterText(), "converter 1.0, downloaded here"));
	CHECK(rig.games->converter()["button"].toString().isEmpty());

	// Each by what it says, whatever its name.
	rig.games->setPackwrightPath(ConverterRig::program(rig.at("a/ps5upload-engine"), kPackwright));
	CHECK(has(rig.converterText(), "Made by Packwright: "));
	rig.games->setPackwrightPath(ConverterRig::program(rig.at("b/convert it"), kPs5upload));
	CHECK(has(rig.converterText(), "Made by ps5upload's converter: "));
	rig.games->setPackwrightPath(ConverterRig::program(rig.at("c/anything"), "#!/bin/sh\necho hello\n"));
	const std::string text = rig.converterText();
	CHECK(has(text, "is not a converter OrbisLink knows"));
	CHECK(has(text, "converter 1.0, downloaded here"));
	qputenv("PATH", path);
}

ORBISLINK_TEST(the_converter_is_downloaded_when_asked_and_used_at_once)
{
	ConverterRig rig(false);
	orbislink::test::FakeHttpServer server;
	std::string body = "something else";
	server.setHandler([&body](const std::string &, const std::string &, const std::string &) {
		orbislink::test::FakeHttpServer::Answer answer;
		answer.body = body;
		return answer;
	});
	CHECK(server.start());
	releases[0].url = "http://127.0.0.1:" + std::to_string(server.port()) + "/engine";
	// Packwright was chosen before: what is downloaded after is used all the same, and the choice kept.
	rig.app.saved.packwrightPath = ConverterRig::program(rig.at("a/packwright"), kPackwright).toStdString();
	rig.open();
	rig.converterText();
	CHECK_EQ(server.requests(), 0);
	const auto download = [&rig]() {
		rig.games->downloadConverter();
		CHECK(rig.games->converter()["downloading"].toBool());
		Rig::until([&rig]() { return !rig.games->converter()["downloading"].toBool(); });
	};
	download();
	CHECK(has(rig.converterText(), "could not be downloaded: what came is not the file OrbisLink knows"));
	CHECK(!rig.app.saved.ownConverterFirst);
	body = kPs5upload;
	download();
	Rig::until([&rig]() { return rig.games->converter()["text"].toString().contains("converter 1.0, downloaded here"); });
	CHECK_EQ(rig.make(), std::string("done: "));
	CHECK(fs::exists(rig.dir / "asked"));
	CHECK_EQ(rig.app.saved.packwrightPath, rig.at("a/packwright").toStdString());

	// A newer one in the next OrbisLink: offered, and the one there goes on until it is asked for.
	const std::string newer = kPs5upload + "# 2.0\n";
	releases.insert(releases.begin(), { "2.0", releases[0].url, sha256Hex(newer), static_cast<int64_t>(newer.size()) });
	const int asked = server.requests();
	CHECK(has(rig.converterText(), "converter 1.0, downloaded here"));
	CHECK_EQ(rig.games->converter()["button"].toString().toStdString(), std::string("Download version 2.0"));
	CHECK_EQ(rig.make(), std::string("done: "));
	CHECK_EQ(server.requests(), asked);
	body = newer;
	download();
	CHECK(has(rig.converterText(), "converter 2.0, downloaded here"));
	CHECK(!QFile::exists(rig.own));

	// Chosen after: that one.
	rig.games->setPackwrightPath(rig.at("a/packwright"));
	CHECK(has(rig.converterText(), "Made by Packwright: "));
}

#endif
#if 1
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
	fs::copy(fs::u8path(qgetenv("ORBISLINK_REAL_GAME").toStdString()), rig.dir / "dumps" / fs::u8path(rig.game), fs::copy_options::recursive);
	// As QFile (the app's own way to a file) and the names in UTF-16 see it.
	std::cout << "the folder is there: " << QFileInfo(rig.at("dumps/" + rig.game)).isDir() << "\n";
	for(const bool image : { false, true })
	{
		QElapsedTimer took;
		took.start();
		rig.start(image);
		qint64 told = -2000;
		Rig::until([&]() {
			if(took.elapsed() - told >= 2000)
			{
				told = took.elapsed();
				std::cout << "  " << told << " ms: " << rig.card()["state"].toString().toStdString() << " " << rig.card()["percent"].toDouble() << "%" << std::endl;
			}
			return !rig.games->converting();
		});
		rig.ended();
		std::cout << "  ended: " << rig.card()["state"].toString().toStdString() << ": " << rig.card()["message"].toString().toStdString() << std::endl;
		CHECK_EQ(rig.card()["state"].toString().toStdString(), std::string("done"));
		const std::string name = rig.game + (image ? ".ffpkg" : ".pkg");
		std::cout << name << ": " << fs::file_size(rig.dir / "out" / fs::u8path(name)) << " bytes in " << took.elapsed() << " ms, \""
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
	// A game whose files have paths longer than Windows' old limit.
	const std::string deep = "Deep/" + std::string(90, 'a') + "/" + std::string(90, 'b') + "/" + std::string(90, 'c');
	const std::string shortName = rig.game;
	rig.game = deep;
	try
	{
		fs::create_directories((rig.dir / "dumps" / deep).parent_path());
		fs::copy(rig.dir / "dumps" / fs::u8path(shortName), rig.dir / "dumps" / deep, fs::copy_options::recursive);
		std::cout << "long path: " << rig.make(false) << "\n";
		std::cout << "long path, image: " << rig.make(true) << "\n";
		for(const std::string &name : rig.output())
			std::cout << "  there: " << name << "\n";
	}
	catch(const std::exception &error)
	{
		std::cout << "long path: not tried: " << error.what() << "\n";
	}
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
