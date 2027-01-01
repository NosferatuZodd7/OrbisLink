// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Remote Play's stage (StreamArea.qml) while a lost connection comes back:
// what it says and its way out fit the small picture too, the mouse pointer is
// seen, and the keys go to the game again.
#include "test_support.h"

#include <QCursor>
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

	// The question before rest mode: what the app says of that console's firmware comes after the rest, on a PS5.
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
		for(QQuickItem *text : shown(all, QString(), "QQuickText"))
			if(text->property("text").toString().startsWith(QStringLiteral("The session ends")))
				return text->property("text").toString();
		return QString();
	};
	const QString warning = QStringLiteral("Keep a backup of your saves.");
	const QString before = question("192.0.2.10", true);
	CHECK(before.contains(QStringLiteral("Close the game completely first")) && !before.contains(warning));
	CHECK(question("192.0.2.14", true) == before + QStringLiteral("\n\n") + warning);
	CHECK(question("192.0.2.10", true) == before);
	CHECK(!question("192.0.2.14", false).contains(warning));
}

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
	QGuiApplication app(argc, argv);
	return orbislink_test::runAll();
}
