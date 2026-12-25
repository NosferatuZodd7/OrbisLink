// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/forget_selftest.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QMouseEvent>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QVariant>
#include <cstdio>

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

// The first card of a console that is not the one in use, by the item tree
// (a Repeater's items are not QObject children of the page).
QQuickItem *otherCard(QQuickItem *item)
{
	if(item->objectName() == QLatin1String("consoleCard") && !item->property("current").toBool())
		return item;
	for(QQuickItem *child : item->childItems())
		if(QQuickItem *found = otherCard(child))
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
}

} // namespace orbislink::forgetselftest
