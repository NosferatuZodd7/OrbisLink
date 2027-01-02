// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The phone page as the app runs it (WebRemoteController), with the window's
// controllers written down in tests/phone_page: what a phone asks for goes to the
// console it named and with what is allowed, also when that changes meanwhile.

#include "orbislink/common/util.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/games_controller.h"
#include "orbislink/qt/library_controller.h"
#include "orbislink/qt/web_remote_controller.h"
#include "disc_image.h"
#include "qr_decode.h"
#include "raw_http.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QThread>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <thread>

using namespace orbislink;
using namespace orbislink::test;
namespace fs = std::filesystem;

namespace {

std::vector<uint8_t> package(const std::string &titleId, const std::string &category)
{
	orbislink_test::PkgOptions options;
	options.contentId = "UP0000-" + titleId + "_00-GAME000000000001";
	options.contentType = 0x1A;
	options.contentFlags = category == "gp" ? 0x40000000 : 0;
	options.sfoEntries = { { "APP_VER", "01.00" }, { "CATEGORY", category }, { "CONTENT_ID", options.contentId },
		{ "TITLE", "Example Game" }, { "TITLE_ID", titleId }, { "VERSION", "01.00" } };
	return orbislink_test::buildPkg(options);
}

struct Rig
{
	fs::path dir = fs::temp_directory_path() / ("orbislink-phone-page-" + randomToken(4));
	AppController app;
	GamesController games;
	LibraryController library;
	std::unique_ptr<WebRemoteController> page;
	uint16_t port = 0;
	std::string cookie, csrf;

	Rig()
	{
		fs::create_directories(dir / "games");
		write("games/game.pkg", package("CUSA00001", "gd"));
		write("games/other.pkg", package("CUSA00002", "gd"));
		app.saved.httpBindAddress = "127.0.0.1";
		app.saved.webRemoteEnabled = true;
		app.saved.webRemotePort = 18800;
		app.saved.webIncomingDirectory = (dir / "in").u8string();
		app.saved.webSharedFolders = { (dir / "games").generic_u8string() };
		app.saved.consoleAddress = "192.0.2.10";
		page = std::make_unique<WebRemoteController>(&app, &games, &library);
		port = static_cast<uint16_t>(QUrl(page->url()).port(0));
		const RawResponse in = ask("POST", "/api/login", "{\"code\":\"" + page->pairingCode().toStdString() + "\"}");
		cookie = in.header("Set-Cookie");
		cookie = cookie.substr(0, cookie.find(';'));
		csrf = in.json()["csrf"].toString();
		QElapsedTimer waited;
		for(waited.start(); idOf("game.pkg").empty() && waited.elapsed() < 10000; turn(50))
			ask("GET", "/api/state");
	}
	~Rig()
	{
		page.reset();
		std::error_code ec;
		fs::remove_all(dir, ec);
	}
	void write(const std::string &name, const std::vector<uint8_t> &bytes) const
	{
		std::ofstream(dir / name, std::ios::binary).write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	}
	// The window goes on for that long.
	static void turn(int ms)
	{
		QElapsedTimer time;
		for(time.start(); time.elapsed() < ms; QThread::msleep(1))
			QCoreApplication::processEvents();
	}
	// The window does nothing until the answer has come, unless `live`.
	RawResponse ask(const std::string &method, const std::string &path, const std::string &body = std::string(), bool live = true) const
	{
		const std::string text = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port)
			+ "\r\nX-OrbisLink-Request: 1\r\n" + (cookie.empty() ? "" : "Cookie: " + cookie + "\r\nX-OrbisLink-CSRF: " + csrf + "\r\n")
			+ (method == "POST" ? std::string("Content-Type: ") + (startsWith(path, "/api/upload") ? "application/octet-stream" : "application/json")
					  + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n" : "")
			+ "Connection: close\r\n\r\n" + body;
		auto answer = std::async(std::launch::async, [this, text]() { return rawRequest(port, text); });
		while(live && answer.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready)
			QCoreApplication::processEvents();
		return answer.get();
	}
	std::string idOf(const std::string &name) const
	{
		const Json list = ask("GET", "/api/library").json();
		for(const Json &one : list["items"].items())
			if(one["name"].toString() == name)
				return one["id"].toString();
		return std::string();
	}
	std::string console() const { return ask("GET", "/api/state").json()["app"]["console"]["id"].toString(); }
	std::string upload(const std::string &name, const std::vector<uint8_t> &bytes) const
	{
		return ask("POST", "/api/upload?path=" + name, std::string(bytes.begin(), bytes.end())).json()["id"].toString();
	}
	void connectTo(const std::string &address)
	{
		app.updateSettings([&](Settings &settings) { settings.consoleAddress = address; });
	}
};

std::string install(const std::string &console, const std::string &id) { return R"({"console":")" + console + R"(","items":[")" + id + R"("]})"; }
std::string send(const std::string &console, const std::string &id, const std::string &target)
{
	return R"({"console":")" + console + R"(","ids":[")" + id + R"("],"target":")" + target + R"("})";
}

const std::string kOther = "the PC is connected to another console";

} // namespace

ORBISLINK_TEST(what_is_asked_goes_to_the_console_that_was_named)
{
	Rig rig;
	const std::string first = rig.console(), game = rig.idOf("game.pkg"), other = rig.idOf("other.pkg");
	const std::string sent = rig.upload("mine.pkg", package("CUSA00003", "gd"));
	CHECK(first.size() == 8 && !game.empty() && !other.empty() && !sent.empty());
	// Accepted, and the console changed on the PC before the window got to it.
	CHECK_EQ(rig.ask("POST", "/api/library/install", install(first, game), false).status, 202);
	CHECK_EQ(rig.ask("POST", "/api/send", send(first, sent, "install"), false).status, 202);
	CHECK_EQ(rig.ask("POST", "/api/send", send(first, sent, "ftp"), false).status, 202);
	CHECK_EQ(rig.ask("POST", "/api/queue", R"({"action":"retry","console":")" + first + R"(","ids":["t1"]})", false).status, 202);
	rig.connectTo("192.0.2.20");
	// And asked for the old one right after, before anything else has run.
	const std::string late[][2] = { { "/api/library/install", install(first, other) }, { "/api/send", send(first, sent, "install") },
		{ "/api/send", send(first, sent, "ftp") }, { "/api/queue", R"({"action":"retry","console":")" + first + R"(","ids":["t1"]})" } };
	for(const auto &one : late)
	{
		const RawResponse answer = rig.ask("POST", one[0], one[1], false);
		CHECK_EQ(answer.status, one[0] == "/api/library/install" ? 404 : 409);
		CHECK_EQ(answer.json()["error"].toString(), kOther);
	}
	Rig::turn(50);
	CHECK(rig.app.did.isEmpty());
	// On the one in use everything goes, once the phone has heard of it.
	Rig::turn(600);
	const std::string second = rig.console();
	CHECK(second != first);
	CHECK_EQ(rig.ask("POST", "/api/library/install", install(second, game)).status, 202);
	CHECK_EQ(rig.ask("POST", "/api/send", send(second, sent, "install")).status, 202);
	Rig::turn(50);
	CHECK(rig.app.did == QStringList({ "install game.pkg", "install mine.pkg" }));
}

// The PC is not to sleep, nor the window to close without a word, in the middle of it.
ORBISLINK_TEST(a_file_on_its_way_from_a_phone_is_known)
{
	Rig rig;
	CHECK(!rig.page->receiving());
	const socket_t phone = connectTo(rig.port);
	sendRaw(phone, "POST /api/upload?path=half.bin HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(rig.port)
			+ "\r\nX-OrbisLink-Request: 1\r\nCookie: " + rig.cookie + "\r\nX-OrbisLink-CSRF: " + rig.csrf
			+ "\r\nContent-Type: application/octet-stream\r\nContent-Length: 100000\r\n\r\nabc");
	for(int i = 0; i < 100 && !rig.page->receiving(); ++i)
		Rig::turn(20);
	CHECK(rig.page->receiving());
	closeSocketHandle(phone);
	for(int i = 0; i < 100 && rig.page->receiving(); ++i)
		Rig::turn(20);
	CHECK(!rig.page->receiving());
}

ORBISLINK_TEST(a_copy_that_the_queue_installs_keeps_the_rules)
{
	Rig rig;
	const std::string console = rig.console(), sent = rig.upload("mine.pkg", package("CUSA00001", "gd"));
	const std::string note = rig.upload("note.txt", { 'a' });
	rig.app.updateSettings([](Settings &settings) { settings.installAfterUpload = true; });
	CHECK_EQ(rig.ask("POST", "/api/library/install", install(console, rig.idOf("game.pkg"))).status, 202);
	const RawResponse again = rig.ask("POST", "/api/send", send(console, sent, "ftp"));
	CHECK_EQ(again.status, 409);
	CHECK_EQ(again.json()["error"].toString(), std::string("already in the queue"));
	// What installs nothing goes, and so does that when it is only copied.
	CHECK_EQ(rig.ask("POST", "/api/send", send(console, note, "ftp")).status, 202);
	rig.app.updateSettings([](Settings &settings) { settings.installAfterUpload = false; });
	CHECK_EQ(rig.ask("POST", "/api/send", send(console, sent, "ftp")).status, 202);
	Rig::turn(50);
	CHECK(rig.app.did == QStringList({ "install game.pkg", "copy note.txt", "copy mine.pkg" }));
}

// It may wait for an answer about its name for longer than what was asked for is remembered.
ORBISLINK_TEST(a_copy_that_waits_for_an_answer_is_asked_for_already)
{
	Rig rig;
	const std::string console = rig.console(), game = rig.idOf("game.pkg");
	rig.app.asksAbout = { QString::fromStdString((rig.dir / "games" / "game.pkg").u8string()), QStringLiteral("gone.pkg") };
	rig.app.updateSettings([](Settings &settings) { settings.installAfterUpload = true; });
	Rig::turn(600);
	const RawResponse again = rig.ask("POST", "/api/library/install", install(console, game));
	CHECK_EQ(again.status, 409);
	CHECK_EQ(again.json()["error"].toString(), std::string("already in the queue"));
	// Left out by the person, or one that installs nothing: it may go.
	rig.app.updateSettings([](Settings &settings) { settings.installAfterUpload = false; });
	Rig::turn(600);
	CHECK_EQ(rig.ask("POST", "/api/library/install", install(console, game)).status, 202);
	Rig::turn(50);
	CHECK(rig.app.did == QStringList({ "install game.pkg" }));
}

ORBISLINK_TEST(a_copy_that_installs_goes_as_it_is_or_not_at_all)
{
	Rig rig;
	const std::string console = rig.console();
	rig.app.updateSettings([](Settings &settings) { settings.installAfterUpload = true; });
	CHECK_EQ(rig.ask("POST", "/api/library/install", install(console, rig.idOf("game.pkg"))).status, 202);
	rig.upload("folder/one.pkg&batch=b1", package("CUSA00001", "gd"));
	const std::string both = rig.upload("folder/two.pkg&batch=b1", package("CUSA00003", "gd"));
	CHECK_EQ(rig.ask("POST", "/api/send", send(console, both, "ftp")).status, 409);
	Rig::turn(50);
	CHECK(rig.app.did == QStringList({ "install game.pkg" }));
}

ORBISLINK_TEST(what_installs_nothing_is_tried_again_with_the_console_off)
{
	Rig rig;
	const std::string console = rig.console();
	rig.app.away = true;
	Rig::turn(600);
	CHECK_EQ(rig.ask("POST", "/api/queue", R"({"action":"retry","console":")" + console + R"(","ids":["c1"]})").status, 202);
	Rig::turn(50);
	CHECK(rig.app.did == QStringList({ "retry c1" }));
}

ORBISLINK_TEST(jobs_of_another_console_say_nothing_of_this_one)
{
	Rig rig;
	const std::string console = rig.console();
	const auto job = [](const char *id, const char *state) {
		return QVariantMap { { "taskId", id }, { "state", state }, { "install", true }, { "kind", "game" }, { "titleId", "CUSA00001" } };
	};
	rig.app.tasks.list = { job("w1", "pending"), job("f1", "error") };
	rig.app.ofAnotherConsole = { "w1", "f1" };
	Rig::turn(1200);
	const Json failed = rig.ask("GET", "/api/state").json()["app"]["history"].items().at(0);
	CHECK_EQ(failed["id"].toString(), std::string("f1"));
	CHECK(!failed["again"].toBool(true));
	const RawResponse again = rig.ask("POST", "/api/queue", R"({"action":"retry","console":")" + console + R"(","ids":["f1"]})");
	CHECK(again.status == 409 && again.json()["error"].toString() == kOther);
	// The same game is not in this one's queue.
	CHECK_EQ(rig.ask("POST", "/api/library/install", install(console, rig.idOf("game.pkg"))).status, 202);
	Rig::turn(50);
	CHECK(rig.app.did == QStringList({ "install game.pkg" }));
}

// The window's library and the phones go by one record: what one asks for, the other does not send again.
ORBISLINK_TEST(the_window_and_the_phones_share_the_record)
{
	Rig rig;
	const std::string console = rig.console(), game = rig.idOf("game.pkg"), other = rig.idOf("other.pkg");
	const auto packageOf = [](const char *titleId) {
		library::InstallPackage one;
		one.kind = "game";
		one.titleId = titleId;
		one.version = "01.00";
		one.platform = "ps4";
		return one;
	};
	CHECK_EQ(rig.page->refusalOf(packageOf("CUSA00001")), std::string());
	CHECK_EQ(rig.page->take({ packageOf("CUSA00001") }).goes.size(), size_t(1));
	const RawResponse again = rig.ask("POST", "/api/library/install", install(console, game));
	CHECK(again.status == 409 && again.json()["error"].toString() == "already in the queue");
	CHECK_EQ(rig.ask("POST", "/api/library/install", install(console, other)).status, 202);
	CHECK_EQ(rig.page->refusalOf(packageOf("CUSA00002")), std::string("queued"));
	CHECK(rig.page->take({ packageOf("CUSA00002") }).goes.empty());
	// Of the console now in use at once, before anything else has run.
	rig.connectTo("192.0.2.20");
	CHECK_EQ(rig.page->refusalOf(packageOf("CUSA00001")), std::string());
}

ORBISLINK_TEST(the_window_keeps_the_record_with_the_page_off)
{
	Rig rig;
	rig.page->setEnabled(false);
	CHECK(!rig.page->running());
	library::InstallPackage game;
	game.kind = "game";
	game.titleId = "CUSA00001";
	int told = 0;
	QObject::connect(rig.page.get(), &WebRemoteController::recordChanged, [&told]() { ++told; });
	rig.page->setWindowLooks(true);
	const auto has = std::make_shared<std::vector<library::InstalledTitle>>(1);
	has->front().titleId = "CUSA00001";
	// Read of another console, by now: not of this one.
	rig.page->consoleRead("192.0.2.20", has, 5000);
	CHECK_EQ(rig.page->refusalOf(game), std::string());
	told = 0;
	rig.page->consoleRead("192.0.2.10", has, 5000);
	CHECK(told == 1 && rig.page->refusalOf(game) == "installed" && rig.page->room() == 5000);
	// What the queue has is followed without a phone.
	rig.app.tasks.list = { QVariantMap { { "taskId", "w1" }, { "state", "pending" }, { "install", true }, { "kind", "game" },
		{ "titleId", "CUSA00002" }, { "totalBytes", 1000.0 } } };
	Rig::turn(1200);
	game.titleId = "CUSA00002";
	CHECK(told == 2 && rig.page->refusalOf(game) == "queued" && rig.page->room() == 4000);
	// What failed and is there by now is not tried again.
	const auto failed = [](const char *id, const char *titleId) {
		return QVariantMap { { "taskId", id }, { "state", "error" }, { "install", true }, { "kind", "game" }, { "titleId", titleId } };
	};
	rig.app.tasks.list = { failed("f1", "CUSA00001"), failed("f3", "CUSA00003") };
	CHECK_EQ(rig.page->whyNotAgain("f1"), std::string("already installed on that console"));
	CHECK(rig.page->whyNotAgain("f3").empty() && rig.page->whyNotAgain("unknown").empty());
	Rig::turn(1200);
	told = 2;
	rig.page->setWindowLooks(false);
	rig.app.tasks.list.clear();
	Rig::turn(1200);
	CHECK_EQ(told, 2);
	// Asked for as the page was left, and over with nobody looking: it is on its way there, not to install again.
	game.titleId = "CUSA00004";
	QVariantMap job { { "taskId", "w2" }, { "state", "pending" }, { "install", true }, { "kind", "game" }, { "titleId", "CUSA00004" } };
	rig.app.tasks.list = { job };
	emit rig.app.tasks.countChanged();
	job["state"] = "completed";
	rig.app.tasks.list = { job };
	rig.page->setWindowLooks(true);
	CHECK_EQ(rig.page->refusalOf(game), std::string("queued"));
}

ORBISLINK_TEST(what_the_settings_take_away_is_gone_at_once)
{
	Rig rig;
	const std::string console = rig.console(), game = rig.idOf("game.pkg");
	rig.app.saved.webPermissions = { "captures", "library" };
	CHECK(rig.page->libraryAllowed());
	rig.page->setLibraryAllowed(false);
	CHECK(rig.app.saved.webPermissions == std::vector<std::string> { "captures" });
	CHECK_EQ(rig.ask("POST", "/api/library/install", install(console, game), false).status, 403);
	rig.page->setLibraryAllowed(true);
	CHECK(rig.app.saved.webPermissions == (std::vector<std::string> { "captures", "library" }));
	CHECK_EQ(rig.ask("GET", "/api/library", std::string(), false).json()["items"].size(), size_t(2));

	rig.page->removeSharedFolder(QString::fromStdString(rig.app.saved.webSharedFolders[0]));
	CHECK_EQ(rig.ask("GET", "/api/library", std::string(), false).json()["items"].size(), size_t(0));
	CHECK_EQ(rig.ask("POST", "/api/library/install", install(console, game), false).status, 404);
	Rig::turn(50);
	CHECK(rig.app.did.isEmpty());
}

ORBISLINK_TEST(a_phone_that_comes_back_during_an_install_sees_the_new_files)
{
	Rig rig;
	rig.app.tasks.list = { QVariantMap { { "taskId", "t9" }, { "state", "running" }, { "active", true }, { "install", true },
		{ "kind", "game" }, { "titleId", "CUSA00009" } } };
	rig.write("games/new.pkg", package("CUSA00004", "gd"));
	Rig::turn(16000); // nobody looks
	QElapsedTimer waited;
	for(waited.start(); rig.idOf("new.pkg").empty() && waited.elapsed() < 5000; Rig::turn(100))
		rig.ask("GET", "/api/state");
	CHECK(!rig.idOf("new.pkg").empty());
}

#ifdef ORBISLINK_HAS_FPKG
// A disc the PC would refuse is not offered: here, one whose second track is not in the folder.
ORBISLINK_TEST(a_disc_that_cannot_be_converted_is_not_listed)
{
	Rig rig;
	const std::string track = "FILE \"Game.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n",
		cut = track + "FILE \"Song.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n";
	rig.write("games/Game.bin", orbislink_test::disc(orbislink_test::kPs1Cnf));
	rig.write("games/Whole.cue", { track.begin(), track.end() });
	rig.write("games/Cut.cue", { cut.begin(), cut.end() });
	// A disc without its sheet is a disc; one of two files, with its sheet, is one entry.
	rig.write("games/Loose.bin", orbislink_test::disc("BOOT2 = cdrom0:\\SLUS_209.46;1\r\n"));
	const std::string two = "FILE \"Two (Track 1).bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"FILE \"Two (Track 2).bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n";
	rig.write("games/Two (Track 1).bin", orbislink_test::disc(orbislink_test::kPs1Cnf));
	rig.write("games/Two (Track 2).bin", orbislink_test::noise(size_t(20) * 2352, 2));
	rig.write("games/Two.cue", { two.begin(), two.end() });
	// Files given another name, and what is written in the sheet not: the disc is there all the same, once.
	const std::string old = "FILE \"Old Name.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n";
	for(const char *name : { "games/Both.bin", "games/Image.bin" })
		rig.write(name, orbislink_test::disc("BOOT2 = cdrom0:\\SLUS_209.46;1\r\n"));
	for(const char *name : { "games/Both.cue", "games/Sheet.cue" })
		rig.write(name, { old.begin(), old.end() });
	const std::string folder = (rig.dir / "games").generic_u8string(); // read again
	rig.page->removeSharedFolder(QString::fromStdString(folder));
	rig.app.updateSettings([&](Settings &settings) { settings.webSharedFolders = { folder }; });
	QElapsedTimer waited;
	for(waited.start(); rig.idOf("Whole.cue").empty() && waited.elapsed() < 10000; Rig::turn(50))
		rig.ask("GET", "/api/state");
	CHECK(!rig.idOf("Whole.cue").empty());
	CHECK(rig.idOf("Cut.cue").empty());
	CHECK(!rig.idOf("Loose.bin").empty());
	CHECK(!rig.idOf("Two.cue").empty());
	CHECK(!rig.idOf("Both.cue").empty());
	CHECK(!rig.idOf("Image.bin").empty());
	for(const char *track : { "Game.bin", "Two (Track 1).bin", "Two (Track 2).bin", "Both.bin", "Sheet.cue" })
		CHECK(rig.idOf(track).empty());
}
#endif

#ifdef ORBISLINK_HAS_FPKG
// A sheet that cannot be used, with its files in a folder below: its data track would be a game without its music,
// so it is not listed, and the sheet is told of, with what is wrong and no path.
ORBISLINK_TEST(a_sheet_that_cannot_be_used_is_told_of)
{
	Rig rig;
	fs::create_directories(rig.dir / "games/set/tracks");
	const std::string sheet = "FILE \"tracks/Game 01.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"FILE \"C:\\Users\\someone\\Game 02.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n";
	rig.write("games/set/tracks/Game 01.bin", orbislink_test::disc(orbislink_test::kPs1Cnf));
	rig.write("games/set/Game.cue", { sheet.begin(), sheet.end() });
	rig.write("games/Loose.bin", orbislink_test::disc("BOOT2 = cdrom0:\\SLUS_209.46;1\r\n"));
	// What a sheet names outside its own folder is still listed by itself.
	const std::string outside = "FILE \"../Alone.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"FILE \"gone.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n";
	rig.write("games/Alone.bin", orbislink_test::disc(orbislink_test::kPs1Cnf));
	rig.write("games/set/Other.cue", { outside.begin(), outside.end() });
	// An album is no game, whether its music is there or not.
	const std::string album = "FILE \"Album.wav\" WAVE\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n";
	fs::create_directories(rig.dir / "games/music");
	rig.write("games/music/Album.cue", { album.begin(), album.end() });
	rig.write("games/music/Album.flac", { 'f', 'L', 'a', 'C' });
	const std::string folder = (rig.dir / "games").generic_u8string(); // read again
	rig.page->removeSharedFolder(QString::fromStdString(folder));
	rig.app.updateSettings([&](Settings &settings) { settings.webSharedFolders = { folder }; });
	QElapsedTimer waited;
	for(waited.start(); rig.idOf("Loose.bin").empty() && waited.elapsed() < 10000; Rig::turn(50))
		rig.ask("GET", "/api/state");
	CHECK(!rig.idOf("Loose.bin").empty());
	CHECK(rig.idOf("Game 01.bin").empty());
	CHECK(!rig.idOf("Alone.bin").empty());
	const Json list = rig.ask("GET", "/api/library").json();
	CHECK_EQ(list["unusable"].size(), size_t(2));
	const Json &one = list["unusable"].at(0);
	CHECK_EQ(one["name"].toString(), std::string("Game.cue"));
	CHECK_EQ(one["folder"].toString(), std::string("set"));
	CHECK_EQ(one["why"].toString(), std::string("a file the cue sheet names is not beside it: Game 02.bin"));
}
#endif

#ifdef ORBISLINK_HAS_FPKG
// A disc without a picture gets the one found for it; what has none is asked for by its platform and title ID.
ORBISLINK_TEST(a_disc_gets_the_cover_found_for_it)
{
	Rig rig;
	rig.write("kept.jpg", { 0xFF, 0xD8, 0xFF, 'c' });
	std::atomic<int> asked { 0 };
	rig.page->setCoverFinder([&](const std::string &platform, const std::string &titleId, const std::atomic<bool> *, std::string *file) {
		++asked;
		if(platform == "ps2" && titleId == "SLUS20946")
			*file = (rig.dir / "kept.jpg").u8string();
		return true;
	});
	rig.write("games/Loose.bin", orbislink_test::disc("BOOT2 = cdrom0:\\SLUS_209.46;1\r\n"));
	rig.write("games/Bare.bin", orbislink_test::disc(orbislink_test::kPs1Cnf));
	const std::string folder = (rig.dir / "games").generic_u8string(); // read again
	rig.page->removeSharedFolder(QString::fromStdString(folder));
	rig.app.updateSettings([&](Settings &settings) { settings.webSharedFolders = { folder }; });
	const auto coverOf = [&](const std::string &name) {
		const Json items = rig.ask("GET", "/api/library").json()["items"];
		for(size_t i = 0; i < items.size(); ++i)
			if(items.at(i)["name"].toString() == name)
				return items.at(i)["cover"].toString();
		return std::string("not there");
	};
	QElapsedTimer waited;
	for(waited.start(); coverOf("Loose.bin").size() != 16 && waited.elapsed() < 10000; Rig::turn(50))
		rig.ask("GET", "/api/state");
	const std::string version = coverOf("Loose.bin");
	const RawResponse picture = rig.ask("GET", "/api/library/cover?id=" + rig.idOf("Loose.bin") + "&v=" + version);
	CHECK_EQ(picture.status, 200);
	CHECK_EQ(picture.body, std::string("\xFF\xD8\xFF" "c"));
	CHECK_EQ(coverOf("Bare.bin"), std::string());
	CHECK(asked.load() >= 2);
	rig.page.reset(); // before what the finder uses goes
}
#endif

#ifdef ORBISLINK_HAS_FPKG
// What this PC has is worn also with no network, where the first that it lacks ends the asking; and nothing is asked during a session.
ORBISLINK_TEST(covers_already_here_need_no_network_and_the_others_wait_for_a_session)
{
	Rig rig;
	rig.write("kept.jpg", { 0xFF, 0xD8, 0xFF, 'c' });
	std::atomic<int> online { 0 };
	std::atomic<bool> hangs { false };
	rig.app.playing = true;
	rig.page->setCoverFinder([&](const std::string &, const std::string &titleId, const std::atomic<bool> *cancel, std::string *file) {
		if(!cancel && titleId == "SLUS20946")
			*file = (rig.dir / "kept.jpg").u8string();
		if(cancel && titleId.compare(0, 4, "CUSA") != 0) // the network hangs
		{
			++online;
			hangs = true;
			for(int i = 0; i < 2000 && !cancel->load(); ++i)
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			hangs = false;
		}
		return !cancel;
	});
	rig.write("games/A.bin", orbislink_test::disc(orbislink_test::kPs1Cnf)); // before the other one, and not here
	rig.write("games/B.bin", orbislink_test::disc("BOOT2 = cdrom0:\\SLUS_209.46;1\r\n"));
	const std::string folder = (rig.dir / "games").generic_u8string();
	rig.page->removeSharedFolder(QString::fromStdString(folder));
	rig.app.updateSettings([&](Settings &settings) { settings.webSharedFolders = { folder }; });
	const auto coverOf = [&](const std::string &name) {
		const Json items = rig.ask("GET", "/api/library").json()["items"];
		for(size_t i = 0; i < items.size(); ++i)
			if(items.at(i)["name"].toString() == name)
				return items.at(i)["cover"].toString();
		return std::string("not there");
	};
	const auto turnUntil = [&](const std::function<bool()> &done, int most) {
		QElapsedTimer waited;
		for(waited.start(); !done() && waited.elapsed() < most; Rig::turn(50))
			rig.ask("GET", "/api/state");
		return done();
	};
	CHECK(turnUntil([&]() { return coverOf("B.bin").size() == 16; }, 10000));
	CHECK(!turnUntil([&]() { return online.load() > 0; }, 1500));
	rig.app.playing = false;
	CHECK(turnUntil([&]() { return hangs.load(); }, 10000)); // the first one may be cut by the console's reading, and asked again
	rig.app.playing = true; // the one under way ends at once
	CHECK(turnUntil([&]() { return !hangs.load(); }, 5000));
	rig.page.reset();
}

// The tracks of a sheet are known by it, for as long as it is there.
ORBISLINK_TEST(a_track_is_listed_once_its_cue_sheet_is_gone)
{
	Rig rig;
	const std::string sheet = "FILE \"Kept.bin\" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n";
	rig.write("games/Kept.bin", orbislink_test::disc(orbislink_test::kPs1Cnf));
	rig.write("games/Kept.cue", std::vector<uint8_t>(sheet.begin(), sheet.end()));
	std::string folder = (rig.dir / "games").generic_u8string();
	const auto again = [&](const std::string &name) {
		rig.page->removeSharedFolder(QString::fromStdString(folder));
		rig.app.updateSettings([&](Settings &settings) { settings.webSharedFolders = { folder }; });
		QElapsedTimer waited;
		for(waited.start(); rig.idOf(name).empty() && waited.elapsed() < 10000; Rig::turn(50))
			rig.ask("GET", "/api/state");
		return !rig.idOf(name).empty();
	};
	CHECK(again("Kept.cue"));
	CHECK(rig.idOf("Kept.bin").empty());
	// The file called like the sheet, until the one it names is there.
	const std::string other = "FILE \"Old.bin\" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n";
	rig.write("games/New.bin", orbislink_test::disc(orbislink_test::kPs1Cnf));
	rig.write("games/New.cue", std::vector<uint8_t>(other.begin(), other.end()));
	CHECK(again("New.cue"));
	CHECK(rig.idOf("New.bin").empty());
	rig.write("games/Old.bin", orbislink_test::disc(orbislink_test::kPs1Cnf));
	CHECK(again("New.bin"));
	CHECK(!rig.idOf("New.cue").empty());
	CHECK(rig.idOf("Old.bin").empty());
	fs::remove(rig.dir / "games/Kept.cue");
	CHECK(again("Kept.bin"));
	// Its sheet in a folder that is no longer shared.
	const std::string below = "FILE \"discs/Low.bin\" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n";
	fs::create_directories(rig.dir / "games/discs");
	rig.write("games/discs/Low.bin", orbislink_test::disc(orbislink_test::kPs1Cnf));
	rig.write("games/Low.cue", std::vector<uint8_t>(below.begin(), below.end()));
	CHECK(again("Low.cue"));
	CHECK(rig.idOf("Low.bin").empty());
	folder += "/discs";
	CHECK(again("Low.bin"));
}

ORBISLINK_TEST(no_cover_is_asked_for_once_the_page_is_off)
{
	Rig rig;
	std::atomic<int> online { 0 };
	rig.page->setCoverFinder([&](const std::string &, const std::string &, const std::atomic<bool> *cancel, std::string *) {
		if(cancel)
			++online;
		std::this_thread::sleep_for(std::chrono::milliseconds(cancel ? 100 : 0));
		return true;
	});
	for(int i = 0; i < 40; ++i)
		rig.write("games/Disc " + std::to_string(i) + ".bin", orbislink_test::disc(orbislink_test::kPs1Cnf));
	const std::string folder = (rig.dir / "games").generic_u8string();
	rig.page->removeSharedFolder(QString::fromStdString(folder));
	rig.app.updateSettings([&](Settings &settings) { settings.webSharedFolders = { folder }; });
	QElapsedTimer waited;
	for(waited.start(); online.load() < 2 && waited.elapsed() < 10000; Rig::turn(50))
		rig.ask("GET", "/api/state");
	CHECK(online.load() >= 2);
	rig.page->setEnabled(false);
	const int then = online.load();
	Rig::turn(1500);
	CHECK(online.load() <= then + 1); // the one under way
	rig.page.reset();
}
#endif

ORBISLINK_TEST(a_session_keeps_no_file_from_the_phone)
{
	Rig rig;
	Rig::turn(16000); // nobody looks
	rig.app.playing = true;
	rig.write("games/new.pkg", package("CUSA00004", "gd"));
	QElapsedTimer waited;
	for(waited.start(); rig.idOf("new.pkg").empty() && waited.elapsed() < 3000; Rig::turn(100))
		rig.ask("GET", "/api/state");
	CHECK(!rig.idOf("new.pkg").empty());

	// Nor one of a folder chosen during it, which is not empty before it was looked in.
	fs::create_directories(rig.dir / "games/more");
	rig.write("games/more/first.pkg", package("CUSA00005", "gd"));
	rig.app.updateSettings([&](Settings &settings) { settings.webSharedFolders = { (rig.dir / "games/more").generic_u8string() }; });
	CHECK(rig.ask("GET", "/api/state", std::string(), false).json()["library"]["reading"].toBool());
	for(waited.start(); rig.idOf("first.pkg").empty() && waited.elapsed() < 3000; Rig::turn(100))
		rig.ask("GET", "/api/state");
	CHECK(!rig.idOf("first.pkg").empty());
	CHECK(!rig.ask("GET", "/api/state").json()["library"]["reading"].toBool());
}

ORBISLINK_TEST(the_qr_code_opens_the_address_shown)
{
	Rig rig;
	const auto read = [&rig]() {
		const QString prefix = QStringLiteral("data:image/png;base64,"), source = rig.page->urlCode();
		CHECK(source.startsWith(prefix));
		const QImage image = QImage::fromData(QByteArray::fromBase64(source.mid(prefix.size()).toLatin1()));
		const int size = image.width() - 8;
		CHECK(size > 0 && image.height() == image.width());
		std::vector<std::vector<bool>> modules(size, std::vector<bool>(size));
		for(int y = -4; y < size + 4; ++y)
			for(int x = -4; x < size + 4; ++x)
			{
				const int light = image.pixelColor(x + 4, y + 4).lightness();
				CHECK(light == 0 || light == 255);
				if(y >= 0 && y < size && x >= 0 && x < size)
					modules[y][x] = light == 0;
				else
					CHECK_EQ(light, 255); // the quiet zone
			}
		return QString::fromStdString(orbislink_test::decodeQr(modules));
	};
	const auto on = [&rig](const char *address) { return QUrl(rig.page->url()).host() == QLatin1String(address); };
	// 127.0.0.1 on a phone is the phone itself.
	CHECK(on("127.0.0.1") && rig.page->urlCode().isEmpty());
	int told = 0;
	QObject::connect(rig.page.get(), &WebRemoteController::changed, [&told]() { ++told; });
	rig.app.updateSettings([](Settings &settings) { settings.httpBindAddress = "127.0.0.2"; });
	CHECK(told > 0 && on("127.0.0.2"));
	CHECK(read() == rig.page->url());
	// Another address of the PC's, which nobody tells the page of.
	const auto wait = [&told]() {
		QElapsedTimer waited;
		for(told = 0, waited.start(); told == 0 && waited.elapsed() < 10000;)
			Rig::turn(50);
		CHECK(told > 0);
	};
	rig.app.saved.httpBindAddress = "127.0.0.3";
	wait();
	CHECK(on("127.0.0.3") && read() == rig.page->url());
	// Off the network the page stays for the phones that come back, but there is no
	// code; on a machine with a network it is that address the page goes to.
	const std::string own = localAddressForConsole(rig.app.saved.consoleAddress);
	const QString code = rig.page->pairingCode();
	rig.app.saved.httpBindAddress.clear();
	wait();
	if(own.empty())
	{
		CHECK(on("127.0.0.3") && rig.page->urlCode().isEmpty());
		rig.app.saved.httpBindAddress = "127.0.0.3";
		wait();
		CHECK(rig.page->pairingCode() == code && read() == rig.page->url());
	}
	else if(rig.page->running())
		CHECK(on(own.c_str()) && read() == rig.page->url());
	rig.page->setEnabled(false);
	CHECK(rig.page->urlCode().isEmpty());
}

ORBISLINK_TEST(the_page_waits_for_the_consoles_network)
{
	const LocalInterface loop{ "lo", "127.0.0.1", "255.0.0.0", true }, wifi{ "wifi", "192.0.2.10", "255.255.255.128" },
		moved{ "wifi", "192.0.2.11", "255.255.255.128" }, vpn{ "vpn", "192.0.2.200", "255.255.255.128" };
	const std::string console = "192.0.2.50";
	CHECK_EQ(followedAddress(wifi.address, moved.address, console, { loop, vpn, moved }), moved.address); // a new lease
	CHECK_EQ(followedAddress(wifi.address, vpn.address, console, { loop, vpn }), std::string()); // a cut, with a VPN on
	CHECK_EQ(followedAddress(vpn.address, wifi.address, console, { loop, vpn, wifi }), wifi.address); // the console's came later
	CHECK_EQ(followedAddress(wifi.address, vpn.address, "", { loop, vpn, wifi }), wifi.address); // no console, and the order changed
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	return orbislink_test::runAll();
}
