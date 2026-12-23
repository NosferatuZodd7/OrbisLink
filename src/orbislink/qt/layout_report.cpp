// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/layout_report.h"

#include <QAccessible>
#include <QColor>
#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QFontMetricsF>
#include <QJSValue>
#include <QKeyEvent>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlIncubationController>
#include <QQuickItem>
#include <QQuickWindow>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <algorithm>
#include <functional>
#include <cmath>
#include <cstdio>
#include <memory>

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

// The type an item is, for the report ("RailItem", "Rectangle").
QString typeName(const QQuickItem *item)
{
	QString type = QString::fromLatin1(item->metaObject()->className());
	const qsizetype cut = type.indexOf(QLatin1String("_QML"));
	if(cut > 0)
		type.truncate(cut);
	if(type.startsWith(QLatin1String("QQuick")))
		type = type.mid(6);
	return type;
}

// A control that is not one of kControls: an item a user clicks or ticks
// (a rail item, a pill, a row), by its accessible role, or taking the Tab
// focus with a click handler of its own.
bool clickable(const QQuickItem *item)
{
	for(QObject *child : item->children())
		if(inherits(child, "QQuickAccessibleAttached"))
			switch(child->property("role").toInt())
			{
			case QAccessible::Button:
			case QAccessible::ButtonMenu:
			case QAccessible::CheckBox:
			case QAccessible::RadioButton:
			case QAccessible::PageTab:
			case QAccessible::ListItem:
				return true;
			default:
				break;
			}
	if(!item->activeFocusOnTab())
		return false;
	for(QObject *child : item->children())
		if(inherits(child, "QQuickTapHandler"))
			return true;
	for(const QQuickItem *child : item->childItems())
		if(inherits(child, "QQuickMouseArea") && child->isEnabled())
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

qreal real(const QQuickItem *item, const char *name)
{
	return item->property(name).toReal();
}

bool shown(const QQuickItem *item)
{
	// A text squeezed to no width still draws its letters, or is cut to nothing.
	const bool letters = inherits(item, "QQuickText")
		&& (real(item, "contentWidth") > 0 || item->property("truncated").toBool());
	if(!item->isVisible() || (!letters && (item->width() <= 0 || item->height() <= 0)))
		return false;
	for(const QQuickItem *at = item; at; at = at->parentItem())
		if(at->opacity() < 0.01)
			return false;
	return true;
}

bool inOverlay(const QQuickItem *item)
{
	for(const QQuickItem *at = item; at; at = at->parentItem())
		if(inherits(at, "QQuickOverlay"))
			return true;
	return false;
}

// The popup (menu, dialog) an item is drawn in, if any.
const QQuickItem *popupOf(const QQuickItem *item)
{
	for(const QQuickItem *at = item; at; at = at->parentItem())
		if(inherits(at, "QQuickPopupItem"))
			return at;
	return nullptr;
}

bool isAncestor(const QQuickItem *ancestor, const QQuickItem *item)
{
	for(const QQuickItem *at = item->parentItem(); at; at = at->parentItem())
		if(at == ancestor)
			return true;
	return false;
}

// Whether `a` is drawn after `b`, so over it where they meet: siblings in
// order of z, then of the child list; neither an ancestor of the other.
bool drawnOver(const QQuickItem *a, const QQuickItem *b)
{
	QList<const QQuickItem *> pa, pb;
	for(const QQuickItem *at = a; at; at = at->parentItem())
		pa.prepend(at);
	for(const QQuickItem *at = b; at; at = at->parentItem())
		pb.prepend(at);
	qsizetype i = 0;
	while(i < pa.size() && i < pb.size() && pa[i] == pb[i])
		++i;
	if(i == 0 || i == pa.size() || i == pb.size())
		return false;
	const QQuickItem *ca = pa[i];
	const QQuickItem *cb = pb[i];
	if(ca->z() != cb->z())
		return ca->z() > cb->z();
	const QList<QQuickItem *> children = pa[i - 1]->childItems();
	return children.indexOf(const_cast<QQuickItem *>(ca)) > children.indexOf(const_cast<QQuickItem *>(cb));
}

// The QML file an item belongs to, for the report ("in FtpBrowser").
QString fileTypeOf(const QQuickItem *item)
{
	for(const QQuickItem *at = item; at; at = at->parentItem())
	{
		const QString name = QString::fromLatin1(at->metaObject()->className());
		const qsizetype cut = name.indexOf(QLatin1String("_QMLTYPE_"));
		if(cut > 0)
			return name.left(cut);
	}
	return {};
}

// The part of `rect` no clipping item between `from` and `stop` cuts away.
QRectF visiblePart(const QQuickItem *from, QRectF rect, const QQuickItem *stop)
{
	for(const QQuickItem *at = from; at && at != stop; at = at->parentItem())
		if(at->clip())
			rect = rect.intersected(sceneRect(at));
	return rect;
}

// Where `rect` (scene) of an item under `from` stands: wholly in view;
// outside a list or page that scrolls, but reachable by scrolling it; inside
// a container folded to nothing (hidden on purpose); or cut by a clipping
// container that does not scroll there (`*cutter`), a fault.
enum class Reach { Shown, Scrolled, Folded, Cut };
Reach reach(const QQuickItem *from, QRectF rect, const QQuickItem *stop, const QQuickItem **cutter)
{
	rect.adjust(0.5, 0.5, -0.5, -0.5);
	Reach result = Reach::Shown;
	for(const QQuickItem *at = from; at && at != stop; at = at->parentItem())
	{
		const QRectF view = sceneRect(at);
		if(view.width() < 1 || view.height() < 1)
		{
			if(at->clip())
				return Reach::Folded;
			continue;
		}
		if(inherits(at, "QQuickFlickable") && !view.contains(rect))
		{
			// The whole content, scrolled or not, in scene coordinates.
			const qreal contentWidth = std::max(real(at, "contentWidth"), at->width());
			const qreal contentHeight = std::max(real(at, "contentHeight"), at->height());
			const QRectF extent = at->mapRectToScene(QRectF(real(at, "originX") - real(at, "contentX"),
				real(at, "originY") - real(at, "contentY"), contentWidth, contentHeight));
			const bool scrollsX = contentWidth > at->width() + 1;
			const bool scrollsY = contentHeight > at->height() + 1;
			bool reachable = true;
			QRectF moved = rect;
			if(scrollsX && moved.width() <= view.width() && moved.left() >= extent.left() - 0.5
				&& moved.right() <= extent.right() + 0.5)
				moved.moveLeft(std::clamp(moved.left(), view.left(), view.right() - moved.width()));
			else if(moved.left() < view.left() || moved.right() > view.right())
				reachable = false;
			if(scrollsY && moved.height() <= view.height() && moved.top() >= extent.top() - 0.5
				&& moved.bottom() <= extent.bottom() + 0.5)
				moved.moveTop(std::clamp(moved.top(), view.top(), view.bottom() - moved.height()));
			else if(moved.top() < view.top() || moved.bottom() > view.bottom())
				reachable = false;
			if(reachable)
			{
				// Measured where it is when scrolled into view (check() scrolls).
				rect = moved;
				result = Reach::Scrolled;
				continue;
			}
		}
		if(at->clip() && !view.contains(rect))
		{
			*cutter = at;
			return Reach::Cut;
		}
	}
	return result;
}

// Where a text's letters are drawn (its own box can be wider or narrower).
QRectF paintedRect(const QQuickItem *text)
{
	const bool image = inherits(text, "QQuickImage");
	const qreal w = real(text, image ? "paintedWidth" : "contentWidth");
	const qreal h = real(text, image ? "paintedHeight" : "contentHeight");
	const qreal left = real(text, "leftPadding");
	const qreal right = real(text, "rightPadding");
	const qreal top = real(text, "topPadding");
	const qreal bottom = real(text, "bottomPadding");
	const int hAlign = text->property(image ? "horizontalAlignment" : "effectiveHorizontalAlignment").toInt();
	const int vAlign = text->property("verticalAlignment").toInt();
	qreal x = left;
	if(hAlign & Qt::AlignRight)
		x = text->width() - right - w;
	else if(hAlign & Qt::AlignHCenter)
		x = left + (text->width() - left - right - w) / 2;
	qreal y = top;
	if(vAlign & Qt::AlignBottom)
		y = text->height() - bottom - h;
	else if(vAlign & Qt::AlignVCenter)
		y = top + (text->height() - top - bottom - h) / 2;
	return text->mapRectToScene(QRectF(x, y, w, h));
}

QObject *toolTipOf(const QQuickItem *item)
{
	for(QObject *child : item->children())
		if(inherits(child, "QQuickToolTipAttached"))
			return child;
	return nullptr;
}

// A fault's line without its coordinates: the same fault seen again at
// another scroll position is said once.
QString faultKey(const QString &line)
{
	static const QRegularExpression rect(QStringLiteral("-?\\d+\\.\\d,-?\\d+\\.\\d -?\\d+\\.\\dx-?\\d+\\.\\d"));
	return QString(line).remove(rect);
}

struct Walk
{
	QQuickWindow *window = nullptr;
	QQuickItem *top = nullptr;
	const QQuickItem *notice = nullptr; // left out: it comes and goes by timing
	QStringList lines;
	QSet<QString> seen;
	// Shown controls, and what may be drawn over one: controls, cards,
	// plates, popups, filled rectangles, images and other painted items
	// (cover), and the letters of shown texts (cover, either way round).
	QList<QPair<QQuickItem *, QString>> controls;
	QList<QQuickItem *> surfaces;
	QList<QPair<QQuickItem *, QRectF>> texts;

	void add(const QString &line)
	{
		const QString key = faultKey(line);
		if(!seen.contains(key))
		{
			seen.insert(key);
			lines << line;
		}
	}

	// A control's type: one of kControls, or a clickable item's own type
	// ("Rectangle in FtpBrowser" for a plain one). Not a part of a kControls
	// control, which is measured whole, nor a card's own click area (as
	// large as the card, its buttons over it on purpose).
	QString controlType(const QQuickItem *item) const
	{
		const QString type = typeAmong(item, kControls);
		if(!type.isEmpty() || !clickable(item))
			return type;
		for(const QQuickItem *at = item->parentItem(); at && at != top; at = at->parentItem())
			if(!typeAmong(at, kControls).isEmpty())
				return {};
		qreal inset = 0;
		if(const QQuickItem *box = containerOf(item, &inset);
			box && sceneRect(item).adjusted(-1, -1, 1, 1).contains(sceneRect(box)))
			return {};
		const QString own = typeName(item);
		const bool plain = !QString::fromLatin1(item->metaObject()->className()).contains(QLatin1String("_QML"));
		const QString file = item->parentItem() ? fileTypeOf(item->parentItem()) : QString();
		return plain && !file.isEmpty() ? own + QStringLiteral(" in ") + file : own;
	}

	QString surfaceName(const QQuickItem *item) const
	{
		QString type = typeAmong(item, kControls + kCards + QStringList{QStringLiteral("Plate")});
		if(type.isEmpty())
			type = typeName(item);
		QString name = describe(item, type);
		const QString file = item->parentItem() ? fileTypeOf(item->parentItem()) : QString();
		if(!file.isEmpty() && file != type)
			name += QStringLiteral(" in ") + file;
		return name;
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

	QString boxName(const QQuickItem *box) const
	{
		QString boxType = typeAmong(box, kCards + QStringList{QStringLiteral("Plate")});
		if(boxType.isEmpty())
			boxType = QStringLiteral("popup");
		return describe(box, boxType);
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

		// Inside its card, with room to spare (a clickable row or rail item:
		// not crossing it).
		qreal inset = 4;
		if(const QQuickItem *box = containerOf(item, &inset))
		{
			if(typeAmong(item, kControls).isEmpty())
				inset = 0;
			const QRectF inner = sceneRect(box).adjusted(inset - 0.5, inset - 0.5, -inset + 0.5, -inset + 0.5);
			if(!inner.contains(rect))
				add(QStringLiteral("contain: %1 at %2 crosses %3 at %4 (inset %5)")
						.arg(name, rectText(rect), boxName(box), rectText(sceneRect(box)))
						.arg(inset));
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

	void clipped(const QString &what, const QRectF &rect, const QQuickItem *cutter)
	{
		add(QStringLiteral("clip: %1 at %2 is cut by %3 at %4")
				.arg(what, rectText(rect), surfaceName(cutter), rectText(sceneRect(cutter))));
	}

	void text(QQuickItem *item, const QRectF &painted)
	{
		const QString whole = item->property("text").toString();
		const QString shortText = whole.left(60);
		// Its letters past its own clip, or past the card it is in.
		if(item->clip() && !sceneRect(item).adjusted(-0.5, -0.5, 0.5, 0.5).contains(painted))
			add(QStringLiteral("cut: text \"%1\" at %2 is cut by its own box at %3")
					.arg(shortText, rectText(painted), rectText(sceneRect(item))));
		qreal inset = 0;
		if(const QQuickItem *box = containerOf(item, &inset);
			box && !sceneRect(box).adjusted(-0.5, -0.5, 0.5, 0.5).contains(painted))
			add(QStringLiteral("cut: text \"%1\" at %2 runs past %3 at %4")
					.arg(shortText, rectText(painted), boxName(box), rectText(sceneRect(box))));
		// ... or past the button (or other control) it is the label of.
		for(const QQuickItem *at = item->parentItem(); at && at != top; at = at->parentItem())
			if(const QString type = controlType(at); !type.isEmpty())
			{
				if(!sceneRect(at).adjusted(-0.5, -0.5, 0.5, 0.5).contains(painted))
					add(QStringLiteral("cut: text \"%1\" at %2 runs past its own %3 at %4")
							.arg(shortText, rectText(painted), describe(at, type), rectText(sceneRect(at))));
				break;
			}
		if(!QRectF(0, 0, window->width(), window->height()).adjusted(-0.5, -0.5, 0.5, 0.5).contains(painted))
			add(QStringLiteral("cut: text \"%1\" at %2 runs past the window's edge").arg(shortText, rectText(painted)));

		if(!item->property("truncated").toBool())
			return;
		// An ellipsis that leaves less than three letters says nothing, tooltip or not.
		const qreal room = item->width() - real(item, "leftPadding") - real(item, "rightPadding");
		if(item->property("elide").toInt() != 0 && whole.size() > 3
			&& QFontMetricsF(item->property("font").value<QFont>()).horizontalAdvance(whole.left(3) + QChar(0x2026))
				> room + 0.5)
			add(QStringLiteral("cut: text \"%1\" at %2 is elided to under three letters")
					.arg(shortText, rectText(sceneRect(item))));
		if(!typeAmong(item, {QStringLiteral("ElideText")}).isEmpty())
			return;
		// Fine when a tooltip shows it whole: its own, or its button's.
		const QQuickItem *at = item;
		for(int level = 0; at && level < 4; ++level, at = at->parentItem())
		{
			if(QObject *tip = toolTipOf(at); tip && tip->property("text").toString().contains(whole))
				return;
			if(level > 0 && !typeAmong(at, kControls).isEmpty())
				break;
		}
		add(QStringLiteral("cut: text \"%1\" at %2 is cut").arg(shortText, rectText(sceneRect(item))));
	}

	Reach reachOf(const QQuickItem *item, const QRectF &rect, const QQuickItem **cutter) const
	{
		return reach(item->parentItem(), rect, top, cutter);
	}

	void visit(QQuickItem *item)
	{
		// An item of no size that does not clip still draws its children.
		if(item == notice || !item->isVisible() || item->opacity() < 0.01 || (item->clip() && (item->width() <= 0 || item->height() <= 0)))
			return;
		const bool self = shown(item);
		const QString type = self ? controlType(item) : QString();
		const QQuickItem *cutter = nullptr;
		if(!type.isEmpty())
		{
			const Reach where = reachOf(item, sceneRect(item), &cutter);
			if(where == Reach::Shown)
			{
				control(item, type);
				controls << qMakePair(item, type);
			}
			else if(where == Reach::Cut)
				clipped(describe(item, type), sceneRect(item), cutter);
		}
		else if(self && inherits(item, "QQuickText") && !item->property("text").toString().isEmpty())
		{
			QRectF painted = paintedRect(item);
			painted.setWidth(std::max<qreal>(painted.width(), 2));
			const Reach where = reachOf(item, painted, &cutter);
			if(where == Reach::Shown)
			{
				text(item, painted);
				texts << qMakePair(item, visiblePart(item, painted, top));
			}
			else if(where == Reach::Cut)
				add(QStringLiteral("cut: text \"%1\" at %2 is cut by %3 at %4")
						.arg(item->property("text").toString().left(60), rectText(painted), surfaceName(cutter),
							rectText(sceneRect(cutter))));
		}
		const bool popup = inherits(item, "QQuickPopupItem") && !(item->parent() && inherits(item->parent(), "QQuickToolTip"));
		// A filled rectangle; not a gradient, which fades a list's edge on purpose.
		const bool filled = inherits(item, "QQuickRectangle") && item->property("color").value<QColor>().alphaF() >= 0.5
			&& item->property("gradient").value<QJSValue>().isUndefined();
		// A picture or anything else painted (an Image that has loaded, a Canvas, a shader).
		const bool painted = (inherits(item, "QQuickImage") && item->property("status").toInt() == 1)
			|| inherits(item, "QQuickCanvasItem") || inherits(item, "QQuickPaintedItem")
			|| inherits(item, "QQuickShaderEffect");
		// The drop overlay counts as a whole, as its scrim may be too faint to be a fill (light themes).
		if(self && (!type.isEmpty() || popup
						|| !typeAmong(item, kCards + QStringList{QStringLiteral("Plate"), QStringLiteral("DropOverlay")}).isEmpty()
						|| filled || painted))
			surfaces << item;

		const QList<QQuickItem *> children = item->childItems();
		// Siblings drawn over each other; cards side by side of unequal height.
		QList<QPair<QQuickItem *, QString>> siblings;
		QList<QQuickItem *> cards;
		for(QQuickItem *child : children)
		{
			const QQuickItem *ignored = nullptr;
			if(!shown(child) || reachOf(child, sceneRect(child), &ignored) != Reach::Shown)
				continue;
			const QString childType = controlType(child);
			if(!childType.isEmpty())
				siblings << qMakePair(child, childType);
			const bool plate = !typeAmong(child, {QStringLiteral("Plate")}).isEmpty();
			if(!typeAmong(child, kCards).isEmpty()
				|| (plate && child->property("level").toString() == QLatin1String("raised")))
			{
				cards << child;
				snapped(child, describe(child, plate ? QStringLiteral("Plate") : typeAmong(child, kCards)));
			}
		}
		for(qsizetype i = 0; i < siblings.size(); ++i)
			for(qsizetype j = i + 1; j < siblings.size(); ++j)
			{
				const QRectF a = sceneRect(siblings[i].first);
				const QRectF b = sceneRect(siblings[j].first);
				const QRectF both = a.intersected(b);
				if(both.width() > 0.5 && both.height() > 0.5)
					add(QStringLiteral("overlap: %1 at %2 and %3 at %4")
							.arg(describe(siblings[i].first, siblings[i].second), rectText(a),
								 describe(siblings[j].first, siblings[j].second), rectText(b)));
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
			visit(child);
	}

	// Whether a popup is over what is under it on purpose: a menu, a tooltip,
	// a modal one (it dims the window), or one whose parent is the control
	// that opens it (a combo's list, a swatch's colour picker). Under a modal
	// one nothing can be reached, so what covers what there is no fault.
	bool meantToCover(const QQuickItem *popupItem) const
	{
		const QObject *popup = popupItem->parent();
		if(!popup)
			return false;
		if(inherits(popup, "QQuickMenu") || inherits(popup, "QQuickToolTip") || popup->property("modal").toBool())
			return true;
		const auto *opener = popup->property("parent").value<QQuickItem *>();
		return (opener && !controlType(opener).isEmpty())
			|| std::any_of(surfaces.cbegin(), surfaces.cend(), [popupItem](const QQuickItem *over) {
				   return inherits(over, "QQuickPopupItem") && over->parent() && over->parent()->property("modal").toBool()
					   && drawnOver(over, popupItem);
			   });
	}

	// A shown control with anything drawn over it that is not its own part:
	// a floating pane over a page's buttons, a card over a card's button, a
	// picture over a button. (Sibling controls are the overlap rule's.)
	// A text's letters on a control are a fault whichever is drawn first.
	// Menus, tooltips, modal dialogs and their dimming, and a popup hung from
	// the control that opens it, are over the window on purpose (each is
	// measured on its own); any other popup is a pane like the rest. So is a
	// see-through scrim (under 60 %; the app's own are 55 % at most) or the
	// drop overlay over the whole window. A more solid cover of the whole
	// window hides its controls: a fault.
	void covers()
	{
		const QRectF whole = sceneRect(top).adjusted(1, 1, -1, -1);
		auto drawn = [this](const QQuickItem *over) {
			return visiblePart(over->parentItem(), inherits(over, "QQuickImage") ? paintedRect(over) : sceneRect(over), top);
		};
		auto scrim = [](const QQuickItem *over) {
			for(const QQuickItem *at = over; at; at = at->parentItem())
				if(!typeAmong(at, {QStringLiteral("DropOverlay"), QStringLiteral("DropZone")}).isEmpty())
					return true;
			if(!inherits(over, "QQuickRectangle"))
				return false;
			qreal opacity = over->property("color").value<QColor>().alphaF();
			for(const QQuickItem *at = over; at; at = at->parentItem())
				opacity *= at->opacity();
			return opacity < 0.6;
		};
		for(const auto &[item, type] : std::as_const(controls))
		{
			const QRectF rect = sceneRect(item);
			const QQuickItem *popup = popupOf(item);
			auto counts = [&](const QQuickItem *over) {
				if(over == item || isAncestor(over, item) || isAncestor(item, over))
					return false;
				const QQuickItem *its = popupOf(over);
				if(!its)
					return !inOverlay(over);
				return its == popup || !meantToCover(its);
			};
			// Under a scrim (a drop zone over the window): out of use for now.
			if(std::any_of(surfaces.cbegin(), surfaces.cend(), [&](const QQuickItem *over) {
				   return counts(over) && scrim(over) && drawn(over).contains(whole) && drawnOver(over, item);
			   }))
				continue;
			bool covered = false;
			for(const QQuickItem *over : std::as_const(surfaces))
			{
				if(!counts(over))
					continue;
				if(!typeAmong(over, kControls).isEmpty() && over->parentItem() == item->parentItem())
					continue;
				const QRectF both = drawn(over).intersected(rect);
				if(both.width() <= 0.5 || both.height() <= 0.5 || !drawnOver(over, item))
					continue;
				add(QStringLiteral("cover: %1 at %2 is covered by %3 at %4")
						.arg(describe(item, type), rectText(rect), surfaceName(over), rectText(drawn(over))));
				covered = true;
				break;
			}
			if(covered)
				continue;
			qreal inset = 0;
			const QQuickItem *box = containerOf(item, &inset);
			for(const auto &[text, letters] : std::as_const(texts))
			{
				const QRectF both = letters.intersected(rect);
				if(both.width() <= 0.5 || both.height() <= 0.5 || isAncestor(item, text) || popupOf(text) != popup)
					continue;
				// A text under the control counts in the same card (not under a pane over it).
				if(!drawnOver(text, item) && containerOf(text, &inset) != box)
					continue;
				add(QStringLiteral("cover: %1 at %2 and the text \"%3\" at %4 are drawn over each other")
						.arg(describe(item, type), rectText(rect), text->property("text").toString().left(60),
							rectText(letters)));
				break;
			}
		}
	}

	void pass()
	{
		controls.clear();
		surfaces.clear();
		texts.clear();
		visit(top);
		covers();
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

QStringList check(QQuickWindow *window, QQuickItem *root, bool withNotice)
{
	Walk walk;
	walk.window = window;
	walk.top = root ? root : window->contentItem();
	walk.notice = withNotice ? nullptr : window->findChild<QQuickItem *>(QStringLiteral("toast"));
	// A list builds the rows past its edge in the frames' spare time (more
	// as it scrolls): a row half built is in the tree, not drawn, its
	// properties unset and its parts at its corner. Each pass waits for them.
	QQmlEngine *engine = qmlEngine(window);
	QQmlIncubationController *rows = engine ? engine->incubationController() : nullptr;
	auto pass = [&walk, rows]() {
		if(rows && rows->incubatingObjectCount() > 0)
		{
			for(int n = 0; n < 100 && rows->incubatingObjectCount() > 0; ++n)
				settle(20);
			settle(120); // and a frame that lays them out
		}
		walk.pass();
	};
	pass();

	// Out of view: each list or page larger than its view, scrolled down (then
	// sideways) a view at a time (at most 12) and measured again, then put back.
	// shortcut: a list inside another, below its fold, is swept without being
	// brought into view first; bring it there when the app nests such lists.
	QList<QPointer<QQuickItem>> views;
	std::function<void(QQuickItem *)> find = [&](QQuickItem *item) {
		if(!shown(item))
			return;
		if(inherits(item, "QQuickFlickable")
			&& (real(item, "contentHeight") > item->height() + 1 || real(item, "contentWidth") > item->width() + 1))
			views << item;
		for(QQuickItem *child : item->childItems())
			find(child);
	};
	find(walk.top);
	struct Axis
	{
		const char *position, *origin, *extent, *room;
	};
	for(const Axis &axis : {Axis{"contentY", "originY", "contentHeight", "height"}, Axis{"contentX", "originX", "contentWidth", "width"}})
		for(const QPointer<QQuickItem> &view : std::as_const(views))
		{
			if(!view || !shown(view) || real(view, axis.extent) <= real(view, axis.room) + 1)
				continue;
			const qreal was = real(view, axis.position);
			const qreal origin = real(view, axis.origin);
			const qreal step = std::max<qreal>(40, std::floor(real(view, axis.room) * 0.75));
			for(int n = 0; n < 12 && view; ++n)
			{
				const qreal end = origin + real(view, axis.extent) - real(view, axis.room);
				const qreal at = std::min(origin + n * step, end);
				view->setProperty(axis.position, std::round(at));
				settle(120);
				pass();
				if(!view || at >= end)
					break;
			}
			if(view)
				view->setProperty(axis.position, was);
		}
	if(!views.isEmpty())
		settle(120);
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

namespace {

// tests/layout-known-faults.txt (ORBISLINK_LAYOUT_KNOWN_FAULTS): faults the
// app has today, one per line, "<package> | <pattern>", where * stands for
// any text and the pattern covers "layout <page> <size>: <fault>". Each one
// is still printed, as known, with the package that is to fix it.
struct Known
{
	QString package;
	QRegularExpression pattern;
};

QRegularExpression globPattern(const QString &glob)
{
	QStringList parts = glob.split(QLatin1Char('*'));
	for(QString &part : parts)
		part = QRegularExpression::escape(part);
	return QRegularExpression(QStringLiteral("^") + parts.join(QStringLiteral(".*")) + QStringLiteral("$"));
}

QList<Known> knownFaults()
{
	QList<Known> known;
	QFile file(qEnvironmentVariable("ORBISLINK_LAYOUT_KNOWN_FAULTS"));
	if(file.fileName().isEmpty() || !file.open(QIODevice::ReadOnly | QIODevice::Text))
		return known;
	for(const QString &raw : QString::fromUtf8(file.readAll()).split(QLatin1Char('\n')))
	{
		const QString line = raw.trimmed();
		const qsizetype bar = line.indexOf(QLatin1Char('|'));
		if(line.isEmpty() || line.startsWith(QLatin1Char('#')) || bar < 0)
			continue;
		known << Known{line.left(bar).trimmed(), globPattern(line.mid(bar + 1).trimmed())};
	}
	return known;
}

QString knownPackage(const QList<Known> &known, const QString &subject)
{
	for(const Known &one : known)
		if(one.pattern.match(subject).hasMatch())
			return one.package;
	return {};
}

} // namespace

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
	const QList<Known> known = knownFaults();
	int faults = 0;
	bool pane = false;
	QString open; // the page open now, for "toast"
	QSet<QString> openFaults; // and what was found on it, said once
	QObject *toast = window->findChild<QObject *>(QStringLiteral("toast"));
	auto sizeText = [window]() {
		QString text = QStringLiteral("%1x%2").arg(window->width()).arg(window->height());
		if(window->effectiveDevicePixelRatio() != 1)
			text += QStringLiteral("@%1").arg(window->effectiveDevicePixelRatio());
		return text;
	};
	QString size = sizeText();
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
				size = sizeText();
			}
			continue;
		}
		// "pane=on": the transfers pane open for the pages after it (it
		// floats under 1440 px and docks from there); "pane=off" closes it.
		if(page.startsWith(QLatin1String("pane=")))
		{
			pane = page == QLatin1String("pane=on");
			continue;
		}
		QQuickItem *root = nullptr;
		bool dialog = false;
		// "toast": one of the app's own notices over the page before it, kept
		// up (no timeout) while the page under it is measured; "toast:long" one
		// as wide as they get.
		const bool longNotice = page == QLatin1String("toast:long");
		const bool notice = longNotice || page == QLatin1String("toast");
		const QVariant timeout = toast ? toast->property("timeout") : QVariant();
		if(notice)
		{
			if(!toast || open.isEmpty())
			{
				say(QStringLiteral("Layout toast: missing"));
				++faults;
				continue;
			}
			QMetaObject::invokeMethod(toast, "hide"); // and its running timer
			toast->setProperty("timeout", 0);
			QMetaObject::invokeMethod(toast, "show",
				Q_ARG(QVariant, longNotice
						? QCoreApplication::translate("SavesView", "%n of them are older than the copy on the PC and were left out: send the PC's copy to the console instead.", nullptr, 3)
						: QCoreApplication::translate("Main", "Nothing was sent: drop the files on “Install directly” or “Send over FTP”.")),
				Q_ARG(QVariant, QStringLiteral("warn")));
		}
		// "settings" is its first section; "settings:N" another (0-6).
		else if(page == QLatin1String("settings") || page.startsWith(QLatin1String("settings:")))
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
		{
			window->setProperty("view", page);
			open = page;
		}
		window->setProperty("panelVisible", pane);
		settle(notice ? 800 : dialog ? 1500 : 2500);
		const QString label = (notice ? open + QLatin1Char('+') + page : page) + (pane ? QStringLiteral("+pane") : QString());
		if(pane && !window->property("panelShown").toBool())
		{
			say(QStringLiteral("Layout %1 %2: pane missing (no FTP or installer answered)").arg(label, size));
			++faults;
		}
		if(dialog)
			root = overlayOf(window);
		QStringList lines = check(window, root, notice);
		if(!notice && !dialog)
		{
			openFaults.clear();
			for(const QString &line : std::as_const(lines))
				openFaults << faultKey(line);
		}
		if(notice)
		{
			// Only what the notice brings.
			lines.removeIf([&openFaults](const QString &line) { return openFaults.contains(faultKey(line)); });
			if(!toast->property("visible").toBool())
			{
				say(QStringLiteral("Layout %1 %2: toast missing").arg(label, size));
				++faults;
			}
			// Over the transfers pane at all, be it only over its texts, which
			// check() does not count. Its own wording, so that no known cover matches it.
			const auto *plate = qobject_cast<QQuickItem *>(toast);
			const auto *transfers = window->findChild<QQuickItem *>(QStringLiteral("transfersPane"));
			if(plate && transfers && transfers->isVisible() && sceneRect(plate).intersects(sceneRect(transfers)))
				lines << QStringLiteral("cover: the notice at %1 is over the transfers pane at %2")
							 .arg(rectText(sceneRect(plate)), rectText(sceneRect(transfers)));
			QMetaObject::invokeMethod(toast, "hide");
			toast->setProperty("timeout", timeout);
			settle(400);
		}
		QStringList fresh;
		QStringList old;
		for(const QString &line : lines)
		{
			const QString package = knownPackage(known, QStringLiteral("layout %1 %2: %3").arg(label, size, line));
			if(package.isEmpty())
				fresh << line;
			else
				old << QStringLiteral("known, for %1: %2").arg(package, line);
		}
		faults += int(fresh.size());
		const QString knownNote = old.isEmpty() ? QString() : QStringLiteral(", %1 known").arg(old.size());
		say(fresh.isEmpty() ? QStringLiteral("Layout %1 %2: clean%3").arg(label, size, knownNote)
							: QStringLiteral("Layout %1 %2: %3 fault(s)%4").arg(label, size).arg(fresh.size()).arg(knownNote));
		for(const QString &line : fresh + old)
			say(QStringLiteral("  ") + line);
		if(dialog)
		{
			pressEscape(window);
			settle(800);
		}
	}
	window->setProperty("panelVisible", false);
	say(QStringLiteral("Layout: every page measured"));
	return faults;
}

namespace {

// One rule's two fixtures: `broken` must give `count` lines starting with
// `rule` (one per broken item), `correct` none at all.
struct RuleCase
{
	const char *rule;
	int count;
	const char *what;
	const char *broken;
	const char *correct;
};

const RuleCase kRuleCases[] = {
	{"cover:", 1, "a pane drawn over a button that is not its sibling",
		// The rectangle lies in another branch, after the button's: over it.
		R"(Item { x: 20; y: 20; width: 200; height: 60
			StyledButton { text: "Example" } }
		Item { anchors.fill: parent
			Rectangle { x: 10; y: 10; width: 150; height: 80; color: "#333333" } })",
		// The same rectangle drawn first (under the button), and one beside it.
		R"(Item { anchors.fill: parent
			Rectangle { x: 10; y: 10; width: 150; height: 80; color: "#333333" } }
		Item { x: 20; y: 20; width: 200; height: 60
			StyledButton { text: "Example" } }
		Rectangle { x: 300; y: 10; width: 150; height: 80; color: "#333333" })"},
	{"clip:", 2, "a button cut by a container, and one past a list's side",
		R"(Item { x: 20; y: 20; width: 120; height: 60; clip: true
			StyledButton { x: 60; y: 10; text: "Example" } }
		Flickable { x: 20; y: 120; width: 200; height: 100; clip: true; contentHeight: 400
			StyledButton { x: 150; y: 300; text: "Example" } })",
		// Below the fold of a list that scrolls there: reachable.
		R"(Item { x: 20; y: 20; width: 220; height: 60; clip: true
			StyledButton { x: 10; y: 10; text: "Example" } }
		Flickable { x: 20; y: 120; width: 200; height: 100; clip: true; contentHeight: 400
			StyledButton { x: 10; y: 300; text: "Example" } })"},
	{"cut:", 2, "text cut by its container, not by an ellipsis",
		R"(Item { x: 20; y: 20; width: 100; height: 30; clip: true
			Text { text: "A line of example text, far too long for its box" } }
		Plate { x: 20; y: 80; width: 100; height: 40
			Text { x: 8; y: 8; text: "Another line of example text, past its plate" } })",
		R"(Item { x: 20; y: 20; width: 300; height: 30; clip: true
			Text { text: "Example" } })"},
	{"contain:", 1, "below the fold, a button past its plate's edge (found by scrolling)",
		R"(Flickable { x: 20; y: 20; width: 300; height: 100; clip: true; contentHeight: 500
			Plate { x: 0; y: 380; width: 120; height: 80
				StyledButton { x: 60; y: 20; text: "Example" } } })",
		R"(Flickable { x: 20; y: 20; width: 300; height: 100; clip: true; contentHeight: 500
			Plate { x: 0; y: 380; width: 280; height: 80
				StyledButton { x: 20; y: 20; text: "Example" } } })"},
	{"contain:", 1, "a button past its plate's edge, in a list that scrolls sideways (found by scrolling)",
		R"(Flickable { x: 20; y: 20; width: 300; height: 100; clip: true; contentWidth: 900
			Plate { x: 600; y: 10; width: 120; height: 80
				StyledButton { x: 60; y: 20; text: "Example" } } })",
		R"(Flickable { x: 20; y: 20; width: 300; height: 100; clip: true; contentWidth: 900
			Plate { x: 600; y: 10; width: 280; height: 80
				StyledButton { x: 60; y: 20; text: "Example" } } })"},
	{"cut:", 1, "a button's label running past its own button (no ellipsis, no clip)",
		R"(Plate { x: 10; y: 10; width: 400; height: 100
			StyledButton { x: 20; y: 20; width: 60; elide: Text.ElideNone; text: "A long example label" } })",
		R"(Plate { x: 10; y: 10; width: 400; height: 100
			StyledButton { x: 20; y: 20; text: "A long example label" } })"},
	{"cover:", 2, "a text's letters on a clickable item and on a button drawn after it",
		R"(Item { x: 20; y: 20; width: 200; height: 36
			Accessible.role: Accessible.Button; Accessible.name: "Example" }
		Text { x: 30; y: 30; text: "Example label" }
		Text { x: 30; y: 120; text: "Example label" }
		StyledButton { x: 20; y: 110; text: "Example" })",
		R"(Item { x: 20; y: 20; width: 200; height: 36
			Accessible.role: Accessible.Button; Accessible.name: "Example" }
		Text { x: 30; y: 70; text: "Example label" }
		StyledButton { x: 20; y: 110; text: "Example" }
		Text { x: 30; y: 160; text: "Example label" })"},
	{"cover:", 1, "a picture drawn over a button in another branch",
		R"(Item { x: 20; y: 20; width: 200; height: 60
			StyledButton { text: "Example" } }
		Item { anchors.fill: parent
			Image { x: 10; y: 10; width: 150; height: 80; source: "qrc:/icons/logo.png" } })",
		R"(Item { anchors.fill: parent
			Image { x: 10; y: 10; width: 150; height: 80; source: "qrc:/icons/logo.png" } }
		Item { x: 20; y: 20; width: 200; height: 60
			StyledButton { text: "Example" } }
		Image { x: 300; y: 10; width: 150; height: 80; source: "qrc:/icons/logo.png" })"},
	{"cover:", 1, "an opaque fill over the whole window hides a button (a see-through scrim does not)",
		R"(StyledButton { x: 20; y: 20; text: "Example" }
		Rectangle { anchors.fill: parent; color: "#333333" })",
		R"(StyledButton { x: 20; y: 20; text: "Example" }
		Rectangle { anchors.fill: parent; color: "#80000000" })"},
	{"cover:", 1, "a 95 % fill over the whole window hides a button (the darkest of the app's scrims, 55 %, does not)",
		R"(StyledButton { x: 20; y: 20; text: "Example" }
		Rectangle { anchors.fill: parent; color: "#F2333333" })",
		R"(StyledButton { x: 20; y: 20; text: "Example" }
		Rectangle { anchors.fill: parent; color: "#8C000000" })"},
	{"cover:", 1, "a popup that is no menu, not modal and hung from no control, over a page's button",
		R"(StyledButton { x: 20; y: 20; text: "Example" }
		Popup { x: 10; y: 10; width: 200; height: 80; modal: false; visible: true })",
		// Over it on purpose: a combo's list, a menu, a modal popup with its dimming.
		R"(StyledCombo { x: 20; y: 20; model: ["Sala PS4", "Quarto PS5"]; Component.onCompleted: popup.open() }
		StyledButton { x: 20; y: 70; text: "Example" }
		StyledButton { x: 220; y: 20; text: "Example" }
		Menu { x: 210; y: 10; visible: true; MenuItem { text: "Example" } }
		StyledButton { x: 20; y: 250; text: "Example" }
		Popup { x: 10; y: 240; width: 200; height: 70; modal: true; visible: true })"},
	{"cover:", 1, "a popup that is not modal over a page's button, a modal one under it (over it, nothing there can be reached)",
		R"(StyledButton { x: 20; y: 20; text: "Example" }
		Popup { x: 10; y: 200; width: 200; height: 80; modal: true; visible: true }
		Popup { x: 10; y: 10; z: 1; width: 200; height: 80; modal: false; visible: true })",
		R"(StyledButton { x: 20; y: 20; text: "Example" }
		Popup { x: 10; y: 10; width: 200; height: 80; modal: false; visible: true }
		Popup { x: 10; y: 200; z: 1; width: 200; height: 80; modal: true; visible: true })"},
	{"cover:", 1, "a sheet over a button, and the drop overlay (a faint scrim, as in a light theme) over it",
		R"(StyledButton { x: 20; y: 20; text: "Example" }
		Plate { x: 10; y: 10; width: 200; height: 80 })",
		// The window as large as the app's, so the sheet holds its two targets.
		R"(Component.onCompleted: { width = 960; height = 600 }
		StyledButton { x: 400; y: 280; text: "Example" }
		DropOverlay { id: drop; active: true; Component.onCompleted: drop.children[0].color = "#33000000" })"},
	{"cover:", 1, "a notice over a button (the app's own, up by timing as a page is measured, is left out)",
		R"(StyledButton { x: 20; y: 20; text: "Example" }
		Toast { x: 10; y: 10; timeout: 0; text: "Example notice"; Component.onCompleted: show() })",
		R"(StyledButton { x: 20; y: 20; text: "Example" }
		Toast { objectName: "toast"; x: 10; y: 10; timeout: 0; text: "Example notice"; Component.onCompleted: show() })"},
	{"cut:", 1, "text past the window's edge, in no card",
		R"(Text { x: 380; y: 20; text: "A line of example text, past the window's edge" })",
		R"(Text { x: 20; y: 20; text: "A line of example text, inside the window" })"},
	{"cut:", 2, "a name elided to under three letters, and one squeezed to no width in a row of no width",
		R"(ElideText { x: 20; y: 20; width: 16; text: "Sala PS4" }
		Item { x: 20; y: 60; width: 0; height: 20
			ElideText { width: 0; text: "Quarto PS5" } })",
		R"(ElideText { x: 20; y: 20; width: 200; text: "Sala PS4" })"},
	{"contain:", 2, "a clickable item (by its role, or by Tab and a click handler) past its plate's edge",
		R"(Plate { x: 20; y: 20; width: 120; height: 120
			Item { x: 60; y: 10; width: 100; height: 36; Accessible.role: Accessible.Button }
			Item { x: 60; y: 60; width: 100; height: 36; objectName: "tabbed"; activeFocusOnTab: true
				MouseArea { anchors.fill: parent } } })",
		R"(Plate { x: 20; y: 20; width: 220; height: 120
			Item { x: 60; y: 10; width: 100; height: 36; Accessible.role: Accessible.Button }
			Item { x: 60; y: 60; width: 100; height: 36; objectName: "tabbed"; activeFocusOnTab: true
				MouseArea { anchors.fill: parent } } })"},
	// The correct list builds many heavy rows ahead as it is scrolled: half
	// built, a row's parts sit together at its corner, not drawn yet (so
	// measured without waiting, its button is "covered").
	{"cover:", 1, "a row's label under its button, and rows still being built as the list scrolls",
		R"(ListView { x: 20; y: 20; width: 400; height: 100; model: 1
			delegate: Item { width: 400; height: 48
				Text { text: "Example label" }
				StyledButton { text: "Example" } } })",
		R"(ListView { x: 20; y: 20; width: 400; height: 100; model: 400; cacheBuffer: 20000
			delegate: RowLayout { width: 400; height: 48
				Text { text: "Example label"; Layout.fillWidth: true }
				StyledButton { text: "Example" }
				Item { Layout.preferredWidth: 0; Repeater { model: 60; Rectangle { width: 1; height: 1 } } } } })"},
};

QStringList checkFixture(QQmlEngine &engine, const char *body, QString *error)
{
	QQmlComponent component(&engine);
	component.setData(QByteArray("import QtQuick\nimport QtQuick.Controls.Basic\nimport QtQuick.Layouts\nimport QtQuick.Window\nimport \"qrc:/qml\"\n"
								 "Window { width: 480; height: 320; visible: true; color: \"white\"\n")
			+ body + "\n}\n",
		QUrl(QStringLiteral("qrc:/layout-fixture.qml")));
	std::unique_ptr<QObject> object(component.create());
	auto *window = qobject_cast<QQuickWindow *>(object.get());
	if(!window)
	{
		*error = component.errorString().trimmed();
		return {};
	}
	settle(400);
	return check(window);
}

} // namespace

int selfTestRules(QQmlEngine &engine)
{
	int failures = 0;
	for(const RuleCase &one : kRuleCases)
	{
		QString error;
		const QStringList broken = checkFixture(engine, one.broken, &error);
		const QStringList correct = error.isEmpty() ? checkFixture(engine, one.correct, &error) : QStringList();
		const bool fires = std::count_if(broken.begin(), broken.end(),
			[&one](const QString &line) { return line.startsWith(QLatin1String(one.rule)); }) == one.count;
		const QString rule = QString::fromLatin1(one.rule).chopped(1);
		if(error.isEmpty() && fires && correct.isEmpty())
		{
			say(QStringLiteral("Layout rule %1 (%2): fires on the broken, quiet on the correct")
					.arg(rule, QLatin1String(one.what)));
			continue;
		}
		++failures;
		say(QStringLiteral("Layout rule %1 FAILED").arg(rule));
		if(!error.isEmpty())
			say(QStringLiteral("  fixture: ") + error);
		for(const QString &line : broken)
			say(QStringLiteral("  broken: ") + line);
		for(const QString &line : correct)
			say(QStringLiteral("  correct: ") + line);
	}
	say(failures ? QStringLiteral("Layout rules: %1 failed").arg(failures) : QStringLiteral("Layout rules: all hold"));
	return failures;
}

} // namespace orbislink::layoutreport
