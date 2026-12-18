// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/shadowmount_selftest.h"

#include "fake_http_server.h"
#include "orbislink/qt/shadowmount_controller.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <cstdio>
#include <functional>

namespace orbislink::shadowmountselftest {
namespace {

void say(const QString &line)
{
	fputs((line + QLatin1Char('\n')).toUtf8().constData(), stdout);
	fflush(stdout);
}

// Lets the window work until `done`, or for `ms` at most.
void waitFor(const std::function<bool()> &done, int ms)
{
	QElapsedTimer clock;
	clock.start();
	while(!done() && clock.elapsed() < ms)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

void settle()
{
	waitFor([]() { return false; }, 400);
}

// A list's rows are not QObject children of the window: the items' tree is walked.
QQuickItem *visibleItem(QQuickItem *item, const QString &name)
{
	if(!item || !item->isVisible())
		return nullptr;
	if(item->objectName() == name)
		return item;
	for(QQuickItem *child : item->childItems())
		if(QQuickItem *found = visibleItem(child, name))
			return found;
	return nullptr;
}

} // namespace

void run(QQmlApplicationEngine &engine, ShadowMountController &controller)
{
	QObject *root = engine.rootObjects().isEmpty() ? nullptr : engine.rootObjects().first();
	QQuickWindow *window = qobject_cast<QQuickWindow *>(root);
	if(!window)
		return say(QStringLiteral("ShadowMountPlus page: no window"));

	// Whatever a game's name could make the page fetch lands here.
	test::FakeHttpServer pictures;
	pictures.setHandler([](const std::string &, const std::string &, const std::string &) {
		return test::FakeHttpServer::Answer();
	});
	pictures.start();
	const std::string name = "Jogo de Exemplo <img src=\\\"http://127.0.0.1:" + std::to_string(pictures.port())
		+ "/x.png\\\">";
	// A made-up PS5 with ShadowMountPlus 1.7 (the fields this app reads).
	test::FakeHttpServer console;
	console.setHandler([name](const std::string &, const std::string &path, const std::string &) {
		test::FakeHttpServer::Answer answer;
		if(path == "/api/v1/version")
			answer.body = R"({"status":0,"api_version":1,"version":"1.7","capabilities":["list_games","mount_game",)"
						  R"("unmount_game","uninstall_game","move_game_source","storage_job_status","storage_job_cancel",)"
						  R"("storage_space","rescan"]})";
		else if(path == "/api/v1/games")
			answer.body = R"({"status":0,"games":[{"title_id":"PPSA00000","title_name":")" + name
				+ R"(","version":"01.000.000","platform":"ps5","source_type":"folder",)"
				  R"("path":"/mnt/usb0/homebrew/PPSA00000","mounted":false,"installed_pkg":false,)"
				  R"("can_uninstall":true,"can_manage_source":true}]})";
		else if(path == "/api/v1/storage")
			answer.body = R"({"status":0,"destinations":[{"path":"/mnt/usb0/homebrew","filesystem":"exfatfs",)"
						  R"("available_bytes":600000000000,"read_only":false},{"path":"/data/homebrew",)"
						  R"("filesystem":"ufs","available_bytes":390000000000,"read_only":false}]})";
		else if(path == "/api/v1/settings")
			answer.body = R"({"status":0,"api_enabled":true,"allow_lan_access":true,"scan_paths":[]})";
		else if(path == "/api/v1/games/storage/status")
			answer.body = R"({"status":0,"job_id":0,"state":"idle","active":false})";
		else
			answer.body = R"({"status":0})";
		return answer;
	});
	console.start();

	controller.useForSelftest(QStringLiteral("127.0.0.1"), console.port());
	QMetaObject::invokeMethod(root, "goTo", Q_ARG(QVariant, QVariant(QStringLiteral("shadowmount"))));
	waitFor([&controller]() { return controller.state() == QLatin1String("found") && !controller.busy(); }, 10000);
	settle();
	say(QStringLiteral("ShadowMountPlus page: %1, %2 game(s)").arg(controller.state()).arg(controller.games().size()));

	QObject *banner = visibleItem(window->contentItem(), QStringLiteral("smpLanBanner"));
	say(QStringLiteral("ShadowMountPlus network warning: %1").arg(QLatin1String(banner ? "shown" : "missing")));

	QObject *shown = visibleItem(window->contentItem(), QStringLiteral("smpGameName"));
	const bool plain = shown && shown->property("textFormat").toInt() == Qt::PlainText
		&& shown->property("text").toString().contains(QLatin1String("<img"));
	say(QStringLiteral("ShadowMountPlus game name: %1, %2 picture request(s)")
			.arg(QLatin1String(plain ? "plain text" : "not plain text"))
			.arg(pictures.connections()));

	QObject *uninstall = visibleItem(window->contentItem(), QStringLiteral("smpUninstallButton"));
	QObject *dialog = root->findChild<QObject *>(QStringLiteral("smpUninstallConfirm"));
	QObject *accept = dialog ? dialog->findChild<QObject *>(QStringLiteral("confirmAccept")) : nullptr;
	QObject *cancel = dialog ? dialog->findChild<QObject *>(QStringLiteral("confirmCancel")) : nullptr;
	if(!uninstall || !dialog || !accept || !cancel)
		return say(QStringLiteral("ShadowMountPlus uninstall: controls missing"));
	QMetaObject::invokeMethod(uninstall, "clicked");
	settle();
	say(QStringLiteral("ShadowMountPlus uninstall question: %1, focus on %2")
			.arg(QLatin1String(dialog->property("visible").toBool() ? "open" : "closed"),
				QLatin1String(cancel->property("activeFocus").toBool() ? "Cancel" : "another control")));
	QKeyEvent press(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
	QKeyEvent release(QEvent::KeyRelease, Qt::Key_Escape, Qt::NoModifier);
	QCoreApplication::sendEvent(window, &press);
	QCoreApplication::sendEvent(window, &release);
	settle();
	say(QStringLiteral("ShadowMountPlus uninstall after Esc: %1 sent").arg(console.hits("/api/v1/games/uninstall")));

	QMetaObject::invokeMethod(uninstall, "clicked");
	settle();
	QMetaObject::invokeMethod(accept, "clicked");
	waitFor([&console]() { return console.hits("/api/v1/games/uninstall") > 0; }, 5000);
	settle();
	say(QStringLiteral("ShadowMountPlus uninstall after Confirm: %1 sent, %2")
			.arg(console.hits("/api/v1/games/uninstall"))
			.arg(QString::fromStdString(console.lastBodyTo("/api/v1/games/uninstall"))));
	waitFor([&controller]() { return !controller.busy(); }, 5000);
	console.stop();
	pictures.stop();
}

} // namespace orbislink::shadowmountselftest
