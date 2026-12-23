// SPDX-License-Identifier: AGPL-3.0-or-later
//
// NOVA in the window, with a made-up controller. Connect NOVA's dialog
// (NovaConnectDialog.qml): its button says Cancel only while cancelling is
// possible, and closing the dialog, by that button or by Esc, asks for it.
// Nothing is cut in either language, the console panel's buttons (ConsoleStatus.qml)
// stay inside it, and a Bridge's words are never read as rich text.
#include "test_support.h"

#include <QFontDatabase>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTranslator>

namespace {

constexpr const char *kNova = R"(import QtQml
QtObject {
	property bool built: true
	property bool busy: false
	property bool cancellable: false
	property string message: ""
	property bool messageIsError: false
	property bool agreed: false
	property bool autoUpdate: false
	property int cancels: 0
	property var pairedConsoles: ["192.0.2.10"]
	property string sessionAddress: ""
	property var capabilities: []
	property var grantedScopes: []
	property bool waitingForCode: false
	signal changed()
	signal releaseAsked(string tag, string origin, string licence)
	function setupAvailable(ps5) { return true }
	function connectNova(id, address, port, lan, file) { busy = true; cancellable = true }
	function cancelSetup() { ++cancels }
	function pairedWith(id, address) { return pairedConsoles.indexOf(address) >= 0 }
	function noticeBridge(id, address, port) {}
	function beginPairing(id, address, port) {}
	function cancelPairing() {}
})";

// A paired PS4 that does not answer.
constexpr const char *kApp = R"(import QtQml
QtObject {
	property string consoleAddress: "192.0.2.10"
	property var consoles: [{ address: "192.0.2.10", type: "ps4", hostId: "" }]
	property string ftpState: "unavailable"
	property string installerState: "unavailable"
	property string remotePlayState: "unavailable"
	property string ftpHint: ""
	property string installerHint: ""
	property string remotePlayHint: ""
	property string consoleFirmware: ""
	property var ftpSpace: ({})
	property var jailbreaks: ({})
	property var henVersions: ({})
	property var consoleSafety: ({})
	property bool consoleEnvBuilt: false
	function consoleStatusDetails() { return { freeSpace: [] } }
	function consoleProviders() { return [] }
	function firmwareAdvice() { return ({}) }
	function settingsMap() { return ({}) }
})";

constexpr const char *kWindow = R"(import QtQuick
import QtQuick.Controls
ApplicationWindow {
	visible: true
	width: 900
	height: 560
	property alias dialog: connectDialog
	property alias panel: status
	ConsoleStatus { id: status; width: 560 }
	NovaConnectDialog { id: connectDialog }
	NovaPairDialog { id: pairDialog }
	function start() { connectDialog.start("connect", "", "192.0.2.10", false, 2121) }
	function send() { connectDialog.send() }
	function choose() { connectDialog.elfFile = "file:///" + "nova-hen-".repeat(20) + ".elf" }
	function remove() { connectDialog.start("remove", "", "192.0.2.10", false, 2121) }
	function pair() { connectDialog.close(); pairDialog.start("", "192.0.2.10", 9040) }
})";

// Twice: a text's new size moves the layout only once it was drawn.
void settle()
{
	for(int i = 0; i < 2; ++i)
	{
		QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
		for(QWindow *window : QGuiApplication::allWindows())
			if(auto *quick = qobject_cast<QQuickWindow *>(window))
				quick->grabWindow();
	}
}

void call(QObject *object, const char *function)
{
	QMetaObject::invokeMethod(object, function);
	settle();
}

// The window, with the made-up controllers.
struct Window
{
	QQmlEngine engine;
	QScopedPointer<QObject> nova, app, window;

	Window()
	{
		const QUrl folder = QUrl::fromLocalFile(QStringLiteral(NOVA_QML_DIR "/"));
		const auto make = [&](const char *qml) {
			QQmlComponent component(&engine);
			component.setData(qml, folder.resolved(QUrl(QStringLiteral("TestWindow.qml"))));
			QObject *made = component.create();
			if(!made)
				std::printf("%s\n", qPrintable(component.errorString()));
			CHECK(made);
			return made;
		};
		nova.reset(make(kNova));
		app.reset(make(kApp));
		// As main.cpp: Qt's Shape can crash in the software renderer.
		engine.rootContext()->setContextProperty(QStringLiteral("softwareRendering"), true);
		engine.rootContext()->setContextProperty(QStringLiteral("nova"), nova.data());
		engine.rootContext()->setContextProperty(QStringLiteral("app"), app.data());
		window.reset(make(kWindow));
		settle();
	}
	void call(const char *function) { ::call(window.data(), function); }
	// Every visible item that has that property.
	QList<QQuickItem *> shown(const char *property) const
	{
		QList<QQuickItem *> found, left { qobject_cast<QQuickWindow *>(window.data())->contentItem() };
		while(!left.isEmpty())
		{
			QQuickItem *item = left.takeFirst();
			if(!item->isVisible())
				continue;
			if(item->property(property).isValid())
				found << item;
			left << item->childItems();
		}
		return found;
	}
	// The first text shown that is cut or runs out of its own width or of the window, else "".
	QString cutText() const
	{
		for(const QQuickItem *text : shown("truncated"))
			if(text->property("truncated").toBool() || text->property("contentWidth").toReal() > text->width() + 1
				|| text->mapToScene(QPointF(text->width(), 0)).x() > text->window()->width())
				return text->property("text").toString();
		return QString();
	}
};

} // namespace

ORBISLINK_TEST(cancel_is_said_while_it_works_and_closing_asks_for_it)
{
	Window made;
	QObject *const nova = made.nova.data();
	QObject *const window = made.window.data();
	QObject *dialog = window->property("dialog").value<QObject *>();
	QObject *button = dialog ? dialog->findChild<QObject *>(QStringLiteral("novaClose")) : nullptr;
	CHECK(button);
	const auto label = [button]() { return button->property("text").toString(); };

	call(window, "start");
	CHECK(label() == "Cancel");
	call(window, "send");
	CHECK(label() == "Cancel");
	call(button, "clicked");
	CHECK(!dialog->property("visible").toBool());
	CHECK_EQ(nova->property("cancels").toInt(), 1);

	// Once the console is being changed there is nothing to cancel: "Close".
	call(window, "start");
	call(window, "send");
	nova->setProperty("cancellable", false);
	settle();
	CHECK(label() == "Close");
	nova->setProperty("cancellable", true);
	call(dialog, "close"); // as Esc and the header's button do
	CHECK_EQ(nova->property("cancels").toInt(), 2);
}

ORBISLINK_TEST(nothing_is_cut_in_either_language)
{
	for(const bool portuguese : { false, true })
	{
		QTranslator translator;
		if(portuguese)
		{
			CHECK(translator.load(QStringLiteral(NOVA_QML_DIR "/../../translations/orbislink_pt_PT.qm")));
			QCoreApplication::installTranslator(&translator);
		}
		Window made;
		// All of the panel's buttons, "Remove NOVA and forget devices…" the last.
		QQuickItem *panel = made.window->property("panel").value<QQuickItem *>();
		const QList<QQuickItem *> buttons = made.shown("chip");
		CHECK_EQ(buttons.size(), qsizetype(6));
		for(const QQuickItem *button : buttons)
			CHECK(button->mapToItem(panel, QPointF(button->width(), 0)).x() <= panel->width());

		made.call("start");
		CHECK_EQ(made.cutText().toStdString(), "");
		// Words without a space, as a Bridge could send.
		made.call("send");
		made.nova->setProperty("message", QString(200, QLatin1Char('m')));
		settle();
		CHECK_EQ(made.cutText().toStdString(), "");
		// Only a chosen file's long name is cut, on its one line.
		made.call("choose");
		CHECK(made.cutText().startsWith(QStringLiteral("nova-hen-")));
		made.call("remove");
		CHECK_EQ(made.cutText().toStdString(), "");
		made.call("pair");
		CHECK_EQ(made.cutText().toStdString(), "");
	}
}

ORBISLINK_TEST(the_bridges_words_are_plain_text)
{
	Window made;
	const QString words = QStringLiteral("<b>refused</b> <img src='x'>");
	made.nova->setProperty("message", words);
	made.nova->setProperty("messageIsError", true);
	const auto check = [&](int times) {
		int seen = 0;
		for(const QQuickItem *text : made.shown("textFormat"))
			if(text->property("text").toString() == words)
			{
				++seen;
				CHECK_EQ(text->property("textFormat").toInt(), int(Qt::PlainText));
			}
		CHECK_EQ(seen, times);
	};
	made.call("start");
	made.call("send");
	check(2); // the panel behind and the dialog
	made.call("pair");
	check(2);
}

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
	QGuiApplication app(argc, argv);
	// The app's own font: what is cut depends on it.
	for(const char *weight : { "Regular", "Medium", "SemiBold", "Bold" })
		QFontDatabase::addApplicationFont(QStringLiteral(NOVA_QML_DIR "/../../third-party/figtree/Figtree-%1.ttf").arg(QLatin1String(weight)));
	app.setFont(QFont(QStringLiteral("Figtree")));
	return orbislink_test::runAll();
}
