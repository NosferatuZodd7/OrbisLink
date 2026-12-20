// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/layout_report.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QKeyEvent>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace orbislink::layoutreport {
namespace {

const QStringList kControls = {
	QStringLiteral("StyledButton"), QStringLiteral("StyledToolButton"), QStringLiteral("StyledField"),
	QStringLiteral("StyledCombo"), QStringLiteral("Tag"), QStringLiteral("SegmentedControl"),
	QStringLiteral("ConsoleSwitch"), QStringLiteral("StyledCheck"), QStringLiteral("StyledTab"),
	QStringLiteral("InlineField"),
};
const QStringList kCards = {
	QStringLiteral("ConsoleCard"), QStringLiteral("AddConsoleCard"), QStringLiteral("SiblingTipCard"),
	QStringLiteral("JobCard"), QStringLiteral("FolderCard"), QStringLiteral("SourceCard"),
	QStringLiteral("TitleCard"),
};

// The QML type an item is, or one it derives from, among `names`
// ("StyledButton_QMLTYPE_12" is a StyledButton; so is a file whose root is one).
QString typeAmong(const QObject *object, const QStringList &names)
{
	for(const QMetaObject *meta = object->metaObject(); meta; meta = meta->superClass())
	{
		QString name = QString::fromLatin1(meta->className());
		const qsizetype cut = name.indexOf(QLatin1String("_QML"));
		if(cut > 0)
			name.truncate(cut);
		if(names.contains(name))
			return name;
	}
	return {};
}

bool inherits(const QObject *object, const char *className)
{
	for(const QMetaObject *meta = object->metaObject(); meta; meta = meta->superClass())
		if(qstrcmp(meta->className(), className) == 0)
			return true;
	return false;
}

QRectF sceneRect(const QQuickItem *item)
{
	return item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
}

QString rectText(const QRectF &r)
{
	return QStringLiteral("%1,%2 %3x%4")
		.arg(r.x(), 0, 'f', 1).arg(r.y(), 0, 'f', 1).arg(r.width(), 0, 'f', 1).arg(r.height(), 0, 'f', 1);
}

QString describe(const QQuickItem *item, const QString &type)
{
	QString label = item->objectName();
	const QVariant text = item->property("text");
	if(label.isEmpty() && text.metaType().id() == QMetaType::QString)
		label = text.toString();
	if(label.isEmpty())
	{
		const QVariant name = item->property("iconName");
		if(name.metaType().id() == QMetaType::QString && !name.toString().isEmpty())
			label = QStringLiteral("icon ") + name.toString();
	}
	if(label.size() > 48)
		label = label.left(47) + QChar(0x2026);
	return label.isEmpty() ? type : QStringLiteral("%1 \"%2\"").arg(type, label);
}

bool shown(const QQuickItem *item)
{
	if(!item->isVisible() || item->width() <= 0 || item->height() <= 0)
		return false;
	for(const QQuickItem *at = item; at; at = at->parentItem())
		if(at->opacity() < 0.01)
			return false;
	return true;
}

// False when a clipping view between the item and `stop` hides part of it:
// scrolled out (or half out) of a list, not a fault of the layout.
bool unclipped(const QQuickItem *item, const QQuickItem *stop)
{
	const QRectF rect = sceneRect(item).adjusted(0.5, 0.5, -0.5, -0.5);
	for(const QQuickItem *at = item->parentItem(); at && at != stop; at = at->parentItem())
		if(at->clip() && !sceneRect(at).contains(rect))
			return false;
	return true;
}

QObject *toolTipOf(const QQuickItem *item)
{
	for(QObject *child : item->children())
		if(inherits(child, "QQuickToolTipAttached"))
			return child;
	return nullptr;
}

struct Walk
{
	QQuickWindow *window = nullptr;
	QStringList lines;
	QSet<QString> seen;

	void add(const QString &line)
	{
		if(!seen.contains(line))
		{
			seen.insert(line);
			lines << line;
		}
	}

	// The card, plate or dialog the control sits in, and how far inside its
	// edge the control must stay.
	const QQuickItem *containerOf(const QQuickItem *item, qreal *inset) const
	{
		for(const QQuickItem *at = item->parentItem(); at; at = at->parentItem())
		{
			if(inherits(at, "QQuickPopupItem"))
			{
				const bool dialog = at->parent() && inherits(at->parent(), "QQuickDialog");
				*inset = dialog ? 16 : 4;
				return at;
			}
			if(!typeAmong(at, kCards).isEmpty() || !typeAmong(at, {QStringLiteral("Plate")}).isEmpty())
			{
				*inset = 4;
				return at;
			}
		}
		return nullptr;
	}

	// On a whole pixel at scale 1: an edge between two pixels draws blurred.
	void snapped(const QQuickItem *item, const QString &name)
	{
		const QRectF rect = sceneRect(item);
		auto off = [](qreal v) { return std::abs(v - std::round(v)) > 0.01; };
		if(window->effectiveDevicePixelRatio() == 1 && (off(rect.x()) || off(rect.y())))
			add(QStringLiteral("snap: %1 at %2 is between pixels").arg(name, rectText(rect)));
	}

	void control(QQuickItem *item, const QString &type)
	{
		const QRectF rect = sceneRect(item);
		const QString name = describe(item, type);
		snapped(item, name);

		// Inside the window.
		const QRectF windowRect(0, 0, window->width(), window->height());
		if(!windowRect.adjusted(-0.5, -0.5, 0.5, 0.5).contains(rect))
			add(QStringLiteral("window: %1 at %2 is past the window's edge").arg(name, rectText(rect)));

		// Inside its card, with room to spare.
		qreal inset = 4;
		if(const QQuickItem *box = containerOf(item, &inset))
		{
			if(unclipped(item, box))
			{
				const QRectF inner = sceneRect(box).adjusted(inset - 0.5, inset - 0.5, -inset + 0.5, -inset + 0.5);
				if(!inner.contains(rect))
				{
					QString boxType = typeAmong(box, kCards + QStringList{QStringLiteral("Plate")});
					if(boxType.isEmpty())
						boxType = QStringLiteral("popup");
					add(QStringLiteral("contain: %1 at %2 crosses %3 at %4 (inset %5)")
							.arg(name, rectText(rect), describe(box, boxType), rectText(sceneRect(box)))
							.arg(inset));
				}
			}
		}

		// One height per size (a segmented control stacked in a column: its width).
		const qreal h = type == QLatin1String("SegmentedControl") ? std::min(item->width(), item->height())
																   : item->height();
		QList<qreal> allowed;
		if(type == QLatin1String("StyledButton") || type == QLatin1String("StyledToolButton"))
			allowed = {28, 36, 44};
		else if(type == QLatin1String("StyledField") || type == QLatin1String("StyledCombo")
				|| type == QLatin1String("SegmentedControl") || type == QLatin1String("InlineField"))
			allowed = {28, 36};
		else if(type == QLatin1String("Tag"))
			allowed = {20, 24};
		else if(type == QLatin1String("StyledTab"))
			allowed = {36};
		bool fits = allowed.isEmpty();
		for(const qreal a : allowed)
			fits = fits || std::abs(h - a) < 0.5;
		if(!fits)
			add(QStringLiteral("size: %1 at %2 is %3 px high").arg(name, rectText(rect)).arg(h));
	}

	void text(QQuickItem *item)
	{
		if(!item->property("truncated").toBool())
			return;
		if(!typeAmong(item, {QStringLiteral("ElideText")}).isEmpty())
			return;
		// Fine when a tooltip shows it whole: its own, or its button's.
		const QString whole = item->property("text").toString();
		const QQuickItem *at = item;
		for(int level = 0; at && level < 4; ++level, at = at->parentItem())
		{
			if(QObject *tip = toolTipOf(at); tip && tip->property("text").toString().contains(whole))
				return;
			if(level > 0 && !typeAmong(at, kControls).isEmpty())
				break;
		}
		add(QStringLiteral("cut: text \"%1\" at %2 is cut")
				.arg(item->property("text").toString().left(60), rectText(sceneRect(item))));
	}

	void visit(QQuickItem *item, QQuickItem *top)
	{
		if(!shown(item))
			return;
		const QString type = typeAmong(item, kControls);
		if(!type.isEmpty() && unclipped(item, top))
			control(item, type);
		else if(type.isEmpty() && inherits(item, "QQuickText") && unclipped(item, top))
			text(item);

		const QList<QQuickItem *> children = item->childItems();
		// Siblings drawn over each other; cards side by side of unequal height.
		QList<QPair<QQuickItem *, QString>> controls;
		QList<QQuickItem *> cards;
		for(QQuickItem *child : children)
		{
			if(!shown(child) || !unclipped(child, top))
				continue;
			const QString childType = typeAmong(child, kControls);
			if(!childType.isEmpty())
				controls << qMakePair(child, childType);
			const bool plate = !typeAmong(child, {QStringLiteral("Plate")}).isEmpty();
			if(!typeAmong(child, kCards).isEmpty()
				|| (plate && child->property("level").toString() == QLatin1String("raised")))
			{
				cards << child;
				snapped(child, describe(child, plate ? QStringLiteral("Plate") : typeAmong(child, kCards)));
			}
		}
		for(qsizetype i = 0; i < controls.size(); ++i)
			for(qsizetype j = i + 1; j < controls.size(); ++j)
			{
				const QRectF a = sceneRect(controls[i].first);
				const QRectF b = sceneRect(controls[j].first);
				const QRectF both = a.intersected(b);
				if(both.width() > 0.5 && both.height() > 0.5)
					add(QStringLiteral("overlap: %1 at %2 and %3 at %4")
							.arg(describe(controls[i].first, controls[i].second), rectText(a),
								 describe(controls[j].first, controls[j].second), rectText(b)));
			}
		for(qsizetype i = 0; i < cards.size(); ++i)
			for(qsizetype j = i + 1; j < cards.size(); ++j)
			{
				const QRectF a = sceneRect(cards[i]);
				const QRectF b = sceneRect(cards[j]);
				if(std::abs(a.y() - b.y()) < 1 && std::abs(a.height() - b.height()) > 0.5
					&& (a.right() <= b.left() + 0.5 || b.right() <= a.left() + 0.5))
					add(QStringLiteral("row: cards side by side at %1 and %2 differ in height")
							.arg(rectText(a), rectText(b)));
			}

		for(QQuickItem *child : children)
			visit(child, top);
	}
};

QQuickItem *overlayOf(QQuickWindow *window)
{
	for(QQuickItem *child : window->contentItem()->childItems())
		if(inherits(child, "QQuickOverlay"))
			return child;
	return nullptr;
}

void settle(int ms)
{
	QEventLoop loop;
	QTimer::singleShot(ms, &loop, &QEventLoop::quit);
	loop.exec();
}

void say(const QString &line)
{
	fputs((line + QLatin1Char('\n')).toUtf8().constData(), stdout);
	fflush(stdout);
}

void pressEscape(QQuickWindow *window)
{
	QKeyEvent press(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
	QKeyEvent release(QEvent::KeyRelease, Qt::Key_Escape, Qt::NoModifier);
	QCoreApplication::sendEvent(window, &press);
	QCoreApplication::sendEvent(window, &release);
}

} // namespace

QStringList check(QQuickWindow *window, QQuickItem *root)
{
	Walk walk;
	walk.window = window;
	QQuickItem *top = root ? root : window->contentItem();
	walk.visit(top, top);
	return walk.lines;
}

bool write(QQuickWindow *window, const QString &path)
{
	QFile file(path);
	if(!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
		return false;
	const QStringList lines = check(window);
	file.write((lines.isEmpty() ? QStringLiteral("clean\n") : lines.join(QLatin1Char('\n')) + QLatin1Char('\n'))
				   .toUtf8());
	return true;
}

int run(QQmlApplicationEngine &engine, const QStringList &pages)
{
	QQuickWindow *window = nullptr;
	for(QObject *root : engine.rootObjects())
		if(!window)
			window = qobject_cast<QQuickWindow *>(root);
	if(!window)
	{
		say(QStringLiteral("Layout: no window"));
		return 1;
	}
	int faults = 0;
	QString size = QStringLiteral("%1x%2").arg(window->width()).arg(window->height());
	for(const QString &page : pages)
	{
		// "size=910x560": the window at that size for the pages after it.
		if(page.startsWith(QLatin1String("size=")))
		{
			const QStringList wh = page.mid(5).split(QLatin1Char('x'));
			if(wh.size() == 2)
			{
				window->resize(wh[0].toInt(), wh[1].toInt());
				settle(800);
				size = QStringLiteral("%1x%2").arg(window->width()).arg(window->height());
			}
			continue;
		}
		QQuickItem *root = nullptr;
		bool dialog = false;
		// "settings" is its first section; "settings:N" another (0-6).
		if(page == QLatin1String("settings") || page.startsWith(QLatin1String("settings:")))
		{
			const int section = page.contains(QLatin1Char(':')) ? page.section(QLatin1Char(':'), 1).toInt() : 0;
			QMetaObject::invokeMethod(window, "openSettings", Q_ARG(QVariant, QVariant(section)));
			dialog = true;
		}
		else if(page == QLatin1String("confirm"))
		{
			// The Store's removal question: ConfirmDialog in a GlassDialog, with its consent box.
			QObject *confirm = window->findChild<QObject *>(QStringLiteral("storeRemoveConfirm"));
			if(!confirm)
			{
				say(QStringLiteral("Layout confirm: missing"));
				++faults;
				continue;
			}
			confirm->setProperty("payload", QStringLiteral("PPSA00000"));
			QMetaObject::invokeMethod(confirm, "open");
			dialog = true;
		}
		else if(page == QLatin1String("diagnostics"))
		{
			QObject *diagnostics = window->findChild<QObject *>(QStringLiteral("diagnosticsDialog"));
			if(!diagnostics)
			{
				say(QStringLiteral("Layout diagnostics: missing"));
				++faults;
				continue;
			}
			QMetaObject::invokeMethod(diagnostics, "open");
			dialog = true;
		}
		else
			window->setProperty("view", page);
		settle(dialog ? 1500 : 2500);
		if(dialog)
			root = overlayOf(window);
		const QStringList lines = check(window, root);
		faults += int(lines.size());
		say(lines.isEmpty() ? QStringLiteral("Layout %1 %2: clean").arg(page, size)
							: QStringLiteral("Layout %1 %2: %3 fault(s)").arg(page, size).arg(lines.size()));
		for(const QString &line : lines)
			say(QStringLiteral("  ") + line);
		if(dialog)
		{
			pressEscape(window);
			settle(800);
		}
	}
	return faults;
}

} // namespace orbislink::layoutreport
