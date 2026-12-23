// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/shadowmount_selftest.h"

#include "fake_ftp_server.h"
#include "fake_http_server.h"
#include "orbislink/common/log.h"
#include "orbislink/qt/shadowmount_controller.h"
#include "orbislink/queue/install_queue.h"
#include "orbislink/settings/settings_store.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTranslator>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <thread>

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

// Focus there, with its ring showing: Qt's own restore after a popup gives
// the focus back without the ring.
bool ringOn(QQuickItem *item)
{
	return item->hasActiveFocus() && item->property("visualFocus").toBool();
}

void key(QQuickWindow *window, Qt::Key which)
{
	QKeyEvent press(QEvent::KeyPress, which, Qt::NoModifier);
	QKeyEvent release(QEvent::KeyRelease, which, Qt::NoModifier);
	QCoreApplication::sendEvent(window, &press);
	QCoreApplication::sendEvent(window, &release);
}

std::string picture(uint16_t port, const char *name)
{
	return "<img src=\\\"http://127.0.0.1:" + std::to_string(port) + "/" + name + ".png\\\">";
}

} // namespace

void run(QQmlApplicationEngine &engine, ShadowMountController &controller)
{
	QObject *root = engine.rootObjects().isEmpty() ? nullptr : engine.rootObjects().first();
	QQuickWindow *window = qobject_cast<QQuickWindow *>(root);
	if(!window)
		return say(QStringLiteral("ShadowMountPlus page: no window"));

	// Whatever console-supplied text could make the window fetch lands here.
	test::FakeHttpServer pictures;
	pictures.setHandler([](const std::string &, const std::string &, const std::string &) {
		return test::FakeHttpServer::Answer();
	});
	pictures.start();
	const std::string name = "Jogo de Exemplo " + picture(pictures.port(), "name");
	const std::string version = "1.7 " + picture(pictures.port(), "version");
	const std::string marked = "/mnt/usb1/" + picture(pictures.port(), "drive");

	// A made-up PS5 with ShadowMountPlus 1.7 (the fields this app reads). Its
	// move answers late, and is then followed to the end by its job id.
	std::atomic<int> polls { -1 };
	test::FakeHttpServer console;
	console.setHandler([&](const std::string &, const std::string &path, const std::string &) {
		test::FakeHttpServer::Answer answer;
		if(path == "/api/v1/version")
			answer.body = R"({"status":0,"api_version":1,"shadowmount_version":")" + version
				+ R"(","capabilities":["list_games","mount_game","unmount_game","uninstall_game","move_game_source",)"
				  R"("storage_job_status","storage_job_cancel","storage_space","rescan"]})";
		else if(path == "/api/v1/games")
			answer.body = R"({"status":0,"games":[{"title_id":"PPSA00000","title_name":")" + name
				+ R"(","version":"01.000.000","platform":"ps5","source_type":"folder",)"
				  R"("path":"/mnt/usb0/homebrew/PPSA00000","mounted":false,"installed_pkg":false,)"
				  R"("can_uninstall":true,"can_manage_source":true}]})";
		else if(path == "/api/v1/storage")
			answer.body = R"({"status":0,"destinations":[{"path":"/mnt/usb0/homebrew","filesystem":"exfatfs",)"
						  R"("available_bytes":600000000000,"read_only":false},{"path":")" + marked
				+ R"(","filesystem":"exfatfs","available_bytes":1,"read_only":false},{"path":"/data/homebrew",)"
				  R"("filesystem":"ufs","available_bytes":390000000000,"read_only":false}]})";
		else if(path == "/api/v1/settings")
			answer.body = R"({"status":0,"api_enabled":true,"allow_lan_access":true,"scan_paths":[]})";
		else if(path == "/api/v1/games/move")
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(1200));
			polls = 0;
			answer.status = 202;
			answer.body = R"({"status":0,"job_id":7,"operation":"move","state":"preparing","active":true,)"
						  R"("title_id":"PPSA00000"})";
		}
		else if(path == "/api/v1/games/storage/status")
		{
			if(polls < 0)
				answer.body = R"({"status":0,"job_id":0,"state":"idle","active":false})";
			else
				answer.body = R"({"status":0,"job_id":7,"operation":"move","title_id":"PPSA00000","active":true,)"
							  R"("cancellable":true,"state":")"
					+ std::string(++polls < 3 ? "transferring" : "completed") + R"("})";
		}
		else
			answer.body = R"({"status":0})";
		return answer;
	});
	console.start();

	controller.useForSelftest(QStringLiteral("127.0.0.1"), console.port());
	QMetaObject::invokeMethod(root, "goTo", Q_ARG(QVariant, QVariant(QStringLiteral("shadowmount"))));
	waitFor([&controller]() { return controller.state() == QLatin1String("found") && !controller.busy(); }, 10000);
	settle();
	say(QStringLiteral("ShadowMountPlus page: %1, %2 game(s), %3 drive(s)")
			.arg(controller.state())
			.arg(controller.games().size())
			.arg(controller.destinations().size()));

	QObject *banner = visibleItem(window->contentItem(), QStringLiteral("smpLanBanner"));
	say(QStringLiteral("ShadowMountPlus network warning: %1").arg(QLatin1String(banner ? "shown" : "missing")));

	QObject *shown = visibleItem(window->contentItem(), QStringLiteral("smpGameName"));
	const bool plain = shown && shown->property("textFormat").toInt() == Qt::PlainText
		&& shown->property("text").toString().contains(QLatin1String("<img"));
	say(QStringLiteral("ShadowMountPlus game name and version: %1, %2 picture request(s)")
			.arg(QLatin1String(plain && controller.version().contains(QLatin1String("<img")) ? "plain text"
																							   : "not plain text"))
			.arg(pictures.connections()));

	// The drive box shows nothing chosen until a drive is picked (its model
	// came after its index), and its list is opened.
	QMetaObject::invokeMethod(root, "goTo", Q_ARG(QVariant, QVariant(QStringLiteral("shadowmount"))));
	QObject *view = nullptr;
	for(QObject *item : root->findChildren<QObject *>())
		if(item->objectName() == QLatin1String("smpDriveBox"))
			view = item;
	if(view)
	{
		QObject *page = view;
		while(page && !page->property("picked").isValid())
			page = page->parent();
		if(page)
			page->setProperty("tab", 1);
		settle();
		const int index = view->property("currentIndex").toInt();
		const QString chosen = page ? page->property("destination").toString() : QStringLiteral("?");
		say(QStringLiteral("ShadowMountPlus drive box: %1")
				.arg(QLatin1String(index < 0 && chosen.isEmpty() ? "nothing chosen" : "a drive shown but not chosen")));
		if(QObject *popup = view->property("popup").value<QObject *>())
		{
			QMetaObject::invokeMethod(popup, "open");
			settle();
			QMetaObject::invokeMethod(popup, "close");
		}
		if(page)
			page->setProperty("tab", 0);
		settle();
	}
	else
		say(QStringLiteral("ShadowMountPlus drive box: missing"));

	// Without `confirmed` the controller sends nothing, whatever the window does.
	const int before = console.requests();
	controller.uninstall(QStringLiteral("PPSA00000"), false);
	controller.move(QStringLiteral("PPSA00000"), QStringLiteral("/data/homebrew"), false);
	controller.mount(QStringLiteral("PPSA00000"), false);
	settle();
	say(QStringLiteral("ShadowMountPlus actions without confirmed: %1 sent").arg(console.requests() - before));

	QQuickItem *uninstall = visibleItem(window->contentItem(), QStringLiteral("smpUninstallButton"));
	QQuickItem *mount = visibleItem(window->contentItem(), QStringLiteral("smpMountButton"));
	QQuickItem *moveButton = visibleItem(window->contentItem(), QStringLiteral("smpMoveButton"));
	QObject *dialog = root->findChild<QObject *>(QStringLiteral("smpUninstallConfirm"));
	QObject *mountDialog = root->findChild<QObject *>(QStringLiteral("smpMountConfirm"));
	QObject *moveDialog = root->findChild<QObject *>(QStringLiteral("smpMoveConfirm"));
	QObject *moveMenu = root->findChild<QObject *>(QStringLiteral("smpMoveMenu"));
	QObject *accept = dialog ? dialog->findChild<QObject *>(QStringLiteral("confirmAccept")) : nullptr;
	QObject *cancel = dialog ? dialog->findChild<QObject *>(QStringLiteral("confirmCancel")) : nullptr;
	if(!uninstall || !mount || !moveButton || !dialog || !mountDialog || !moveDialog || !moveMenu || !accept || !cancel)
		return say(QStringLiteral("ShadowMountPlus uninstall: controls missing"));

	// The first mount asks, with the corruption warning, before anything is sent.
	QMetaObject::invokeMethod(mount, "clicked");
	settle();
	say(QStringLiteral("ShadowMountPlus first mount: %1, %2 sent")
			.arg(QLatin1String(mountDialog->property("visible").toBool()
							&& !mountDialog->property("warning").toString().isEmpty()
						? "asked first, with the warning"
						: "not asked"))
			.arg(console.hits("/api/v1/games/mount")));
	key(window, Qt::Key_Escape);
	settle();
	QMetaObject::invokeMethod(mount, "clicked");
	settle();
	if(QObject *yes = mountDialog->findChild<QObject *>(QStringLiteral("confirmAccept")))
		QMetaObject::invokeMethod(yes, "clicked");
	waitFor([&console]() { return console.hits("/api/v1/games/mount") > 0; }, 5000);
	waitFor([&controller]() { return !controller.busy(); }, 5000);
	settle();
	say(QStringLiteral("ShadowMountPlus mount after Confirm: %1 sent").arg(console.hits("/api/v1/games/mount")));

	uninstall->forceActiveFocus(Qt::TabFocusReason);
	QMetaObject::invokeMethod(uninstall, "clicked");
	settle();
	say(QStringLiteral("ShadowMountPlus uninstall question: %1, focus on %2")
			.arg(QLatin1String(dialog->property("visible").toBool() ? "open" : "closed"),
				QLatin1String(cancel->property("activeFocus").toBool() ? "Cancel" : "another control")));
	key(window, Qt::Key_Escape);
	settle();
	say(QStringLiteral("ShadowMountPlus uninstall after Esc: %1 sent, focus %2")
			.arg(console.hits("/api/v1/games/uninstall"))
			.arg(QLatin1String(ringOn(uninstall) ? "back on Uninstall" : "elsewhere")));

	// A move to the internal drive asks what an upload there asks; while its
	// request is on its way the console in use changes, and the move is
	// still followed once it is back.
	// The question opens from a menu item, which is gone once it closes: Esc
	// puts the keyboard back on Move.
	const auto askMove = [&]() {
		moveButton->forceActiveFocus(Qt::TabFocusReason);
		QMetaObject::invokeMethod(moveButton, "clicked");
		settle();
		QQuickItem *first = nullptr;
		QMetaObject::invokeMethod(moveMenu, "itemAt", Q_RETURN_ARG(QQuickItem *, first), Q_ARG(int, 0));
		const int drives = moveMenu->property("count").toInt();
		if(first)
			QMetaObject::invokeMethod(first, "triggered");
		settle();
		return drives;
	};
	say(QStringLiteral("ShadowMountPlus Move menu: %1 drive(s)").arg(askMove()));
	key(window, Qt::Key_Escape);
	settle();
	say(QStringLiteral("ShadowMountPlus move question after Esc: %1 sent, focus %2")
			.arg(console.hits("/api/v1/games/move"))
			.arg(QLatin1String(ringOn(moveButton) ? "back on Move" : "elsewhere")));
	askMove();
	QObject *consent = moveDialog->findChild<QObject *>(QStringLiteral("confirmConsent"));
	QObject *moveYes = moveDialog->findChild<QObject *>(QStringLiteral("confirmAccept"));
	const bool guarded = moveDialog->property("visible").toBool()
		&& !moveDialog->property("warning").toString().isEmpty() && moveYes && !moveYes->property("enabled").toBool();
	say(QStringLiteral("ShadowMountPlus move to the internal drive: %1")
			.arg(QLatin1String(guarded ? "warning shown, backup switch required" : "not guarded")));
	if(consent && moveYes)
	{
		consent->setProperty("checked", true);
		settle();
		QMetaObject::invokeMethod(moveYes, "clicked");
	}
	waitFor([&console]() { return console.hits("/api/v1/games/move") > 0; }, 3000);
	controller.useForSelftest(QStringLiteral("127.0.0.2"), console.port());
	waitFor([&polls]() { return polls >= 0; }, 5000);
	settle();
	controller.useForSelftest(QStringLiteral("127.0.0.1"), console.port());
	waitFor([&controller]() { return !controller.outcome().isEmpty(); }, 15000);
	settle();
	say(QStringLiteral("ShadowMountPlus move across a console switch: %1, %2 move request(s)")
			.arg(QLatin1String(controller.outcome().contains(QLatin1String("/data/homebrew")) && !controller.outcomeError()
						? "followed to the end"
						: "lost"))
			.arg(console.hits("/api/v1/games/move")));
	QObject *toast = root->findChild<QObject *>(QStringLiteral("toastText"));
	say(QStringLiteral("ShadowMountPlus notice: %1")
			.arg(QLatin1String(toast && toast->property("textFormat").toInt() == Qt::PlainText
						&& toast->property("text").toString().contains(QLatin1String("<img"))
					? "plain text"
					: "not plain text")));

	QMetaObject::invokeMethod(uninstall, "clicked");
	settle();
	QMetaObject::invokeMethod(accept, "clicked");
	waitFor([&console]() { return console.hits("/api/v1/games/uninstall") > 0; }, 5000);
	settle();
	say(QStringLiteral("ShadowMountPlus uninstall after Confirm: %1 sent, %2")
			.arg(console.hits("/api/v1/games/uninstall"))
			.arg(QString::fromStdString(console.lastBodyTo("/api/v1/games/uninstall"))));
	waitFor([&controller]() { return !controller.busy(); }, 5000);

	// The shared pieces any page puts console text in: a header, a menu row
	// and a drop-down list, given markup directly.
	const QString markup = QStringLiteral("<img src=\"http://127.0.0.1:%1/shared.png\">").arg(pictures.port());
	QQmlComponent shared(&engine);
	shared.setData(QStringLiteral("import QtQuick\nimport QtQuick.Controls.Basic\n"
								  "Item {\n property string markup\n width: 600; height: 400\n"
								  " PageHeader { title: markup; subtitle: markup; width: 600 }\n"
								  " StyledCombo { objectName: \"sharedCombo\"; y: 120; width: 300; model: [markup]; currentIndex: 0 }\n"
								  " Menu { objectName: \"sharedMenu\"; background: Rectangle {}\n"
								  "  StyledMenuItem { text: markup } }\n}\n")
					   .toUtf8(),
		// Beside Main.qml, wherever it was loaded from, so its pieces are the ones in use.
		QQmlEngine::contextForObject(root)->resolvedUrl(QUrl(QStringLiteral("SharedMarkupCheck.qml"))));
	std::unique_ptr<QObject> made(shared.create());
	if(auto *item = qobject_cast<QQuickItem *>(made.get()))
	{
		item->setProperty("markup", markup);
		item->setParentItem(window->contentItem());
		if(QObject *combo = item->findChild<QObject *>(QStringLiteral("sharedCombo")))
			if(QObject *popup = combo->property("popup").value<QObject *>())
				QMetaObject::invokeMethod(popup, "open");
		if(QObject *menu = item->findChild<QObject *>(QStringLiteral("sharedMenu")))
			QMetaObject::invokeMethod(menu, "open");
		settle();
		say(QStringLiteral("Shared text pieces given markup: shown"));
	}
	else
		say(QStringLiteral("Shared text pieces given markup: %1").arg(shared.errorString().trimmed()));
	say(QStringLiteral("ShadowMountPlus pictures fetched: %1").arg(pictures.connections()));
	made.reset();
	settle();

	// Pieces left in staging: found, asked about, Esc deletes nothing, Delete
	// takes only them.
	test::FakeFtpServer ftp;
	ftp.start();
	ftp.makeFolder("/data/orbislink/staging/aaaa1111");
	ftp.putFile("/data/orbislink/staging/aaaa1111/Jogo.ffpkg.orbislink-part", "x");
	ftp.putFile("/data/orbislink/staging/aaaa1111/notas.txt", "keep");
	controller.useFtpForSelftest(ftp.port());
	QObject *find = root->findChild<QObject *>(QStringLiteral("smpLeftoversFind"));
	QObject *drop = root->findChild<QObject *>(QStringLiteral("smpLeftoversDelete"));
	QObject *dropDialog = root->findChild<QObject *>(QStringLiteral("smpLeftoversConfirm"));
	QObject *dropYes = dropDialog ? dropDialog->findChild<QObject *>(QStringLiteral("confirmAccept")) : nullptr;
	if(find && drop && dropDialog && dropYes)
	{
		QMetaObject::invokeMethod(find, "clicked");
		waitFor([&controller]() { return controller.leftoversLooked() && !controller.busy(); }, 10000);
		settle();
		const int found = static_cast<int>(controller.leftovers().size());
		QMetaObject::invokeMethod(drop, "clicked");
		settle();
		const bool asked = dropDialog->property("visible").toBool();
		key(window, Qt::Key_Escape);
		settle();
		const bool kept = ftp.hasFile("/data/orbislink/staging/aaaa1111/Jogo.ffpkg.orbislink-part");
		QMetaObject::invokeMethod(drop, "clicked");
		settle();
		QMetaObject::invokeMethod(dropYes, "clicked");
		waitFor([&ftp]() { return !ftp.hasFile("/data/orbislink/staging/aaaa1111/Jogo.ffpkg.orbislink-part"); }, 10000);
		waitFor([&controller]() { return !controller.busy(); }, 10000);
		settle();
		say(QStringLiteral("ShadowMountPlus leftovers: %1 found, %2, %3 after Esc, %4 left after Delete, other files %5")
				.arg(found)
				.arg(QLatin1String(asked ? "asked first" : "not asked"),
					QLatin1String(kept ? "kept" : "deleted"))
				.arg(controller.leftovers().size())
				.arg(QLatin1String(ftp.hasFile("/data/orbislink/staging/aaaa1111/notas.txt") ? "kept" : "deleted")));
	}
	else
		say(QStringLiteral("ShadowMountPlus leftovers: controls missing"));
	ftp.stop();
	// A piece that became a task's between looking and deleting is refused;
	// the refusal reaches the page translated.
	{
		FtpClient none(FtpClient::Config {});
		const std::string refusal = removeLeftoverImageStaging(none, "/data/homebrew/Jogo.ffpkg", {}).message;
		QTranslator portuguese;
		const bool translated = portuguese.load(QStringLiteral(":/i18n/orbislink_pt_PT.qm"))
			&& !portuguese.translate("Messages", refusal.substr(0, refusal.find(": ")).c_str()).isEmpty();
		say(QStringLiteral("ShadowMountPlus leftovers refusal: %1")
				.arg(QLatin1String(translated ? "translated" : "not translated")));
	}

	// Settings' "Open ShadowMountPlus" keeps what was typed in Settings.
	QObject *settings = root->findChild<QObject *>(QStringLiteral("settingsDialog"));
	QObject *uploadDir = root->findChild<QObject *>(QStringLiteral("settingsUploadDir"));
	QObject *fromSettings = root->findChild<QObject *>(QStringLiteral("settingsOpenShadowMount"));
	if(settings && uploadDir && fromSettings)
	{
		QMetaObject::invokeMethod(root, "goTo", Q_ARG(QVariant, QVariant(QStringLiteral("games"))));
		QMetaObject::invokeMethod(settings, "loadValues");
		QMetaObject::invokeMethod(settings, "open");
		settle();
		Settings saved;
		const SettingsStore store(SettingsStore::defaultSettingsPath());
		store.load(&saved);
		// Differs from what is stored, also when the test runs again.
		const std::string typed = saved.ftpUploadDirectory == "/data/exemplo" ? "/data/exemplo2" : "/data/exemplo";
		uploadDir->setProperty("text", QString::fromStdString(typed));
		QMetaObject::invokeMethod(fromSettings, "clicked");
		settle();
		store.load(&saved);
		say(QStringLiteral("ShadowMountPlus from Settings: %1, %2, page %3")
				.arg(QLatin1String(saved.ftpUploadDirectory == typed ? "changes saved" : "changes lost"),
					QLatin1String(settings->property("visible").toBool() ? "Settings open" : "Settings closed"),
					root->property("view").toString()));
	}
	else
		say(QStringLiteral("ShadowMountPlus from Settings: controls missing"));
	console.stop();
	pictures.stop();
}

} // namespace orbislink::shadowmountselftest
