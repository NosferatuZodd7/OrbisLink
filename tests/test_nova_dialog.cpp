// SPDX-License-Identifier: AGPL-3.0-or-later
//
// NOVA in the window, with a made-up controller. Connect NOVA's dialog
// (NovaConnectDialog.qml): its button says Cancel only while cancelling is
// possible, and closing the dialog, by that button or by Esc, asks for it.
// NovaView.qml, NOVA's page: its one button does what the controller's word for
// the state asks, the cable rests while nobody can see it, and nothing is
// asked on a timer. The free space is followed only while it is seen, and a
// reading changes its numbers in place. With NovaPairDialog.qml: the switches show
// what is saved, and pairing again is explained before anything is asked of the
// console. Nothing is cut in either language, the page's buttons stay inside it,
// and a Bridge's words are never read as rich text. ConsoleStatus.qml says the
// same state in a line. PrepareDialog.qml: each of the two answers, PS4 and PS5,
// is the one that is saved, and the console is followed only while it is open.
#include "test_support.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QKeyEvent>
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
	property string message: ""
	property bool messageIsError: false
	property string origin: "https://github.com/example/nova"
	property string licence: "GPL-3.0-or-later"
	property bool agreed: false // the one yes of the console in use
	function sendAgreed(id, address) { return agreed }
	property int cancels: 0
	property var pairedConsoles: ["192.0.2.10"]
	property string sessionAddress: ""
	property var capabilities: []
	property var grantedScopes: []
	property bool waitingForCode: false
	signal changed()
	signal setupEnded(string message, bool error)
	signal runsAlready(int port, bool notices)
	signal settingsAsked(bool functions)
	signal replaceAsked()
	property bool whileInUse: false
	property string sentWith: "none"
	function setupAvailable(ps5) { return true }
	function connectNova(id, address, port, yes, file, notices, settings, remotePlay, inUse) { whileInUse = inUse; ask("connect " + port + (yes ? " yes" : "")); busy = true; cancellable = true; loadedForNotices = notices; sentWith = "connect " + settings }
	function removeNova(id, address, port, confirmed, settings) { ask("remove " + port + " " + confirmed); busy = true; sentWith = "remove " + settings }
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
	property bool space: true
	property bool waits: false
	property string chosen: ""
	property var log: []
	property string logNote: ""
	// What NovaPanel decided, and everything that was started.
	property var word: ({ state: "silent", action: "connect", orReconnect: true })
	property var asked: []
	function ask(what) { asked = asked.concat([what]) }
	function panel(id, address, port, release, version) { return word }
	function functionOn(id, address, notices) { return notices ? on : space }
	function functionsWait(id, address) { return waits }
	function chooseFunctions(id, address, ftpPort, port, wantSpace, wantNotices, settings) {
		chosen = [address, ftpPort, port, wantSpace, wantNotices].join(" ") + (settings ? " " + settings : "")
		space = wantSpace
		on = wantNotices
		pairedConsoles = pairedConsoles.slice()
	}
	function checkNewest(id, address, now) { ask(now ? "newest now" : "newest") }
	function refresh(id, address, port) { ask("refresh " + port) }
	function reconnectNova(id, address, ftpPort, settings) { ask("reconnect " + ftpPort + (settings ? " " + settings : "")) }
	function readLog(id, address, port) { ask("log " + port) }
	function forget(id, address) { ask("forget") }
	function sendTestNotice(id, address, port) { }
	property string about: "" // whose the message is: "" for any console
	function saidOf(id, address) { return about === "" || about === address }
	function pairedWith(id, address) { return pairedConsoles.indexOf(address) >= 0 }
	function noticeBridge(id, address, port) {}
	property string sensorsState: ""
	property var sensors: ({})
	property string powerState: ""
	property string installsState: ""
	signal toolboxAsked()
	signal sensorsRead()
	function controlWaits(id, address) { return false }
	function toolboxWanted(id, address) { return true }
	function beginPairing(id, address, port, notices) { ++pairings; if (notices) ++pairingsForNotices; waitingForCode = true }
	function cancelPairing() { ++pairingsCancelled; waitingForCode = false }
})";

// What it does to the console (NovaConsoleController).
constexpr const char *kNovaConsole = R"(import QtQml
QtObject {
	property var installs: []
	property bool installsPaused: false
	property bool installsKnown: false
	property bool installsBusy: false
	property string installsNote: ""
	property string powerAddress: ""
	property bool powerBusy: false
	property string powerMessage: ""
	property bool powerFailed: false
	property var before: ({ blocked: "", installing: "" })
	property var asked: []
	function ask(what) { asked = asked.concat([what]) }
	function watchInstalls(id, address, port) { ask("watch " + port) }
	function stopInstalls() { ask("stop") }
	function queueAction(action, id) { ask(action + (id ? " " + id : "")) }
	function beforePower(address) { return before }
	function power(id, address, port, restart) { ask((restart ? "restart " : "off ") + address) }
})";

// A paired PS4 that does not answer.
constexpr const char *kApp = R"(import QtQml
QtObject {
	property string consoleAddress: "192.0.2.10"
	property var consoles: [{ address: "192.0.2.10", name: "PS4 Sala", type: "ps4", hostId: "" }]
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
	property bool showTechnicalDetails: false
	property string backgroundAnimation: "off"
	property var details: ({ freeSpace: [], titanCore: "", ftpPort: 2121 })
	function consoleStatusDetails() { return details }
	function consoleProviders() { return [] }
	function firmwareAdvice() { return ({}) }
	property bool updates: true
	function settingsMap() { return ({ checkForUpdates: updates }) }
})";

constexpr const char *kWindow = R"(import QtQuick
import QtQuick.Controls
ApplicationWindow {
	id: window
	visible: true
	width: 900
	height: 560
	property alias state: novaState
	property alias page: page
	property alias panel: status
	property string went: ""
	property QtObject prepareDialog: QtObject { property bool opened: false }
	function goTo(name) { went = name }
	// As the app's window does (Main.qml): the one Motion setting, and NOVA's state, read once.
	Binding { target: Theme; property: "motion"; value: app.backgroundAnimation === "on" ? "full" : app.backgroundAnimation }
	NovaState { id: novaState }
	NovaView { id: page; width: 660; height: 560 }
	ConsoleStatus { id: status; visible: false; width: 560 }
	function start() { page.connect() }
})";

// What "Prepare the console" reads and calls besides.
constexpr const char *kPrepareApp = R"(import QtQml
QtObject {
	property string consoleAddress: "192.0.2.10"
	property string consoleName: "Sala"
	property var consoles: [{ address: "192.0.2.10", name: "Sala", type: "ps5", hostId: "", active: true }]
	property string ftpState: "available"
	property string installerState: "unavailable"
	property string remotePlayState: "unavailable"
	property string consoleFirmware: ""
	property var ftpReachable: ({})
	property var ftpSpace: ({})
	property var jailbreaks: ({})
	property string backgroundAnimation: "off"
	property string streamAccountId: ""
	property var accounts: []
	property string said: ""
	property int looks: 0
	function setConsoleKind(address, ps5) { said = address + (ps5 ? " ps5" : " ps4") }
	function lookAgain() { ++looks }
	function consoleStatusDetails() { return ({ freeSpace: [], titanCore: "", ftpPort: 2121 }) }
	function settingsMap() { return ({ firstRunDone: true }) }
	function applySettings(change) { }
})";

constexpr const char *kPrepare = R"(import QtQml
QtObject {
	property var lines: [{ id: "console", title: "Sala", state: "ready", stateText: "Ready", text: "PS5", action: "change", actionText: "Change…", byPerson: true }]
	property string step: ""
	property string message: ""
	property string next: ""
	property var users: []
	property int user: -1
	function installerPort() { return 9090 }
	function giveUp() { }
})";

constexpr const char *kPrepareWindow = R"(import QtQuick
import QtQuick.Controls
ApplicationWindow {
	id: window
	visible: true
	width: 900
	height: 600
	property alias screen: screen
	Binding { target: Theme; property: "motion"; value: "off" }
	NovaState { id: novaState }
	PrepareDialog { id: screen }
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
	// A QML function with an argument left out is only found with it: undefined, as from QML.
	if(object->metaObject()->indexOfMethod((QByteArray(function) + "(QVariant)").constData()) >= 0)
		QMetaObject::invokeMethod(object, function, Q_ARG(QVariant, QVariant()));
	else
		QMetaObject::invokeMethod(object, function);
	settle();
}

// The window, with the made-up controllers.
struct Window
{
	QQmlEngine engine;
	QScopedPointer<QObject> nova, console, app, window;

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
		console.reset(make(kNovaConsole));
		app.reset(make(kApp));
		// As main.cpp: Qt's Shape can crash in the software renderer.
		engine.rootContext()->setContextProperty(QStringLiteral("softwareRendering"), true);
		engine.rootContext()->setContextProperty(QStringLiteral("nova"), nova.data());
		engine.rootContext()->setContextProperty(QStringLiteral("novaConsole"), console.data());
		engine.rootContext()->setContextProperty(QStringLiteral("app"), app.data());
		window.reset(make(kWindow));
		page()->setProperty("chosenTab", 1); // the connection's, which most tests are about
		settle();
	}
	void call(const char *function) { ::call(window.data(), function); }
	QQuickItem *page() const { return window->property("page").value<QQuickItem *>(); }
	// The page's own dialog of that type.
	QObject *dialog(const char *type) const
	{
		for(QObject *made : page()->findChildren<QObject *>())
			if(QByteArray(made->metaObject()->className()).startsWith(type))
				return made;
		orbislink_test::failCheck(type, __FILE__, __LINE__, "not on the page");
		return nullptr;
	}
	// What the controller says of the console in use, and where NOVA answers (0: it does not).
	void says(const char *state, const char *action, int port, const QVariantMap &more = {})
	{
		QVariantMap word { { "state", state }, { "action", action } };
		word.insert(more);
		nova->setProperty("word", word);
		app->setProperty("details", QVariantMap { { "freeSpace", QVariantList() }, { "titanCore", "" },
			{ "ftpPort", 2121 }, { "novaPort", port } });
		nova->setProperty("busy", qstrcmp(state, "busy") == 0);
		nova->setProperty("pairedConsoles", nova->property("pairedConsoles"));
		QMetaObject::invokeMethod(app.data(), "consolesChanged"); // the panel is read again
		settle();
	}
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
	QObject *dialog = made.dialog("NovaConnectDialog");
	QObject *button = dialog ? dialog->findChild<QObject *>(QStringLiteral("novaClose")) : nullptr;
	CHECK(button);
	const auto label = [button]() { return button->property("text").toString(); };

	call(window, "start");
	CHECK(label() == "Cancel");
	call(dialog, "send");
	CHECK(label() == "Cancel");
	call(button, "clicked");
	CHECK(!dialog->property("visible").toBool());
	CHECK_EQ(nova->property("cancels").toInt(), 1);

	// Once the console is being changed there is nothing to cancel: "Close".
	call(window, "start");
	call(dialog, "send");
	nova->setProperty("cancellable", false);
	settle();
	CHECK(label() == "Close");
	nova->setProperty("cancellable", true);
	call(dialog, "close"); // as Esc and the header's button do
	CHECK_EQ(nova->property("cancels").toInt(), 2);
}

namespace {

void settingsAsked(QObject *nova, bool functions)
{
	QMetaObject::invokeMethod(nova, "settingsAsked", Q_ARG(bool, functions));
	settle();
}

} // namespace

// Settings that are not the ones last saved: what the person was doing goes on with the ones they choose, and not at all
// when they choose none.
ORBISLINK_TEST(which_of_novas_settings_stay_is_asked_and_what_was_being_done_goes_on)
{
	for(const bool removing : { false, true })
	{
		Window made;
		QObject *const nova = made.nova.data(), *const window = made.window.data(), *const dialog = made.dialog("NovaConnectDialog");
		QObject *const question = dialog->findChild<QObject *>(QStringLiteral("novaSettingsQuestion"));
		CHECK(question);
		const QString what = removing ? QStringLiteral("remove ") : QStringLiteral("connect ");
		call(window, "start");
		dialog->setProperty("mode", removing ? "remove" : "connect");
		settingsAsked(nova, false); // not from here: nothing was sent yet
		CHECK(!question->property("visible").toBool());
		call(dialog, "send");
		CHECK_EQ(nova->property("sentWith").toString().toStdString(), what.toStdString());
		for(const auto &[button, choice] : { std::pair("", ""), std::pair("confirmAccept", "keep"), std::pair("confirmOther", "saved") })
		{
			nova->setProperty("busy", false);
			nova->setProperty("sentWith", "nothing");
			settingsAsked(nova, false);
			CHECK(question->property("visible").toBool());
			CHECK_EQ(made.cutText().toStdString(), std::string());
			QQuickItem *const all = made.window->property("contentItem").value<QQuickItem *>()->window()->contentItem();
			for(QQuickItem *cancel : named(all, "confirmCancel")) // two answers, and the corner or Esc for none
				CHECK(!cancel->isVisible());
			// Each answer writes over something: Enter on what has the keys at first gives neither.
			CHECK(question->property("firstButton").value<QQuickItem *>()->hasActiveFocus());
			for(const char *answer : { "confirmAccept", "confirmOther" })
				for(QQuickItem *one : named(all, answer))
					CHECK(!one->hasActiveFocus());
			const QList<QQuickItem *> found = named(all, button);
			if(*button)
				CHECK_EQ(found.size(), 1);
			call(*button ? static_cast<QObject *>(found[0]) : question, *button ? "clicked" : "close");
			settle();
			CHECK(!question->property("visible").toBool());
			CHECK_EQ(nova->property("sentWith").toString().toStdString(), *choice ? (what + choice).toStdString() : std::string("nothing"));
		}
		CHECK(dialog->property("visible").toBool());
	}
}

// With Remote Play on, an older NOVA is replaced only once that was said yes to, and the next Send asks again.
ORBISLINK_TEST(replacing_nova_during_a_session_is_asked_first)
{
	Window made;
	QObject *const nova = made.nova.data(), *const dialog = made.dialog("NovaConnectDialog");
	QObject *const question = dialog->findChild<QObject *>(QStringLiteral("novaReplaceQuestion"));
	CHECK(question);
	const auto asks = [&]() {
		QMetaObject::invokeMethod(nova, "replaceAsked");
		settle();
		return question->property("visible").toBool();
	};
	CHECK(!asks()); // no window sent anything
	nova->setProperty("agreed", true);
	for(int i = 0; i < 2; ++i)
	{
		made.call("start");
		CHECK(!nova->property("whileInUse").toBool());
		nova->setProperty("busy", false);
		CHECK(asks());
		CHECK_EQ(made.cutText().toStdString(), std::string());
		const int sent = nova->property("asked").toStringList().size();
		call(question, "close");
		CHECK_EQ(nova->property("asked").toStringList().size(), sent);
		CHECK(asks());
		QMetaObject::invokeMethod(question, "confirmed", Q_ARG(QVariant, QVariant()));
		call(question, "close");
		settle();
		CHECK(nova->property("whileInUse").toBool());
		CHECK_EQ(nova->property("asked").toStringList().size(), sent + 1);
		call(dialog, "close");
		nova->setProperty("busy", false);
	}
}

// The same question for what the page does with no dialog open: Reconnect, and the choices, whose write can wait for a login.
ORBISLINK_TEST(the_page_asks_which_settings_stay_for_reconnect_and_for_its_choices)
{
	Window made;
	QObject *const nova = made.nova.data(), *const dialog = made.dialog("NovaConnectDialog");
	QObject *const question = dialog->findChild<QObject *>(QStringLiteral("novaSettingsQuestion"));
	QQuickItem *const page = made.page();
	const auto asks = [&]() { return question->property("visible").toBool(); };
	const auto press = [&](const char *button) {
		const QList<QQuickItem *> found = named(qobject_cast<QQuickWindow *>(made.window.data())->contentItem(), button);
		CHECK_EQ(found.size(), 1);
		call(found[0], "clicked");
		CHECK(!asks() && !dialog->property("visible").toBool());
	};
	nova->setProperty("message", "They differ.");
	nova->setProperty("messageIsError", true);

	made.says("silent", "connect", 0, { { "orReconnect", true } });
	settingsAsked(nova, false); // of a Connect whose window was closed
	CHECK(!asks());
	call(named(page, "novaReconnect").value(0), "clicked");
	settingsAsked(nova, false);
	CHECK(asks());
	CHECK_EQ(made.cutText().toStdString(), std::string());
	press("confirmAccept");
	CHECK(nova->property("asked").toStringList().contains("reconnect 2121 keep"));

	// Another page is on the screen: asked once this one is.
	made.says("on", "check", 7710);
	page->setVisible(false);
	settingsAsked(nova, true);
	CHECK(!asks());
	page->setVisible(true);
	settle();
	CHECK(asks());
	press("confirmOther");
	CHECK(nova->property("chosen").toString() == "192.0.2.10 2121 7710 true false saved");
	// None chosen, and then something else was said meanwhile.
	settingsAsked(nova, true);
	nova->setProperty("chosen", "");
	call(question, "close");
	settle();
	page->setVisible(false);
	settingsAsked(nova, true);
	nova->setProperty("message", "Paired.");
	page->setVisible(true);
	settle();
	CHECK(!asks() && nova->property("chosen").toString().isEmpty());
}

// One NOVA for every app: Connect NOVA that finds it running goes on to the code, asked for once.
ORBISLINK_TEST(connect_nova_that_finds_it_running_asks_for_the_code_by_itself)
{
	Window made;
	QObject *const nova = made.nova.data();
	QObject *const connect = made.dialog("NovaConnectDialog"), *const pair = made.dialog("NovaPairDialog");
	const auto start = [&](const char *mode) {
		QMetaObject::invokeMethod(connect, "start", Q_ARG(QVariant, mode), Q_ARG(QVariant, ""),
			Q_ARG(QVariant, "192.0.2.10"), Q_ARG(QVariant, false), Q_ARG(QVariant, 2121), Q_ARG(QVariant, false), Q_ARG(QVariant, false));
		settle();
		call(connect, "send");
	};
	const auto found = [&](bool notices) {
		nova->setProperty("busy", false);
		nova->setProperty("cancellable", false);
		QMetaObject::invokeMethod(nova, "runsAlready", Q_ARG(int, 7710), Q_ARG(bool, notices));
		settle();
	};
	// The first time, without and with the notices chosen before connecting; and paired without their permission.
	int asked = 0, askedForNotices = 0;
	for(const auto &[mode, notices] : { std::pair("connect", false), std::pair("connect", true), std::pair("notices", true) })
	{
		start(mode);
		found(notices);
		CHECK(!connect->property("visible").toBool() && pair->property("visible").toBool());
		CHECK_EQ(nova->property("pairings").toInt(), ++asked);
		CHECK_EQ(nova->property("pairingsForNotices").toInt(), askedForNotices += notices);
		CHECK_EQ(pair->property("address").toString().toStdString(), "192.0.2.10");
		CHECK_EQ(pair->property("port").toInt(), 7710);
		CHECK(!pair->property("explaining").toBool());

		// The console asks to wait: said, and nothing is asked again before the person does.
		nova->setProperty("waitingForCode", false);
		nova->setProperty("message", "wait");
		nova->setProperty("messageIsError", true);
		QMetaObject::invokeMethod(nova, "changed");
		settle();
		CHECK_EQ(nova->property("pairings").toInt(), asked);
		nova->setProperty("message", "");
		nova->setProperty("messageIsError", false);
		call(pair, "close");
	}
	// The window closed meanwhile: nobody is there to read a code, so none is asked for.
	start("connect");
	call(connect, "close");
	found(false);
	CHECK_EQ(nova->property("pairings").toInt(), asked);
	CHECK(!pair->property("visible").toBool());
}

ORBISLINK_TEST(the_page_reads_while_seen_and_pairing_again_is_explained_first)
{
	Window made;
	QObject *nova = made.nova.data(), *window = made.window.data(), *dialog = made.dialog("NovaConnectDialog");
	// Hidden, it asks for nothing; shown, until it, its window or the session is gone.
	QObject *card = made.page();
	card->setProperty("visible", false);
	made.says("on", "check", 7710);
	nova->setProperty("sessionAddress", "192.0.2.10");
	settle();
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
	stopsAndStarts([&]() { made.app->setProperty("consoleAddress", "192.0.2.11"); },
		[&]() { made.app->setProperty("consoleAddress", "192.0.2.10"); });
	stopsAndStarts([&]() { nova->setProperty("space", false); }, [&]() { nova->setProperty("space", true); });
	nova->setProperty("disks", QVariantList { disk("internal", "space", 123456789012., 987654321098.),
		disk("external", "absent"), disk("usb0", "failed"), disk("usb1", "absent") });
	settle();
	QStringList lines;
	for(QQuickItem *line : named(card, "novaDisk"))
		if(line->isVisible())
			lines << line->property("label").toString() + ": " + line->property("value").toString();
	CHECK(lines == QStringList({ "Internal disk: 115.0 GB free of 919.8 GB", "External disk: not available",
		"USB drive (usb0): could not be read" }));

	// The switches show what is saved, and the two go together to the controller.
	QObject *notices = named(card, "novaNotices").value(0), *space = named(card, "novaSpaceSwitch").value(0);
	QObject *button = named(card, "novaMain").value(0), *pairDialog = made.dialog("NovaPairDialog");
	QObject *pairAgain = pairDialog->findChild<QObject *>(QStringLiteral("novaPairAgain"));
	CHECK(notices && space && button && pairAgain);
	const auto toggle = [&](QObject *what) {
		what->setProperty("checked", !what->property("checked").toBool());
		call(what, "toggled");
	};
	toggle(notices);
	CHECK(notices->property("checked").toBool());
	CHECK(nova->property("chosen").toString() == "192.0.2.10 2121 7710 true true");
	toggle(space);
	CHECK(!space->property("checked").toBool());
	CHECK(nova->property("chosen").toString() == "192.0.2.10 2121 7710 false true");
	toggle(space);
	nova->setProperty("on", false); // refused: it goes back
	made.says("on", "check", 7710);
	CHECK(!notices->property("checked").toBool());
	toggle(notices);

	// Paired without the permission: why, before anything is asked.
	made.says("on", "pair", 7710);
	call(button, "clicked");
	CHECK(pairDialog->property("visible").toBool() && pairDialog->property("explaining").toBool());
	CHECK_EQ(nova->property("pairings").toInt(), 0);
	call(pairDialog, "close");
	CHECK_EQ(nova->property("pairings").toInt() + nova->property("pairingsCancelled").toInt(), 0);
	call(button, "clicked");
	call(pairAgain, "clicked");
	CHECK_EQ(nova->property("pairingsForNotices").toInt(), 1);
	CHECK(!pairDialog->property("explaining").toBool());
	call(pairDialog, "close");
	CHECK_EQ(nova->property("pairingsCancelled").toInt(), 1);

	// No NOVA running: it is loaded again, asking for them.
	nova->setProperty("sessionAddress", "");
	made.says("silent", "connect", 0);
	call(button, "clicked");
	CHECK(dialog->property("visible").toBool());
	call(dialog, "send");
	CHECK(nova->property("loadedForNotices").toBool());
	nova->setProperty("busy", false);
	call(dialog, "close");

	// The console refused the pairing kept here: asked at once, and only a login ends it.
	nova->setProperty("granted", true);
	made.says("off", "pair", 7710);
	call(button, "clicked");
	CHECK(pairDialog->property("visible").toBool() && !pairDialog->property("explaining").toBool());
	CHECK_EQ(nova->property("pairings").toInt(), 2);
	nova->setProperty("waitingForCode", false);
	settle();
	CHECK(!pairDialog->property("paired").toBool());
	CHECK(pairDialog->findChild<QObject *>(QStringLiteral("novaPairAsk"))->property("visible").toBool());
	QMetaObject::invokeMethod(nova, "loggedIn");
	CHECK(pairDialog->property("paired").toBool());
	CHECK(!pairDialog->findChild<QObject *>(QStringLiteral("novaPairAsk"))->property("visible").toBool()); // the code is typed: nothing more to ask
}

// Where it comes from, its licence and what the network sees, in one window whose button sends; from then on no question.
ORBISLINK_TEST(sending_nova_asks_once_in_one_window)
{
	Window made;
	QObject *const nova = made.nova.data(), *const dialog = made.dialog("NovaConnectDialog");
	const auto asked = [&]() {
		const QString all = nova->property("asked").toStringList().join(", ");
		nova->setProperty("asked", QVariantList());
		return all.toStdString();
	};
	const auto start = [&](const char *mode, bool choosing) {
		nova->setProperty("busy", false);
		asked();
		QMetaObject::invokeMethod(dialog, "start", Q_ARG(QVariant, mode), Q_ARG(QVariant, ""), Q_ARG(QVariant, "192.0.2.10"),
			Q_ARG(QVariant, false), Q_ARG(QVariant, 2121), Q_ARG(QVariant, false), Q_ARG(QVariant, choosing));
		settle();
		CHECK(dialog->property("visible").toBool());
	};
	const auto words = [&]() {
		QString all;
		for(const QQuickItem *text : made.shown("textFormat"))
			all += text->property("text").toString() + QLatin1Char('\n');
		return all;
	};
	QObject *const send = dialog->findChild<QObject *>(QStringLiteral("novaSend"));
	CHECK(send);
	made.says("off", "connect", 0);
	start("connect", false);
	CHECK_EQ(asked(), ""); // nothing goes without a press
	for(const char *said : { "https://github.com/example/nova", "GPL-3.0-or-later", "not encrypted", "asked once per console" })
		CHECK(words().contains(QLatin1String(said)));
	CHECK(send->property("enabled").toBool() && send->property("text").toString() == "Send");
	call(send, "clicked");
	CHECK_EQ(asked(), "connect 2121 yes");

	// It went wrong: said there. It went well: the window goes by itself.
	nova->setProperty("busy", false);
	nova->setProperty("message", "no loader");
	nova->setProperty("messageIsError", true);
	QMetaObject::invokeMethod(nova, "setupEnded", Q_ARG(QString, "no loader"), Q_ARG(bool, true));
	settle();
	CHECK(dialog->property("visible").toBool() && words().contains("no loader"));
	call(send, "clicked");
	CHECK_EQ(asked(), "connect 2121 yes");
	QMetaObject::invokeMethod(nova, "setupEnded", Q_ARG(QString, "connected"), Q_ARG(bool, false));
	settle();
	CHECK(!dialog->property("visible").toBool());

	// Whether one runs could not be told: its button looks again and sends nothing, until there is none.
	start("connect", false);
	call(send, "clicked");
	nova->setProperty("message", "unclear");
	made.says("error", "check", 0);
	asked();
	CHECK_EQ(send->property("text").toString().toStdString(), "Check again");
	call(send, "clicked");
	CHECK_EQ(asked(), "refresh 0");
	made.says("off", "connect", 0);
	CHECK_EQ(send->property("text").toString().toStdString(), "Send");

	// Said yes to: it opens already sending. Another version or a file waits for its button, and removing asks as ever.
	nova->setProperty("agreed", true);
	nova->setProperty("message", "Checking");
	nova->setProperty("messageIsError", false);
	for(const char *mode : { "connect", "notices" })
	{
		start(mode, false);
		CHECK_EQ(asked(), "connect 2121");
		CHECK(words().contains("Checking") && !words().contains("github.com/example"));
	}
	start("connect", true);
	CHECK_EQ(asked(), "");
	start("remove", false);
	CHECK_EQ(asked(), "");
	call(dialog, "close");
}

// NovaPanel's word for the state (test_nova_setup) and nothing else decides the button.
ORBISLINK_TEST(the_button_does_what_the_state_asks)
{
	Window made;
	QObject *nova = made.nova.data(), *dialog = made.dialog("NovaConnectDialog");
	QQuickItem *page = made.page();
	QQuickItem *main = named(page, "novaMain").value(0), *last = named(page, "novaLastStep").value(0);
	QQuickItem *quiet = named(page, "novaReconnect").value(0), *check = named(page, "novaCheck").value(0);
	QQuickItem *other = named(page, "novaOther").value(0);
	CHECK(main && last && quiet && other && check);
	const auto asked = [&]() {
		const QStringList all = nova->property("asked").toStringList();
		nova->setProperty("asked", QVariantList());
		return all.join(", ");
	};
	const auto press = [&](QQuickItem *button) {
		CHECK(button->isVisible() && button->isEnabled());
		asked();
		call(button, "clicked");
		return asked();
	};
	const auto text = [](const QQuickItem *button) { return button->property("text").toString().toStdString(); };
	const auto opened = [&]() {
		const bool shown = dialog->property("visible").toBool();
		call(dialog, "close");
		return shown;
	};

	made.says("off", "connect", 0);
	CHECK_EQ(text(main), "Send NOVA-HEN");
	CHECK(!quiet->isVisible() && !other->isVisible() && !check->isVisible());
	CHECK(press(main).isEmpty() && opened()); // the first time: one window, and its button sends
	made.says("on", "check", 7710);
	CHECK(!main->isVisible() && !last->isVisible());
	CHECK(press(check) == "refresh 7710, newest now");
	// It could not be told whether one runs: looked at again, and nothing is sent.
	made.says("error", "check", 0);
	CHECK_EQ(text(main), "Check again");
	CHECK(press(main) == "refresh 0, newest now" && !opened());

	// Said yes to: the press is all it takes, the newest too. The file kept here and another one are the quiet choices.
	nova->setProperty("agreed", true);
	made.says("silent", "connect", 0, { { "agreed", true }, { "orReconnect", true }, { "newest", "v0.1.0-dev.5" } });
	CHECK_EQ(text(main), "Send NOVA-HEN");
	CHECK(press(main) == "connect 2121" && opened());
	nova->setProperty("busy", false);
	CHECK(press(quiet) == "reconnect 2121" && !opened());
	CHECK(press(other).isEmpty() && opened());

	// While it runs, the console restarts first: the last step is off until NOVA stops.
	for(const char *action : { "update", "install" })
	{
		made.says("on", action, 7710, { { "restartFirst", true }, { "version", "0.1.0" }, { "newest", "v0.1.0-dev.5" } });
		CHECK(!main->isVisible() && last->isVisible() && !last->isEnabled());
		CHECK_EQ(text(last), "Send NOVA-HEN");
	}
	// One that makes room by itself: the button sends it, and what waits for a start of NOVA starts with it.
	for(const bool waits : { false, true })
	{
		nova->setProperty("waits", waits);
		made.says("on", "update", 7710, { { "restartFirst", false }, { "agreed", true }, { "version", "0.1.0-dev.5" }, { "newest", "v0.1.0-dev.6" } });
		CHECK(main->isVisible() && main->isEnabled() && !last->isVisible());
		CHECK_EQ(text(main), "Send NOVA-HEN");
		CHECK(press(main) == "connect 2121" && opened());
	}
	// The same for what was chosen here, until NOVA runs with it.
	nova->setProperty("waits", true);
	made.says("on", "check", 7710);
	CHECK(last->isVisible() && !last->isEnabled());
	CHECK_EQ(text(last), "Send NOVA-HEN");
	made.says("silent", "connect", 0);
	CHECK(!main->isVisible());
	CHECK(press(last) == "connect 2121" && opened());
	made.says("busy", "", 0);
	CHECK(!last->isEnabled());

	// Nothing starts while something is under way.
	nova->setProperty("waits", false);
	for(const char *action : { "connect", "pair", "update", "check" })
	{
		made.says("silent", action, 0, { { "orReconnect", true }, { "agreed", true } });
		nova->setProperty("busy", true);
		settle();
		for(const char *name : { "novaMain", "novaReconnect", "novaOther", "novaCheck", "novaForget", "novaRemove",
				"novaSpaceSwitch", "novaNotices", "novaTestNotice" })
			for(const QQuickItem *button : named(page, name))
				CHECK(!button->isVisible() || !button->isEnabled());
	}

	// Ending it: this PC's pairing alone, or NOVA with all of them. Both ask first.
	made.says("silent", "connect", 0);
	CHECK(press(named(page, "novaForget").value(0)).isEmpty());
	QObject *confirm = page->findChild<QObject *>(QStringLiteral("novaForgetConfirm"));
	CHECK(confirm && confirm->property("visible").toBool());
	QMetaObject::invokeMethod(confirm, "confirmed", Q_ARG(QVariant, QVariant()));
	CHECK_EQ(asked().toStdString(), "forget");
	call(confirm, "close");
	CHECK(press(named(page, "novaRemove").value(0)).isEmpty());
	CHECK(dialog->property("visible").toBool() && dialog->property("removing").toBool());
	CHECK(dialog->findChild<QQuickItem *>(QStringLiteral("novaClose"))->hasActiveFocus()); // Enter does not remove it
	call(dialog, "close");
	CHECK(asked().isEmpty());
}

// "Which is the newest" and the disks' watch as the page is shown, NOVA's log as it is opened; then nothing by itself.
ORBISLINK_TEST(the_page_asks_for_nothing_on_a_timer)
{
	Window made;
	QObject *nova = made.nova.data();
	made.says("on", "check", 7710);
	nova->setProperty("sessionAddress", "192.0.2.10");
	settle();
	CHECK(nova->property("asked").toStringList() == QStringList { "newest" });
	CHECK_EQ(nova->property("watches").toInt(), 1);
	QElapsedTimer timer;
	timer.start();
	while(timer.elapsed() < 2500)
		settle();
	CHECK(nova->property("asked").toStringList() == QStringList { "newest" });
	CHECK_EQ(nova->property("watches").toInt(), 1);
	call(named(made.page(), "novaLog").value(0), "clicked");
	CHECK(nova->property("asked").toStringList() == QStringList({ "newest", "log 7710" }));
	// Shown again: asked only while looking for updates is on in Settings.
	for(const bool updates : { false, true })
	{
		made.app->setProperty("updates", updates);
		nova->setProperty("asked", QStringList());
		made.page()->setVisible(false);
		made.page()->setVisible(true);
		settle();
		CHECK_EQ(nova->property("asked").toStringList().contains("newest"), updates);
	}
	const QDir folder(QStringLiteral(NOVA_QML_DIR));
	const QStringList files = folder.entryList({ "Nova*.qml" });
	CHECK(files.size() >= 7);
	for(const QString &name : files)
	{
		QFile file(folder.filePath(name));
		CHECK(file.open(QIODevice::ReadOnly));
		CHECK(!file.readAll().contains("Timer {"));
	}
}

ORBISLINK_TEST(the_cable_rests_while_nobody_sees_it_and_the_words_stay)
{
	Window made;
	QQuickItem *page = made.page(), *cable = named(page, "novaCable").value(0), *heading = named(page, "novaHeading").value(0);
	auto *window = qobject_cast<QQuickWindow *>(made.window.data());
	CHECK(cable && heading);
	window->requestActivate();
	made.app->setProperty("backgroundAnimation", "on");
	made.says("busy", "", 0);
	const auto moves = [&]() {
		const double before = cable->property("run").toDouble();
		QElapsedTimer timer;
		timer.start();
		while(timer.elapsed() < 200)
			settle();
		const bool ran = cable->property("run").toDouble() != before;
		CHECK_EQ(cable->property("moving").toBool(), ran);
		return ran;
	};
	CHECK(moves());
	page->setVisible(false);
	CHECK(!moves());
	page->setVisible(true);
	CHECK(moves());
	window->showMinimized();
	CHECK(!moves());
	window->showNormal();
	window->requestActivate();
	CHECK(moves());
	window->hide();
	CHECK(!moves());
	window->show();
	window->requestActivate();
	const QString said = heading->property("text").toString();
	for(const char *motion : { "reduced", "off" })
	{
		made.app->setProperty("backgroundAnimation", motion);
		settle();
		CHECK(!moves());
		CHECK(heading->property("text").toString() == said);
	}
	CHECK(said == QString::fromUtf8("Working…"));
}

ORBISLINK_TEST(the_keyboard_reaches_all_of_the_page)
{
	Window made;
	auto *window = qobject_cast<QQuickWindow *>(made.window.data());
	window->requestActivate();
	made.nova->setProperty("on", true);
	made.nova->setProperty("noticeState", "ready");
	made.nova->setProperty("sessionAddress", "192.0.2.10");
	made.nova->setProperty("capabilities", QVariantList { QVariantMap { { "id", "diagnostics" }, { "usable", true } } });
	for(const char *state : { "on", "silent" })
	{
		const bool on = state == std::string("on");
		made.says(state, on ? "check" : "connect", on ? 7710 : 0, { { "orReconnect", true } });
		QList<QQuickItem *> reached;
		for(int i = 0; i < 40; ++i)
		{
			QKeyEvent down(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier), up(QEvent::KeyRelease, Qt::Key_Tab, Qt::NoModifier);
			QCoreApplication::sendEvent(window, &down);
			QCoreApplication::sendEvent(window, &up);
			QQuickItem *item = window->activeFocusItem();
			CHECK(item);
			if(item->property("visualFocus").isValid())
				CHECK(item->property("visualFocus").toBool());
			reached << item;
		}
		QStringList names { "novaSpaceSwitch", "novaNotices", "novaTestNotice", "novaDetails", "novaForget", "novaRemove" };
		names << (on ? QStringList { "novaCheck", "novaLog" } : QStringList { "novaMain", "novaReconnect" });
		for(const QString &name : names)
			CHECK_EQ((reached.contains(named(made.page(), qPrintable(name)).value(0)) ? "" : name.toStdString()), std::string());
	}
}

// Five states, five signs and five words, the same wherever they show.
ORBISLINK_TEST(the_states_are_told_apart_without_colour)
{
	Window made;
	QObject *state = made.window->property("state").value<QObject *>();
	made.window->property("panel").value<QQuickItem *>()->setVisible(true);
	made.page()->setVisible(false);
	QStringList signs, words;
	for(const char *name : { "on", "silent", "busy", "off", "error" })
	{
		made.says(name, "", 0);
		signs << state->property("mark").toString();
		words << state->property("word").toString();
		// In Settings it starts the line.
		CHECK(named(made.window->property("panel").value<QQuickItem *>(), "settingsNovaState").value(0)
				->property("text").toString() == words.last().left(1).toUpper() + words.last().mid(1));
	}
	CHECK(words == QStringList({ "connected", "no answer", QString::fromUtf8("working…"), "not connected", "error" }));
	CHECK_EQ(signs.removeDuplicates(), 0);
	call(named(made.window->property("panel").value<QQuickItem *>(), "settingsOpenNova").value(0), "clicked");
	CHECK(made.window->property("went").toString() == "nova");
}

// The page names a reason only when it is there to be read, and another console's job and message are not this one's.
ORBISLINK_TEST(the_page_tells_what_is_this_consoles)
{
	Window made;
	QObject *const nova = made.nova.data();
	const auto sentence = [&]() { return named(made.page(), "novaSentence").value(0)->property("text").toString(); };
	const auto shows = [&](const char *name) { return named(made.page(), name).value(0)->isVisible(); };
	nova->setProperty("message", "It was refused.");
	nova->setProperty("messageIsError", true);
	made.says("error", "connect", 0);
	CHECK(sentence().contains("The reason is below") && shows("novaMessage"));
	// Given up the pairing: the state stays, its reason does not.
	nova->setProperty("message", "");
	nova->setProperty("messageIsError", false);
	settle();
	CHECK(!sentence().contains("below") && !shows("novaMessage"));
	// The code is waited for: that is no reason.
	nova->setProperty("message", "Type the code.");
	settle();
	CHECK(!sentence().contains("below"));

	nova->setProperty("about", "192.0.2.24");
	made.says("off", "connect", 0, { { "workingOn", "PS5 Quarto" } });
	CHECK(!shows("novaMessage") && shows("novaElsewhere"));
	CHECK(named(made.page(), "novaElsewhere").value(0)->property("text").toString().contains("PS5 Quarto"));
	made.says("off", "connect", 0);
	CHECK(!shows("novaElsewhere"));
}

// What the console did not grant is not ticked, nor its log offered.
ORBISLINK_TEST(novas_log_is_offered_only_when_the_console_lets_it_be_read)
{
	Window made;
	QObject *const nova = made.nova.data();
	const auto offered = [&]() { return named(made.page(), "novaLog").value(0)->isEnabled(); };
	const auto capability = [](bool usable) {
		return QVariantList { QVariantMap { { "id", "diagnostics" }, { "supported", true }, { "available", true }, { "usable", usable },
			{ "permission", "READ_DIAGNOSTICS" } } };
	};
	made.says("on", "check", 7710);
	nova->setProperty("capabilities", capability(true));
	settle();
	CHECK(!offered()); // not logged in
	nova->setProperty("sessionAddress", "192.0.2.10");
	settle();
	CHECK(offered());
	nova->setProperty("capabilities", capability(false));
	settle();
	CHECK(!offered());
}

// Measured where it went wrong: the bar beside its list, the heading clear of the two ends of the cable, the steps on their
// numbers' line after the page was narrow, and the dashes of a disk with no number from edge to edge.
ORBISLINK_TEST(the_page_keeps_its_lines_whatever_its_width)
{
	Window made;
	QQuickItem *page = made.page();
	page->setHeight(400);
	made.nova->setProperty("waits", true);
	const auto place = [&](const QQuickItem *item) { return item->mapRectToItem(page, QRectF(0, 0, item->width(), item->height())); };
	for(const int width : { 860, 500, 600, 860 })
	{
		page->setWidth(width);
		for(const char *state : { "on", "silent" })
		{
			made.says(state, state == std::string("on") ? "check" : "connect", state == std::string("on") ? 7710 : 0);
			QQuickItem *body = named(page, "novaBody").value(0);
			const auto *bar = QQmlProperty(body, "ScrollBar.vertical", qmlContext(body)).read().value<QQuickItem *>();
			CHECK(bar && bar->isVisible());
			CHECK(place(bar).top() >= place(body).top() && place(bar).bottom() <= place(body).bottom());
			CHECK(place(bar).left() >= place(body).right() && place(bar).right() <= page->width());

			const QRectF heading = place(named(page, "novaHeading").value(0)->parentItem());
			const QList<QQuickItem *> seals = named(page, "novaSeal");
			CHECK_EQ(seals.size(), 2);
			for(const QQuickItem *seal : seals)
				CHECK(!place(seal).intersects(heading));

			for(const QQuickItem *step : named(page, "novaStepText"))
			{
				const qreal line = place(step).top() + (step->height() - step->property("contentHeight").toReal()) / 2;
				if(step->property("lineCount").toInt() == 1 && !step->property("text").toString().isEmpty())
					CHECK(step->property("verticalAlignment").toInt() == Qt::AlignVCenter
						&& qAbs(line + step->property("contentHeight").toReal() / 2 - place(step->parentItem()).center().y()) < 1.5);
			}
		}
	}
	const QQuickItem *dashes = named(page, "novaDashes").value(0);
	CHECK(dashes && dashes->isVisible());
	qreal right = 0;
	for(const QQuickItem *dash : dashes->childItems())
		right = std::max(right, dash->x() + dash->width());
	CHECK(qAbs(right - dashes->width()) < 1);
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
		QQuickItem *page = made.page();
		const auto fits = [&]() {
			CHECK_EQ(made.cutText().toStdString(), "");
			const QList<QQuickItem *> buttons = made.shown("chip");
			CHECK(!buttons.isEmpty());
			for(const QQuickItem *button : buttons)
				CHECK(button->mapToItem(page, QPointF(button->width(), 0)).x() <= page->width());
		};
		QObject *dialog = made.dialog("NovaConnectDialog"), *pairDialog = made.dialog("NovaPairDialog");
		const QVariantMap newer { { "restartFirst", true }, { "orReconnect", true }, { "agreed", true }, { "version", "0.1.0, dev.2 or earlier" },
			{ "newest", "v0.1.0-dev.5" } };
		page->setProperty("detailsOpen", true);
		for(const int width : { 500, 660, 900 })
		{
			page->setWidth(width);
			for(const char *action : { "connect", "pair", "update", "install", "check" })
				for(const char *state : { "off", "silent", "on", "error" })
				{
					made.says(state, action, state == std::string("on") ? 7710 : 0, newer);
					fits();
				}
		}

		// Logged in, with a disk, the notices on and a long answer to the test one.
		page->setWidth(500);
		made.says("on", "check", 7710);
		made.nova->setProperty("disks", QVariantList { QVariantMap { { "disk", "internal" }, { "state", "space" },
			{ "free", 9.9e13 }, { "total", 9.9e13 } }, QVariantMap { { "disk", "usb0" }, { "state", "failed" } } });
		made.nova->setProperty("sessionAddress", "192.0.2.10");
		made.nova->setProperty("on", true);
		made.nova->setProperty("noticeState", "ready");
		made.nova->setProperty("noticeMessage", QStringLiteral("answer ").repeated(30));
		settle();
		fits();
		made.nova->setProperty("sessionAddress", "");
		page->setWidth(660);
		settle();

		made.call("start");
		CHECK_EQ(made.cutText().toStdString(), "");
		// Words without a space, as a Bridge could send.
		call(dialog, "send");
		made.nova->setProperty("message", QString(200, QLatin1Char('m')));
		settle();
		CHECK_EQ(made.cutText().toStdString(), "");
		made.nova->setProperty("messageIsError", true); // on the error banner
		settle();
		CHECK_EQ(made.cutText().toStdString(), "");
		// Only a chosen file's long name is cut, on its one line.
		dialog->setProperty("elfFile", "file:///" + QStringLiteral("nova-hen-").repeated(20) + ".elf");
		settle();
		CHECK(made.cutText().startsWith(QStringLiteral("nova-hen-")));
		QMetaObject::invokeMethod(dialog, "start", Q_ARG(QVariant, "remove"), Q_ARG(QVariant, ""),
			Q_ARG(QVariant, "192.0.2.10"), Q_ARG(QVariant, false), Q_ARG(QVariant, 2121), Q_ARG(QVariant, false), Q_ARG(QVariant, false));
		settle();
		CHECK_EQ(made.cutText().toStdString(), "");
		call(dialog, "close");
		QMetaObject::invokeMethod(pairDialog, "start", Q_ARG(QVariant, ""), Q_ARG(QVariant, "192.0.2.10"),
			Q_ARG(QVariant, 7710), Q_ARG(QVariant, false), Q_ARG(QVariant, false), Q_ARG(QVariant, false));
		settle();
		CHECK_EQ(made.cutText().toStdString(), "");
		made.nova->setProperty("messageIsError", false);
		settle();
		CHECK_EQ(made.cutText().toStdString(), "");
	}
}

ORBISLINK_TEST(the_messages_name_the_buttons_as_the_page_does)
{
	QTranslator translator;
	CHECK(translator.load(QStringLiteral(NOVA_QML_DIR "/../../translations/orbislink_pt_PT.qm")));
	const QString said = translator.translate("orbislink::NovaController",
		"Press \"Send NOVA-HEN\" again, or \"Pair\" once it is there: this PC then asks for a code and says where to read it.");
	CHECK(!said.isEmpty());
	for(const char *button : { "Send NOVA-HEN", "Pair" })
	{
		CHECK(said.contains(QStringLiteral("«%1»").arg(translator.translate("NovaLink", button))));
		CHECK(!translator.translate("NovaLink", button).isEmpty());
	}
	// One name, on NOVA's page and in "Prepare the console".
	CHECK(translator.translate("NovaLink", "Send NOVA-HEN") == QStringLiteral("Enviar NOVA-HEN"));
	CHECK(translator.translate("orbislink::PrepareController", "Send NOVA-HEN") == QStringLiteral("Enviar NOVA-HEN"));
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
	QObject *dialog = made.dialog("NovaConnectDialog"), *pairDialog = made.dialog("NovaPairDialog");
	made.call("start");
	call(dialog, "send");
	made.nova->setProperty("busy", false);
	settle();
	check(2); // the page behind and the dialog
	call(dialog, "close");
	QMetaObject::invokeMethod(pairDialog, "start", Q_ARG(QVariant, ""), Q_ARG(QVariant, "192.0.2.10"),
		Q_ARG(QVariant, 7710), Q_ARG(QVariant, false), Q_ARG(QVariant, false), Q_ARG(QVariant, false));
	settle();
	check(2);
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
	QQuickItem *card = made.page();
	made.app->setProperty("backgroundAnimation", "on");
	made.window->setProperty("height", 1400); // all of it, nothing scrolled
	card->setHeight(1400);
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
	CHECK(blocks[1]->height() > 8 && blocks[1]->height() == lines[1]->height()); // the internal one has a note under it
	CHECK(QQmlProperty::read(lines[0], "Accessible.name", qmlContext(lines[0])).toString() == "Internal disk: reading…");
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

	// With Motion off nothing moves.
	made.app->setProperty("backgroundAnimation", "off");
	nova->setProperty("disks", withUsb);
	CHECK(lines[2]->property("shown").toDouble() == 1);
	nova->setProperty("disks", both(300.1));
	CHECK(!lines[2]->isVisible());
	CHECK(lines[0]->property("value").toString() == "300.1 GB free of 395.2 GB");
	CHECK(named(card, "novaDisk") == lines);

	// Read no more, then again: not from the old number.
	made.app->setProperty("backgroundAnimation", "on");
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
		made.app->setProperty("consoles", QVariantList { QVariantMap { { "address", "192.0.2.10" }, { "name", "Sala" }, { "type", type },
			{ "hostId", "" } } });
		made.nova->setProperty("sessionAddress", "192.0.2.10");
		made.nova->setProperty("disks", QVariantList { disk("internal", "space", 9e9, 9e10), disk("external", "absent") });
		settle();
		const QList<QQuickItem *> notes = named(made.page(), "novaPs4Note");
		CHECK_EQ(std::count_if(notes.begin(), notes.end(), [](const QQuickItem *note) { return note->isVisible(); }),
			type == std::string("ps4") ? 1 : 0);
	}
}

ORBISLINK_TEST(the_page_stops_reading_when_it_is_destroyed)
{
	Window made;
	QObject *nova = made.nova.data();
	nova->setProperty("sessionAddress", "192.0.2.10");
	settle();
	const int stops = nova->property("stops").toInt();
	delete made.page();
	CHECK_EQ(nova->property("stops").toInt(), stops + 1);
}

ORBISLINK_TEST(settings_says_where_the_free_space_is)
{
	Window made;
	QObject *nova = made.nova.data();
	made.window->property("panel").value<QQuickItem *>()->setVisible(true);
	made.page()->setVisible(false);
	// What the line "Free space" says.
	const auto said = [&]() {
		QStringList texts;
		const std::function<void(const QQuickItem *)> read = [&](const QQuickItem *item) {
			for(const QQuickItem *value : item->childItems())
			{
				if(value->isVisible() && value->property("text").isValid())
					texts << value->property("text").toString();
				read(value);
			}
		};
		const QList<QQuickItem *> all = made.shown("textFormat");
		for(const QQuickItem *text : all)
			if(text->property("text").toString() == "Free space")
				for(const QQuickItem *beside : text->parentItem()->childItems())
					if(beside != text)
						read(beside);
		return texts;
	};
	const QStringList without { "not known: it is read through FTP" };
	CHECK(said() == without);
	nova->setProperty("sessionAddress", "192.0.2.10");
	CHECK(said() == QStringList { "said by NOVA, on NOVA's page" });
	nova->setProperty("spaceState", "off");
	CHECK(said() == without);
	nova->setProperty("sessionAddress", "");
	CHECK(said() == without);
}

// The console's own tab: shown by itself while NOVA is connected, and nothing is done to the console without a yes.
ORBISLINK_TEST(the_consoles_tab_shows_what_it_says_and_asks_before_it_does_anything)
{
	Window made;
	QQuickItem *const page = made.page();
	const auto item = [page](const char *name) {
		QQuickItem *const found = named(page, name).value(0);
		CHECK(found);
		return found;
	};
	const auto press = [&](const char *name) {
		CHECK(item(name)->isVisible() && item(name)->isEnabled());
		QMetaObject::invokeMethod(item(name), "clicked");
		settle();
	};
	const auto asked = [&]() { return made.console->property("asked").toStringList(); };
	page->setProperty("chosenTab", -1);
	settle();
	CHECK(item("novaLink")->isVisible() && !item("novaConsole")->isVisible());

	made.app->setProperty("consoles", QVariantList { QVariantMap { { "address", "192.0.2.10" }, { "name", "Quarto PS5" }, { "type", "ps5" }, { "hostId", "" } } });
	made.nova->setProperty("sensorsState", "ready");
	made.nova->setProperty("powerState", "ready");
	made.nova->setProperty("installsState", "ready");
	made.says("on", "check", 7710);
	made.nova->setProperty("sessionAddress", "192.0.2.10");
	settle();
	CHECK(!item("novaLink")->isVisible() && item("novaConsole")->isVisible());
	CHECK(asked().contains("watch 7710"));
	CHECK(made.nova->property("watches").toInt() > 0); // the readings, though the free space's card is not seen
	// Only what it says has a line.
	CHECK(item("novaNowNote")->isVisible());
	made.nova->setProperty("sensors", QVariantMap { { "soc.temperature", 61.0 }, { "system.uptime", 11520.0 } });
	QMetaObject::invokeMethod(made.nova.data(), "sensorsRead");
	settle();
	CHECK(!item("novaNowNote")->isVisible());
	CHECK(!item("novaConsole")->property("hasCpu").toBool() && item("novaConsole")->property("hasSoc").toBool());
	CHECK_EQ(item("novaConsole")->property("bars").toList().size(), qsizetype(0));

	// Turned off only once said yes to, and not at all while something is being sent there.
	press("novaTurnOff");
	QObject *const confirm = page->findChild<QObject *>("novaPowerConfirm");
	CHECK(confirm && confirm->property("opened").toBool());
	CHECK(confirm->property("warning").toString().isEmpty() && !asked().contains("off 192.0.2.10"));
	QMetaObject::invokeMethod(confirm, "close");
	made.console->setProperty("before", QVariantMap { { "blocked", "" }, { "installing", "Example" } });
	press("novaRestart");
	CHECK(confirm->property("warning").toString().contains("Example"));
	QMetaObject::invokeMethod(confirm, "confirmed", Q_ARG(QVariant, QVariant()));
	settle();
	CHECK(asked().contains("restart 192.0.2.10"));
	QMetaObject::invokeMethod(confirm, "close");
	settle();
	made.console->setProperty("before", QVariantMap { { "blocked", "The TV is working on it" }, { "installing", "" } });
	press("novaTurnOff");
	CHECK(!confirm->property("opened").toBool());
	CHECK_EQ(item("novaPowerNote")->property("text").toString().toStdString(), std::string("The TV is working on it"));

	// Its queue.
	const auto row = [](const char *id, const char *state) {
		return QVariantMap { { "id", id }, { "title", "Example" }, { "size", 1000 }, { "state", state }, { "percent", -1 }, { "by", "" }, { "why", "" } };
	};
	made.console->setProperty("installsKnown", true);
	CHECK(!item("novaQueuePause")->isVisible() && !item("novaQueueClear")->isVisible());
	made.console->setProperty("installs", QVariantList { row("a", "waiting") });
	settle();
	CHECK(!item("novaQueueClear")->isVisible());
	press("novaQueueCancel");
	press("novaQueuePause");
	made.console->setProperty("installs", QVariantList { row("a", "handed") });
	settle();
	CHECK(!item("novaQueueCancel")->isEnabled());
	press("novaQueueClear");
	CHECK(asked().endsWith("clear") && asked().contains("cancel a") && asked().contains("pause"));

	// The toolbox that is not there, and the one that cannot be because of another HEN.
	made.nova->setProperty("installsState", "unavailable");
	settle();
	CHECK(asked().last() == "stop" && item("novaSendToolbox")->isVisible());
	made.app->setProperty("jailbreaks", QVariantMap { { "192.0.2.10", "nexHEN" } });
	settle();
	CHECK(!item("novaSendToolbox")->isVisible() && item("novaQueueNote")->property("text").toString().contains("nexHEN"));

	// The connection ends: its own tab, by itself; one that was chosen stays.
	made.nova->setProperty("sessionAddress", "");
	settle();
	CHECK(item("novaLink")->isVisible());
	page->setProperty("chosenTab", 0);
	settle();
	CHECK(!item("novaLink")->isVisible() && item("novaNotThere")->isVisible());
}

ORBISLINK_TEST(each_answer_is_saved_as_what_it_says_and_only_an_open_screen_follows_the_console)
{
	QQmlEngine engine;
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
	const QScopedPointer<QObject> nova(make(kNova)), console(make(kNovaConsole)), app(make(kPrepareApp)), prepare(make(kPrepare));
	engine.rootContext()->setContextProperty(QStringLiteral("softwareRendering"), true);
	engine.rootContext()->setContextProperty(QStringLiteral("nova"), nova.data());
	engine.rootContext()->setContextProperty(QStringLiteral("novaConsole"), console.data());
	engine.rootContext()->setContextProperty(QStringLiteral("app"), app.data());
	engine.rootContext()->setContextProperty(QStringLiteral("prepare"), prepare.data());
	const QScopedPointer<QObject> window(make(kPrepareWindow));
	QObject *const screen = window->property("screen").value<QObject *>();
	CHECK(screen);
	settle();
	CHECK_EQ(app->property("looks").toInt(), 0);
	call(screen, "begin");
	CHECK_EQ(app->property("looks").toInt(), 1);

	QObject *const question = screen->findChild<QObject *>(QStringLiteral("prepareKind"));
	QObject *const again = screen->findChild<QObject *>(QStringLiteral("prepareKindAgain"));
	CHECK(question && again && again->property("visible").toBool());
	const auto press = [&](const char *words) {
		QMetaObject::invokeMethod(again, "clicked");
		settle();
		CHECK(question->property("opened").toBool());
		QList<QQuickItem *> left { qobject_cast<QQuickWindow *>(window.data())->contentItem()->parentItem()
				? qobject_cast<QQuickWindow *>(window.data())->contentItem()->parentItem()
				: qobject_cast<QQuickWindow *>(window.data())->contentItem() };
		while(!left.isEmpty())
		{
			QQuickItem *const item = left.takeFirst();
			if(item->isVisible() && item->property("text").toString() == QLatin1String(words)
				&& item->metaObject()->indexOfSignal("clicked()") >= 0)
			{
				QMetaObject::invokeMethod(item, "clicked");
				settle();
				return app->property("said").toString().toStdString();
			}
			left << item->childItems();
		}
		return std::string("no such button");
	};
	CHECK_EQ(press("PS5"), std::string("192.0.2.10 ps5"));
	CHECK_EQ(press("PS4"), std::string("192.0.2.10 ps4"));

	// A Send whose window was closed once the console was being changed: what it asks is asked here, and it goes on.
	QObject *connect = nullptr;
	for(QObject *one : screen->findChildren<QObject *>())
		if(QByteArray(one->metaObject()->className()).startsWith("NovaConnectDialog"))
			connect = one;
	CHECK(connect);
	nova->setProperty("agreed", true);
	QMetaObject::invokeMethod(screen, "act", Q_ARG(QVariant, (QVariantMap { { "action", "connect" } })));
	settle();
	CHECK_EQ(nova->property("sentWith").toString().toStdString(), std::string("connect "));
	call(connect, "close");
	QObject *const settingsQuestion = connect->findChild<QObject *>(QStringLiteral("novaSettingsQuestion"));
	nova->setProperty("about", "192.0.2.99"); // the page's Reconnect of another console: not this one's to answer
	settingsAsked(nova.data(), false);
	CHECK(!settingsQuestion->property("visible").toBool());
	nova->setProperty("about", "");
	settingsAsked(nova.data(), false);
	CHECK(settingsQuestion->property("visible").toBool());
	QMetaObject::invokeMethod(settingsQuestion, "confirmed", Q_ARG(QVariant, QVariant()));
	settle();
	CHECK_EQ(nova->property("sentWith").toString().toStdString(), std::string("connect keep"));
	call(settingsQuestion, "close");

	call(screen, "close");
	const int looks = app->property("looks").toInt();
	QElapsedTimer waited;
	for(waited.start(); waited.elapsed() < 9000;)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
	CHECK_EQ(app->property("looks").toInt(), looks);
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
