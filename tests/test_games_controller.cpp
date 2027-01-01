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
#include "orbislink/qt/games_controller.h"
#include "disc_image.h"
#include "fpkg_reader.h"
#include "test_support.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QThread>

#include <algorithm>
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
		for(const char *settings : { "XDG_CONFIG_HOME", "APPDATA" })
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
		<< R"({"title":"One","install":true,"path":")" << gone << R"(1.7z","archiveFirst":")" << gone << R"(1.7z","packages":{")"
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

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QGuiApplication app(argc, argv);
	return orbislink_test::runAll();
}
