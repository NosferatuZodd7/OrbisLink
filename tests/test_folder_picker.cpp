// SPDX-License-Identifier: AGPL-3.0-or-later
//
// "Move to…" (FtpFolderPicker.qml), closed: another console brings other folders
// at hand, and then the window gets another height. The rows of a list inside the
// layout of a closed popup stayed in that layout after they were deleted (Qt 6.4),
// and the app crashed there.
#include "test_support.h"

#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>

namespace {

constexpr const char *kApp = R"(import QtQml
QtObject {
	property var ftpShortcuts: ["/data/GoldHEN", "/data/pkg", "/data/GoldHEN/plugins"]
	function ftpListFolders(path) {}
	function ftpCreateFolder(path) {}
})";

constexpr const char *kWindow = R"(import QtQuick
import QtQuick.Controls
ApplicationWindow {
	visible: true
	width: 1280
	height: 600
	FtpFolderPicker { }
})";

} // namespace

ORBISLINK_TEST(another_console_and_then_a_lower_window)
{
	QQmlEngine engine;
	const auto make = [&engine](const char *qml) {
		QQmlComponent component(&engine);
		component.setData(qml, QUrl::fromLocalFile(QStringLiteral(ORBISLINK_QML_FOLDER "/TestWindow.qml")));
		QObject *made = component.create();
		if(!made)
			std::printf("%s\n", qPrintable(component.errorString()));
		CHECK(made);
		return made;
	};
	const auto settle = [] {
		for(int i = 0; i < 3; ++i)
		{
			QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
			QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // no loop runs here to do it
		}
	};
	const QScopedPointer<QObject> app(make(kApp));
	engine.rootContext()->setContextProperty(QStringLiteral("softwareRendering"), true);
	engine.rootContext()->setContextProperty(QStringLiteral("app"), app.data());
	const QScopedPointer<QObject> window(make(kWindow));
	settle();
	for(int height : { 560, 480, 600 })
	{
		app->setProperty("ftpShortcuts", QStringList { QStringLiteral("/data/etaHEN"), QString::number(height) });
		settle();
		window->setProperty("height", height);
		settle();
		CHECK_EQ(qobject_cast<QQuickWindow *>(window.data())->height(), height);
	}
}

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
	QGuiApplication app(argc, argv);
	return orbislink_test::runAll();
}
