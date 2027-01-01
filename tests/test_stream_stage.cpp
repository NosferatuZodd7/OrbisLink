// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Remote Play's stage (StreamArea.qml) while a lost connection comes back:
// what it says and its way out fit the small picture too, the mouse pointer is
// seen, and the keys go to the game again.
#include "test_support.h"

#include <QCursor>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>

#include <functional>

namespace {

constexpr const char *kSession = R"(import QtQml
QtObject {
	property string address: "192.0.2.10"
	property string sessionAddress: address
	property bool consolePs5: true
	property string sessionState: "connected"
	property string sessionDetail: "The connection was lost. Going back to the game…"
	property string connectStage: ""
	property string consoleState: "ready"
	property string runningApp: ""
	property bool streaming: true
	property bool restarting: false
	property bool returning: false
	property bool cantDisplay: false
	property int lastKey: 0
	property QtObject video: QtObject { function setVideoSink(sink) {} }
	function touchpadFromMouse() { return true }
	function releaseAllKeys() {}
	function keyPressed(key) { lastKey = key; return true }
	function keyReleased(key) { return true }
	function canConnectTo(address) { return false }
})";

constexpr const char *kApp = R"(import QtQml
QtObject {
	property var consoles: [{ "address": "192.0.2.10", "name": "Living room PS5" }]
	property string streamLayout: "pip"
	property string streamAspect: "fit"
	property var jailbreaks: ({})
	property var henVersions: ({})
	property var ftpReachable: ({})
	property var accounts: []
	function restModeWarning(address) { return address === "192.0.2.14" ? "Keep a backup of your saves." : "" }
	property QtObject queue: QtObject { property int count: 0; property string totalSpeedText: "" }
})";

constexpr const char *kWindow = R"(import QtQuick
import QtQuick.Controls
ApplicationWindow {
	id: window
	visible: true
	width: 900
	height: 560
	property bool live1: stream.streaming || stream.restarting
	property bool live2: stream2.streaming || stream2.restarting
	property int focusedSession: 1
	property bool streamFullscreen: false
	property string overSection: ""
	function setStreamFullscreen(on) {}
	StreamArea { anchors.fill: parent }
})";

void settle()
{
	for(int i = 0; i < 5; ++i)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
}

// The items seen on screen with this text, or of this type.
QList<QQuickItem *> shown(QQuickItem *from, const QString &text, const char *type)
{
	QList<QQuickItem *> found;
	if(!from->isVisible())
		return found;
	if(QByteArray(from->metaObject()->className()).startsWith(type) && (text.isEmpty() || from->property("text") == text))
		found << from;
	for(QQuickItem *child : from->childItems())
		found += shown(child, text, type);
	return found;
}

QRectF place(QQuickItem *item) { return item->mapRectToScene(QRectF(0, 0, item->width(), item->height())); }

void set(QObject *session, bool streaming, bool returning)
{
	// Never neither of them in between: for the stage that is the end.
	if(streaming)
		session->setProperty("streaming", true);
	session->setProperty("restarting", returning);
	session->setProperty("returning", returning);
	session->setProperty("streaming", streaming);
	settle();
}

} // namespace

ORBISLINK_TEST(the_stage_of_a_lost_connection)
{
	QQmlEngine engine;
	const auto make = [&engine](const char *qml) {
		QQmlComponent component(&engine);
		component.setData(qml, QUrl(QStringLiteral("qrc:/qml/TestWindow.qml")));
		QObject *made = component.create();
		if(!made)
			std::printf("%s\n", qPrintable(component.errorString()));
		CHECK(made);
		return made;
	};
	const QScopedPointer<QObject> app(make(kApp)), stream(make(kSession)), stream2(make(kSession));
	engine.rootContext()->setContextProperty(QStringLiteral("softwareRendering"), true);
	engine.rootContext()->setContextProperty(QStringLiteral("app"), app.data());
	engine.rootContext()->setContextProperty(QStringLiteral("stream"), stream.data());
	engine.rootContext()->setContextProperty(QStringLiteral("stream2"), stream2.data());
	const QScopedPointer<QObject> made(make(kWindow));
	auto *window = qobject_cast<QQuickWindow *>(made.data());
	window->requestActivate();
	settle();
	QQuickItem *all = window->contentItem();
	const QString said = stream->property("sessionDetail").toString();

	// The second one small over the first: its text and button inside it, and not under its name.
	CHECK_EQ(shown(all, QStringLiteral("Living room PS5"), "QQuickText").size(), qsizetype(1));
	set(stream2.data(), false, true);
	const QList<QQuickItem *> texts = shown(all, said, "QQuickText");
	const QList<QQuickItem *> buttons = shown(all, QStringLiteral("Cancel"), "StyledButton");
	CHECK_EQ(texts.size(), qsizetype(1));
	CHECK_EQ(buttons.size(), qsizetype(1));
	const QRectF small = place(texts.first()->parentItem()->parentItem());
	CHECK(small.width() < 300);
	CHECK(small.contains(place(texts.first())) && small.contains(place(buttons.first())));
	CHECK(shown(all, QStringLiteral("Living room PS5"), "QQuickText").isEmpty());

	// Its Cancel never under the bar, where a click ends the other session.
	auto *bar = window->findChild<QQuickItem *>(QStringLiteral("streamToolbar"));
	CHECK(bar);
	for(const char *layout : { "pip", "stacked", "side" }) // (the smallest: 220 x 124)
		for(const QSize size : { QSize(664, 560), QSize(900, 480), QSize(900, 560), QSize(1064, 800), QSize(1600, 900) })
		{
			app->setProperty("streamLayout", layout);
			window->resize(size);
			settle();
			QQuickItem *button = shown(all, QStringLiteral("Cancel"), "StyledButton").first(), *text = shown(all, said, "QQuickText").first();
			const QRectF note = place(button).united(place(text)), stage = place(text->parentItem()->parentItem());
			if(!stage.contains(note) || note.intersects(place(bar)) || place(button).intersects(place(text)))
				std::printf("%s %dx%d: button %g,%g %gx%g text %g,%g %gx%g stage %g,%g %gx%g bar %g,%g %gx%g\n", layout, size.width(), size.height(),
					place(button).x(), place(button).y(), place(button).width(), place(button).height(), place(text).x(), place(text).y(),
					place(text).width(), place(text).height(), stage.x(), stage.y(), stage.width(), stage.height(), place(bar).x(), place(bar).y(),
					place(bar).width(), place(bar).height());
			CHECK(stage.contains(note) && !note.intersects(place(bar)) && !place(button).intersects(place(text)));
		}
	app->setProperty("streamLayout", "pip");
	window->resize(900, 560);
	settle();

	// One alone: the pointer hides over the game, and shows while there is a button to find.
	stream2->setProperty("sessionAddress", QString());
	set(stream2.data(), false, false);
	const auto pointer = [&]() {
		const QList<QQuickItem *> pictures = shown(all, QString(), "StreamVideo");
		CHECK_EQ(pictures.size(), qsizetype(1));
		for(QQuickItem *child : pictures.first()->childItems())
			if(child->inherits("QQuickMouseArea"))
				return child->property("cursorShape").toInt();
		return -1;
	};
	CHECK_EQ(pointer(), int(Qt::BlankCursor));
	set(stream.data(), false, true);
	CHECK_EQ(pointer(), int(Qt::ArrowCursor));

	// Back while the button had the keyboard: the game has it again.
	shown(all, QStringLiteral("Cancel"), "StyledButton").first()->forceActiveFocus();
	set(stream.data(), true, false);
	QKeyEvent key(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
	QCoreApplication::sendEvent(window, &key);
	CHECK_EQ(stream->property("lastKey").toInt(), int(Qt::Key_Return));

	// The question before rest mode: what the app says of that console's firmware is its warning, on a PS5.
	const std::function<QQuickItem *(QQuickItem *)> moon = [&moon](QQuickItem *from) -> QQuickItem * {
		if(from->property("iconName") == QLatin1String("moon"))
			return from;
		for(QQuickItem *child : from->childItems())
			if(QQuickItem *found = moon(child))
				return found;
		return nullptr;
	};
	QQuickItem *button = moon(all);
	CHECK(button);
	const auto question = [&](const char *address, bool ps5) {
		stream->setProperty("address", QString::fromLatin1(address));
		stream->setProperty("consolePs5", ps5);
		QMetaObject::invokeMethod(button, "clicked");
		settle();
		QObject *dialog = window->findChild<QObject *>(QStringLiteral("restDialog"));
		CHECK(dialog && dialog->property("visible").toBool()); // "opened" waits for its animation
		const QString body = dialog->property("body").toString();
		CHECK(body.startsWith(QStringLiteral("The session ends")));
		CHECK_EQ(body.contains(QStringLiteral("Close the game completely first")), ps5);
		QMetaObject::invokeMethod(dialog, "close");
		return dialog->property("warning").toString();
	};
	CHECK(question("192.0.2.10", true).isEmpty());
	CHECK(question("192.0.2.14", true) == QStringLiteral("Keep a backup of your saves."));
	CHECK(question("192.0.2.10", true).isEmpty());
	CHECK(question("192.0.2.14", false).isEmpty());
}

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
	QGuiApplication app(argc, argv);
	// The app's own letters: the system's may be wider.
	for(const char *weight : {"Regular", "Medium", "SemiBold", "Bold"})
		QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/Figtree-%1.ttf").arg(QLatin1String(weight)));
	return orbislink_test::runAll();
}
