// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/forget_selftest.h"

#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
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

} // namespace

void run(QQmlApplicationEngine &engine)
{
	QObject *app = engine.rootContext()->contextProperty(QStringLiteral("app")).value<QObject *>();
	QQuickWindow *window = engine.rootObjects().isEmpty() ? nullptr
		: qobject_cast<QQuickWindow *>(engine.rootObjects().first());
	QObject *card = window ? otherCard(window->contentItem()) : nullptr;
	QObject *toast = find(engine, "toast");
	if(!app || !card || !toast)
	{
		say(QStringLiteral("Forget: missing%1%2%3").arg(QLatin1String(app ? "" : " app"),
			QLatin1String(card ? "" : " card"), QLatin1String(toast ? "" : " toast")));
		return;
	}
	const auto saved = [app]() { return app->property("consoles").toList().size(); };
	const auto shown = [card]() { return QLatin1String(card->property("visible").toBool() ? "shown" : "hidden"); };
	const auto forget = [card]() {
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
	forget();
	QMetaObject::invokeMethod(toast, "hide");
	say(QStringLiteral("Forget after the notice: %1 saved").arg(saved()));
}

} // namespace orbislink::forgetselftest
