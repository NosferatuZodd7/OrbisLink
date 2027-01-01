// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/design_selftest.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFont>
#include <QKeyEvent>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QTimer>
#include <algorithm>
#include <functional>
#include <cstdio>

namespace orbislink::designselftest {
namespace {

void say(const QString &line)
{
	fputs((line + QLatin1Char('\n')).toUtf8().constData(), stdout);
	fflush(stdout);
}

void settle(int ms)
{
	QEventLoop loop;
	QTimer::singleShot(ms, &loop, &QEventLoop::quit);
	loop.exec();
}

void press(QQuickWindow *window, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
{
	QKeyEvent down(QEvent::KeyPress, key, modifiers);
	QKeyEvent up(QEvent::KeyRelease, key, modifiers);
	QCoreApplication::sendEvent(window, &down);
	QCoreApplication::sendEvent(window, &up);
	settle(60);
}

QQuickWindow *windowOf(QQmlApplicationEngine &engine)
{
	for(QObject *root : engine.rootObjects())
		if(auto *window = qobject_cast<QQuickWindow *>(root))
			return window;
	return nullptr;
}

bool typeIs(const QObject *object, const char *prefix)
{
	return QLatin1String(object->metaObject()->className()).startsWith(QLatin1String(prefix));
}

bool shown(const QQuickItem *item)
{
	for(const QQuickItem *at = item; at; at = at->parentItem())
		if(!at->isVisible() || at->opacity() <= 0)
			return false;
	return true;
}

QQuickItem *ancestor(QQuickItem *item, const char *prefix)
{
	for(QQuickItem *at = item; at; at = at->parentItem())
		if(typeIs(at, prefix))
			return at;
	return nullptr;
}

bool within(QQuickItem *item, QQuickItem *container)
{
	for(QQuickItem *at = item; at; at = at->parentItem())
		if(at == container)
			return true;
	return false;
}

// The visible items under `root` that Tab stops at.
void tabStops(QQuickItem *root, QList<QQuickItem *> &out)
{
	if(!root->isVisible() || root->opacity() <= 0)
		return;
	if(root->activeFocusOnTab() && root->isEnabled())
		out << root;
	for(QQuickItem *child : root->childItems())
		tabStops(child, out);
}

QList<QQuickItem *> findAll(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
{
	QList<QQuickItem *> out;
	if(match(root))
		out << root;
	for(QQuickItem *child : root->childItems())
		out << findAll(child, match);
	return out;
}

// The focus ring a control shows for the keyboard: a FocusRing (FocusRing.qml)
// drawn inside it.
bool ringShown(QQuickItem *item)
{
	return !findAll(item, [](QQuickItem *at) { return typeIs(at, "FocusRing") && shown(at); }).isEmpty();
}

QQuickItem *overlayOf(QQuickWindow *window)
{
	for(QQuickItem *child : window->contentItem()->childItems())
		if(child->inherits("QQuickOverlay"))
			return child;
	return nullptr;
}

QString describe(QQuickItem *item)
{
	if(!item)
		return QStringLiteral("nothing");
	QString name = QString::fromLatin1(item->metaObject()->className()).section(QLatin1Char('_'), 0, 0);
	const QString text = item->property("text").toString();
	if(!text.isEmpty())
		name += QStringLiteral(" \"%1\"").arg(text);
	else if(!item->objectName().isEmpty())
		name += QStringLiteral(" %1").arg(item->objectName());
	return name;
}

// Tab pressed until the focus comes back where it started (at most `limit`
// times); the stops in order.
QList<QQuickItem *> tabRound(QQuickWindow *window, int limit)
{
	QList<QQuickItem *> stops;
	QQuickItem *first = window->activeFocusItem();
	for(int i = 0; i < limit; ++i)
	{
		press(window, Qt::Key_Tab);
		QQuickItem *now = window->activeFocusItem();
		if(!now || now == first || (!stops.isEmpty() && now == stops.first()))
			break;
		stops << now;
	}
	return stops;
}

} // namespace

int focus(QQmlApplicationEngine &engine)
{
	QQuickWindow *window = windowOf(engine);
	if(!window)
	{
		say(QStringLiteral("Focus: no window"));
		return 1;
	}
	int faults = 0;
	const auto fault = [&faults](const QString &line) {
		say(line);
		++faults;
	};
	window->setProperty("view", QStringLiteral("home"));
	window->requestActivate();
	settle(1500);

	// The sidebar's items and the console cards, as Tab should find them.
	QQuickItem *content = window->contentItem();
	const QList<QQuickItem *> navs = findAll(content, [](QQuickItem *at) { return typeIs(at, "SideNav"); });
	QList<QQuickItem *> navStops;
	if(!navs.isEmpty())
		tabStops(navs.first(), navStops);
	const QList<QQuickItem *> cards = findAll(content, [](QQuickItem *at) {
		return at->objectName() == QLatin1String("consoleCard") && shown(at);
	});
	if(navStops.isEmpty() || cards.size() < 2)
	{
		fault(QStringLiteral("Focus: missing (%1 sidebar item(s), %2 console card(s))").arg(navStops.size()).arg(cards.size()));
		return faults;
	}

	// Round the window from the first sidebar item.
	navStops.first()->forceActiveFocus(Qt::TabFocusReason);
	settle(200);
	QList<QQuickItem *> stops = tabRound(window, 400);
	stops.prepend(navStops.first());
	const bool closed = stops.size() < 400 && window->activeFocusItem() == navStops.first();
	if(closed)
		say(QStringLiteral("Focus round: closes after %1 stop(s), no trap").arg(stops.size()));
	else
		fault(QStringLiteral("Focus round: does not come back (%1 stop(s), now on %2)")
				  .arg(stops.size()).arg(describe(window->activeFocusItem())));
	const QSet<QQuickItem *> reached(stops.begin(), stops.end());
	int navMissed = 0;
	for(QQuickItem *item : navStops)
		if(!reached.contains(item))
		{
			++navMissed;
			say(QStringLiteral("  not reached: %1").arg(describe(item)));
		}
	if(navMissed == 0)
		say(QStringLiteral("Focus sidebar: every item reached (%1)").arg(navStops.size()));
	else
		fault(QStringLiteral("Focus sidebar: %1 of %2 item(s) not reached").arg(navMissed).arg(navStops.size()));
	int cardsMissed = 0;
	for(QQuickItem *card : cards)
		if(!reached.contains(card))
			++cardsMissed;
	if(cardsMissed == 0)
		say(QStringLiteral("Focus console cards: every card reached (%1)").arg(cards.size()));
	else
		fault(QStringLiteral("Focus console cards: %1 of %2 not reached").arg(cardsMissed).arg(cards.size()));
	// Reading order: the sidebar before the page.
	int lastNav = -1, firstCard = int(stops.size());
	for(int i = 0; i < stops.size(); ++i)
	{
		if(navStops.contains(stops[i]))
			lastNav = i;
		if(cards.contains(stops[i]))
			firstCard = std::min(firstCard, i);
	}
	if(lastNav < firstCard)
		say(QStringLiteral("Focus order: the sidebar, then the page"));
	else
		fault(QStringLiteral("Focus order: a console card comes before the end of the sidebar"));
	// Every stop shows its ring.
	int ringless = 0;
	for(QQuickItem *item : stops)
	{
		item->forceActiveFocus(Qt::TabFocusReason);
		settle(30);
		if(!ringShown(item) && !ringShown(item->parentItem()))
		{
			++ringless;
			say(QStringLiteral("  no ring: %1").arg(describe(item)));
		}
	}
	if(ringless == 0)
		say(QStringLiteral("Focus ring: shown at every stop"));
	else
		fault(QStringLiteral("Focus ring: missing at %1 of %2 stop(s)").arg(ringless).arg(stops.size()));

	// F6 (Main.qml's nextPane): from the sidebar to another pane.
	// shortcut: calls nextPane() as the F6 Shortcut does; a key event sent to
	// the window does not reach QML Shortcuts without the platform's input path.
	navStops.first()->forceActiveFocus(Qt::TabFocusReason);
	QMetaObject::invokeMethod(window, "nextPane", Q_ARG(QVariant, QVariant(1)));
	settle(100);
	if(window->activeFocusItem() && !within(window->activeFocusItem(), navs.first()))
		say(QStringLiteral("Focus F6: moves to the next pane"));
	else
		fault(QStringLiteral("Focus F6: stays in the sidebar"));

	// Settings from the keyboard: its rail, then Esc back to the opener.
	QQuickItem *settingsItem = nullptr;
	QQuickItem *logItem = nullptr;
	for(QQuickItem *item : navStops)
	{
		if(item->property("iconName").toString() == QLatin1String("settings") && !settingsItem)
			settingsItem = item;
		if(item->property("iconName").toString() == QLatin1String("log") && !logItem)
			logItem = item;
	}
	QQuickItem *overlay = overlayOf(window);
	if(!settingsItem || !logItem || !overlay)
	{
		fault(QStringLiteral("Focus Settings: missing (settings %1, log %2)")
				  .arg(QLatin1String(settingsItem ? "yes" : "no"), QLatin1String(logItem ? "yes" : "no")));
		return faults;
	}
	settingsItem->forceActiveFocus(Qt::TabFocusReason);
	press(window, Qt::Key_Return);
	settle(1200);
	QList<QQuickItem *> rail = findAll(overlay, [](QQuickItem *at) {
		return QLatin1String(at->metaObject()->className()).contains(QLatin1String("RailItem")) && shown(at);
	});
	const QList<QQuickItem *> inSettings = tabRound(window, 200);
	int railMissed = 0;
	for(QQuickItem *item : rail)
		if(!inSettings.contains(item) && window->activeFocusItem() != item)
			++railMissed;
	if(rail.isEmpty())
		fault(QStringLiteral("Focus Settings rail: missing"));
	else if(railMissed == 0)
		say(QStringLiteral("Focus Settings rail: every section reached (%1)").arg(rail.size()));
	else
		fault(QStringLiteral("Focus Settings rail: %1 of %2 section(s) not reached").arg(railMissed).arg(rail.size()));
	int outside = 0;
	for(QQuickItem *item : inSettings)
		if(!within(item, overlay))
			++outside;
	if(outside == 0)
		say(QStringLiteral("Focus Settings: Tab stays inside (%1 stop(s))").arg(inSettings.size()));
	else
		fault(QStringLiteral("Focus Settings: Tab leaves the dialog %1 time(s)").arg(outside));
	press(window, Qt::Key_Escape);
	settle(800);
	if(window->activeFocusItem() == settingsItem)
		say(QStringLiteral("Focus Settings after Esc: closed, focus back on its opener"));
	else
		fault(QStringLiteral("Focus Settings after Esc: focus on %1").arg(describe(window->activeFocusItem())));

	// The log dialog likewise.
	logItem->forceActiveFocus(Qt::TabFocusReason);
	press(window, Qt::Key_Return);
	settle(1200);
	const QList<QQuickItem *> inLog = tabRound(window, 200);
	outside = 0;
	for(QQuickItem *item : inLog)
		if(!within(item, overlay))
			++outside;
	if(!inLog.isEmpty() && outside == 0)
		say(QStringLiteral("Focus dialog: Tab stays inside (%1 stop(s))").arg(inLog.size()));
	else
		fault(QStringLiteral("Focus dialog: %1 stop(s), %2 outside it").arg(inLog.size()).arg(outside));
	press(window, Qt::Key_Escape);
	settle(800);
	if(window->activeFocusItem() == logItem)
		say(QStringLiteral("Focus dialog after Esc: closed, focus back on its opener"));
	else
		fault(QStringLiteral("Focus dialog after Esc: focus on %1").arg(describe(window->activeFocusItem())));
	say(faults == 0 ? QStringLiteral("Focus: clean") : QStringLiteral("Focus: %1 fault(s)").arg(faults));
	return faults;
}

int themes(QQmlApplicationEngine &engine)
{
	QQuickWindow *window = windowOf(engine);
	QObject *app = engine.rootContext()->contextProperty(QStringLiteral("app")).value<QObject *>();
	QObject *diagnostics = window ? window->findChild<QObject *>(QStringLiteral("diagnosticsDialog")) : nullptr;
	QObject *picker = window ? window->findChild<QObject *>(QStringLiteral("consolePicker")) : nullptr;
	if(!window || !app || !diagnostics || !picker)
	{
		say(QStringLiteral("Themes: missing"));
		return 1;
	}
	const QStringList names = { QStringLiteral("dark"), QStringLiteral("glass"), QStringLiteral("light"),
								QStringLiteral("orbit-graphite"), QStringLiteral("orbit-indigo"),
								QStringLiteral("tactical"), QStringLiteral("ember"), QStringLiteral("bloom") };
	const QStringList motions = { QStringLiteral("on"), QStringLiteral("reduced"), QStringLiteral("off") };
	const auto saved = [app]() {
		QVariantMap values;
		QMetaObject::invokeMethod(app, "settingsMap", Q_RETURN_ARG(QVariantMap, values));
		return values.value(QStringLiteral("theme")).toString();
	};
	const QString wasTheme = saved();
	const QString wasMotion = app->property("backgroundAnimation").toString();
	QQmlExpression drawn(qmlContext(window), window, QStringLiteral("Theme.name + ' ' + Theme.motion"));
	int switched = 0, faults = 0, still = 0;
	for(const QString &name : names)
		for(const QString &motion : motions)
		{
			QMetaObject::invokeMethod(app, "setTheme", Q_ARG(QString, name));
			QMetaObject::invokeMethod(app, "setBackgroundAnimation", Q_ARG(QString, motion));
			settle(300);
			const QString expected = name + QLatin1Char(' ') + (motion == QLatin1String("on") ? QStringLiteral("full") : motion);
			const QString now = drawn.evaluate().toString();
			if(saved() != name || now != expected)
			{
				say(QStringLiteral("Themes: %1 under %2 not taken (drawn as %3)").arg(name, motion, now));
				++faults;
				continue;
			}
			// Motion Off: the Orbit scene stands still (no new frame).
			const QList<QQuickItem *> orbits = findAll(window->contentItem(), [](QQuickItem *at) {
				return typeIs(at, "OrbitBackground");
			});
			if(name.startsWith(QLatin1String("orbit-")) && orbits.isEmpty())
			{
				say(QStringLiteral("Themes: %1 has no Orbit scene").arg(name));
				++faults;
			}
			// The scene drawn with letters: there in Ember and Bloom, and still unless Motion is Full.
			const QList<QQuickItem *> scenes = findAll(window->contentItem(), [](QQuickItem *at) {
				return typeIs(at, "orbislink::qt::AsciiItem") || typeIs(at, "AsciiScene");
			});
			if(scenes.isEmpty() == (name == QLatin1String("ember") || name == QLatin1String("bloom")))
			{
				say(QStringLiteral("Themes: %1 drew %2 scene(s) with letters").arg(name).arg(scenes.size()));
				++faults;
			}
			if(motion != QLatin1String("on") && !scenes.isEmpty())
			{
				const int before = scenes.first()->property("frames").toInt();
				settle(700);
				if(scenes.first()->property("frames").toInt() != before)
				{
					say(QStringLiteral("Themes: %1 under Motion %2 drew its scene").arg(name, motion));
					++faults;
				}
			}
			// What a person wrote is never put in capitals.
			const QString named = app->property("consoleName").toString();
			for(const QQuickItem *text : findAll(window->contentItem(), [&named](QQuickItem *at) {
					return !named.isEmpty() && typeIs(at, "QQuickText") && at->property("text").toString().contains(named);
				}))
				if(text->property("font").value<QFont>().capitalization() == QFont::AllUppercase)
				{
					say(QStringLiteral("Themes: %1 put the console's name in capitals").arg(name));
					++faults;
				}
			if(motion == QLatin1String("off") && !orbits.isEmpty())
			{
				const int before = orbits.first()->property("frames").toInt();
				settle(700);
				const int after = orbits.first()->property("frames").toInt();
				if(after != before || orbits.first()->property("fps").toInt() != 0)
				{
					say(QStringLiteral("Themes: %1 under Motion Off drew %2 frame(s) at %3 fps")
							.arg(name).arg(after - before).arg(orbits.first()->property("fps").toInt()));
					++faults;
				}
				else
					++still;
			}
			QMetaObject::invokeMethod(window, "openSettings", Q_ARG(QVariant, QVariant(4)));
			settle(500);
			press(window, Qt::Key_Escape);
			QMetaObject::invokeMethod(diagnostics, "open");
			settle(400);
			press(window, Qt::Key_Escape);
			QMetaObject::invokeMethod(picker, "open");
			settle(300);
			press(window, Qt::Key_Escape);
			settle(200);
			++switched;
		}
	// Back to what the file had: the run leaves the settings as it found them.
	QMetaObject::invokeMethod(app, "setTheme", Q_ARG(QString, wasTheme));
	QMetaObject::invokeMethod(app, "setBackgroundAnimation", Q_ARG(QString, wasMotion));
	settle(300);
	say(QStringLiteral("Themes: %1 switched, the Orbit scene still under Motion Off in %2").arg(switched).arg(still));
	return faults;
}

} // namespace orbislink::designselftest
