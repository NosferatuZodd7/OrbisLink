// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Connect NOVA's dialog (NovaConnectDialog.qml) with a made-up controller:
// its button says Cancel only while cancelling is possible, and closing the
// dialog, by that button or by Esc, asks for it.
#include "test_support.h"

#include <QGuiApplication>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickWindow>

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
	signal releaseAsked(string tag, string origin, string licence)
	function setupAvailable(ps5) { return true }
	function connectNova(id, address, port, lan, file) { busy = true; cancellable = true }
	function cancelSetup() { ++cancels }
})";

constexpr const char *kWindow = R"(import QtQuick
import QtQuick.Controls
ApplicationWindow {
	visible: true
	width: 1280
	height: 800
	property alias dialog: connectDialog
	NovaConnectDialog { id: connectDialog }
	function start() { connectDialog.start("connect", "", "192.0.2.10", false, 2121) }
	function send() { connectDialog.send() }
})";

void settle()
{
	for(int i = 0; i < 20; ++i)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
}

} // namespace

ORBISLINK_TEST(cancel_is_said_while_it_works_and_closing_asks_for_it)
{
	const QUrl folder = QUrl::fromLocalFile(QStringLiteral(NOVA_QML_DIR "/"));
	QQmlEngine engine;
	QQmlComponent fake(&engine);
	fake.setData(kNova, folder);
	QScopedPointer<QObject> nova(fake.create());
	CHECK(nova);
	engine.rootContext()->setContextProperty(QStringLiteral("nova"), nova.data());
	QQmlComponent component(&engine);
	component.setData(kWindow, folder.resolved(QUrl(QStringLiteral("TestWindow.qml"))));
	QScopedPointer<QObject> window(component.create());
	if(!window)
		std::printf("%s\n", qPrintable(component.errorString()));
	CHECK(window);
	QObject *dialog = window->property("dialog").value<QObject *>();
	QObject *button = dialog ? dialog->findChild<QObject *>(QStringLiteral("novaClose")) : nullptr;
	CHECK(button);
	const auto call = [](QObject *object, const char *function) {
		QMetaObject::invokeMethod(object, function);
		settle();
	};
	const auto label = [button]() { return button->property("text").toString(); };

	call(window.data(), "start");
	CHECK(label() == "Cancel");
	call(window.data(), "send");
	CHECK(label() == "Cancel");
	call(button, "clicked");
	CHECK(!dialog->property("visible").toBool());
	CHECK_EQ(nova->property("cancels").toInt(), 1);

	// Once the console is being changed there is nothing to cancel: "Close".
	call(window.data(), "start");
	call(window.data(), "send");
	nova->setProperty("cancellable", false);
	settle();
	CHECK(label() == "Close");
	nova->setProperty("cancellable", true);
	call(dialog, "close"); // as Esc and the header's button do
	CHECK_EQ(nova->property("cancels").toInt(), 2);
}

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
	QGuiApplication app(argc, argv);
	return orbislink_test::runAll();
}
