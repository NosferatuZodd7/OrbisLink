// SPDX-License-Identifier: AGPL-3.0-or-later
//
// NOVA in the window, with a made-up controller. Connect NOVA's dialog
// (NovaConnectDialog.qml): its button says Cancel only while cancelling is
// possible, and closing the dialog, by that button or by Esc, asks for it.
// NovaFunctions.qml: the free space is followed only while it is seen, and a
// reading changes its numbers in place. With NovaPairDialog.qml: the notices switch shows what is
// saved, and pairing again is explained before anything is asked of the console.
// Nothing is cut in either language, the console panel's buttons (ConsoleStatus.qml)
// stay inside it, and a Bridge's words are never read as rich text.
#include "test_support.h"

#include <QElapsedTimer>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTranslator>

#include <algorithm>
#include <functional>

namespace {

constexpr const char *kNova = R"(import QtQml
QtObject {
	property bool built: true
	property bool busy: false
	property bool cancellable: false
	property string setupAddress: ""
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
	signal runsAlready(int port, bool notices)
	signal settingsAsked()
	property string sentWith: "none"
	function setupAvailable(ps5) { return true }
	function connectNova(id, address, port, lan, file, notices, settings) { busy = true; cancellable = true; loadedForNotices = notices; sentWith = "connect " + settings }
	function removeNova(id, address, port, confirmed, settings) { busy = true; sentWith = "remove " + settings }
	function cancelSetup() { ++cancels }

	property bool loadedForNotices: false
	property bool on: false
	property bool granted: false
	property string spaceState: "ready"
	property string spaceNote: ""
	property string noticeState: "refused"
	property string noticeNote: "refused note"
	property string bridgeVersion: "0.1.0"
	property var disks: []
	property bool sendingNotice: false
	property string noticeMessage: ""
	property bool noticeMessageIsError: false
	property int watches: 0
	property int stops: 0
	property int pairings: 0
	property int pairingsForNotices: 0
	property int pairingsCancelled: 0
	signal loggedIn()
	function watchDisks(id, address, port) { ++watches }
	function stopDisks() { ++stops }
	function noticesOn(id, address) { return on }
	function noticesGranted(id, address) { return granted }
	function setNotices(id, address, wanted) { on = wanted; pairedConsoles = pairedConsoles.slice() }
	function sendTestNotice(id, address, port) { }
	function pairedWith(id, address) { return pairedConsoles.indexOf(address) >= 0 }
	function noticeBridge(id, address, port) {}
	function beginPairing(id, address, port, notices) { ++pairings; if (notices) ++pairingsForNotices; waitingForCode = true }
	function cancelPairing() { ++pairingsCancelled; waitingForCode = false }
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
	property var jailbreakNotes: ({})
	property var henVersions: ({})
	property var consoleSafety: ({})
	property bool consoleEnvBuilt: false
	property bool backgroundMotion: false
	property string backgroundAnimation: "off"
	function consoleStatusDetails() { return { freeSpace: [], titanCore: "" } }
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
	property alias pairDialog: pairDialog
	property alias functions: functions
	ConsoleStatus { id: status; width: 560 }
	NovaConnectDialog { id: connectDialog; onPairInstead: (port) => pairDialog.start(consoleId, address, port, notices) }
	NovaPairDialog { id: pairDialog }
	NovaFunctions {
		id: functions
		width: 600
		visible: false
		address: "192.0.2.10"
		port: 7710
		onPairAgain: pairDialog.startForNotices(consoleId, address, port)
		onLoadAgain: connectDialog.start("notices", consoleId, address, false, 2121)
	}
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

QVariant disk(const char *name, const char *state, double free = 0, double total = 0)
{
	return QVariantMap { { "disk", name }, { "state", state }, { "free", free }, { "total", total } };
}

// The items of that name under `root`, in their order.
QList<QQuickItem *> named(QObject *root, const char *name)
{
	QList<QQuickItem *> found, left { qobject_cast<QQuickItem *>(root) };
	while(!left.isEmpty())
	{
		QQuickItem *item = left.takeFirst();
		if(item->objectName() == QLatin1String(name))
			found << item;
		left << item->childItems();
	}
	return found;
}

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

// Settings that are not the ones last saved: what the person was doing goes on with the ones they choose, and not at all
// when they choose none.
ORBISLINK_TEST(which_of_novas_settings_stay_is_asked_and_what_was_being_done_goes_on)
{
	for(const bool removing : { false, true })
	{
		Window made;
		QObject *const nova = made.nova.data(), *const window = made.window.data(), *const dialog = window->property("dialog").value<QObject *>();
		QObject *const question = dialog->findChild<QObject *>(QStringLiteral("novaSettingsQuestion"));
		CHECK(question);
		const QString what = removing ? QStringLiteral("remove ") : QStringLiteral("connect ");
		call(window, "start");
		dialog->setProperty("mode", removing ? "remove" : "connect");
		call(window, "send");
		CHECK_EQ(nova->property("sentWith").toString().toStdString(), what.toStdString());
		for(const auto &[button, choice] : { std::pair("confirmCancel", ""), std::pair("confirmAccept", "keep"), std::pair("confirmOther", "saved") })
		{
			nova->setProperty("busy", false);
			nova->setProperty("sentWith", "nothing");
			call(nova, "settingsAsked");
			settle();
			CHECK(question->property("visible").toBool());
			CHECK_EQ(made.cutText().toStdString(), std::string());
			const QList<QQuickItem *> found = named(made.window->property("contentItem").value<QQuickItem *>()->window()->contentItem(), button);
			CHECK_EQ(found.size(), 1);
			call(found[0], "clicked");
			settle();
			CHECK(!question->property("visible").toBool());
			CHECK_EQ(nova->property("sentWith").toString().toStdString(), *choice ? (what + choice).toStdString() : std::string("nothing"));
		}
		CHECK(dialog->property("visible").toBool());
	}
}

// One NOVA for every app: Connect NOVA that finds it running goes on to the code, asked for once.
ORBISLINK_TEST(connect_nova_that_finds_it_running_asks_for_the_code_by_itself)
{
	Window made;
	QObject *const nova = made.nova.data(), *const window = made.window.data();
	QObject *const panel = window->property("panel").value<QObject *>();
	QObject *const connect = window->property("dialog").value<QObject *>(), *const pair = window->property("pairDialog").value<QObject *>();
	const auto found = [&](bool notices) {
		nova->setProperty("busy", false);
		nova->setProperty("cancellable", false);
		QMetaObject::invokeMethod(nova, "runsAlready", Q_ARG(int, 7710), Q_ARG(bool, notices));
		settle();
	};
	for(const bool notices : { false, true })
	{
		QMetaObject::invokeMethod(connect, "start", Q_ARG(QVariant, notices ? "notices" : "connect"), Q_ARG(QVariant, ""),
			Q_ARG(QVariant, "192.0.2.10"), Q_ARG(QVariant, false), Q_ARG(QVariant, 2121));
		settle();
		call(window, "send");
		const int before = nova->property("pairings").toInt();
		found(notices);
		CHECK(!connect->property("visible").toBool() && pair->property("visible").toBool());
		CHECK_EQ(nova->property("pairings").toInt(), before + 1);
		CHECK_EQ(nova->property("pairingsForNotices").toInt(), notices ? 1 : 0);
		CHECK_EQ(pair->property("address").toString().toStdString(), "192.0.2.10");
		CHECK_EQ(pair->property("port").toInt(), 7710);
		CHECK(!pair->property("explaining").toBool());
		call(pair, "close");
	}
	// The window closed meanwhile: nobody is there to read a code, so none is asked for.
	const int before = nova->property("pairings").toInt();
	call(window, "start");
	call(window, "send");
	call(connect, "close");
	found(false);
	CHECK_EQ(nova->property("pairings").toInt(), before);
	CHECK(!pair->property("visible").toBool());

	// The app's own page does it too, with its own two dialogs.
	QObject *own = nullptr;
	for(QObject *child : panel->findChildren<QObject *>())
		if(child->metaObject()->indexOfSignal("pairInstead(int)") >= 0)
			own = child;
	CHECK(own);
	const int forNotices = nova->property("pairingsForNotices").toInt();
	for(const bool notices : { false, true })
	{
		QMetaObject::invokeMethod(own, "start", Q_ARG(QVariant, notices ? "notices" : "connect"), Q_ARG(QVariant, ""),
			Q_ARG(QVariant, "192.0.2.10"), Q_ARG(QVariant, false), Q_ARG(QVariant, 2121));
		settle();
		found(notices);
		CHECK(!own->property("visible").toBool());
		CHECK_EQ(nova->property("pairings").toInt(), before + (notices ? 2 : 1));
		CHECK_EQ(nova->property("pairingsForNotices").toInt(), forNotices + (notices ? 1 : 0));
	}
}

ORBISLINK_TEST(the_card_reads_while_seen_and_pairing_again_is_explained_first)
{
	Window made;
	QObject *nova = made.nova.data(), *window = made.window.data(), *dialog = window->property("dialog").value<QObject *>();
	// The panel has a card of its own, out of the count.
	window->property("panel").value<QObject *>()->setProperty("visible", false);
	nova->setProperty("sessionAddress", "192.0.2.10");
	settle();

	// The NOVA card. Hidden, it asks for nothing; shown, until it, its window or the session is gone.
	QObject *card = window->property("functions").value<QObject *>();
	nova->setProperty("busy", false);
	nova->setProperty("cancellable", false);
	CHECK_EQ(nova->property("watches").toInt(), 0);
	card->setProperty("visible", true);
	settle();
	CHECK_EQ(nova->property("watches").toInt(), 1);
	const auto stopsAndStarts = [&](const std::function<void()> &gone, const std::function<void()> &back) {
		const int watches = nova->property("watches").toInt(), stops = nova->property("stops").toInt();
		gone();
		CHECK_EQ(nova->property("stops").toInt(), stops + 1);
		CHECK_EQ(nova->property("watches").toInt(), watches);
		back();
		CHECK_EQ(nova->property("watches").toInt(), watches + 1);
		CHECK_EQ(nova->property("stops").toInt(), stops + 1);
	};
	auto *seen = qobject_cast<QQuickWindow *>(window);
	stopsAndStarts([&]() { card->setProperty("visible", false); }, [&]() { card->setProperty("visible", true); });
	stopsAndStarts([&]() { seen->showMinimized(); }, [&]() { seen->showNormal(); });
	stopsAndStarts([&]() { seen->hide(); }, [&]() { seen->show(); });
	stopsAndStarts([&]() { nova->setProperty("sessionAddress", ""); },
		[&]() { nova->setProperty("sessionAddress", "192.0.2.10"); });
	stopsAndStarts([&]() { card->setProperty("address", "192.0.2.11"); },
		[&]() { card->setProperty("address", "192.0.2.10"); });
	nova->setProperty("disks", QVariantList { disk("internal", "space", 123456789012., 987654321098.),
		disk("external", "absent"), disk("usb0", "failed"), disk("usb1", "absent") });
	settle();
	QStringList lines;
	for(QQuickItem *line : named(card, "novaDisk"))
		if(line->isVisible())
			lines << line->property("label").toString() + ": " + line->property("value").toString();
	CHECK(lines == QStringList({ "Internal disk: 115.0 GB free of 919.8 GB", "External disk: not available",
		"USB drive (usb0): could not be read" }));

	// The switch, without the permission: back to off, and why before anything is asked.
	QObject *notices = card->findChild<QObject *>(QStringLiteral("novaNotices"));
	QObject *pairDialog = window->property("pairDialog").value<QObject *>();
	QObject *pairAgain = pairDialog->findChild<QObject *>(QStringLiteral("novaPairAgain"));
	CHECK(notices && pairAgain);
	const auto toggle = [&]() {
		notices->setProperty("checked", !notices->property("checked").toBool());
		call(notices, "toggled");
	};
	toggle();
	CHECK(!notices->property("checked").toBool() && !nova->property("on").toBool());
	CHECK(pairDialog->property("visible").toBool() && pairDialog->property("explaining").toBool());
	CHECK_EQ(nova->property("pairings").toInt(), 0);
	call(pairDialog, "close");
	CHECK_EQ(nova->property("pairings").toInt() + nova->property("pairingsCancelled").toInt(), 0);
	toggle();
	call(pairAgain, "clicked");
	CHECK_EQ(nova->property("pairingsForNotices").toInt(), 1);
	CHECK(!pairDialog->property("explaining").toBool() && !pairDialog->property("paired").toBool());
	call(pairDialog, "close");
	CHECK_EQ(nova->property("pairingsCancelled").toInt(), 1);
	CHECK(!notices->property("checked").toBool());

	// No NOVA running: it is loaded again, asking for them.
	card->setProperty("port", 0);
	nova->setProperty("sessionAddress", "");
	settle();
	toggle();
	CHECK(dialog->property("visible").toBool() && !notices->property("checked").toBool());
	call(window, "send");
	CHECK(nova->property("loadedForNotices").toBool());
	nova->setProperty("busy", false);
	call(dialog, "close");

	// With it, the switch is a switch.
	card->setProperty("port", 7710);
	nova->setProperty("sessionAddress", "192.0.2.10");
	nova->setProperty("noticeState", "ready");
	settle();
	toggle();
	CHECK(notices->property("checked").toBool() && nova->property("on").toBool());
	toggle();
	CHECK(!notices->property("checked").toBool() && !nova->property("on").toBool());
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

		// Logged in, with a disk, the notices on and a long answer to the test one.
		made.nova->setProperty("disks", QVariantList { QVariantMap { { "disk", "internal" }, { "state", "space" },
			{ "free", 9.9e14 }, { "total", 9.9e14 } }, QVariantMap { { "disk", "usb0" }, { "state", "failed" } } });
		made.nova->setProperty("sessionAddress", "192.0.2.10");
		made.nova->setProperty("on", true);
		made.nova->setProperty("noticeState", "ready");
		made.nova->setProperty("noticeMessage", QStringLiteral("answer ").repeated(30));
		settle();
		CHECK_EQ(made.cutText().toStdString(), "");
		const QList<QQuickItem *> all = made.shown("chip");
		CHECK(all.size() > buttons.size());
		for(const QQuickItem *button : all)
			CHECK(button->mapToItem(panel, QPointF(button->width(), 0)).x() <= panel->width());
		made.nova->setProperty("sessionAddress", "");
		settle();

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
	// How far it is, under the buttons: for the console it runs on, and no other's.
	made.nova->setProperty("setupAddress", "192.0.2.99");
	check(2);
	made.nova->setProperty("setupAddress", "192.0.2.10");
	check(3);
}

ORBISLINK_TEST(a_reading_changes_the_numbers_in_place)
{
	constexpr double gb = 1073741824.;
	const auto both = [&](double free) {
		return QVariantList { disk("internal", "space", free * gb, 395.2 * gb), disk("external", "absent"),
			disk("usb0", "absent") };
	};
	Window made;
	QObject *nova = made.nova.data();
	QQuickItem *card = made.window->property("functions").value<QQuickItem *>();
	made.app->setProperty("backgroundMotion", true);
	card->setProperty("visible", true);
	nova->setProperty("sessionAddress", "192.0.2.10");
	settle();
	const QList<QQuickItem *> lines = named(card, "novaDisk"), blocks = named(card, "novaSkeleton");
	QQuickItem *notices = named(card, "novaNotices").value(0);
	CHECK(lines.size() == 10 && blocks.size() == 10 && notices);
	const auto skeletons = [&]() {
		return std::count_if(blocks.begin(), blocks.end(), [](const QQuickItem *block) { return block->isVisible(); });
	};

	// The first reading: blocks where the two lines will be, as high as they are.
	CHECK_EQ(skeletons(), 2);
	CHECK(lines[0]->isVisible() && lines[1]->isVisible() && !lines[2]->isVisible());
	const qreal switchAt = notices->mapToScene(QPointF()).y();
	const QList<qreal> heights { lines[0]->height(), lines[1]->height() };
	CHECK(blocks[0]->height() > 8 && blocks[0]->height() == lines[0]->height());
	CHECK(QQmlProperty::read(blocks[0], "Accessible.name", qmlContext(blocks[0])).toString() == "Internal disk: reading…");
	nova->setProperty("disks", both(120.4));
	CHECK_EQ(skeletons(), 0);
	// Straight to the first number, not up from 0.
	CHECK(lines[0]->property("value").toString() == "120.4 GB free of 395.2 GB");
	settle();
	CHECK(heights == QList<qreal>({ lines[0]->height(), lines[1]->height() }));
	CHECK_EQ(notices->mapToScene(QPointF()).y(), switchAt);

	// The next ones: the same lines, no blocks, and the number goes softly to its new value.
	nova->setProperty("disks", both(20.4));
	CHECK(named(card, "novaDisk") == lines);
	CHECK_EQ(skeletons(), 0);
	CHECK(lines[0]->property("free").toDouble() > 100 * gb);
	const auto reaches = [](const std::function<bool()> &done) {
		QElapsedTimer timer;
		timer.start();
		while(!done() && timer.elapsed() < 10000)
			settle();
		return done();
	};
	CHECK(reaches([&]() { return lines[0]->property("value").toString() == "20.4 GB free of 395.2 GB"; }));

	// A USB drive opens its line and closes it, with its words in it until it is closed.
	QVariantList withUsb = both(20.4);
	withUsb[2] = disk("usb0", "space", 41.7 * gb, 58.6 * gb);
	nova->setProperty("disks", withUsb);
	CHECK(lines[2]->height() < 8);
	CHECK(reaches([&]() { return lines[2]->property("shown").toDouble() == 1; }));
	CHECK(lines[2]->height() > 8 && lines[2]->property("value").toString() == "41.7 GB free of 58.6 GB");
	nova->setProperty("disks", both(20.4));
	CHECK(lines[2]->isVisible() && lines[2]->height() > 8);
	CHECK(lines[2]->property("value").toString() == "41.7 GB free of 58.6 GB");
	CHECK(reaches([&]() { return !lines[2]->isVisible(); }));
	settle();
	CHECK_EQ(notices->mapToScene(QPointF()).y(), switchAt);

	// With a still background nothing moves here either.
	made.app->setProperty("backgroundMotion", false);
	nova->setProperty("disks", withUsb);
	CHECK(lines[2]->property("shown").toDouble() == 1);
	nova->setProperty("disks", both(300.1));
	CHECK(!lines[2]->isVisible());
	CHECK(lines[0]->property("value").toString() == "300.1 GB free of 395.2 GB");
	CHECK(named(card, "novaDisk") == lines);

	// Read no more, then again: not from the old number.
	made.app->setProperty("backgroundMotion", true);
	nova->setProperty("disks", QVariantList());
	CHECK_EQ(skeletons(), 2);
	nova->setProperty("disks", both(10));
	CHECK(lines[0]->property("value").toString() == "10.0 GB free of 395.2 GB");
}

ORBISLINK_TEST(the_storage_screen_note_is_for_a_ps4_only)
{
	for(const char *type : { "ps4", "ps5", "" })
	{
		Window made;
		made.app->setProperty("consoles", QVariantList { QVariantMap { { "address", "192.0.2.10" }, { "type", type },
			{ "hostId", "" } } });
		made.nova->setProperty("sessionAddress", "192.0.2.10");
		made.nova->setProperty("disks", QVariantList { disk("internal", "space", 9e9, 9e10), disk("external", "absent") });
		settle();
		const QList<QQuickItem *> notes = named(made.window->property("panel").value<QObject *>(), "novaPs4Note");
		CHECK_EQ(std::count_if(notes.begin(), notes.end(), [](const QQuickItem *note) { return note->isVisible(); }),
			type == std::string("ps4") ? 1 : 0);
	}
}

ORBISLINK_TEST(the_card_stops_reading_when_it_is_destroyed)
{
	Window made;
	QObject *nova = made.nova.data();
	nova->setProperty("sessionAddress", "192.0.2.10");
	settle();
	const int stops = nova->property("stops").toInt();
	delete made.window->property("panel").value<QQuickItem *>();
	CHECK_EQ(nova->property("stops").toInt(), stops + 1);
}

// The status is above the card: what it says moves nothing at once.
ORBISLINK_TEST(the_status_moves_the_card_softly_and_only_when_a_disk_comes_or_goes)
{
	constexpr double gb = 1073741824.;
	for(const bool portuguese : { false, true })
		for(const int width : { 560, 650 })
		{
			QTranslator translator;
			if(portuguese)
			{
				CHECK(translator.load(QStringLiteral(NOVA_QML_DIR "/../../translations/orbislink_pt_PT.qm")));
				QCoreApplication::installTranslator(&translator);
			}
			Window made;
			QObject *nova = made.nova.data();
			auto *window = qobject_cast<QQuickWindow *>(made.window.data());
			QQuickItem *panel = window->property("panel").value<QQuickItem *>();
			panel->setWidth(width);
			made.app->setProperty("backgroundMotion", true);
			nova->setProperty("sessionAddress", "192.0.2.10");
			settle();
			const QList<QQuickItem *> lines = named(panel, "novaDisk"), said = named(panel, "novaStatusDisk");
			CHECK(lines.size() == 10 && said.size() == 9);
			const auto y = [&]() { return lines[0]->mapToItem(panel, QPointF()).y(); };
			const auto shown = [&]() { return said[1]->property("shown").toDouble(); };
			// usb0's line is `shown` of its height open, and the card is that much lower.
			const auto follows = [&](double closed, double to) {
				CHECK(shown() == 1 - to);
				QElapsedTimer timer;
				timer.start();
				while(shown() != to && timer.elapsed() < 10000)
				{
					QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
					const double before = shown();
					window->grabWindow();
					const double line = said[1]->implicitHeight(), at = y() - closed;
					CHECK(at >= line * std::min(before, shown()) - 1 && at <= line * std::max(before, shown()) + 2);
				}
				CHECK(shown() == to);
				settle();
			};

			// The first numbers, in the place of "Reading…".
			const double reading = y();
			QVariantList disks { disk("internal", "space", 1111.1 * gb, 1862.6 * gb), disk("external", "absent"),
				disk("usb0", "absent") };
			nova->setProperty("disks", disks);
			settle();
			CHECK_EQ(y(), reading);
			// A number that moves, through wider and narrower digits.
			disks[0] = disk("internal", "space", 988.8 * gb, 1862.6 * gb);
			nova->setProperty("disks", disks);
			CHECK(lines[0]->property("free").toDouble() > 1000 * gb);
			QElapsedTimer timer;
			timer.start();
			while(lines[0]->property("free").toDouble() != 988.8 * gb && timer.elapsed() < 10000)
			{
				settle();
				CHECK_EQ(y(), reading);
			}
			CHECK(lines[0]->property("free").toDouble() == 988.8 * gb);
			disks[2] = disk("usb0", "space", 41.7 * gb, 58.6 * gb);
			nova->setProperty("disks", disks);
			follows(reading, 1);
			CHECK(y() > reading + 8);
			CHECK_EQ(said[1]->property("lineCount").toInt(), 1);
			disks[2] = disk("usb0", "absent");
			nova->setProperty("disks", disks);
			follows(reading, 0);
			CHECK_EQ(y(), reading);
			// Not read any more: the card stays where it is.
			nova->setProperty("disks", QVariantList { disk("internal", "failed"), disk("external", "failed") });
			settle();
			CHECK_EQ(y(), reading);
			// With a still background it opens at once.
			made.app->setProperty("backgroundMotion", false);
			disks[2] = disk("usb0", "space", 41.7 * gb, 58.6 * gb);
			nova->setProperty("disks", disks);
			CHECK(shown() == 1);
		}
}

ORBISLINK_TEST(the_status_says_the_free_space_as_nova_does)
{
	Window made;
	QObject *nova = made.nova.data();
	made.app->setProperty("backgroundMotion", true);
	// What the line "Free space" says, and its note.
	const auto said = [&]() {
		QStringList texts;
		const QList<QQuickItem *> all = made.shown("textFormat");
		for(const QQuickItem *text : all)
			if(text->property("text").toString() == "Free space")
				for(const QQuickItem *beside : text->parentItem()->childItems())
					for(const QQuickItem *value : beside->childItems())
						if(value->isVisible() && value->property("text").isValid())
							texts << value->property("text").toString();
		return texts;
	};
	const QStringList without { "not known: it is read through FTP" };
	CHECK(said() == without);
	nova->setProperty("sessionAddress", "192.0.2.10");
	settle();
	CHECK(said() == QStringList({ "Reading…", " " })); // the note's height, no words: it said nothing yet
	constexpr double gb = 1073741824.;
	QVariantList disks { disk("internal", "space", 120.4 * gb, 395.2 * gb), disk("external", "absent") };
	nova->setProperty("disks", disks);
	CHECK(said() == QStringList({ "120.4 GB free of 395.2 GB on the internal disk", "Said by NOVA" }));
	disks[0] = disk("internal", "space", 20.4 * gb, 395.2 * gb);
	disks << disk("usb0", "space", 41.7 * gb, 58.6 * gb);
	nova->setProperty("disks", disks);
	// While the number moves too, it is the card's.
	QElapsedTimer timer;
	timer.start();
	const QList<QQuickItem *> lines = named(made.window->property("panel").value<QObject *>(), "novaDisk");
	do
	{
		settle();
		QStringList now { lines[0]->property("value").toString() + " on the internal disk", "Said by NOVA" };
		if(said().size() == 3) // the USB drive's line has begun to open
			now.insert(1, "41.7 GB free of 58.6 GB on the USB drive (usb0)");
		CHECK(said() == now);
	} while((lines[0]->property("value").toString() != "20.4 GB free of 395.2 GB" || said().size() != 3)
		&& timer.elapsed() < 10000);
	CHECK(lines[0]->property("value").toString() == "20.4 GB free of 395.2 GB");
	CHECK_EQ(said().size(), qsizetype(3));
	// Only another disk is read: the internal one's line says what the card does.
	made.app->setProperty("backgroundMotion", false);
	disks[0] = disk("internal", "failed");
	nova->setProperty("disks", disks);
	CHECK(said() == QStringList({ "Internal disk: could not be read", "41.7 GB free of 58.6 GB on the USB drive (usb0)",
		"Said by NOVA" }));
	// None is read, turned off there, or no session: as without NOVA.
	nova->setProperty("disks", QVariantList { disk("internal", "failed"), disk("external", "failed") });
	CHECK(said() == QStringList({ without[0], " " }));
	nova->setProperty("disks", disks);
	nova->setProperty("disks", QVariantList());
	nova->setProperty("spaceState", "off");
	CHECK(said() == without);
	nova->setProperty("sessionAddress", "");
	CHECK(said() == without);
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
