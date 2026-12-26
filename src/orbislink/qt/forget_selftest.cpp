// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/forget_selftest.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QMouseEvent>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariant>
#include <cstdio>
#include <functional>

namespace orbislink::forgetselftest {
namespace {

void say(const QString &line)
{
	fputs((line + QLatin1Char('\n')).toUtf8().constData(), stdout);
	fflush(stdout);
}

QObject *find(QQmlApplicationEngine &engine, const char *name)
{
	for(QObject *root : engine.rootObjects())
		if(QObject *found = root->findChild<QObject *>(QLatin1String(name)))
			return found;
	return nullptr;
}

// The first card of a console that is not the one in use (or is), by the item tree
// (a Repeater's items are not QObject children of the page).
QQuickItem *otherCard(QQuickItem *item, bool inUse = false)
{
	if(item->objectName() == QLatin1String("consoleCard") && item->property("current").toBool() == inUse)
		return item;
	for(QQuickItem *child : item->childItems())
		if(QQuickItem *found = otherCard(child, inUse))
			return found;
	return nullptr;
}

void settle(int milliseconds = 400)
{
	QEventLoop loop;
	QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
	loop.exec();
}

void click(QQuickWindow *window, const QPointF &at)
{
	QMouseEvent press(QEvent::MouseButtonPress, at, window->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
	QCoreApplication::sendEvent(window, &press);
	// Made only now: the two share the pointer's state, and an earlier one would undo the press.
	QMouseEvent release(QEvent::MouseButtonRelease, at, window->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
	QCoreApplication::sendEvent(window, &release);
}

// Another console's card, clicked as a person does, and the window made
// smaller after it: the click changes the list its own card is drawn from.
// Twice in a row, the second click finds the card that took its place.
void use(QQuickWindow *window, QObject *app, int clicks)
{
	QQuickItem *card = otherCard(window->contentItem());
	const QString wanted = card->property("address").toString();
	const QPointF at = card->mapToScene(QPointF(card->width() / 2, 24));
	for(int done = 0; done < clicks; ++done)
	{
		if(done)
			settle(120);
		click(window, at);
	}
	settle(700); // past the time of a double click
	window->resize(window->width() - 40, window->height() - 30);
	settle();
	say(QStringLiteral("Use %1: %2").arg(QLatin1String(clicks > 1 ? "twice" : "once"),
		QLatin1String(app->property("consoleAddress").toString() == wanted ? "in use" : "not in use")));
}

// The game chosen in the library, while the list it is in still grows: its panel stays its own, whatever comes before it.
void choose(QQmlApplicationEngine &engine, QQuickWindow *window)
{
	QObject *inside = find(engine, "runPayloadDialog");
	const QTemporaryDir folder;
	const auto file = [&folder](const char *name) { QFile made(folder.filePath(QLatin1String(name))); return made.open(QIODevice::WriteOnly) && made.write("x") == 1; };
	if(!inside || !file("m.elf") || !file("t.elf"))
		return say(QStringLiteral("Chosen in the library: missing"));
	const auto evaluate = [inside](const QString &what) { return QQmlExpression(qmlContext(inside), inside, what).evaluate(); };
	window->resize(1600, 1000);
	evaluate(QStringLiteral("window.view = 'games'; shelf.onlyGames = false; shelf.addPlace('%1', 'pc'); shelf.home(); "
		"for (var i = 0; i < shelf.count; ++i) if (shelf.card(i).id === shelf.locations[shelf.locations.length - 1].id) { view.activate(i, 0); break }")
		.arg(folder.path()));
	settle(1000);
	evaluate(QStringLiteral("view.select(1)"));
	const auto shown = [&evaluate]() { return evaluate(QStringLiteral("details.card.name + ' at ' + view.current + ' of ' + shelf.count")).toString(); };
	const QString before = shown();
	file("a.elf");
	evaluate(QStringLiteral("shelf.refresh()"));
	settle(1000);
	say(QStringLiteral("Chosen in the library: %1, then %2").arg(before, shown()));
	// The places told again, as when a console stops answering: the same place is still open.
	evaluate(QStringLiteral("shelf.onlyGames = true; shelf.onlyGames = false"));
	settle(1000);
	say(QStringLiteral("Its places told again: %1").arg(shown()));
	// Not in the list yet, as it is read again: the panel waits for it, and only then goes to another.
	const QString meanwhile = evaluate(QStringLiteral("shelf.refresh(); view.chosenKey = 'gone'; view.keepChosen(); view.current = 0; "
		"details.card.name + (detailsBody.enabled ? ', to use' : ', waiting')")).toString();
	settle(1000);
	say(QStringLiteral("Read again without it: %1, then %2, %3").arg(meanwhile, shown(),
		evaluate(QStringLiteral("view.chosenKey === details.card.key && detailsBody.enabled ? 'the one chosen now' : 'not chosen'")).toString()));
	// The same with words in the search, which find it.
	evaluate(QStringLiteral("shelf.query = '.elf'; view.select(1)"));
	const QString searching = evaluate(QStringLiteral("shelf.refresh(); view.chosenKey = 'gone'; view.keepChosen(); "
		"details.card.name + (detailsBody.enabled ? ', to use' : ', waiting')")).toString();
	settle(1000);
	// And with words that leave it out, the one in its place.
	const QString other = evaluate(QStringLiteral("(function () { shelf.query = 'm.elf'; var now = details.card.name + (view.awaited ? ', waiting' : ', to use'); "
		"shelf.query = ''; return now })()")).toString();
	say(QStringLiteral("Read again in a search: %1; other words: %2").arg(searching, other));
	// What was chosen on this PC stays chosen as another console is used.
	const QString change = QStringLiteral("app.selectConsole(app.consoles.filter(function (c) { return !c.active })[0].address)");
	const QString onPc = evaluate(QStringLiteral("(function () { var kept = view.chosenKey; %1; return view.chosenKey === kept ? 'kept' : 'lost' })()").arg(change)).toString();
	settle(1000);
	// Back to the places: on the one left.
	evaluate(QStringLiteral("view.goBack()"));
	settle(1000);
	say(QStringLiteral("Back to the places: %1").arg(QLatin1String(evaluate(QStringLiteral("shelf.card(view.current).id === shelf.locations[shelf.locations.length - 1].id")).toBool()
		? "on the one left" : "on another")));
	// So does a place; what a search found does not. The panel shows neither, and may still have what was there before.
	const QString onPlace = evaluate(QStringLiteral("(function () { var at = view.current; details.card = { where: 'console' }; %1; "
		"return at > 0 && view.current === at ? 'kept' : 'lost' })()").arg(change)).toString();
	const QString found = evaluate(QStringLiteral("(function () { shelf.query = 'elf'; view.chosenKey = 'one'; view.current = 1; details.card = { where: 'pc' }; %1; "
		"var left = view.chosenKey === '' && view.current === 0; shelf.query = ''; return left ? 'left' : 'kept' })()").arg(change)).toString();
	say(QStringLiteral("Another console, and the choice is %1 on this PC, %2 on a place, %3 in a search").arg(onPc, onPlace, found));
	evaluate(QStringLiteral("window.view = 'home'"));
	settle();
}

} // namespace

void run(QQmlApplicationEngine &engine)
{
	QObject *app = engine.rootContext()->contextProperty(QStringLiteral("app")).value<QObject *>();
	QQuickWindow *window = engine.rootObjects().isEmpty() ? nullptr
		: qobject_cast<QQuickWindow *>(engine.rootObjects().first());
	if(app && window && otherCard(window->contentItem()))
	{
		use(window, app, 1);
		use(window, app, 2);
	}
	if(window)
		choose(engine, window);
	QQuickItem *card = window ? otherCard(window->contentItem()) : nullptr;
	QObject *toast = find(engine, "toast");
	if(!app || !card || !toast)
	{
		say(QStringLiteral("Forget: missing%1%2%3").arg(QLatin1String(app ? "" : " app"),
			QLatin1String(card ? "" : " card"), QLatin1String(toast ? "" : " toast")));
		return;
	}
	const auto saved = [app]() { return app->property("consoles").toList().size(); };
	const auto shown = [&card]() { return QLatin1String(card->property("visible").toBool() ? "shown" : "hidden"); };
	// As by hand: the button that was clicked has the focus when the card goes.
	const auto forget = [&card]() {
		card->forceActiveFocus();
		QMetaObject::invokeMethod(card, "arm");
		if(QObject *armed = card->findChild<QObject *>(QStringLiteral("forgetArmed")))
			QMetaObject::invokeMethod(armed, "clicked");
	};

	QMetaObject::invokeMethod(card, "arm");
	say(QStringLiteral("Forget: armed %1").arg(QLatin1String(card->property("confirmRemoval").toBool() ? "yes" : "no")));
	QMetaObject::invokeMethod(card, "disarm");
	forget();
	say(QStringLiteral("Forget: card %1, %2 saved").arg(shown()).arg(saved()));
	// The notice's Undo: its action, then it hides (Toast.qml).
	QMetaObject::invokeMethod(toast, "action");
	QMetaObject::invokeMethod(toast, "hide");
	say(QStringLiteral("Forget after Undo: card %1, %2 saved").arg(shown()).arg(saved()));
	// The same by hand and over a window, with a notice up since before it opened: the window takes the presses outside it.
	const auto evaluate = [toast](const char *what) { return QQmlExpression(qmlContext(toast), toast, QLatin1String(what)).evaluate(); };
	evaluate("toast.show('Example notice', 'info')");
	evaluate("diagnosticsDialog.open()");
	settle();
	forget();
	settle();
	if(auto *words = toast->findChild<QQuickItem *>(QStringLiteral("toastText")))
		click(window, words->mapToScene(QPointF(words->width() / 2, words->height() / 2))); // not a press outside the window
	if(auto *undo = toast->findChild<QQuickItem *>(QStringLiteral("toastAction")))
		click(window, undo->mapToScene(QPointF(undo->width() / 2, undo->height() / 2)));
	settle();
	say(QStringLiteral("Undo over a window: card %1, %2 saved, the window %3").arg(shown()).arg(saved())
		.arg(QLatin1String(evaluate("diagnosticsDialog.opened").toBool() ? "open" : "closed")));
	evaluate("toast.hide()");
	evaluate("diagnosticsDialog.close()");
	settle();
	// Chosen before the notice went: it stays, and is the one in use.
	const QString address = card->property("address").toString();
	forget();
	QMetaObject::invokeMethod(app, "selectConsole", Q_ARG(QString, address));
	settle();
	QMetaObject::invokeMethod(toast, "hide");
	settle();
	say(QStringLiteral("Forget, and choose it: %1, %2 saved").arg(QLatin1String(app->property("consoleAddress").toString() == address
		? "in use" : "not in use")).arg(saved()));
	// The same under another notice, which stays.
	card = otherCard(window->contentItem());
	if(!card)
		return;
	const QString back = card->property("address").toString();
	forget();
	evaluate("toast.show('Example error', true)");
	QMetaObject::invokeMethod(app, "selectConsole", Q_ARG(QString, back));
	settle();
	say(QStringLiteral("Forget, and choose it under a notice: %1 saved, %2").arg(saved())
		.arg(toast->property("shown").toBool() ? toast->property("text").toString() : QStringLiteral("no notice")));
	evaluate("toast.hide()");
	settle();
	// Its address goes to another console before the notice goes: that one stays.
	card = otherCard(window->contentItem());
	if(!card)
		return;
	const QString its = card->property("address").toString();
	const auto names = [app]() {
		QStringList all;
		for(const QVariant &console : app->property("consoles").toList())
			all << console.toMap().value(QStringLiteral("name")).toString();
		return all.join(QLatin1String(", "));
	};
	const auto move = [app](const QString &from, const QString &name, const QString &to) {
		QMetaObject::invokeMethod(app, "updateConsole", Q_ARG(QString, from), Q_ARG(QString, name), Q_ARG(QString, to));
	};
	QMetaObject::invokeMethod(app, "addConsole", Q_ARG(QString, QStringLiteral("Newcomer")), Q_ARG(QString, QStringLiteral("192.0.2.88")),
		Q_ARG(QString, QStringLiteral("ps4")), Q_ARG(bool, false), Q_ARG(QString, QString()));
	settle();
	move(its, QStringLiteral("Forgotten"), its);
	settle();
	card = nullptr;
	const std::function<QQuickItem *(QQuickItem *)> cardAt = [&](QQuickItem *item) -> QQuickItem * {
		if(item->objectName() == QLatin1String("consoleCard") && item->property("address").toString() == its)
			return item;
		for(QQuickItem *child : item->childItems())
			if(QQuickItem *found = cardAt(child))
				return found;
		return nullptr;
	};
	card = cardAt(window->contentItem());
	if(!card)
		return;
	forget();
	move(its, QStringLiteral("Forgotten"), QStringLiteral("192.0.2.89"));
	move(QStringLiteral("192.0.2.88"), QStringLiteral("Newcomer"), its);
	settle();
	evaluate("toast.hide()");
	settle();
	say(QStringLiteral("Forget, and another takes its address: %1").arg(names()));
	// Another console chosen in the list of Settings, with ports of its own: nothing was typed.
	const char *other = "app.selectConsole(app.consoles.filter(function (c) { return !c.active })[0].address)";
	evaluate("app.applySettings({ installerPort: 9090 })");
	evaluate("settingsDialog.loadValues()");
	evaluate("settingsDialog.open()");
	settle();
	evaluate(other);
	settle();
	say(QStringLiteral("Settings, and another console chosen: %1").arg(QLatin1String(evaluate("settingsDialog.edited").toBool() ? "edited" : "as it was")));
	evaluate("settingsDialog.close()");
	evaluate(other);
	settle();
	// What was asked of one console is not done on another.
	const QVariantList file { QVariantMap { { QStringLiteral("path"), QStringLiteral("/data/x") } } };
	QMetaObject::invokeMethod(app, "ftpDeleteMany", Q_ARG(QVariantList, file), Q_ARG(QString, QStringLiteral("192.0.2.99")));
	settle();
	say(QStringLiteral("Delete asked of another console: %1").arg(toast->property("text").toString()));
	// Settings lists the consoles, and edits the one in use: done before it opens.
	card = otherCard(window->contentItem());
	if(!card)
		return;
	forget();
	evaluate("diagnosticsDialog.open()"); // over another window too
	settle();
	evaluate("settingsDialog.loadValues()");
	evaluate("diagnosticsDialog.close()");
	settle();
	say(QStringLiteral("Forget, and open Settings: %1 saved").arg(saved()));
	const auto add = [app](const char *address, bool select) {
		QMetaObject::invokeMethod(app, "addConsole", Q_ARG(QString, QStringLiteral("Example PS4")), Q_ARG(QString, QLatin1String(address)),
			Q_ARG(QString, QStringLiteral("ps4")), Q_ARG(bool, select), Q_ARG(QString, QString()));
		settle();
	};
	add("192.0.2.26", false);
	// And before one is added, which may be the same.
	card = otherCard(window->contentItem());
	QObject *adding = find(engine, "addConsoleDialog");
	if(!card || !adding)
		return;
	const QString again = card->property("address").toString();
	forget();
	QMetaObject::invokeMethod(adding, "open");
	const auto left3 = saved();
	add(again.toLatin1().constData(), false);
	QMetaObject::invokeMethod(adding, "close");
	evaluate("toast.hide()");
	settle();
	say(QStringLiteral("Forget, and add it again: %1 saved, then %2").arg(left3).arg(saved()));
	// With a question open the notice goes and the console stays, until it closes. Another notice does not take its Undo.
	card = otherCard(window->contentItem());
	if(!card)
		return;
	forget();
	settle();
	evaluate("diagnosticsDialog.open()");
	settle();
	evaluate("toast.show('Example notice', 'info')");
	say(QStringLiteral("Another notice: the action \"%1\"").arg(toast->property("actionText").toString()));
	evaluate("toast.hide()");
	settle();
	const auto during = saved();
	// Under a page's menu too, and a row's.
	QObject *page = find(engine, "runPayloadDialog");
	QPointer<QObject> row; // its card goes with the list, when it changes
	if(QQuickItem *used = otherCard(window->contentItem(), true))
		row = used->findChild<QObject *>(QStringLiteral("accountMenu"));
	if(!page || !row)
		return say(QStringLiteral("Forget under a menu: missing"));
	QQmlExpression(qmlContext(page), page, QStringLiteral("sortMenu.open()")).evaluate();
	evaluate("diagnosticsDialog.close()");
	settle();
	const auto underMenu = saved();
	if(row)
		QMetaObject::invokeMethod(row, "open");
	QQmlExpression(qmlContext(page), page, QStringLiteral("sortMenu.close()")).evaluate();
	settle();
	const auto underRow = saved();
	if(row)
		QMetaObject::invokeMethod(row, "close");
	settle();
	say(QStringLiteral("Forget under a window: %1 saved, %2 under a menu, %3 under a row's, %4 once it closed")
		.arg(during).arg(underMenu).arg(underRow).arg(saved()));
	card = otherCard(window->contentItem());
	if(!card)
		return;
	forget();
	const QQuickItem *left = window->activeFocusItem();
	const bool held = left == card;
	QMetaObject::invokeMethod(toast, "hide");
	// The keys left with a card that is out of the window end the app when it is next drawn.
	left = window->activeFocusItem();
	while(left && left->parentItem())
		left = left->parentItem();
	say(QStringLiteral("Forget: %1, %2").arg(QLatin1String(held ? "the card had the keys" : "the card had no keys"),
		QLatin1String(!left || left == window->contentItem() || left == window->contentItem()->parentItem() ? "the window has them" : "and kept them")));
	settle();
	say(QStringLiteral("Forget after the notice: %1 saved").arg(saved()));
	// What was sent to it from a question answered meanwhile is still to go: it stays in use. The last one: a window on its installer opens later.
	const QString first = QStringLiteral("192.0.2.27"); // a PS4: what it is to install waits for its installer
	add("192.0.2.27", true);
	card = otherCard(window->contentItem(), true);
	const QTemporaryDir folder;
	QFile package(folder.filePath(QStringLiteral("x.pkg")));
	QByteArray bytes(8192, '\0'); // a package's start, and a table of one entry at 0x1000
	bytes.replace(0, 4, "\x7F" "CNT");
	bytes[0x13] = 1;
	bytes[0x1A] = 0x10;
	if(!card || !package.open(QIODevice::WriteOnly) || package.write(bytes) != bytes.size())
		return;
	package.close();
	forget();
	evaluate("diagnosticsDialog.open()");
	settle();
	QMetaObject::invokeMethod(app, "addPaths", Q_ARG(QStringList, QStringList(package.fileName())), Q_ARG(int, 0), Q_ARG(QString, QString()));
	evaluate("toast.show('Example error', true)"); // read first: why the console stays comes after it
	evaluate("diagnosticsDialog.close()");
	settle();
	const QString error = toast->property("text").toString();
	toast->setProperty("timeout", 300);
	evaluate("toast.hide()");
	const QString why = toast->property("text").toString();
	settle(1500);
	evaluate("settingsDialog.open()");
	settle();
	const QVariantList consoles = app->property("consoles").toList();
	for(const QVariant &console : consoles)
		if(QObject *const manager = window->findChild<QObject *>(QStringLiteral("consoleManager")); manager && console.toMap().value(QStringLiteral("address")) == first)
			for(int click = 0; click < 2; ++click)
				QMetaObject::invokeMethod(manager, "confirmRemove", Q_ARG(QVariant, console));
	evaluate("settingsDialog.close()");
	settle();
	say(QStringLiteral("Forget with a file on its way: %1, %2 saved, %3, then %4 And removed in Settings: %5").arg(QLatin1String(app->property("consoleAddress").toString() == first
		? "in use" : "not in use")).arg(saved()).arg(error, why, toast->property("text").toString()));
	// With another in use, its job still keeps it.
	add("192.0.2.28", true);
	say(QStringLiteral("And with another in use: %1").arg(evaluate("app.staysInList('192.0.2.27')").toString()));
	// Two in a row, and work came for the first meanwhile: why it stays is not lost under the second's notice.
	add("192.0.2.29", false);
	toast->setProperty("timeout", 5000); // still there when the second goes, however slow the machine
	evaluate("streamArea.forget('192.0.2.28', 'First')");
	QMetaObject::invokeMethod(app, "addPaths", Q_ARG(QStringList, QStringList(package.fileName())), Q_ARG(int, 0), Q_ARG(QString, QString()));
	settle();
	evaluate("streamArea.forget('192.0.2.29', 'Second')");
	say(QStringLiteral("Forget two in a row: %1").arg(toast->property("text").toString()));
}

} // namespace orbislink::forgetselftest
