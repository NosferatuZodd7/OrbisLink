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
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/archive_tool.h"
#include "orbislink/qt/games_controller.h"
#include "disc_image.h"
#include "fake_ftp_server.h"
#include "fake_http_server.h"
#include "fpkg_reader.h"
#include "test_support.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QGuiApplication>
#include <QThread>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>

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
		qputenv("XDG_CACHE_HOME", QByteArray::fromStdString((dir / "cache").u8string()));
		qputenv("ORBISLINK_PS2_PATCHES_URL", "http://127.0.0.1:1/%1"); // nobody there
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
		// The cards come after the work.
		until([this]() {
			const QVariantList jobs = games->conversions();
			return !games->converting() && std::none_of(jobs.begin(), jobs.end(), [](const QVariant &job) {
				const QString state = job.toMap()["state"].toString();
				return state == "waiting" || state == "converting";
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

// The patches PCSX2's collection has for a disc: looked for once, offered and
// put into the package when chosen. Without them, the package is not taken for
// what was asked for.
ORBISLINK_TEST(the_patches_of_a_disc_are_fetched_offered_and_used)
{
	Rig rig;
	// SYSTEM.CNF and the program, whose words give 0x12345678 (the cache of
	// Windows is the user's: this name is no game's).
	const auto with = [](std::vector<uint8_t> iso, const std::string &name, const std::string &content) {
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
	};
	std::vector<uint8_t> disc = with(orbislink_test::disc(ps2Cnf("SLUS_300.02"), 2048, 0), "SLUS_300.02;1",
		"\177ELF\x07\x13\x78\x54");
	rig.write("games/Plain.iso", disc);
	rig.write("classics/ps2-configs/widescreen.dat", with(orbislink_test::disc({}, 2048, 0), "12345678.LUA;1",
		"apiRequest(1.0)\nlocal eeObj = getEEObject()\nlocal emuObj = getEmuObject()\nlocal widescreen = function()\n"
		"eeObj.WriteMem32(0x00200000,0x1)\nend\nemuObj.AddVsyncHook(widescreen)\n"));
	const std::string word = "patch=1,EE,00100000,word,";
	int asked = 0;
	std::string page = "<html>Sign in to this network</html>";
	test::FakeHttpServer server;
	server.setHandler([&](const std::string &, const std::string &path, const std::string &) {
		++asked;
		test::FakeHttpServer::Answer answer;
		if(path == "/SLUS-30002_1234567B.pnach")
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
	CHECK(note.isEmpty());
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
	rig.ps1("Old.bin");
	rig.open();
	rig.choose("Old", "icon", "/nowhere/picture.png");
	rig.games->convert({ rig.game("Old")["path"].toString() }, true, { "Old" }, false);
	rig.idle();
	const auto card = [&]() { return rig.games->conversions().last().toMap(); };
	CHECK(card()["note"].toString().contains("picture.png"));
	rig.app.saved.keepConvertedPackages = false;
	rig.app.moved[card()["pkgPath"].toString()] = QVariantMap { { "stage", "installed" }, { "taskId", "1" } };
	emit rig.app.transfersChanged();
	Rig::until([&]() { return rig.output().empty(); });
	Rig::until([&]() { return card()["note"].toString().contains("deleted"); });
	CHECK(card()["note"].toString().contains("picture.png"));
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

#ifndef _WIN32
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

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QGuiApplication app(argc, argv);
	return orbislink_test::runAll();
}
