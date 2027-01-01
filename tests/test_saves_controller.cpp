// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The save vault as the window drives it, against an FTP server in memory:
// when the automatic backup counts as done, what it leaves alone, and what
// the page is told.
#include "fake_ftp_server.h"
#include "orbislink/net/socket_compat.h"
#include "orbislink/payloads/payload_firmware.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/saves_controller.h"
#include "orbislink/saves/garlic_helper.h"
#include "test_support.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <thread>

using namespace orbislink;

// Under other names here (tests/CMakeLists.txt): any file is the save helper, one that knows up to 14.22.
bool garlic::helperFileValid(const std::string &) { return true; }
bool garlic::readHelperBytes(const std::string &, std::vector<uint8_t> *) { return true; }
uint16_t payloads::newestFirmware(const std::vector<uint8_t> &) { return 0x1422; }

namespace {

const char *const kConsole = "192.0.2.10";
const std::string kSaves = "/user/home/3a7c5e91/savedata/";
constexpr qint64 kMinute = 60 * 1000;

struct Rig
{
	QTemporaryDir home;
	test::FakeFtpServer server;
	test::FakeFtpServer::Faults faults;
	AppController app;
	std::unique_ptr<SavesController> saves;
	QString said;
	bool error = false;

	Rig()
	{
		qputenv("XDG_CONFIG_HOME", home.path().toUtf8());
		qputenv("APPDATA", home.path().toUtf8());
		SettingsStore::ensureDirectory(SettingsStore::defaultDirectory());
		CHECK(server.start());
		for(const std::string game : { "CUSA00001", "CUSA00002" })
		{
			server.makeFolder(kSaves + game);
			play(game, 'x');
		}
		app.port = server.port();
		app.saved.consoleAddress = kConsole;
		app.saved.autoSaveBackup = true;
		app.saved.saveVaultFolder = home.filePath(QStringLiteral("vault")).toStdString();
		app.saved.saveAccountLinks["3a7c5e91"] = QByteArray::fromHex("95b0d7418e2c6a3f").toBase64().toStdString();
		restart();
	}
	// The app opened again.
	void restart()
	{
		saves = std::make_unique<SavesController>(&app);
		QObject::connect(saves.get(), &SavesController::finished, saves.get(), [this](const QString &message, bool failed) {
			said = message;
			error = failed;
		});
	}
	void play(const std::string &game, char fill)
	{
		server.putFile(kSaves + game + "/sdimg_SAVE" + game.back(), std::string(4096, fill));
		server.putFile(kSaves + game + "/SAVE" + game.back() + ".bin", std::string(96, fill));
	}
	void wait()
	{
		QElapsedTimer waited;
		for(waited.start(); saves->busy() && waited.elapsed() < 20000; QThread::msleep(5))
			QCoreApplication::processEvents();
		CHECK(!saves->busy());
	}
	// Whether it had anything to do.
	bool backUpByItself()
	{
		said.clear();
		saves->maybeAutoBackup();
		const bool began = saves->busy();
		wait();
		return began;
	}
	bool inVault(const std::string &game) const
	{
		return QFile::exists(QString::fromStdString(app.saved.saveVaultFolder + "/PS4/SAVEDATA/3f6a2c8e41d7b095/" + game + "/SAVE" + game.back()));
	}
	QString timesPath() const
	{
		return QDir(QString::fromStdString(SettingsStore::defaultDirectory())).filePath(QStringLiteral("auto-save-backup.json"));
	}
	// How long ago the last automatic backup is noted as.
	qint64 ago() const
	{
		QFile file(timesPath());
		CHECK(file.open(QIODevice::ReadOnly));
		const QJsonObject times = QJsonDocument::fromJson(file.readAll()).object();
		return QDateTime::currentMSecsSinceEpoch() - static_cast<qint64>(times.value(QLatin1String(kConsole)).toDouble());
	}
	void noteAgo(qint64 ms)
	{
		QFile file(timesPath());
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(QJsonDocument(QJsonObject { { QLatin1String(kConsole),
			static_cast<double>(QDateTime::currentMSecsSinceEpoch() - ms) } }).toJson());
		file.close();
		restart();
	}
	// Left undone: not again at once, and again at the next half hour's look.
	void checkSoonAgain()
	{
		CHECK(!backUpByItself());
		const qint64 noted = ago();
		CHECK(noted < 6 * 60 * kMinute - 20 * kMinute);
		noteAgo(noted + 29 * kMinute);
		CHECK(backUpByItself());
	}
};

// A save helper that runs on `address`, busy with another job until it `greets`.
struct BusyHelper
{
	socket_t listener = ORBISLINK_INVALID_SOCKET;
	bool listens = false;
	std::atomic<bool> greets { false };
	std::atomic<bool> stop { false };
	std::thread thread;

	explicit BusyHelper(const char *address)
	{
		initSocketsOnce();
		listener = socket(AF_INET, SOCK_STREAM, 0);
		int yes = 1;
		setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof(yes));
		sockaddr_in at {};
		at.sin_family = AF_INET;
		at.sin_port = htons(garlic::kHelperPort);
		inet_pton(AF_INET, address, &at.sin_addr);
		listens = bind(listener, reinterpret_cast<sockaddr *>(&at), sizeof(at)) == 0 && listen(listener, 8) == 0;
		thread = std::thread([this]() {
			while(!greets && !stop)
				QThread::msleep(50);
			const std::string hello = R"({"type":"hello","protocol":"garlic-local-v1","platform":"ps5"})";
			const std::string message = std::string(3, '\0') + static_cast<char>(hello.size()) + hello;
			while(listens && !stop)
			{
				const socket_t client = accept(listener, nullptr, nullptr);
				if(client == ORBISLINK_INVALID_SOCKET)
					return;
				::send(client, message.data(), static_cast<int>(message.size()), test::kFtpSendFlags);
				closeSocketHandle(client);
			}
		});
	}
	~BusyHelper()
	{
		stop = true;
		if(listens)
			closeSocketHandle(connectTcp("127.0.0.77", garlic::kHelperPort, 1000)); // out of accept()
		thread.join();
		closeSocketHandle(listener);
	}
};

} // namespace

ORBISLINK_TEST(a_save_helper_that_runs_already_is_used_on_any_firmware)
{
	// An address of its own: other tests need that port closed on 127.0.0.1.
	const char *const address = "127.0.0.77";
	auto helper = std::make_unique<BusyHelper>(address);
	if(!helper->listens)
	{
		std::printf("        not run: %s:%u cannot be listened on here\n", address, unsigned(garlic::kHelperPort));
		return;
	}
	Rig rig;
	ConsoleEntry ps5;
	ps5.address = address;
	ps5.type = "ps5";
	ps5.firmware = 0x1442;
	rig.app.saved.consoles = { ps5 };
	rig.app.saved.saveHelperFile = "helper.elf";
	const QString account = QString::fromLatin1(QByteArray::fromHex("95b0d7418e2c6a3f").toBase64());
	const auto resign = [&]() { rig.saves->resign({}, account, QLatin1String(address), false); };
	resign();
	rig.saves->cancelResign();
	rig.wait();
	CHECK(rig.said == QStringLiteral("Cancelled."));
	resign();
	QTimer::singleShot(4000, rig.saves.get(), [&helper]() { helper->greets = true; });
	rig.wait();
	CHECK(rig.saves->resignLog().join(QLatin1Char(' ')).contains(QStringLiteral("already running")) && !rig.error);
	// Not there: not sent either.
	helper.reset();
	resign();
	rig.wait();
	CHECK(rig.error && rig.said.contains(QStringLiteral("up to 14.22")) && rig.said.contains(QStringLiteral("has 14.42")));
}

ORBISLINK_TEST(a_time_in_the_future_does_not_stop_the_automatic_backup)
{
	Rig rig;
	rig.noteAgo(-30ll * 24 * 60 * kMinute);
	// A second name for the file of the times: only one that is written in place, and could be cut short, keeps both.
	namespace fs = std::filesystem;
	const fs::path times = fs::u8path(rig.timesPath().toStdString());
	fs::create_hard_link(times, fs::path(times).concat(".before"));
	CHECK(rig.backUpByItself());
	CHECK_EQ(fs::hard_link_count(times), static_cast<std::uintmax_t>(1));
	CHECK(rig.inVault("CUSA00001") && rig.inVault("CUSA00002"));
	// Done: not again for six hours.
	CHECK(rig.ago() >= 0 && rig.ago() < kMinute);
	CHECK(!rig.backUpByItself());
	rig.noteAgo(5 * 60 * kMinute);
	CHECK(!rig.backUpByItself());
	rig.noteAgo(7 * 60 * kMinute);
	CHECK(rig.backUpByItself());
}

ORBISLINK_TEST(an_automatic_backup_that_failed_is_tried_again_soon)
{
	Rig rig;
	rig.faults.instead = [](const std::string &line) -> std::string {
		return line.rfind("RETR", 0) == 0 && line.find("sdimg_SAVE2") != std::string::npos ? "550 refused" : "";
	};
	rig.server.setFaults(rig.faults);
	CHECK(rig.backUpByItself());
	CHECK(rig.error);
	CHECK(rig.inVault("CUSA00001") && !rig.inVault("CUSA00002"));
	rig.checkSoonAgain();
	rig.server.setFaults({});
	rig.noteAgo(rig.ago() + 29 * kMinute);
	CHECK(rig.backUpByItself());
	CHECK(rig.inVault("CUSA00002"));
	CHECK(rig.ago() < kMinute);
}

// Only a person can link it: trying again soon would read the console every half hour, for good.
ORBISLINK_TEST(a_user_with_no_psid_does_not_hurry_the_automatic_backup)
{
	Rig rig;
	const std::string other = "/user/home/5a6b7c8d/savedata/CUSA00003";
	rig.server.makeFolder(other);
	rig.server.putFile(other + "/sdimg_SAVE3", std::string(4096, 'x'));
	rig.server.putFile(other + "/SAVE3.bin", std::string(96, 'x'));
	CHECK(rig.backUpByItself());
	CHECK(!rig.error);
	CHECK(rig.inVault("CUSA00001") && rig.inVault("CUSA00002"));
	CHECK(rig.ago() < kMinute);
}

// As the page knows it: the window's `stream`.
ORBISLINK_TEST(the_save_of_an_open_game_waits_for_the_next_automatic_backup)
{
	Rig rig;
	QObject stream;
	stream.setProperty("address", QLatin1String(kConsole));
	stream.setProperty("runningAppTitleId", QStringLiteral("CUSA00001"));
	QQmlEngine engine;
	engine.rootContext()->setContextProperty(QStringLiteral("stream"), &stream);
	QQmlComponent component(&engine);
	component.setData("import QtQuick\nWindow {}", QUrl());
	const std::unique_ptr<QObject> window(component.create());
	CHECK(window != nullptr);

	CHECK(rig.backUpByItself());
	CHECK(!rig.inVault("CUSA00001") && rig.inVault("CUSA00002"));
	rig.checkSoonAgain();
	CHECK(!rig.inVault("CUSA00001"));
	// Closed, or open on another console.
	stream.setProperty("address", QStringLiteral("192.0.2.11"));
	rig.noteAgo(rig.ago() + 29 * kMinute);
	CHECK(rig.backUpByItself());
	CHECK(rig.inVault("CUSA00001"));
	CHECK(rig.ago() < kMinute);
}

ORBISLINK_TEST(a_folder_that_was_not_read_is_never_everything_on_the_pc)
{
	Rig rig;
	CHECK(rig.backUpByItself());
	CHECK_EQ(rig.saves->unread(), 0); // the console has no savedata_prospero, and says so
	rig.saves->backup({});
	rig.wait();
	CHECK_EQ(rig.said.toStdString(), std::string("Everything on the console is already on the PC."));
	CHECK(!rig.error);

	rig.faults.brokenList = kSaves + "CUSA00002";
	rig.server.setFaults(rig.faults);
	rig.saves->refresh();
	rig.wait();
	CHECK_EQ(rig.saves->unread(), 1);
	rig.saves->backup({});
	rig.wait();
	CHECK(rig.said.contains(QStringLiteral("could not be read")) && rig.error);
	rig.noteAgo(7 * 60 * kMinute);
	CHECK(rig.backUpByItself());
	rig.checkSoonAgain();
}

ORBISLINK_TEST(sending_says_that_the_consoles_save_was_kept)
{
	Rig rig;
	CHECK(rig.backUpByItself());
	rig.play("CUSA00001", 'n');
	const QStringList key { QStringLiteral("3f6a2c8e41d7b095/CUSA00001/SAVE1") };
	rig.saves->send(key, QString());
	rig.wait();
	CHECK(rig.said.contains(QStringLiteral("are kept on the PC")));
	CHECK_EQ(rig.server.file(kSaves + "CUSA00001/sdimg_SAVE1"), std::string(4096, 'x'));
	// The same save again: nothing to keep.
	rig.saves->send(key, QString());
	rig.wait();
	CHECK(!rig.said.contains(QStringLiteral("are kept on the PC")));
}

ORBISLINK_TEST(the_page_chooses_which_copy_goes_back)
{
	Rig rig;
	CHECK(rig.backUpByItself());
	const QString key = QStringLiteral("3f6a2c8e41d7b095/CUSA00001/SAVE1");
	const auto save = [&]() {
		for(const QVariant &one : rig.saves->saves())
			if(one.toMap().value(QStringLiteral("key")) == key)
				return one.toMap();
		return QVariantMap();
	};
	CHECK(!save().contains(QStringLiteral("copies"))); // of one alone there is nothing to choose
	rig.play("CUSA00001", 'n');
	rig.server.putFile(kSaves + "CUSA00001/sdimg_SAVE1", std::string(5000, 'n'));
	rig.saves->refresh();
	rig.wait();
	rig.saves->backup({ key });
	rig.wait();
	QVariantList copies = save().value(QStringLiteral("copies")).toList();
	CHECK_EQ(copies.size(), 2);
	CHECK(copies[0].toMap().value(QStringLiteral("latest")).toBool() && copies[0].toMap().value(QStringLiteral("onConsole")).toBool());
	CHECK(copies[0].toMap().value(QStringLiteral("size")) != copies[1].toMap().value(QStringLiteral("size")));
	const QString earlier = copies[1].toMap().value(QStringLiteral("name")).toString();
	// As the locale writes it, and with the seconds: two of the same minute are not the same line.
	const QDateTime made = QDateTime::fromString(earlier.left(15), QStringLiteral("yyyyMMdd-HHmmss"));
	const QString date = copies[1].toMap().value(QStringLiteral("date")).toString();
	CHECK(date.startsWith(QLocale().toString(made.date(), QLocale::ShortFormat)));
	CHECK(date.contains(made.toString(QStringLiteral("mm:ss"))));

	rig.saves->send({ key }, QString(), earlier);
	rig.wait();
	CHECK_EQ(rig.server.file(kSaves + "CUSA00001/sdimg_SAVE1"), std::string(4096, 'x'));
	CHECK_EQ(save().value(QStringLiteral("sync")).toString().toStdString(), std::string("older"));
	copies = save().value(QStringLiteral("copies")).toList();
	CHECK_EQ(copies.size(), 2);
	CHECK(copies[1].toMap().value(QStringLiteral("onConsole")).toBool());

	// One that went meanwhile: nothing is sent in its place.
	rig.saves->send({ key }, QString(), QStringLiteral("20000101-000000"));
	rig.wait();
	CHECK(rig.error && rig.said.contains(QStringLiteral("nothing was sent")));
	CHECK_EQ(rig.server.file(kSaves + "CUSA00001/sdimg_SAVE1"), std::string(4096, 'x'));
	rig.saves->send({ key }, QString());
	rig.wait();
	CHECK_EQ(rig.server.file(kSaves + "CUSA00001/sdimg_SAVE1"), std::string(5000, 'n'));
}

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QGuiApplication app(argc, argv);
	return orbislink_test::runAll();
}
