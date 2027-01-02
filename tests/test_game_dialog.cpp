// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A PS1/PS2 game's dialog (GameDialog.qml) and the window with its settings
// (ClassicSettings.qml), with a made-up converter: a line typed there is kept
// however the window is closed, or it is said why not, and a package made with
// other settings is not the one the main button sends.
#include "test_support.h"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>

namespace {

// It keeps one game's settings, refuses lines that say "bad", and has a package
// made with the settings in `madeWith`.
constexpr const char *kGames = R"(import QtQuick
QtObject {
	property string outputFolder: "/out"
	property string storage: "internal"
	property string storageFolder: "/data"
	property string assetsState: "ready"
	property var drives: ({})
	property string pictureTypes: "*.png"
	property var kept: ({ platform: "ps2", emulators: [] })
	property string madeWith: ""
	signal widescreenChecked(string path, bool available, var patches, string note)
	function checkDrives() {}
	function folderFor(id) { return "/data" }
	function folderUrl(path) { return "file:///" }
	function checkWidescreen(path) {
		widescreenChecked(path, true, [{ name: "60 FPS", about: "faster" }, { name: "480p Mode", about: "sharper" }], "credit")
	}
	function classicSettings(path) { return kept }
	property int saves: 0
	function setClassicSettings(path, values) {
		++saves
		if ((values.lines || "").indexOf("bad") >= 0 || (values.patches || "") === "60 FPS\n480p Mode")
			return "refused"
		kept = values
		return ""
	}
	function existingPackage(path, title) { return madeWith === (kept.lines || "") + (kept.quality || "") ? "/out/Game.pkg" : "" }
})";

constexpr const char *kApp = R"(import QtQuick
QtObject {
	property bool canUseFtp: true
	property bool installsFromConsole: false
	property string installerState: "available"
	property string installerWays: ""
	property string consoleAddress: "192.0.2.10"
	property string consoleName: "Test"
	property var jailbreaks: ({})
})";

constexpr const char *kShelf = R"(import QtQuick
QtObject {
	property int coverRevision: 0
	function cover(platform, serial) { return "" }
})";

constexpr const char *kWindow = R"(import QtQuick
import QtQuick.Controls
ApplicationWindow {
	visible: true
	width: 1280
	height: 800
	property alias dialog: dialog
	GameDialog { id: dialog }
	function start() {
		dialog.begin([{ path: "/g.iso", title: "Game", platform: "ps2", serial: "SLUS-30002", region: "USA", fileName: "g.iso",
			sizeText: "1 MB", format: "iso", discs: 1, folder: "/", convertible: true, problem: "" }])
	}
})";

void settle()
{
	for(int i = 0; i < 3; ++i)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
}

struct Window
{
	QQmlEngine engine;
	QScopedPointer<QObject> games, app, shelf, window;
	QObject *dialog = nullptr, *settings = nullptr, *lines = nullptr;

	Window()
	{
		const auto make = [this](const char *qml) {
			QQmlComponent component(&engine);
			component.setData(qml, QUrl::fromLocalFile(QStringLiteral(ORBISLINK_QML_FOLDER "/TestWindow.qml")));
			QObject *made = component.create();
			if(!made)
				std::printf("%s\n", qPrintable(component.errorString()));
			CHECK(made);
			return made;
		};
		games.reset(make(kGames));
		app.reset(make(kApp));
		shelf.reset(make(kShelf));
		engine.rootContext()->setContextProperty(QStringLiteral("softwareRendering"), true);
		engine.rootContext()->setContextProperty(QStringLiteral("games"), games.data());
		engine.rootContext()->setContextProperty(QStringLiteral("app"), app.data());
		engine.rootContext()->setContextProperty(QStringLiteral("shelf"), shelf.data());
		window.reset(make(kWindow));
		dialog = window->property("dialog").value<QObject *>();
		settings = dialog->findChild<QObject *>(QStringLiteral("classicSettings"));
		lines = dialog->findChild<QObject *>(QStringLiteral("classicLines"));
		CHECK(settings && lines);
		call(window.data(), "start");
	}
	static void call(QObject *object, const char *function)
	{
		CHECK(QMetaObject::invokeMethod(object, function));
		settle();
	}
	void type(const char *text)
	{
		lines->setProperty("text", text);
		settle();
	}
	void escape()
	{
		for(const QEvent::Type type : { QEvent::KeyPress, QEvent::KeyRelease })
		{
			QKeyEvent key(type, Qt::Key_Escape, Qt::NoModifier);
			QCoreApplication::sendEvent(window.data(), &key);
		}
		settle();
	}
	bool open() const { return settings->property("editing").toBool(); }
	std::string kept() const { return games->property("kept").toMap()["lines"].toString().toStdString(); }
	std::string why() const { return settings->property("problem").toString().toStdString(); }
};

} // namespace

ORBISLINK_TEST(a_line_typed_is_kept_however_the_window_is_closed)
{
	Window made;
	made.call(made.settings, "openSettings");
	CHECK(made.open());
	made.type("--one=1");
	made.escape();
	CHECK(!made.open());
	CHECK_EQ(made.kept(), std::string("--one=1"));

	made.call(made.settings, "openSettings");
	made.type("--two=2");
	made.call(made.settings, "closeSettings"); // Done
	CHECK(!made.open());
	CHECK_EQ(made.kept(), std::string("--two=2"));

	// Refused: it stays, with why. Closed again as it is, it goes without the line.
	made.call(made.settings, "openSettings");
	made.type("bad");
	made.escape();
	CHECK(made.open());
	CHECK_EQ(made.why(), std::string("refused"));
	CHECK_EQ(made.lines->property("text").toString().toStdString(), std::string("bad"));
	made.type("--three=3");
	CHECK_EQ(made.why(), std::string());
	made.type("bad");
	made.escape();
	CHECK(made.open());
	made.call(made.settings, "closeSettings");
	CHECK(made.open()); // Done never leaves one out
	made.escape();
	CHECK(!made.open());
	CHECK_EQ(made.kept(), std::string("--two=2"));
	made.call(made.settings, "openSettings");
	CHECK_EQ(made.lines->property("text").toString().toStdString(), std::string("--two=2"));
}

ORBISLINK_TEST(a_package_made_with_other_settings_is_not_sent)
{
	Window made;
	const auto reusing = [&made]() { return made.dialog->property("reusing").toBool(); };
	CHECK(reusing());
	const auto quality = [&made](const char *value) {
		QMetaObject::invokeMethod(made.settings, "set", Q_ARG(QVariant, "quality"), Q_ARG(QVariant, value));
		settle();
	};
	quality("original");
	CHECK(!reusing());
	// Opened again, the same.
	made.call(made.dialog, "close");
	made.call(made.window.data(), "start");
	CHECK(!reusing());
	// As it was made: it can be sent again.
	quality("");
	CHECK(reusing());
}

// The window stands still while a large picture is looked at: once is enough.
ORBISLINK_TEST(a_picture_is_kept_for_icon_and_background_in_one_go)
{
	Window made;
	for(const char *picture : { "/own.png", "" })
	{
		made.games->setProperty("saves", 0);
		QMetaObject::invokeMethod(made.settings, "set", Q_ARG(QVariant, "icon"), Q_ARG(QVariant, picture));
		const QVariantMap kept = made.games->property("kept").toMap();
		CHECK(kept["icon"].toString() == picture && kept["background"].toString() == picture);
		CHECK_EQ(made.games->property("saves").toInt(), 1);
	}
}

ORBISLINK_TEST(a_patch_refused_goes_back_and_costs_no_line)
{
	Window made;
	made.call(made.settings, "openSettings");
	const auto patch = [&made](const char *name, bool on) {
		QVariant done;
		QMetaObject::invokeMethod(made.settings, "setPatch", Q_RETURN_ARG(QVariant, done), Q_ARG(QVariant, name), Q_ARG(QVariant, on));
		settle();
		return done.toBool();
	};
	const auto kept = [&made]() { return made.games->property("kept").toMap()["patches"].toString().toStdString(); };
	const auto said = [&made]() {
		const QObject *note = made.dialog->findChild<QObject *>(QStringLiteral("classicPatchNote"));
		return note ? note->property("text").toString().toStdString() : std::string("no note");
	};
	CHECK_EQ(made.settings->property("patches").toList().size(), qsizetype(2));
	CHECK(patch("60 FPS", true));
	CHECK_EQ(said(), std::string("credit"));
	CHECK_EQ(made.settings->property("chosen").toInt(), 1);
	made.type("--one=1");
	CHECK(!patch("480p Mode", true));
	CHECK_EQ(kept(), std::string("60 FPS"));
	CHECK_EQ(said(), std::string("refused"));
	made.escape();
	CHECK(!made.open());
	CHECK_EQ(made.kept(), std::string("--one=1"));
	CHECK(patch("60 FPS", false));
	CHECK_EQ(kept(), std::string());
	CHECK_EQ(said(), std::string("credit")); // back, once nothing is refused
	CHECK_EQ(made.settings->property("chosen").toInt(), 1); // the line
}

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
	QGuiApplication app(argc, argv);
	return orbislink_test::runAll();
}
