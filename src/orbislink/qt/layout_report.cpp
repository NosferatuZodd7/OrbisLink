// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/layout_report.h"

#include <QAccessible>
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFontMetricsF>
#include <QImage>
#include <QJSValue>
#include <QKeyEvent>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQmlIncubationController>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickWindow>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QTextLayout>
#include <QTimer>
#include <QtMath>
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
	QStringLiteral("InlineField"), QStringLiteral("ConsoleChip"), QStringLiteral("ServiceIndicator"),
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
	bool rest = true; // the first pass, nothing scrolled yet
	QStringList lines;
	QSet<QString> seen;
	// Shown controls, and what may be drawn over one: controls, cards,
	// plates, popups, filled rectangles, images and other painted items
	// (cover), and the letters of shown texts (cover, either way round).
	QList<QPair<QQuickItem *, QString>> controls;
	QList<QQuickItem *> surfaces;
	QList<QPair<QQuickItem *, QRectF>> texts;
	// The upright scroll bars of the lists and pages with more than shows.
	QList<QQuickItem *> bars;
	// Every list and page on screen, and the round discs an icon or two letters sit in.
	QList<QQuickItem *> pages, discs;
	QList<QPointer<QQuickItem>> codes; // looked at once the frame is over: its picture draws the window again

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

	void qrCodes()
	{
		for(const QPointer<QQuickItem> &item : std::as_const(codes))
			if(item)
				qrCode(item);
	}

	// As a phone's camera needs it, on the window's own picture: a whole number of
	// pixels for each module, nothing between black and white, white around it.
	void qrCode(const QQuickItem *item)
	{
		for(const QQuickItem *at = item; at; at = at->parentItem())
			if(at->opacity() < 1)
				return; // its window still fades in: it is seen again as the page is scrolled
		const qreal scale = window->effectiveDevicePixelRatio(), module = item->width() * scale / real(item, "implicitWidth");
		if(std::abs(module - std::round(module)) > 0.01)
			add(QStringLiteral("code: %1 pixels for each module of a QR code").arg(module));
		const QImage picture = window->grabWindow();
		const QRectF rect = sceneRect(item), shows = visiblePart(item->parentItem(), QRectF(0, 0, window->width(), window->height()), top);
		const auto pixels = [&](const QRectF &part) {
			const QRectF seen = part.intersected(shows);
			return QRect(QPoint(qCeil(seen.left() * scale), qCeil(seen.top() * scale)),
				QPoint(qFloor(seen.right() * scale) - 1, qFloor(seen.bottom() * scale) - 1)).intersected(picture.rect());
		};
		const QRect code = pixels(rect), beside = pixels(rect.adjusted(-2, 20, 2, -20)); // clear of its tile's round corners
		const QRect around = code.united(beside);
		bool grey = false, dark = false;
		for(int y = around.top(); y <= around.bottom(); ++y)
			for(int x = around.left(); x <= around.right(); ++x)
			{
				const QRgb colour = picture.pixel(x, y) & 0xFFFFFF;
				if(code.contains(x, y))
					grey = grey || (colour != 0 && colour != 0xFFFFFF);
				else if(beside.contains(x, y))
					dark = dark || colour != 0xFFFFFF;
			}
		if(grey)
			add(QStringLiteral("code: grey in a QR code"));
		if(dark)
			add(QStringLiteral("code: a QR code not on white"));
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
			QRectF inner = sceneRect(box).adjusted(inset - 0.5, inset - 0.5, -inset + 0.5, -inset + 0.5);
			// Scrolled up or down in a page as tall as the card, it passes the
			// card's edge on the way (the clip rule has what cannot be reached).
			for(const QQuickItem *at = item->parentItem(); at && at != box; at = at->parentItem())
				if(at->clip() && inherits(at, "QQuickFlickable") && real(at, "contentHeight") > at->height() + 1)
				{
					inner.setTop(std::min(inner.top(), rect.top()));
					inner.setBottom(std::max(inner.bottom(), rect.bottom()));
					break;
				}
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

		// Lines a layout gave no room to: they run into what comes next.
		if(item->property("lineCount").toInt() > 1 && item->height() > 0 && item->height() + 1 < real(item, "contentHeight"))
			add(QStringLiteral("cut: text \"%1\" at %2 has room for only %3 of its height")
					.arg(shortText, rectText(painted)).arg(item->height()));

		// A version or an address broken between two lines ("v0.1.0-dev." / "1?").
		if(const int wrap = item->property("wrapMode").toInt(); wrap != QTextOption::NoWrap && wrap != QTextOption::WrapAnywhere
			&& item->property("lineCount").toInt() > 1)
		{
			static const QRegularExpression number(QStringLiteral("\\d+\\x{2060}*\\.\\x{2060}*\\d[\\w.\\-\\x{2060}]*"));
			QString laid = whole;
			QTextLayout layout(laid.replace(QLatin1Char('\n'), QChar::LineSeparator), item->property("font").value<QFont>());
			QTextOption option;
			option.setWrapMode(QTextOption::WrapMode(wrap));
			option.setUseDesignMetrics(item->property("renderType").toInt() != 1); // as Text does (1: NativeRendering)
			layout.setTextOption(option);
			layout.beginLayout();
			for(QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine())
				line.setLineWidth(item->width() - real(item, "leftPadding") - real(item, "rightPadding"));
			layout.endLayout();
			for(auto found = number.globalMatch(whole); found.hasNext();)
				if(const QRegularExpressionMatch one = found.next();
					layout.lineForTextPosition(int(one.capturedStart())).lineNumber()
					!= layout.lineForTextPosition(int(one.capturedEnd()) - 1).lineNumber())
					add(QStringLiteral("cut: text \"%1\" at %2 breaks inside \"%3\"").arg(shortText, rectText(painted), one.captured()));
		}

		if(!item->property("truncated").toBool())
			return;
		// A button that asks ("Forget Quarto PS5?") says all of it, tooltip or not.
		if(whole.endsWith(QLatin1Char('?')))
			for(const QQuickItem *at = item->parentItem(); at && at != top; at = at->parentItem())
				if(!typeAmong(at, {QStringLiteral("StyledButton")}).isEmpty())
				{
					add(QStringLiteral("cut: the question \"%1\" at %2 is cut on its button").arg(shortText, rectText(sceneRect(item))));
					break;
				}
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

	// An open menu: clear of the window's edge and of the control it was
	// opened from, its rows' texts whole and starting on one line.
	void menu(const QQuickItem *item)
	{
		const QRectF rect = sceneRect(item);
		if(!QRectF(0, 0, window->width(), window->height()).adjusted(4, 4, -4, -4).contains(rect))
			add(QStringLiteral("menu: the menu at %1 is against the window's edge").arg(rectText(rect)));
		const auto *opener = item->parent()->property("parent").value<QQuickItem *>();
		if(const QString type = opener ? controlType(opener) : QString(); !type.isEmpty())
			if(const QRectF both = rect.intersected(sceneRect(opener)); both.width() > 0.5 && both.height() > 0.5)
				add(QStringLiteral("menu: the menu at %1 covers its own %2 at %3")
						.arg(rectText(rect), describe(opener, type), rectText(sceneRect(opener))));
		std::function<const QQuickItem *(const QQuickItem *)> label = [&label](const QQuickItem *from) -> const QQuickItem * {
			if(!shown(from) || inherits(from, "QQuickText"))
				return shown(from) ? from : nullptr;
			for(const QQuickItem *child : from->childItems())
				if(const QQuickItem *found = label(child))
					return found;
			return nullptr;
		};
		const QQuickItem *first = nullptr;
		std::function<void(const QQuickItem *)> rows = [&](const QQuickItem *from) {
			if(!inherits(from, "QQuickMenuItem"))
			{
				for(const QQuickItem *child : from->childItems())
					rows(child);
				return;
			}
			const QQuickItem *text = label(from);
			if(!text)
				return;
			// A menu grows to its widest row, up to the width it says is its limit.
			if(const QVariant most = item->parent()->property("widthLimit");
				from->property("truncated").toBool() && (!most.isValid() || item->width() + 0.5 < most.toReal()))
				add(QStringLiteral("menu: the row \"%1\" at %2 is cut, in a menu that could be wider")
						.arg(from->property("text").toString().left(60), rectText(sceneRect(from))));
			if(!first)
				first = text;
			if(std::abs(sceneRect(text).x() - sceneRect(first).x()) > 0.5)
				add(QStringLiteral("menu: the text \"%1\" at %2 does not start where \"%3\" does, at %4")
						.arg(text->property("text").toString().left(60), rectText(sceneRect(text)),
							first->property("text").toString().left(60), rectText(sceneRect(first))));
		};
		rows(item);
	}

	// The queue's narrow column: each job in it, or in the "+N" at its foot.
	void jobsCounted(const QQuickItem *rail)
	{
		int slots_ = 0, more = 0;
		std::function<void(const QQuickItem *)> count = [&](const QQuickItem *from) {
			for(const QQuickItem *child : from->childItems())
			{
				if(!shown(child))
					continue;
				if(child->property("thumb").isValid() && child->property("key").isValid())
					++slots_;
				else if(const QString text = child->property("text").toString(); inherits(child, "QQuickText") && text.startsWith(QLatin1Char('+')))
					more = text.mid(1).toInt();
				else
					count(child);
			}
		};
		count(rail);
		if(const int jobs = rail->property("jobs").toInt(); slots_ + more != jobs)
			add(QStringLiteral("rail: %1 job(s) in sight and %2 counted, of %3, in the column at %4")
					.arg(slots_).arg(more).arg(jobs).arg(rectText(sceneRect(rail))));
	}

	// A scroll bar over what it scrolls past: a field's or a button's edge, a
	// line's last letters.
	void barsClear()
	{
		for(const QQuickItem *bar : std::as_const(bars))
		{
			const QQuickItem *popup = popupOf(bar);
			const QRectF rect = visiblePart(bar->parentItem(), sceneRect(bar), top);
			auto over = [&](const QRectF &what) { return what.intersected(rect).width() > 0.5 && what.intersected(rect).height() > 0.5; };
			for(const auto &[item, type] : std::as_const(controls))
				if(popup && popupOf(item) == popup && !isAncestor(item, bar) && over(sceneRect(item)))
					add(QStringLiteral("bar: the scroll bar at %1 is over %2 at %3").arg(rectText(rect), describe(item, type), rectText(sceneRect(item))));
			for(const auto &[item, letters] : std::as_const(texts))
				if(popup && popupOf(item) == popup && over(letters))
					add(QStringLiteral("bar: the scroll bar at %1 is over the text \"%2\" at %3")
							.arg(rectText(rect), item->property("text").toString().left(60), rectText(letters)));
		}
		// One put beside its list by hand: as high as the list at most, and clear of what is in it.
		for(const QQuickItem *page : std::as_const(pages))
		{
			const auto *bar = QQmlProperty(const_cast<QQuickItem *>(page), QStringLiteral("ScrollBar.vertical"), qmlContext(page))
								  .read().value<QQuickItem *>();
			if(!bar || !bars.contains(const_cast<QQuickItem *>(bar)) || bar->parentItem() == page)
				continue;
			const QRectF rect = sceneRect(bar), view = sceneRect(page);
			if(rect.top() < view.top() - 1 || rect.bottom() > view.bottom() + 1)
				add(QStringLiteral("bar: the scroll bar at %1 is not beside what it scrolls, at %2").arg(rectText(rect), rectText(view)));
			for(const QQuickItem *box : std::as_const(surfaces))
				if(const QRectF both = visiblePart(box->parentItem(), sceneRect(box), top).intersected(rect);
					isAncestor(page, box) && !typeAmong(box, {QStringLiteral("Plate")}).isEmpty() && both.width() > 0.5 && both.height() > 0.5)
					add(QStringLiteral("bar: the scroll bar at %1 is over %2 at %3").arg(rectText(rect), surfaceName(box), rectText(sceneRect(box))));
		}
	}

	// A disc is not written over: only what is in it is on it.
	void discsClear()
	{
		qreal inset = 0;
		for(const QQuickItem *disc : std::as_const(discs))
			for(const auto &[item, letters] : std::as_const(texts))
				if(const QRectF both = letters.intersected(visiblePart(disc->parentItem(), sceneRect(disc), top)); both.width() > 0.5 && both.height() > 0.5
					&& popupOf(item) == popupOf(disc) && containerOf(item, &inset) == containerOf(disc, &inset) && !isAncestor(disc, item))
					add(QStringLiteral("disc: the text \"%1\" at %2 is over the disc at %3")
							.arg(item->property("text").toString().left(60), rectText(letters), rectText(sceneRect(disc))));
	}

	// A list with rows shows at least one of them whole.
	void rowInSight(const QQuickItem *list)
	{
		if(!inherits(list, "QQuickListView") || !list->isVisible() || list->width() <= 0 || real(list, "count") < 1
			|| list->property("orientation").toInt() != Qt::Vertical)
			return;
		const QRectF view = sceneRect(list).normalized();
		if(list->height() > 0 && visiblePart(list->parentItem(), view, top) != view)
			return; // in a page that scrolls
		for(const QQuickItem *at = list->parentItem(); at && at != top; at = at->parentItem())
			if(at->opacity() < 0.01 || at->width() < 1 || at->height() < 1)
				return; // folded on purpose
		if(list->height() > 0)
			for(const QQuickItem *row : list->property("contentItem").value<QQuickItem *>()->childItems())
				if(row->isVisible() && row->height() > 0 && view.adjusted(-0.5, -0.5, 0.5, 0.5).contains(sceneRect(row)))
					return;
		add(QStringLiteral("list: none of the %1 row(s) of the list at %2 is whole in sight").arg(real(list, "count")).arg(rectText(sceneRect(list))));
	}

	// A row's stretching child starts right after what stands before it, or at
	// the row's start: places kept from before an icon came or went leave a
	// hole there, or the icon over the text.
	void rowPlaces(const QQuickItem *row)
	{
		auto layout = [row](QQuickItem *child, const char *name) {
			return QQmlProperty(child, QStringLiteral("Layout.") + QLatin1String(name), qmlContext(row)).read();
		};
		const QQuickItem *before = nullptr;
		for(QQuickItem *child : row->childItems())
		{
			if(!child->isVisible() || inherits(child, "QQuickRepeater"))
				continue;
			// One with a widest size (a nested layout has its own) may stand apart in its cell.
			if(!inherits(child, "QQuickLayout") && layout(child, "fillWidth").toBool() && layout(child, "maximumWidth").toReal() > 1e6)
			{
				const qreal due = layout(child, "leftMargin").toReal()
					+ (before ? before->x() + before->width() + layout(const_cast<QQuickItem *>(before), "rightMargin").toReal() + real(row, "spacing") : 0);
				if(std::abs(child->x() - due) > 1.5)
					add(QStringLiteral("place: %1 at %2 starts %3 px from where its row puts it%4")
							.arg(inherits(child, "QQuickText") ? QStringLiteral("the text \"%1\"").arg(child->property("text").toString().left(60))
															   : surfaceName(child),
								rectText(sceneRect(child)))
							.arg(child->x() - due)
							.arg(before ? QStringLiteral(", after %1 at %2").arg(surfaceName(before), rectText(sceneRect(before))) : QString()));
			}
			// One line at the top of a box high enough for two, beside a number or a button: off their middle.
			if(inherits(child, "QQuickText") && child->property("lineCount").toInt() == 1 && real(child, "contentHeight") > 0
				&& child->height() > 1.5 * real(child, "contentHeight") && child->property("verticalAlignment").toInt() == Qt::AlignTop
				&& !(layout(child, "alignment").toInt() & Qt::AlignTop) && row->height() < 2 * child->height())
				add(QStringLiteral("place: the text \"%1\" at %2 is one line at the top of the room of two, %3 high")
						.arg(child->property("text").toString().left(60), rectText(paintedRect(child))).arg(child->height()));
			before = child;
		}
	}

	// A floating plate (a bar) over a rounded box, all but a strip of it
	// inside: it crosses the box's edge.
	void platesInside()
	{
		for(const QQuickItem *plate : std::as_const(surfaces))
		{
			if(typeAmong(plate, {QStringLiteral("Plate")}).isEmpty() || plate->property("level").toString() != QLatin1String("overlay"))
				continue;
			const QRectF rect = sceneRect(plate);
			for(const QQuickItem *box : std::as_const(surfaces))
			{
				if(!inherits(box, "QQuickRectangle") || real(box, "radius") <= 1 || isAncestor(box, plate) || isAncestor(plate, box)
					|| popupOf(box) != popupOf(plate) || !drawnOver(plate, box))
					continue;
				const QRectF edge = sceneRect(box), both = rect.intersected(edge);
				if(visiblePart(box->parentItem(), edge, top) != edge)
					continue; // scrolled under it
				if(!edge.adjusted(-0.5, -0.5, 0.5, 0.5).contains(rect) && both.width() > rect.width() * 0.75 && both.height() > rect.height() * 0.75)
					add(QStringLiteral("edge: %1 at %2 crosses the edge of %3 at %4")
							.arg(surfaceName(plate), rectText(rect), surfaceName(box), rectText(edge)));
			}
		}
	}

	// Two modal popups open: Qt 6.4 gives neither the mouse wheel.
	void modals()
	{
		QStringList open;
		for(const QQuickItem *item : std::as_const(surfaces))
			if(inherits(item, "QQuickPopupItem") && item->parent() && item->parent()->property("modal").toBool())
				open << QStringLiteral("\"%1\" at %2").arg(item->parent()->property("title").toString(), rectText(sceneRect(item)));
		if(open.size() > 1)
			add(QStringLiteral("modal: the wheel does nothing with two modal windows open: ") + open.join(QStringLiteral(" and ")));
	}

	// A whole card (a click area of its own) taller than the page it scrolls
	// in: seen in two goes. What is in it is measured on its own.
	bool readByScrolling(const QQuickItem *item, const QQuickItem *page) const
	{
		const QRectF card = sceneRect(item), view = sceneRect(page);
		return !typeAmong(item, kCards).isEmpty() && inherits(page, "QQuickFlickable") && real(page, "contentHeight") > page->height() + 1
			&& card.height() > view.height() && card.left() >= view.left() - 0.5 && card.right() <= view.right() + 0.5;
	}

	// An empty or error state stays in the room of the list it stands for (its
	// "Details" open make it taller).
	void stateInRoom(const QQuickItem *item)
	{
		const QQuickItem *room = item->parentItem();
		if(room && !typeAmong(item, {QStringLiteral("StateView")}).isEmpty()
			&& !sceneRect(room).adjusted(-0.5, -0.5, 0.5, 0.5).contains(sceneRect(item)))
			add(QStringLiteral("contain: the state view \"%1\" at %2 is larger than its room at %3")
					.arg(item->property("title").toString().left(60), rectText(sceneRect(item)), rectText(sceneRect(room))));
	}

	Reach reachOf(const QQuickItem *item, const QRectF &rect, const QQuickItem **cutter) const
	{
		return reach(item->parentItem(), rect, top, cutter);
	}

	void visit(QQuickItem *item)
	{
		if(rest)
			rowInSight(item);
		// An item of no size that does not clip still draws its children.
		if(item == notice || (notice && inherits(item, "QQuickPopupItem") && item->isAncestorOf(notice)) || !item->isVisible() || item->opacity() < 0.01 || (item->clip() && (item->width() <= 0 || item->height() <= 0)))
			return;
		const bool self = shown(item);
		const QString type = self ? controlType(item) : QString();
		if(self)
			stateInRoom(item);
		if(self && inherits(item, "QQuickFlickable"))
			pages << item;
		if(self && inherits(item, "QQuickRectangle") && item->width() >= 40 && item->width() == item->height()
			&& real(item, "radius") >= item->width() / 2 && !item->childItems().isEmpty())
			discs << item;
		// One of the two places to drop files: its disc and its words stay inside its edge.
		if(self && !typeAmong(item, {QStringLiteral("DropZone")}).isEmpty() && real(item, "contentHeight") + 16 > item->height())
			add(QStringLiteral("contain: what \"%1\" at %2 says is %3 high").arg(item->property("title").toString(), rectText(sceneRect(item)))
					.arg(real(item, "contentHeight")));
		if(self && inherits(item, "QQuickScrollBar") && real(item, "size") < 0.999 && item->property("orientation").toInt() == Qt::Vertical)
			bars << item;
		// Drawn with nothing to scroll: it flashes as the window opens.
		if(const auto *handle = rest && self && inherits(item, "QQuickScrollBar") && real(item, "size") >= 0.999
				? item->property("contentItem").value<QQuickItem *>() : nullptr;
			handle && handle->isVisible() && handle->opacity() > 0.01)
			add(QStringLiteral("bar: the scroll bar at %1 shows with nothing to scroll").arg(rectText(sceneRect(item))));
		// A dialog keeps its margin to the window; past it, its body is squeezed onto the footer.
		if(self && inherits(item, "QQuickPopupItem") && item->parent() && inherits(item->parent(), "QQuickDialog")
			&& !QRectF(0, 0, window->width(), window->height()).adjusted(23.5, 23.5, -23.5, -23.5).contains(sceneRect(item)))
			add(QStringLiteral("dialog: \"%1\" at %2 is within 24 px of the window's edge")
					.arg(item->parent()->property("title").toString(), rectText(sceneRect(item))));
		// A hairline on a card's own edge sticks out past its round corners.
		if(self && inherits(item, "QQuickRectangle") && item->height() <= 1.01)
			if(qreal inset = 0; const QQuickItem *box = containerOf(item, &inset))
				if(const QRectF line = sceneRect(item), card = sceneRect(box); real(box, "radius") > 1 && line.width() > card.width() - 2
					&& (std::abs(line.top() - card.top()) < 1 || std::abs(line.bottom() - card.bottom()) < 1))
					add(QStringLiteral("line: the line at %1 is on the edge of %2 at %3").arg(rectText(line), boxName(box), rectText(card)));
		if(self && inherits(item, "QQuickRowLayout"))
			rowPlaces(item);
		if(self && item->objectName() == QLatin1String("qrCode"))
			codes << item;
		if(self && !typeAmong(item, {QStringLiteral("QueueRail")}).isEmpty())
			jobsCounted(item);
		// The sidebar as it stands: every item whole, or out of sight.
		if(rest && self && !typeAmong(item, {QStringLiteral("NavItem")}).isEmpty())
			if(const QRectF part = visiblePart(item->parentItem(), sceneRect(item), top);
				part.height() > 0.5 && part.height() < item->height() - 0.5)
				add(QStringLiteral("cut: %1 at %2 is half in sight, %3 of it").arg(describe(item, QStringLiteral("NavItem")), rectText(sceneRect(item)), rectText(part)));
		const QQuickItem *cutter = nullptr;
		if(!type.isEmpty())
		{
			const Reach where = reachOf(item, sceneRect(item), &cutter);
			if(where == Reach::Shown)
			{
				control(item, type);
				controls << qMakePair(item, type);
			}
			else if(where == Reach::Cut && !readByScrolling(item, cutter))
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
		if(self && popup && item->parent() && inherits(item->parent(), "QQuickMenu"))
			menu(item);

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
	// a pane over a page's buttons, a card over a card's button, a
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

	// Two texts of one row or column whose letters meet (a line with more to
	// say than room, none of it elided).
	void textsApart()
	{
		for(qsizetype i = 0; i < texts.size(); ++i)
			for(qsizetype j = i + 1; j < texts.size(); ++j)
				if(const QRectF both = texts[i].second.intersected(texts[j].second);
					texts[i].first->parentItem() == texts[j].first->parentItem() && both.width() > 1 && both.height() > 3)
					add(QStringLiteral("cover: the texts \"%1\" at %2 and \"%3\" at %4 are drawn over each other")
							.arg(texts[i].first->property("text").toString().left(60), rectText(texts[i].second),
								texts[j].first->property("text").toString().left(60), rectText(texts[j].second)));
	}

	void pass()
	{
		controls.clear();
		surfaces.clear();
		texts.clear();
		bars.clear();
		pages.clear();
		discs.clear();
		codes.clear();
		visit(top);
		covers();
		textsApart();
		barsClear();
		discsClear();
		platesInside();
		modals();
		rest = false;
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
	// as it scrolls, all again when it is filled anew): a row half built is in
	// the tree, not drawn, its properties unset and its parts at its corner.
	QQmlEngine *engine = qmlEngine(window);
	QQmlIncubationController *rows = engine ? engine->incubationController() : nullptr;
	// So the walk is done in a frame with none of those, there and then, as
	// soon as it is laid out: once it is being drawn (in a thread of its own,
	// with a graphics card) the app goes on, and rows come that no frame has
	// laid out yet.
	bool rests = true;
	auto pass = [&walk, &rests, rows, window]() {
		bool walked = false, drawn = false;
		QElapsedTimer waiting;
		waiting.start();
		while(!walked && (drawn ? waiting.elapsed() < 10000 : !waiting.hasExpired(500)))
		{
			QEventLoop frame;
			QObject::connect(window, &QQuickWindow::afterAnimating, &frame, [&]() {
				drawn = true;
				if(!walked && (!rows || rows->incubatingObjectCount() == 0))
				{
					walk.pass();
					walked = true;
				}
				frame.quit();
			});
			QTimer::singleShot(500, &frame, &QEventLoop::quit);
			window->update();
			frame.exec();
			if(!walked)
				settle(5); // for the rows still to come
		}
		if(!walked && drawn)
		{
			walk.add(QStringLiteral("rest: a list is filled over and over, and the window could not be measured"));
			rests = false;
		}
		else if(!walked) // not drawn at all: nothing changes meanwhile
			walk.pass();
		walk.qrCodes();
	};
	pass();
	if(!rests)
		return walk.lines;

	// Out of view: each list or page larger than its view, scrolled down (then
	// sideways) a view at a time (at most 12) and measured again, then put back.
	// A list inside a page that scrolls is brought into view first.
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
			QList<std::pair<QPointer<QQuickItem>, qreal>> pages;
			for(QQuickItem *at = view->parentItem(); at; at = at->parentItem())
				if(inherits(at, "QQuickFlickable") && real(at, "contentHeight") > at->height() + 1)
				{
					pages << std::pair(QPointer<QQuickItem>(at), real(at, "contentY"));
					const qreal top = view->mapToItem(at->property("contentItem").value<QQuickItem *>(), QPointF()).y();
					at->setProperty("contentY", std::round(std::clamp<qreal>(top, 0, real(at, "contentHeight") - at->height())));
				}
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
				if(!rests)
					return walk.lines;
				if(!view || at >= end)
					break;
			}
			if(view) // where it was, or its end now (a notice that went gave the page room)
				view->setProperty(axis.position, std::min(was, origin + std::max<qreal>(0, real(view, axis.extent) - real(view, axis.room))));
			for(const auto &[page, y] : std::as_const(pages))
				if(page)
					page->setProperty("contentY", y);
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

// "pane:<name>": what the transfers pane shows and opens, reached as a click
// would, by what the control calls, against the consoles of
// with-mock-consoles.py --pane (its folders and packages, %1 its folder on
// this PC). Each runs with the ids of one of the pane's files in reach.
// "win:<name>": the same for a surface of the rest of the window, with the
// pane as "pane=on" or "pane=off" left it.
struct PaneSurface
{
	const char *name;
	// The file whose ids are in reach: the first item of that type in the
	// pane, or else in the window ("" is Main.qml), then an object of it with ids of its own.
	const char *where, *inside;
	const char *open, *until, *close;
	// A menu or a dialog: what is over the window is measured, not the page.
	bool over;
};

// Whether no text under `from` with `part` in it is cut.
#define NOT_CUT(from, part) \
	"(function whole(at) { return !(at.truncated && at.text.indexOf('" part "') >= 0) && Array.from(at.children).every(whole) })(" from ")"
// One of the library's places, opened by its id; a card of the place shown,
// by its title ID ("card" is then its number).
#define OPEN_PLACE(id) \
	"view.stopPicking(); view.trail = []; view.restoreKey = ''; shelf.home(); " \
	"for (var i = 0; i < shelf.count; ++i) if (shelf.card(i).id === '" id "') { view.activate(i, 0); break } "
#define FIND_CARD(what) \
	"var card = -1; for (var i = 0; i < shelf.count; ++i) if (" what ") card = i; if (card < 0) throw 'no such card'; "

// A GET of one of the pages' server's own addresses (layout_pages_data.py), then `then`.
#define ASK_WEB(path, then) \
	"var ask = new XMLHttpRequest(); ask.onreadystatechange = function () { if (ask.readyState === 4) { " then " } }; " \
	"ask.open('GET', '%4" path "'); ask.send()"
// The page over the picture starts at its top.
#define AT_TOP \
	"(function top(at) { return at.contentY === undefined ? top(at.parent) : at.contentY === 0 })(sectionOverlay.slot)"
// Whatever is read over FTP or HTTP waits until the next RELEASE.
#define HOLD(then) ASK_WEB("/hold", then)
#define RELEASE ASK_WEB("/release", "")
// The raw error of the state view under `from`, open (true) or folded (false).
#define STATE_DETAILS(from, open) \
	"var state = null; (function find(at) { if (at.detailsOpen !== undefined && at.visible && at.details.length > 0) state = at; " \
	"for (var i = 0; i < at.children.length; ++i) find(at.children[i]) })(" from "); state.detailsOpen = " open
// The first disc of the converter that is so.
#define FIND_DISC(what) "var disc = games.games.find(g => " what "); "
// The window of a game's settings, inside GameDialog.
#define DISC_SETTINGS "Array.from(classic.resources).find(d => d.eyebrow !== undefined)"
// The consoles --pages makes up, by their place in the list.
#define PS5_CONSOLE "app.consoles[1].address"
#define SILENT_CONSOLE "app.consoles[2].address"
// NOVA's page, from its top, at the connection's tab and for a PS4 whose NOVA is so (NovaState.qml).
#define NOVA_PAGE(panel, port, paired, session, waits, disks) \
	"window.view = 'nova'; root.chosenTab = 1; body.contentY = 0; novaState.type = 'ps4'; novaState.port = " port "; novaState.paired = " paired "; " \
	"novaState.spaceOn = " paired "; novaState.noticesOn = " paired "; novaState.session = " session "; novaState.waits = " waits "; " \
	"novaState.spaceState = novaState.noticeState = " session " ? 'ready' : ''; novaState.readsLog = " session "; novaState.disks = " disks "; novaState.panel = " panel
#define NOVA_ON "{ state: 'on', action: 'check', version: '0.1.0-dev.5' }"
#define NOVA_DISKS "[{ disk: 'internal', state: 'space', free: 129277000000, total: 424342000000 }, { disk: 'external', state: 'absent' }, " \
	"{ disk: 'usb0', state: 'space', free: 2774000000, total: 62921000000 }]"
// Its other tab, the console's, for a PS5 that lets this PC do so much.
#define NOVA_CONSOLE(power, installs, sensors) \
	NOVA_PAGE(NOVA_ON, "7710", "true", "true", "false", NOVA_DISKS) "; root.chosenTab = 0; novaState.type = 'ps5'; " \
	"novaState.powerState = '" power "'; novaState.installsState = '" installs "'; novaState.sensorsState = 'ready'; " \
	"novaState.controlWaits = false; novaState.sensors = " sensors "; consoleTab.cpu = []; consoleTab.soc = []"
#define NOVA_SENSORS "{ 'cpu.temperature': 52, 'soc.temperature': 61, 'cpu.load': 0.41, 'fan.duty': 0.38, 'memory.used': 7200000000, " \
	"'memory.total': 12500000000, 'system.uptime': 11520 }"
#define NOVA_QUEUE "[{ id: 'a', title: 'Outro Jogo com um nome que não cabe todo numa linha só', size: 45419000000, state: 'installing', percent: 62, by: 'OrbisLink', why: '' }, " \
	"{ id: 'b', title: 'Mapa extra', size: 1932735283, state: 'waiting', percent: -1, by: 'OrbisLink TV', why: '' }, " \
	"{ id: 'c', title: 'example-app.pkg', size: 100663296, state: 'handed', percent: -1, by: 'OrbisLink', why: '' }, " \
	"{ id: 'd', title: 'Jogo de Exemplo', size: 100663296, state: 'failed', percent: -1, by: '', why: 'A consola não tem espaço para o instalar.' }]"
#define CONSENT_IN_SIGHT "consent.mapToItem(dialog.contentItem, 0, consent.height).y <= dialog.contentItem.height + Theme.dialogPadding"
#define NOVA_SHOWN "root.visible && body.contentHeight > 0"

const PaneSurface kPaneSurfaces[] = {
	// ── the bar over the picture beside the pane, a session with no console
	// (--demo-stream): its menus, up from the bar. "hud-more" first of all:
	// a menu's size is not known before it has been open once.
	{"hud-more", "StreamArea", "",
		"if (!root.streaming) stream.startStream()",
		"root.streaming && (window.panelVisible = true) && panelDock.width > Theme.sideNavCompact && (streamToolbar.shown = true) && (viewMenu.visible || (moreButton.visible ? (moreButton.clicked(), false) : streamToolbar.level < 2))",
		"viewMenu.close()", true},
	{"hud-more-closed", "StreamArea", "", "if (!root.streaming) stream.startStream(); window.panelVisible = false",
		"root.streaming && ((window.panelVisible = false), panelDock.width === 0) && (streamToolbar.shown = true) && (viewMenu.visible || (moreButton.visible ? (moreButton.clicked(), false) : streamToolbar.level < 2))",
		"viewMenu.close(); window.panelVisible = true", true},
	{"hud-quality", "StreamArea", "", "streamToolbar.shown = true; qualityButton.clicked()", "qualityMenu.opened", "qualityMenu.close()", true},
	{"hud-end", "StreamArea", "", "streamToolbar.shown = false; stream.stopStream()", "!root.streaming && !streamToolbar.visible", "", false},
	// ── the pages' menus where only the choice in use has an icon, and the
	// one that opens up from a dialog's foot
	{"games-filter-menu", "ShelfView", "", "window.view = 'games'; if (view.home) shelf.openCard(0)",
		"filterMenu.visible || (filterButton.visible ? (filterButton.clicked(), false) : false)", "filterMenu.close()", true},
	{"games-sort-menu", "ShelfView", "", "sortButton.clicked()", "sortMenu.opened", "sortMenu.close()", true},
	{"games-place-menu", "ShelfView", "", "places.open()",
		"places.opened && (addMenu.visible || (addPlaceFooter.clicked(), false))", "addMenu.close(); places.close(); shelf.home()", true},
	{"saves-platform-menu", "SavesView", "", "window.view = 'saves'; platformButton.clicked()", "platformMenu.opened", "platformMenu.close()", true},
	{"saves-sort-menu", "SavesView", "", "sortButton.clicked()", "sortMenu.opened", "sortMenu.close(); window.view = 'home'", true},
	// ── NOVA: its line in Settings; its page in each state, as novaState can be
	// (the mock consoles run no NOVA; test_nova_gui has the page with one); then
	// its dialogs over it: as they open, a file chosen, refused (the box not
	// ticked), the question before the first download, the removal, a pairing
	// nothing answers, and what is said before pairing again for the notices.
	{"nova-settings", "", "", "window.openSettings(0)", "settingsDialog.opened", "", true},
	{"nova-line", "ConsoleStatus", "",
		"var page = panel; while (page.contentY === undefined) page = page.parent; page.contentY = page.contentHeight - page.height",
		"novaCard.visible", "settingsDialog.close()", true},
	// The ways in, and in a build without NOVA none of them.
	{"nova-entry", "SideNav", "", "novaItem.clicked()", "novaItem.visible && window.view === 'nova'", "window.view = 'home'", false},
	{"nova-indicator", "TopBar", "", "novaService.clicked()", "novaService.visible && window.view === 'nova'", "window.view = 'home'", false},
	{"nova-none", "", "", "",
		"!novaState.built && !window.pageOrder.includes('nova') && Array.from(novaSlot.contentItem.children).every(child => !child.item)", "", false},
	{"nova-none-entry", "SideNav", "", "", "!novaItem.visible", "", false},
	{"nova-none-indicator", "TopBar", "", "", "!novaService.visible", "", false},
	// With a NOVA that answers (test_nova_gui): logged in by itself, its disks read.
	{"nova-live", "NovaView", "", "window.view = 'nova'",
		"novaState.name === 'on' && novaState.disks.length === 10 && !space.reading", "", false},
	// With one this PC is not paired with (test_nova_gui): its code is asked for.
	{"nova-code", "NovaView", "", "window.view = 'nova'",
		"pairDialog.visible ? pairDialog.opened && nova.waitingForCode : (novaState.panel.action === 'pair' && root.act(), false)", "pairDialog.close()", true},
	{"nova-page", "NovaView", "", "window.view = 'nova'", "root.visible", "", false},
	// No console saved: the title is where every page has it.
	{"nova-no-console", "NovaView", "", "window.view = 'nova'", "novaState.address.length === 0 && header.y === 0 && header.width === page.width", "", false},
	{"nova-page-end", "NovaView", "", "body.contentY = body.contentHeight - body.height", "root.visible", "body.contentY = 0; window.view = 'home'", false},
	{"nova-off", "NovaView", "", NOVA_PAGE("{ state: 'off', action: 'connect' }", "0", "false", "false", "false", "[]"), NOVA_SHOWN, "", false},
	{"nova-off-end", "NovaView", "", "body.contentY = body.contentHeight - body.height", NOVA_SHOWN, "body.contentY = 0", false},
	{"nova-to-pair", "NovaView", "", NOVA_PAGE("{ state: 'off', action: 'pair', version: '0.1.0-dev.4' }", "7710", "false", "false", "false", "[]"), NOVA_SHOWN, "", false},
	{"nova-working", "NovaView", "", NOVA_PAGE("{ state: 'busy', action: '' }", "0", "true", "false", "false", "[]"), NOVA_SHOWN, "", false},
	{"nova-first-reading", "NovaView", "", NOVA_PAGE(NOVA_ON, "7710", "true", "true", "false", "[]"), NOVA_SHOWN " && space.reading", "", false},
	{"nova-on", "NovaView", "", NOVA_PAGE(NOVA_ON, "7710", "true", "true", "false", NOVA_DISKS), NOVA_SHOWN " && !space.reading", "", false},
	{"nova-details", "NovaView", "", "root.detailsOpen = true",
		"scopes.visible && scopes.height > 0 && (body.contentY = scopes.mapToItem(board, 0, 0).y - body.height / 2, true)", "", false},
	{"nova-end", "NovaView", "", "body.contentY = body.contentHeight - body.height", NOVA_SHOWN, "root.detailsOpen = false; body.contentY = 0", false},
	{"nova-console", "NovaView", "",
		NOVA_CONSOLE("ready", "ready", NOVA_SENSORS) "; novaState.installsKnown = true; novaState.installsPaused = false; novaState.installs = " NOVA_QUEUE "; "
		"for (let i = 0; i < 60; ++i) { consoleTab.cpu.push(50 + Math.round(4 * Math.sin(i / 9))); consoleTab.soc.push(i === 30 ? null : 58 + Math.round(i / 15)) } "
		"consoleTab.times = [0, 355000]; consoleTab.cpu = consoleTab.cpu.slice(); consoleTab.soc = consoleTab.soc.slice()",
		NOVA_SHOWN " && consoleTab.visible && consoleTab.hasCpu", "", false},
	{"nova-console-end", "NovaView", "", "novaState.installsPaused = true; body.contentY = body.contentHeight - body.height", NOVA_SHOWN, "body.contentY = 0", false},
	{"nova-power", "NovaConsole", "", "root.restart = true; powerConfirm.warning = 'A consola está a instalar «Outro Jogo»: isso parava a meio.'; powerConfirm.open()",
		"powerConfirm.opened", "powerConfirm.close()", true},
	{"nova-control", "NovaConsole", "", "controlConfirm.open()", "controlConfirm.opened", "controlConfirm.close()", true},
	{"nova-toolbox", "NovaConsole", "", "toolboxConfirm.open()", "toolboxConfirm.opened", "toolboxConfirm.close()", true},
	{"nova-console-allow", "NovaView", "", NOVA_CONSOLE("off", "off", "{}"), NOVA_SHOWN " && consoleTab.visible", "", false},
	{"nova-console-again", "NovaView", "", NOVA_CONSOLE("refused", "unavailable", "{ 'soc.temperature': 61 }") "; consoleTab.soc = [61]", NOVA_SHOWN " && consoleTab.hasSoc", "", false},
	{"nova-permission", "NovaView", "", NOVA_PAGE("{ state: 'on', action: 'pair', version: '0.1.0-dev.4' }", "7710", "true", "true", "false", NOVA_DISKS), NOVA_SHOWN, "", false},
	{"nova-restart", "NovaView", "", NOVA_PAGE(NOVA_ON, "7710", "true", "true", "true", "[]") "; novaState.spaceState = 'off'", NOVA_SHOWN, "", false},
	{"nova-restarted", "NovaView", "", NOVA_PAGE("{ state: 'silent', action: 'connect', agreed: true, orReconnect: true }", "0", "true", "false", "true", "[]"), NOVA_SHOWN, "", false},
	{"nova-update", "NovaView", "",
		NOVA_PAGE("{ state: 'on', action: 'update', restartFirst: true, version: '0.1.0-dev.4', newest: 'v0.1.0-dev.5' }", "7710", "true", "true", "false", NOVA_DISKS),
		NOVA_SHOWN, "", false},
	{"nova-install", "NovaView", "",
		NOVA_PAGE("{ state: 'on', action: 'install', restartFirst: true, version: nova.panel('', '', 7710, '', '0.1.0').version, newest: 'v0.1.0-dev.5' }",
			"7710", "true", "true", "false", NOVA_DISKS),
		NOVA_SHOWN, "", false},
	{"nova-unclear", "NovaView", "", NOVA_PAGE("{ state: 'error', action: 'check', agreed: true }", "0", "false", "false", "false", "[]"), NOVA_SHOWN, "", false},
	{"nova-silent", "NovaView", "", NOVA_PAGE("{ state: 'silent', action: 'connect', agreed: true, orReconnect: true }", "0", "true", "false", "false", "[]"), NOVA_SHOWN, "", false},
	{"nova-forget", "NovaView", "", "forgetConfirm.open()", "forgetConfirm.opened", "forgetConfirm.close()", true},
	{"nova-remove", "NovaView", "", "connectDialog.start('remove', novaState.consoleId, novaState.address, false, novaState.ftpPort)",
		"connectDialog.opened", "connectDialog.close()", true},
	{"nova-connect", "NovaView", "", "connectDialog.start('connect', novaState.consoleId, novaState.address, true, novaState.ftpPort)",
		"connectDialog.opened", "", true},
	// What its button says yes to is in sight, whatever the window.
	{"nova-connect-yes", "NovaView", "connectDialog.contentItem", "", CONSENT_IN_SIGHT, "", true},
	{"nova-file", "NovaView", "connectDialog.contentItem",
		"dialog.elfFile = 'file:///um-ficheiro-de-exemplo-com-um-nome-mesmo-muito-comprido-para-a-janela-onde-aparece.elf'",
		"dialog.elfFile.length > 0 && " CONSENT_IN_SIGHT, "dialog.elfFile = ''", true},
	{"nova-refused", "NovaView", "connectDialog.contentItem", "dialog.send()", "!nova.busy && nova.messageIsError", "", true},
	{"nova-differ", "NovaView", "connectDialog.contentItem", "dialog.askSettings()", "settingsQuestion.opened", "settingsQuestion.close(); dialog.close()", true},
	{"nova-load-again", "NovaView", "", "connectDialog.start('notices', novaState.consoleId, novaState.address, false, novaState.ftpPort)",
		"connectDialog.opened", "", true},
	{"nova-load-again-yes", "NovaView", "connectDialog.contentItem", "", CONSENT_IN_SIGHT, "dialog.close()", true},
	{"nova-pair", "NovaView", "", "pairDialog.start(novaState.consoleId, novaState.address, 1)",
		"pairDialog.opened && !nova.busy && nova.messageIsError", "pairDialog.close()", true},
	{"nova-pair-again", "NovaView", "", "pairDialog.startForNotices(novaState.consoleId, novaState.address, 1)",
		"pairDialog.opened", "pairDialog.close()", true},
	// With the reason the last of them left.
	{"nova-error", "NovaView", "", NOVA_PAGE("{ state: 'error', action: 'connect', agreed: true, orReconnect: true }", "0", "true", "false", "false", "[]"),
		NOVA_SHOWN " && nova.messageIsError", "", false},
	{"nova-last", "NovaView", "", NOVA_PAGE("{ state: 'off', action: 'connect' }", "0", "false", "false", "false", "[]"), NOVA_SHOWN, "window.view = 'home'", false},
	// ── the console's files
	{"files", "FtpBrowser", "", "tabs.currentIndex = 1; app.ftpNavigate('/data/pkg/')",
		"!app.ftpBusy && app.ftpPath.indexOf('/data/pkg') === 0 && files.count > 4", "", false},
	{"files-picked", "FtpBrowser", "", "root.pickAll()", "root.picking", "root.clearPicks()", false},
	{"files-filtered", "FtpBrowser", "", "filterField.text = 'nada com este nome'", "files.count === 0", "filterField.text = ''", false},
	{"files-download", "FtpBrowser", "", "app.ftpPrepareForDrag('/data/pkg/Jogo-de-Exemplo-Parte-2.pkg', 'Jogo-de-Exemplo-Parte-2.pkg', 4194304)",
		"app.downloadActive", "app.cancelDownload()", false},
	{"files-tabs", "FtpBrowser", "", "tabs.currentIndex = 1; app.ftpNavigate('/data/pkg/')", "root.visible && tabs.visible && files.count > 4", "", false},
	{"pinned-menu", "FtpBrowser", "", "if (root.tight) pinsButton.clicked()", "pinsMenu.opened || !root.tight", "pinsMenu.close()", true},
	{"sort-menu", "FtpBrowser", "", "sortButton.clicked()", "sortMenu.opened", "sortMenu.close()", true},
	{"server-menu", "FtpBrowser", "", "serverButton.clicked()", "serverMenu.opened", "serverMenu.close()", true},
	{"picked-menu", "FtpBrowser", "", "root.pickAll(); pickedMore.clicked()", "pickedMenu.opened", "pickedMenu.close(); root.clearPicks()", true},
	{"row-menu", "FtpBrowser", "",
		"var place = app.files.indexOfPath('/data/pkg/leia-me.txt'); files.positionViewAtIndex(place, 1); files.forceLayout(); var row = files.itemAtIndex(place); "
		"rowMenu.popupFor(row.rowPath, row.rowName, false, row.rowSize, row.rowSizeText, row); "
		"var at = row.mapToItem(root, 40, 20); rowMenu.popup(root, at.x, at.y)",
		"rowMenu.opened", "rowMenu.close()", true},
	{"folder-menu", "FtpBrowser", "",
		"files.positionViewAtIndex(0, 0); files.forceLayout(); var row = files.itemAtIndex(0); "
		"rowMenu.popupFor(row.rowPath, row.rowName, true, row.rowSize, row.rowSizeText, row); "
		"var at = row.mapToItem(root, 40, 20); rowMenu.popup(root, at.x, at.y)",
		"rowMenu.opened && rowMenu.targetIsDirectory", "rowMenu.close()", true},
	{"rename", "FtpBrowser", "", "renameDialog.open('/data/pkg/leia-me.txt', 'leia-me.txt')", "renameDialog.opened", "renameDialog.close()", true},
	{"permissions", "FtpBrowser", "", "permissionsDialog.openFor([app.files.get(0)], 'drwxr-xr-x')", "permissionsDialog.opened",
		"permissionsDialog.close()", true},
	{"editor", "FtpBrowser", "", "textEditor.load('/data/pkg/leia-me.txt')", "textEditor.opened && !textEditor.loading", "textEditor.close()", true},
	{"delete", "FtpBrowser", "", "confirmDelete.openRows([app.files.get(1)])", "confirmDelete.opened", "confirmDelete.close()", true},
	{"delete-many", "FtpBrowser", "", "root.pickAll(); confirmDelete.openRows(root.pickedRows())", "confirmDelete.opened",
		"confirmDelete.close(); root.clearPicks()", true},
	{"server-stop", "FtpBrowser", "", "serverConfirm.ask('KILL')", "serverConfirm.opened", "serverConfirm.close()", true},
	{"server-writable", "FtpBrowser", "", "serverConfirm.ask('MTRW')", "serverConfirm.opened", "serverConfirm.close()", true},
	{"move-to", "FtpBrowser", "", "folderPicker.openFor('/data/pkg/leia-me.txt', 'leia-me.txt', app.ftpPath, false)",
		"folderPicker.opened && folderPicker.revealing === ''", "", true},
	{"move-new-folder", "FtpBrowser", "folderPicker.contentItem", "newFolderButton.clicked()", "newFolderPopup.opened",
		"newFolderPopup.close(); picker.close()", true},
	{"console-menu", "ConsoleSwitch", "", "root.open()", "menu.opened", "menu.close()", true},
	{"files-empty", "FtpBrowser", "", "app.ftpNavigate('/data/vazia/')", "!app.ftpBusy && app.ftpPath.indexOf('/data/vazia') === 0 && app.files.total === 0", "", false},
	{"files-error", "FtpBrowser", "", "app.ftpNavigate('/data/partida/')", "!app.ftpBusy && app.ftpListError.length > 0", "", false},
	{"files-error-details", "FtpBrowser", "", STATE_DETAILS("root", "true"), "app.ftpListError.length > 0", STATE_DETAILS("root", "false"), false},
	{"files-loading", "FtpBrowser", "", "app.ftpNavigate('/data/lenta/')", "app.ftpBusy && files.count === 0", "", false},
	// ── the queue
	// All over: one installed, one failed.
	{"queue-done", "TransferPanel", "", "tabs.currentIndex = 0; if (cards.count === 0) app.addPaths(['%1/feito.pkg', '%1/falha.pkg'], 0)",
		"root.activeCount === 0 && root.finishedCount > 1", "", false},
	{"queue", "TransferPanel", "",
		"tabs.currentIndex = 0; "
		"if (!root.busy) { app.addPaths(['%1/a-instalar.pkg'], 0); app.addPaths([1, 2, 3, 4, 5, 6].map(n => '%1/a-seguir-' + n + '.pkg'), 0) }",
		"root.runningCount > 0 && root.waitingCount > 4 && root.finishedCount > 1", "", false},
	{"queue-paused", "TransferPanel", "", "app.pauseQueue()", "app.queuePaused", "app.resumeQueue()", false},
	{"password", "TransferPanel", "", "tabs.currentIndex = 0; archivePassword.ask('Jogo de Exemplo.7z', true, null)", "archivePassword.opened", "archivePassword.close()", true},
	{"queue-cancel-all", "TransferPanel", "", "cancelDialog.here = 'Uma consola com um nome mesmo muito comprido'; cancelDialog.body = "
		"'Um jogo de exemplo com um título mesmo muito comprido também vai a caminho de Sala PS4, Quarto PS5.'; cancelDialog.open()",
		"cancelDialog.opened", "cancelDialog.close()", true},
	{"conflict", "", "", "app.addPaths(['%1/leia-me.txt', '%1/Jogo-de-Exemplo.pkg'], 1, '/data/pkg/')", "uploadConflictDialog.opened",
		"uploadConflictDialog.close()", true},
	// The pane closed: its jobs in a narrow column.
	{"rail", "", "", "window.panelVisible = false", "window.railShown && panelDock.width >= Theme.sideNavCompact", "window.panelVisible = true", false},
	// ── the installer gone (a port nothing listens on): the queue waits for it
	{"queue-waiting", "TransferPanel", "",
		// A port typed during an install is used once that ends: the one under way is cancelled.
		"tabs.currentIndex = 0; if (!app.waitingForInstaller) { app.applySettings({ installerPort: 1 }); "
		"app.queue.rows.filter(r => r.active).forEach(r => app.cancelTask(r.taskId)) }",
		// Its help comes up once by itself: put away, the banner under it is what is measured.
		"app.waitingForInstaller && window.installerHelpSeen && (serviceHelpDialog.close(), !serviceHelpDialog.visible)", "", false},
	{"installer-help", "", "", "window.showInstallerHelp()", "serviceHelpDialog.opened", "serviceHelpDialog.close()", true},
	{"nexhen-ask", "", "", "nexHenDialog.heading = qsTranslate('Main', 'Send nexHEN to %' + '1?').arg('Quarto PS5'); nexHenDialog.body = ["
		"qsTranslate('orbislink::PayloadsController', 'nexHEN\\'s package server does not answer there. Once nexHEN runs, packages can be installed there, and those in the queue go on by themselves.'), "
		"qsTranslate('orbislink::PayloadsController', 'If nexHEN, etaHEN, OnionHEN or HyperHEN is already loaded, choose Not now: nexHEN over it may lock the console up.'), "
		"qsTranslate('orbislink::PayloadsController', 'It is the one on this PC: %' + '1').arg('/home/exemplo/Transferências/jailbreak/nexHEN-PS5_v1.50.elf'), "
		"qsTranslate('orbislink::PayloadsController', 'On firmware 14.00 to 14.42, nexHEN 1.50 and older lack the kstuff for it: kstuff-14xx.elf has to be loaded too, in Payloads.')"
		"].join('\\n\\n'); nexHenDialog.open()", "nexHenDialog.opened", "nexHenDialog.close()", true},
	{"files-waiting", "FtpBrowser", "", "tabs.currentIndex = 1; app.ftpNavigate('/data/pkg/')", "root.visible && files.count > 4", "", false},
	// ── the FTP gone too: no tabs, the queue alone; then nothing in it, the
	// installer back (with neither service and no jobs there is no pane)
	{"ftp-gone", "TransferPanel", "", "app.applySettings({ ftpPort: 1 })", "window.ftpAbsent && root.visible", "", false},
	{"ftp-help", "", "", "app.openFiles()", "serviceHelpDialog.opened", "serviceHelpDialog.close()", true},
	{"queue-empty", "TransferPanel", "",
		"app.queue.rows.forEach(r => app.cancelTask(r.taskId)); app.applySettings({ installerPort: %2 })",
		"(root.activeCount > 0 || (root.clearFinished(), true)) && cards.count === 0 && root.visible", "", false},
	// ── "win:": the console cards, the one in use and another, in each state
	// (their own properties, as Remote Play would set them)
	{"card-ready", "StreamArea", "", "",
		"[0, 1].every(function (i) { var c = cardRepeater.itemAt(i); c.status = 'ready'; c.registered = true; c.connecting = c.searching = false; c.stage = ''; "
		"c.note = i === 0 ? qsTranslate('StreamArea', 'Running: %1').arg('Jogo de Exemplo com um nome comprido') : ''; return c.mood === 'ready' })",
		"cardRepeater.model = []; cardRepeater.model = Qt.binding(function () { return root.ordered.length })", false},
	{"card-unregistered", "StreamArea", "", "",
		"(function () { var c = cardRepeater.itemAt(0); c.status = 'ready'; c.registered = c.connecting = c.searching = false; c.stage = ''; "
		"c.note = qsTranslate('StreamArea', 'On the PS5: Settings → System → Remote Play → Link Device. An 8-digit PIN appears.'); return c.mood === 'unregistered' })()",
		"cardRepeater.model = []; cardRepeater.model = Qt.binding(function () { return root.ordered.length })", false},
	{"card-standby", "StreamArea", "", "",
		"[0, 1].every(function (i) { var c = cardRepeater.itemAt(i); c.status = 'standby'; c.registered = true; c.connecting = c.searching = false; c.stage = ''; return c.mood === 'standby' })",
		"cardRepeater.model = []; cardRepeater.model = Qt.binding(function () { return root.ordered.length })", false},
	{"card-direct", "StreamArea", "", "",
		"[0, 1].every(function (i) { var c = cardRepeater.itemAt(i); c.status = 'offline'; c.direct = c.ftpAvailable = true; c.jailbreak = 'GoldHEN'; c.connecting = c.searching = false; c.stage = ''; "
		"c.note = i === 0 ? qsTranslate('StreamArea', 'This console does not answer the network search, but takes a direct connection: Remote Play connects all the same.') : ''; return c.mood === 'direct' })",
		"cardRepeater.model = []; cardRepeater.model = Qt.binding(function () { return root.ordered.length })", false},
	// Its FTP gone too: Files stays, off, with why.
	{"card-offline", "StreamArea", "", "",
		"[0, 1].every(function (i) { var c = cardRepeater.itemAt(i); c.status = 'offline'; c.direct = c.ftpAvailable = false; c.jailbreak = 'GoldHEN'; c.connecting = c.searching = false; c.stage = ''; "
		"if (i === 0) { c.note = qsTranslate('StreamArea', 'Check the IP in the settings, and that the console is on the same network.'); c.noteAction = qsTranslate('StreamArea', 'Open the settings') } return c.mood === 'offline' })",
		"cardRepeater.model = []; cardRepeater.model = Qt.binding(function () { return root.ordered.length })", false},
	{"card-off", "StreamArea", "", "",
		"[0, 1].every(function (i) { var c = cardRepeater.itemAt(i); c.available = false; return c.mood === 'off' })",
		"cardRepeater.model = []; cardRepeater.model = Qt.binding(function () { return root.ordered.length })", false},
	{"card-connecting", "StreamArea", "", "",
		"(function () { var c = cardRepeater.itemAt(0); c.registered = c.connecting = true; return c.cancelReady })()",
		"cardRepeater.model = []; cardRepeater.model = Qt.binding(function () { return root.ordered.length })", false},
	{"card-waking", "StreamArea", "", "",
		"(function () { var c = cardRepeater.itemAt(0); c.registered = true; c.stage = 'waking'; return c.cancelReady })()",
		"cardRepeater.model = []; cardRepeater.model = Qt.binding(function () { return root.ordered.length })", false},
	{"card-locating", "StreamArea", "", "",
		"(function () { var c = cardRepeater.itemAt(0); c.registered = true; c.stage = 'locating'; return c.cancelReady })()",
		"cardRepeater.model = []; cardRepeater.model = Qt.binding(function () { return root.ordered.length })", false},
	{"card-spotlight", "StreamArea", "", "root.spotlightAddress = cardRepeater.itemAt(1).address", "cardRepeater.itemAt(1).spotlight",
		"root.spotlightAddress = ''", false},
	{"card-armed", "StreamArea", "", "cardRepeater.itemAt(0).arm(); cardRepeater.itemAt(1).arm()",
		"cardRepeater.itemAt(0).confirmRemoval && cardRepeater.itemAt(1).confirmRemoval",
		"cardRepeater.itemAt(0).disarm(); cardRepeater.itemAt(1).disarm()", false},
	{"notice-undo", "StreamArea", "",
		"toast.timeout = 0; var c = cardRepeater.itemAt(1); root.forget(c.address, c.shownName)", "toast.opacity === 1 && toast.actionText.length > 0",
		"toast.action(); toast.hide(); toast.timeout = 5000", false},
	{"card-more", "StreamArea", "cardRepeater.itemAt(0).children[0]", "card.registered = true; moreButton.clicked()", "moreMenu.opened", "moreMenu.close()", true},
	{"card-more-other", "StreamArea", "cardRepeater.itemAt(1).children[0]", "moreButton.clicked()", "moreMenu.opened", "moreMenu.close()", true},
	{"card-accounts", "StreamArea", "cardRepeater.itemAt(0).children[0]", "accountChip.clicked()", "accountMenu.opened", "accountMenu.close()", true},
	// ── what a pointer (or the keyboard) brings up: the shared tooltip, the
	// card's own, a service's, a folded page's name
	{"tip-shared", "StreamArea", "cardRepeater.itemAt(0).children[0]", "henTag.ToolTip.visible = true", "henTag.ToolTip.toolTip.opened", "henTag.ToolTip.visible = false", true},
	{"tip-card", "StreamArea", "cardRepeater.itemAt(1).children[0]", "useTip.visible = true", "useTip.opened", "useTip.visible = false", true},
	{"tip-service", "ServiceIndicator", "", "tip.visible = true", "tip.opened", "tip.visible = false", true},
	{"tip-page", "SideNav", "", "gamesItem.forceActiveFocus(Qt.TabFocusReason)", "Array.from(gamesItem.data).some(function (o) { return o.opened === true })",
		"window.contentItem.forceActiveFocus()", true},
	{"tip-page-last", "SideNav", "", "payloadsItem.forceActiveFocus(Qt.TabFocusReason)", "Array.from(payloadsItem.data).some(function (o) { return o.opened === true })",
		"window.contentItem.forceActiveFocus()", true},
	// ── the top bar's console, with consoles saved
	{"chip-menu", "ConsoleChip", "", "chip.press()", "picker.opened", "picker.close()", true},
	{"chip-add", "ConsoleChip", "", "addDialog.open()", "addDialog.opened", "addDialog.close()", true},
	// ── adding a console: searching, what answered, none, by FTP
	{"add-console", "StreamArea", "", "addConsoleDialog.open()", "addConsoleDialog.opened && addConsoleDialog.searching", "", true},
	{"add-console-none", "StreamArea", "", "", "!addConsoleDialog.searching && addConsoleDialog.found.length === 0", "", true},
	{"add-console-found", "StreamArea", "addConsoleDialog.contentItem",
		"startBox.currentIndex = 1; dialog.found = [{ name: 'Sala PS4 com um nome mesmo muito comprido', address: '192.0.2.10', state: 'standby', kind: 'ps4' }, "
		"{ name: '', address: '192.0.2.124', state: 'ftp', kind: '' }, { name: 'Quarto PS5', address: app.consoleAddress, state: 'ready', kind: 'ps5' }]",
		"dialog.found.length === 3", "dialog.found = Qt.binding(function () { return stream ? stream.scanResults : [] }); dialog.close()", true},
	// ── Remote Play before a session: registering this PC, the accounts, the
	// console's own PIN, the launch view
	{"register", "StreamArea", "", "registerDialog.open()", "registerDialog.opened", "", true},
	{"register-details", "StreamArea", "registerDialog.contentItem", "accountField.expanded = true; whereText.visible = true", "accountField.expanded && whereText.visible", "dialog.close()", true},
	{"account-picker", "StreamArea", "", "accountPicker.ask()", "accountPicker.opened", "accountPicker.close()", true},
	{"login-pin", "StreamArea", "", "loginPinDialog.incorrect = false; loginPinDialog.open()", "loginPinDialog.opened", "loginPinDialog.close()", true},
	{"login-pin-wrong", "StreamArea", "", "loginPinDialog.incorrect = true; loginPinDialog.open()", "loginPinDialog.opened", "loginPinDialog.close()", true},
	{"launch", "StreamArea", "", "root.launching = true", "launchView.visible", "", false},
	{"launch-connecting", "StreamArea", "", "", "(root.activeCard.registered = root.activeCard.connecting = true) && root.activeCard.cancelReady",
		"root.launching = false; cardRepeater.model = []; cardRepeater.model = Qt.binding(function () { return root.ordered.length })", false},
	{"keys", "StreamArea", "", "keysDialog.open()", "keysDialog.opened", "", true},
	{"keys-editing", "StreamArea", "", "keyboardMap.editing = true", "keyboardMap.editing", "keyboardMap.editing = false; keysDialog.close()", true},
	// ── the TV: the tip's details, sending a registration step by step
	{"tv-details", "SiblingTipCard", "", "tip.openDetails()", "details.opened", "details.close()", true},
	{"tv-notice", "ConsoleChip", "", "transferDialog.open()", "transferDialog.opened && (transferDialog.noticing || true)", "", true},
	{"tv-send", "ConsoleChip", "transferDialog.contentItem", "transfer.acknowledgeNotice()", "dialog.picking && dialog.registrations.length > 0", "", true},
	// The rest needs a TV that answers: the steps' own items, with what it would say.
	{"tv-code", "ConsoleChip", "transferDialog.contentItem",
		"dialog.phase = 'code'; codePrompt.text = qsTranslate('orbislink::TransferController', 'Send %' + '1 (%' + '2) to the TV at %' + '3: type the code shown on the TV').arg('Sala PS4').arg('PlayerOne').arg('192.0.2.124:7721'); outcome.text = qsTranslate('orbislink::TransferController', 'Wrong code. 1 try left.')",
		"codeField.visible", "", true},
	{"tv-confirm", "ConsoleChip", "transferDialog.contentItem", "dialog.phase = 'confirming'; confirmation.text = '482 913'; outcome.text = qsTranslate('orbislink::TransferController', 'Confirm on %' + '1 with the code %' + '2').arg('Sala PS4').arg('482 913')", "confirmation.visible",
		"dialog.phase = 'idle'; dialog.close()", true},
	// ── preparing the console: which one, its lines, the longest of each, and registering through NOVA
	{"prepare", "", "", "prepareDialog.begin()", "prepareDialog.opened && prepareDialog.lines.length === 6", "", true},
	{"prepare-choose", "", "prepareDialog.contentItem",
		"dialog.changing = true; dialog.found = [{ name: 'Sala PS4 com um nome mesmo muito comprido', address: '192.0.2.10', state: 'standby', kind: 'ps4' }, "
		"{ name: '', address: '192.0.2.124', state: 'ftp', kind: '' }]",
		"dialog.choosing && dialog.choices.length > 1 && dialog.choices[0].address === '192.0.2.10'", "dialog.changing = false; dialog.found = Qt.binding(function () { return stream ? stream.scanResults : [] })", true},
	{"prepare-lines", "", "prepareDialog.contentItem",
		"var t = function (w) { return qsTranslate('orbislink::PrepareController', w) }; "
		"var l = function (id, title, state, word, text, action, button) { return { id: id, title: title, state: state, stateText: t(word), text: text, action: action, actionText: button } }; "
		"dialog.lines = [l('console', 'Quarto PS5 com um nome mesmo muito comprido para uma linha só', 'ready', 'Ready', 'PS5  ·  192.0.2.24', 'change', t('Change…')), "
		"l('jailbreak', t('Jailbreak'), 'needs', 'Needs you', t('None answers. Start yours on the console. This line changes by itself once it runs. If it is running already, its FTP may be off.'), '', ''), "
		"l('install', t('Installing packages'), 'needs', 'Needs you', app.installerWays, 'usual-port', t('Use port %' + '1').arg(12800)), "
		"l('files', t('Files (FTP)'), 'unseen', 'Could not see', app.ftpWays, '', ''), "
		"l('nova', 'NOVA', 'optional', 'Not needed', t('A small program on the console. It adds the free space of its disks, notices on the TV and, on a PS5, registering for Remote Play with no PIN to type.'), 'connect', t('Send NOVA-HEN')), "
		"l('remoteplay', t('Remote Play'), 'optional', 'Not needed', t('Allowed from the next time NOVA starts: restart the console, run the jailbreak again and send NOVA-HEN. Or use the PIN now.'), 'by-hand', t('Use the PIN…'))]",
		"dialog.lines[0].action === 'change'", "dialog.lines = Qt.binding(function () { return prepare.lines })", true},
	{"prepare-allow", "", "prepareDialog.contentItem", "allowQuestion.open()", "allowQuestion.opened", "allowQuestion.close()", true},
	{"prepare-connect", "", "prepareDialog.contentItem", "connectDialog.start('connect', '', '192.0.2.24', true, 2121, true)", "connectDialog.opened", "connectDialog.close()", true},
	{"prepare-kind", "", "prepareDialog.contentItem", "kindQuestion.open()", "kindQuestion.opened", "kindQuestion.close()", true},
	{"prepare-warn", "", "prepareDialog.contentItem", "registerDialog.step = 'warn'; registerDialog.open()", "registerDialog.opened", "", true},
	{"prepare-who", "", "prepareDialog.contentItem",
		"registerDialog.users = [{ name: 'PlayerOne', usable: true, front: true }, { name: 'Um nome de utilizador mesmo muito comprido', usable: true, front: false }, { name: 'Guest', usable: false, none: false, front: false }]; "
		"registerDialog.step = 'confirm'; registerDialog.user = 0; registerDialog.open()",
		"registerDialog.opened && registerDialog.users.length === 3", "", true},
	{"prepare-working", "", "prepareDialog.contentItem",
		"registerDialog.step = 'registering'; registerDialog.message = qsTranslate('orbislink::PrepareController', 'Registering this PC… The console shows a notice on the TV.')",
		"registerDialog.working", "", true},
	{"prepare-failed", "", "prepareDialog.contentItem",
		"registerDialog.step = 'failed'; registerDialog.next = 'again'; registerDialog.message = qsTranslate('orbislink::PrepareController', 'The console did not do it: this firmware may not have it, or the notice on the TV could not be shown. Try again, or use the PIN from the console\\'s settings.')",
		"registerDialog.failed", "", true},
	{"prepare-done", "", "prepareDialog.contentItem",
		"registerDialog.step = 'done'; registerDialog.message = qsTranslate('orbislink::PrepareController', 'This PC is registered. Remote Play opens from now on without a PIN.')",
		"registerDialog.step === 'done'", "registerDialog.close(); dialog.close()", true},
	// ── a new version, its download and one that failed
	{"update", "", "", "app.loadDemoUpdate(); updateDialog.open()", "updateDialog.opened && app.updateState === 'available'", "", true},
	{"update-downloading", "", "", "app.loadDemoUpdate('downloading')", "app.updateState === 'downloading'", "", true},
	{"update-error", "", "", "app.loadDemoUpdate('error')", "app.updateState === 'error'", "updateDialog.close()", true},
	// ── Settings: what a click opens in its sections, over it or in them
	{"settings-consoles", "", "", "window.openSettings(0)", "settingsDialog.opened", "", true},
	{"settings-edit", "ConsoleManager", "", 
		"(function pencil(item) { return Array.from(item.children).some(function (c) { return c.iconName === 'pencil' ? (c.clicked(), true) : pencil(c) }) })(manager)",
		"settingsDialog.opened && manager.editing.length > 0 && manager.orphans.length > 0", "", true},
	{"settings-add", "ConsoleManager", "", "manager.editing = ''; addDialog.open()", "addDialog.opened", "addDialog.close()", true},
	{"settings-accounts", "", "", "window.openSettings(1)", "app.accounts.length > 1 && settingsDialog.opened", "", true},
	{"settings-account-new", "AccountManager", "", "manager.startEdit('+', '', '', '')", "manager.editing === '+'", "", true},
	{"settings-account-edit", "AccountManager", "",
		"manager.startEdit(app.accounts[0].accountId, app.accounts[0].label, app.accounts[0].accountId, '123')", "manager.editing.length > 1", "manager.editing = ''", true},
	// The phone page's rows, at the end of theirs, with folders for the phone to see.
	{"settings-phone", "", "settingsDialog.contentItem",
		"webRemote.addSharedFolder('/usr/share'); webRemote.addSharedFolder('/usr/bin'); window.openSettings(0); settingsDialog.section = 2; "
		"var page = phoneGroup; while (page.contentY === undefined) page = page.parent; page.contentY = page.contentHeight - page.height",
		"settingsDialog.opened && settingsDialog.section === 2 && webRemote.sharedFolders.length === 2", "", true},
	// The page turned on: its address with the QR code, and the pairing code.
	{"settings-phone-on", "", "settingsDialog.contentItem",
		"webRemote.setEnabled(true); window.openSettings(0); settingsDialog.section = 2",
		"var page = phoneGroup; while (page.contentY === undefined) page = page.parent; "
		"page.contentY = Math.min(phoneGroup.mapToItem(page.contentItem, 0, 0).y, page.contentHeight - page.height); "
		"settingsDialog.opened && settingsDialog.section === 2 && webRemote.running && urlCode.width > 0", "", true},
	// The same with an address that is this PC's alone, as with no network: no code, and why.
	{"settings-phone-alone", "", "settingsDialog.contentItem",
		"window.title = webRemote.url.split(/[/:]+/)[1]; app.applySettings({ httpBindAddress: '127.0.0.1' })",
		"settingsDialog.opened && settingsDialog.section === 2 && webRemote.running && !urlCode.visible",
		"app.applySettings({ httpBindAddress: window.title }); window.title = 'OrbisLink'; webRemote.setEnabled(false)", true},
	{"settings-play", "", "", "window.openSettings(3)", "settingsDialog.opened && settingsDialog.section === 3", "", true},
	// Chosen once the window is open, as with the mouse: its page is first shown then.
	{"settings-look", "", "", "window.openSettings(0)", "settingsDialog.opened && (settingsDialog.section = 4) === 4", "", true},
	{"settings-colour", "", "settingsDialog.contentItem",
		"var found = []; (function walk(item) { for (var i = 0; i < item.children.length; ++i) { var c = item.children[i]; "
		"if (c.shown !== undefined && c.radius !== undefined && c.visible) found.push(c); walk(c) } })(settingsDialog.contentItem); "
		"var swatch = found[found.length - 1]; var page = swatch; while (page.contentY === undefined) page = page.parent; "
		"page.contentY = page.contentHeight - page.height; swatch.children[1].clicked(null)",
		"colourPicker.opened", "colourPicker.close()", true},
	{"settings-testing", "", "settingsDialog.contentItem", "app.loadDemoUpdate('stable'); window.openSettings(5); updateChannelBox.currentIndex = 1",
		"stableBox.visible && stableBox.fresh && settingsDialog.section === 5", "", true},
	{"settings-stable", "", "settingsDialog.contentItem", "stableConfirm.open()", "stableConfirm.opened", "stableConfirm.close(); updateChannelBox.currentIndex = 0; settingsDialog.close()", true},
	// ── the log: with nothing in it, the console's own, and that one empty
	{"log-empty", "", "diagnosticsDialog.contentItem", "dialog.open()", "dialog.opened && (lines.clear(), shown.clear(), lines.count === 0)", "", true},
	{"log-console-empty", "", "diagnosticsDialog.contentItem", "dialog.tab = 1; klog.clear()", "klogPanel.visible && klog.lineCount === 0", "", true},
	{"log-console", "KlogPanel", "", "klog.port = %3; klog.start(); klog.search = 'exemplo'", "klog.lineCount > 3 && klog.state === 'connected'", "", true},
	{"log-console-paused", "KlogPanel", "", "klog.paused = true", "klog.waitingLines > 0",
		"klog.search = ''; klog.paused = false; klog.stop(); diagnosticsDialog.tab = 0; diagnosticsDialog.close()", true},
	// ── the store's questions: an app under another's ID, from a store or this
	// PC; a removal; the notice of an update that left files behind
	{"store-replace", "", "", "window.view = 'store'; store.replaceAsked({ titleId: 'PPSA99001', name: 'Aplicação de Exemplo com um nome comprido', installedAs: 'folder', path: '/nada.zip' })",
		"window.view === 'store'", "Theme.openDialogs[0].close()", true},
	{"store-update", "", "", "store.updateAsked({ titleId: 'PPSA99001', name: 'Aplicação de Exemplo com um nome comprido', installedAs: 'folder', path: '/nada.zip' })",
		"Theme.openDialogs.length === 1", "Theme.openDialogs[0].close()", true},
	{"store-replace-package", "", "", "store.replaceAsked({ titleId: 'PPSA99001', name: 'Aplicação de Exemplo com um nome comprido', installedAs: 'package' })",
		"Theme.openDialogs.length === 1", "Theme.openDialogs[0].close()", true},
	{"notice-left-behind", "", "",
		"toast.timeout = 0; toast.show('Aplicação de Exemplo: ' + qsTranslate('orbislink::StoreController', 'Some files of the earlier version could not be moved to the new one. They are still on the console: %' + '1')"
		".arg([1, 2, 3].map(function (n) { return '/data/homebrew/PPSA99001/dados/um-ficheiro-de-exemplo-com-um-nome-comprido-' + n + '.dat' }).join(', ')), true)",
		"toast.opacity === 1", "toast.hide(); toast.timeout = 5000; window.view = 'home'", false},
	// Over a tall window: its close button is not under the notice.
	{"notice-over-window", "", "",
		"window.openSettings(0); "
		"toast.timeout = 0; toast.show('Aplicação de Exemplo: ' + qsTranslate('orbislink::StoreController', 'Some files of the earlier version could not be moved to the new one. They are still on the console: %' + '1')"
		".arg([1, 2, 3].map(function (n) { return '/data/homebrew/PPSA99001/dados/um-ficheiro-de-exemplo-com-um-nome-comprido-' + n + '.dat' }).join(', ')), true)",
		"toast.opacity === 1 && toast.over && settingsDialog.opened && (function (close) { var at = close.mapToItem(null, 0, 0), notice = toast.mapToItem(null, 0, 0); "
		"return notice.x + toast.width <= at.x || notice.y + toast.height <= at.y })(settingsDialog.header.closeButton)",
		"toast.hide(); toast.timeout = 5000; settingsDialog.close()", true},
	// ── a session with no console (--demo-stream): the picture and its bar, its
	// menus, what is said over the picture, two sessions
	{"session", "StreamArea", "", "window.view = 'home'; stream.startStream()", "root.live1 && stream.streaming && (streamToolbar.shown = true) && streamToolbar.opacity === 1", "", false},
	{"notice-session", "StreamArea", "",
		"toast.timeout = 0; toast.show(qsTranslate('StreamArea', 'Register this PC on that console first, from its card, then connect a second session.'), true)",
		"toast.opacity === 1 && (streamToolbar.shown = true)", "toast.hide(); toast.timeout = 5000", false},
	{"session-second", "StreamArea", "", "", "secondMenu.visible || (secondButton.visible ? (secondButton.clicked(), false) : streamToolbar.level >= secondButton.foldAt)", "secondMenu.close()", true},
	{"session-lost", "StreamArea", "", "stage1.ctrl = { streaming: true, restarting: false, returning: false, sessionDetail: '', cantDisplay: true, connectStage: '', address: stream.address }",
		"stage1.ctrl.cantDisplay && (streamToolbar.shown = true)", "", false},
	{"session-again", "StreamArea", "", "stage1.ctrl = { streaming: false, restarting: true, returning: true, sessionDetail: qsTranslate('orbislink::StreamController', 'Starting again at %' + '1p, %' + '2 fps…').arg(1080).arg(60), "
		"cantDisplay: false, connectStage: '', address: stream.address }", "stage1.ctrl.restarting", "stage1.ctrl = Qt.binding(function () { return root.built ? stream : null })", false},
	{"rest-mode", "StreamArea", "", "restDialog.ask(stream)", "restDialog.opened", "restDialog.close()", true},
	// A PS5's with firmware 14.x: what users report of it too.
	{"rest-mode-ps5", "StreamArea", "", "restDialog.ask({ consolePs5: true, address: " PS5_CONSOLE " })", "restDialog.opened && restDialog.warning.length > 0", "restDialog.close()", true},
	{"settings-session", "", "", "window.openSettings(0)", "window.anyStreaming && settingsDialog.opened", "settingsDialog.close()", true},
	{"over-games", "", "", "window.showSection('games')", "sectionOverlay.visible && window.overSection === 'games' && " AT_TOP, "", false},
	{"over-store", "", "", "window.showSection('store')", "window.overSection === 'store' && " AT_TOP, "", false},
	{"over-saves", "", "", "window.showSection('saves')", "window.overSection === 'saves' && " AT_TOP, "", false},
	{"over-trophies", "", "", "window.showSection('trophies')", "window.overSection === 'trophies' && " AT_TOP, "", false},
	{"over-nova", "", "", "window.showSection('nova')", "window.overSection === 'nova' && " AT_TOP, "", false},
	{"over-payloads", "", "", "window.showSection('payloads')", "window.overSection === 'payloads' && " AT_TOP, "window.closeSection()", false},
	{"session-connecting", "StreamArea", "", "stream2.connectTo(app.consoles[1].address); stage2.ctrl = { streaming: false, restarting: false, returning: false, sessionDetail: '', cantDisplay: false, connectStage: 'waking', address: app.consoles[1].address }",
		"root.both && (app.streamLayout = 'stacked') && (streamToolbar.shown = true)", "stage2.ctrl = Qt.binding(function () { return root.has2 ? stream2 : null })", false},
	{"session-two", "StreamArea", "", "app.streamLayout = 'side'", "root.both && stream2.streaming && (streamToolbar.shown = true)"
		// The ring on the one played shows on the stage.
		" && Array.from(stage2.children).some(at => at.visible && at.border && at.border.width === Theme.focusWidth && Theme.contrast(at.border.color, Theme.stageIdle) >= 3)", "", false},
	{"session-two-stacked", "StreamArea", "", "app.streamLayout = 'stacked'", "root.both && (streamToolbar.shown = true)", "", false},
	{"session-two-corner", "StreamArea", "", "app.streamLayout = 'pip'", "root.both && (streamToolbar.shown = true)", "", false},
	{"session-layout", "StreamArea", "", "layoutButton.clicked()", "layoutMenu.opened", "layoutMenu.close(); app.streamLayout = 'side'; stream2.stopStream()", true},
	// The picture has the whole window; then the jobs over it (seven of them).
	{"full-screen", "StreamArea", "", "window.streamFullscreen = true", "!root.both && !stream2.streaming && root.streaming && (streamToolbar.shown = true)", "", false},
	{"full-screen-queue", "", "",
		"window.queueOverPicture = true; if (!transferPanel.busy) { app.addPaths(['%1/a-instalar.pkg'], 0); app.addPaths([1, 2, 3, 4, 5, 6].map(n => '%1/a-seguir-' + n + '.pkg'), 0) }",
		"jobsOverPicture.visible && transferPanel.runningCount > 0 && transferPanel.waitingCount > 4", "", false},
	{"notice-full-screen", "StreamArea", "",
		"toast.timeout = 0; toast.show(qsTranslate('StreamArea', 'Register this PC on that console first, from its card, then connect a second session.'), true)",
		"toast.opacity === 1 && (streamToolbar.shown = true)", "toast.hide(); toast.timeout = 5000; window.queueOverPicture = false; window.streamFullscreen = false", false},
	{"session-end", "StreamArea", "", "streamToolbar.shown = false; stream.stopStream()", "!root.streaming && !streamToolbar.visible", "", false},
	{"queue-rail", "", "", "window.panelVisible = false", "window.railShown", "", false},
	{"queue-clear", "", "", "app.queue.rows.forEach(r => app.cancelTask(r.taskId))", "transferPanel.activeCount === 0", "transferPanel.clearFinished()", false},
	// ── the pages, against with-mock-consoles.py --pages: first with nothing on
	// the consoles ("full" puts the rest in place), then with it
	{"full", "", "",
		"window.title = ''; " ASK_WEB("/full", "window.title = 'full'"),
		"window.title === 'full'", "window.title = 'OrbisLink'", false},
	// The library: its first view, a place being read, empty, one that is gone
	// and one that refuses, a filter that leaves nothing.
	{"library-home", "ShelfView", "", "app.selectConsole(app.consoles[0].address); window.view = 'games'; view.trail = []; shelf.home()",
		"view.visible && view.home && !view.consoleDown && shelf.count > 4", "", false},
	{"library-empty", "ShelfView", "", OPEN_PLACE("preset-desktop"), "!shelf.loading && shelf.count === 0 && !view.home", "", false},
	{"library-reading", "ShelfView", "", "shelf.addPlace('/data/lenta', 'console'); " HOLD(OPEN_PLACE("' + shelf.locations[shelf.locations.length - 1].id + '")),
		"shelf.loading && shelf.count === 0 && !view.home", RELEASE, false},
	{"library-refused", "ShelfView", "", "shelf.addPlace('/data/partida', 'console'); " OPEN_PLACE("' + shelf.locations[shelf.locations.length - 1].id + '"),
		"!shelf.loading && shelf.message.length > 0", "", false},
	{"library-gone", "ShelfView", "",
		"shelf.addPlace('%1/retirada', 'pc'); " OPEN_PLACE("' + shelf.locations[shelf.locations.length - 1].id + '")
		ASK_WEB("/gone", "shelf.renameLocation(shelf.locations[shelf.locations.length - 1].id, 'Retirada')"),
		"shelf.gone", "for (var n = 0; n < 3; ++n) shelf.removeLocation(shelf.locations[shelf.locations.length - 1].id); "
		ASK_WEB("/back", ""), false},
	{"library-no-games", "ShelfView", "", OPEN_PLACE("preset-downloads"),
		"!shelf.loading && shelf.total > 3 && (shelf.onlyGames = true) && (shelf.query = 'nada com este nome') && shelf.count === 0",
		"shelf.query = ''; shelf.onlyGames = false", false},
	{"library-place", "ShelfView", "", "app.selectConsole(app.consoles[0].address); window.view = 'games'; shelf.onlyGames = false; " OPEN_PLACE("preset-downloads"), "!shelf.loading && shelf.count > 9", "", false},
	{"library-pick-none", "ShelfView", "", "view.picking = true", "pickBar.visible && pickBar.count === 0 && " NOT_CUT("pickBar", "Shift"), "", false},
	{"library-picked", "ShelfView", "", "view.pickAll()", "pickBar.count > 2", "view.stopPicking()", false},
	{"library-filter", "ShelfView", "", "filterButton.clicked()", "filterMenu.opened", "filterMenu.close()", true},
	{"library-sort", "ShelfView", "", "sortButton.clicked()", "sortMenu.opened", "sortMenu.close()", true},
	{"library-add", "ShelfView", "", "view.addPlace(addPlaceButton)", "addMenu.opened", "addMenu.close()", true},
	// A game's details, in a dialog on a narrow page and beside the grid on a
	// wide one: a package, one that cannot be read, a PS5 app folder, a payload.
	{"details-package", "ShelfView", "", FIND_CARD("shelf.card(i).official === true") "view.activate(card, 0)",
		"view.inspecting || detailsDialog.opened", "", false},
	{"details-more", "ShelfView", "", "gameMore.clicked()", "moreMenu.opened", "moreMenu.close(); detailsDialog.close()", true},
	// What the console has may have been read before "full" put it there.
	{"library-read", "ShelfView", "", "shelf.refresh()",
		"!shelf.loading && Array.from(Array(shelf.count).keys()).some(function (i) { return shelf.card(i).state === 'complete' })", "", false},
	// A game with nothing more to send: the other consoles.
	{"details-whole", "ShelfView", "", FIND_CARD("shelf.card(i).state === 'complete'") "view.activate(card, 0)",
		"(view.inspecting || detailsDialog.opened) && gameParts.consolesButton.visible", "", false},
	{"details-consoles", "ShelfView", "", "gameParts.consolesButton.clicked()",
		"consolesDialog.opened && !consolesDialog.choices.some(function (one) { return one.reading })",
		"consolesDialog.close(); detailsDialog.close()", true},
	{"details-ps5", "ShelfView", "", FIND_CARD("shelf.card(i).titleId === 'PPSA00003'") "view.activate(card, 0)",
		"view.inspecting || detailsDialog.opened", "detailsDialog.close()", false},
	{"details-payload", "ShelfView", "", FIND_CARD("(shelf.card(i).actions || []).indexOf('runPayload') >= 0") "view.activate(card, 0)",
		"view.inspecting || detailsDialog.opened", "detailsDialog.close()", false},
	{"run-payload", "ShelfView", "", FIND_CARD("(shelf.card(i).actions || []).indexOf('runPayload') >= 0") "view.run('runPayload', shelf.card(card))",
		"runPayloadDialog.opened && runPayloadDialog.name.length > 0", "runPayloadDialog.close()", true},
	{"console-folder", "ShelfView", "", "consoleFolder.open()", "consoleFolder.opened", "consoleFolder.close()", true},
	{"places", "ShelfView", "", "view.managePlaces()", "places.opened", "places.close()", true},
	// Read at once from this disk: put back to not read yet, as it opens.
	{"organise-reading", "ShelfView", "organizeDialog.contentItem", "view.organize()",
		"dialog.opened && (!dialog.planned || dialog.steps.length > 0) && !shelf.organizing && (dialog.steps = [], dialog.planned = false, true)", "", true},
	{"organise", "ShelfView", "organizeDialog.contentItem", "dialog.plan()", "dialog.planned && dialog.steps.length > 4", "", true},
	// A package in parts that do not join: why it stays.
	{"organise-parts", "ShelfView", "organizeDialog.contentItem", "dialog.steps = [{ from: 'Jogo-de-Exemplo-com-um-nome-mesmo-muito-comprido-para-a-linha_0.pkg  ·  3 partes', to: '', "
		"duplicate: false, sameAs: '', changes: false, problem: qsTranslate('orbislink::ShelfController', 'Left as it is: %' + '1').arg('Jogo-de-Exemplo-com-um-nome-mesmo-muito-comprido-para-a-linha_2.pkg') }]",
		"dialog.steps.length === 1", "dialog.close()", true},
	{"archive-password", "ShelfView", "", "archivePassword.ask('Jogo de Exemplo com um nome mesmo muito comprido.7z', false, null)",
		"archivePassword.opened", "archivePassword.close()", true},
	// The console's: installed, their removal, a copy that does not fit this PC.
	{"installed", "ShelfView", "", OPEN_PLACE("console-installed"), "!shelf.loading && shelf.count > 6", "", false},
	{"details-installed", "ShelfView", "", FIND_CARD("shelf.card(i).titleId === 'CUSA00001'") "view.activate(card, 0)",
		"(view.inspecting || detailsDialog.opened) && " NOT_CUT("detailsBody", " · "), "detailsDialog.close()", false},
	{"installed-picked", "ShelfView", "", "view.picking = true; view.pickAll()", "pickBar.count > 5", "view.stopPicking()", false},
	{"uninstall", "ShelfView", "", FIND_CARD("shelf.card(i).titleId === 'CUSA00001'") "view.run('uninstall', shelf.card(card))", "uninstallDialog.opened && uninstallDialog.card.titleId === 'CUSA00001'", "uninstallDialog.close()", true},
	{"uninstall-update", "ShelfView", "", FIND_CARD("shelf.card(i).titleId === 'CUSA00001'") "view.run('uninstallUpdate', shelf.card(card))",
		"uninstallDialog.opened && uninstallDialog.updateOnly && uninstallDialog.card.titleId === 'CUSA00001'", "uninstallDialog.close()", true},
	{"copy", "ShelfView", "", FIND_CARD("shelf.card(i).titleId === 'CUSA00001'") "view.run('copyToPc', shelf.card(card))", "copyDialog.opened && copyDialog.first.titleId === 'CUSA00001'", "copyDialog.close()", true},
	{"copy-many", "ShelfView", "", "view.picking = true; view.pickAll(); copyDialog.ask(view.pickedKeys)", "copyDialog.opened",
		"copyDialog.close(); view.stopPicking()", true},
	// A drive with no room at all.
	{"copy-full", "ShelfView", "", FIND_CARD("shelf.card(i).titleId === 'CUSA00001'") "shelf.setCopyFolder('file:///proc'); view.run('copyToPc', shelf.card(card))",
		"copyDialog.opened && copyDialog.plan.enough === false", "copyDialog.close(); shelf.setCopyFolder('file://%1/pacotes')", true},
	{"cheats", "ShelfView", "cheatsDialog.contentItem", FIND_CARD("shelf.card(i).titleId === 'CUSA00001'") "view.run('cheats', shelf.card(card))",
		"dialog.opened && cheats.loaded && !cheats.busy", "", true},
	{"cheats-patches", "ShelfView", "cheatsDialog.contentItem", "dialog.tab = 1", "dialog.tab === 1 && cheats.patches.length > 1", "dialog.close()", true},
	{"cheats-reading", "ShelfView", "cheatsDialog.contentItem",
		HOLD("dialog.begin({ titleId: 'CUSA00099', title: 'Jogo de Exemplo com um nome mesmo muito comprido', version: '01.00' })"),
		"dialog.opened && cheats.busy && !cheats.loaded", RELEASE, true},
	{"cheats-failed", "ShelfView", "cheatsDialog.contentItem", "", "!cheats.busy && dialog.listsFailed", "", true},
	{"cheats-details", "ShelfView", "cheatsDialog.contentItem", STATE_DETAILS("dialog.contentItem", "true"), "dialog.listsFailed",
		STATE_DETAILS("dialog.contentItem", "false") "; dialog.close()", true},
	{"cheats-none", "ShelfView", "cheatsDialog.contentItem",
		"dialog.begin({ titleId: 'CUSA00099', title: 'Jogo de Exemplo com um nome mesmo muito comprido', version: '01.00' })",
		"dialog.opened && !cheats.busy && dialog.emptyKind === 'empty'", "dialog.close()", true},
	{"library-pkg", "ShelfView", "", OPEN_PLACE("preset-console-pkg"), "!view.home && !shelf.loading && shelf.count > 0", "", false},
	{"remove-file", "ShelfView", "", "removal.ask(shelf.card(0))", "removal.opened && removal.card.name.length > 0", "removal.close()", true},
	{"remove-many", "ShelfView", "", "bulkRemoval.ask(shelf.count > 0 ? [shelf.card(0).key] : [])", "bulkRemoval.opened",
		"bulkRemoval.close(); shelf.home()", true},
	// Why the transfers are locked: nothing answers and nothing is queued.
	{"notice-locked", "", "", "toast.hide(); toast.timeout = 0; window.view = 'saves'; app.selectConsole(" SILENT_CONSOLE ")",
		"!window.panelAllowed && (toast.shown ? toast.opacity === 1 : (window.togglePanel(), false))",
		"toast.hide(); toast.timeout = 5000; app.selectConsole(app.consoles[0].address)", false},
	// The PS1/PS2 converter: no folder, one with no discs, discs picked and on
	// their way, a game's window, its settings, one that cannot be converted.
	{"converter", "GamesView", "", "app.selectConsole(app.consoles[0].address); window.view = 'games'; root.tab = 1; games.setGamesFolder('')",
		"root.tab === 1 && app.canUseFtp && !games.scanning && games.gamesFolder.length === 0", "", false},
	{"converter-empty", "GamesView", "", "root.tab = 1; games.setGamesFolder('%1/vazia')",
		"root.tab === 1 && !games.scanning && games.gamesFolder.length > 0 && games.games.length === 0", "", false},
	{"converter-discs", "GamesView", "", "window.view = 'games'; root.tab = 1; games.setGamesFolder('%1/discos')", "root.tab === 1 && !games.scanning && games.games.length > 4", "", false},
	{"converter-picked", "GamesView", "", "root.tab = 1; games.games.forEach(g => root.toggle(g.path))", "root.tab === 1 && root.selected.length > 4", "", false},
	{"game-many", "GamesView", "", "gameDialog.begin(root.selectedGames())", "gameDialog.opened", "gameDialog.close(); root.selected = []", true},
	{"game", "GamesView", "", FIND_DISC("g.platform === 'ps2' && g.convertible") "gameDialog.begin([disc])", "gameDialog.opened", "", true},
	// Every row it has: a wider view known, patches, one refused, several emulators, a picture, a line it refuses.
	{"game-settings", "GamesView", "gameDialog.contentItem",
		"classic.openSettings(); classic.set('icon', '%1/Capa-de-Exemplo-com-um-nome-mesmo-muito-comprido-para-a-linha.png'); "
		"classic.values = Object.assign({}, classic.values, { known: true, widescreen: true, emulators: ['Exemplo v1', 'Exemplo v2'] }); "
		"classic.patchRefused = 'Estes dois mudam o mesmo sítio do jogo: escolhe só um deles, e experimenta um de cada vez.'; "
		"classic.set('lines', 'uma linha que não é uma opção do emulador, e que não acaba logo')",
		// The patches once what is known of the disc has come: it would take their place.
		DISC_SETTINGS ".opened && classic.problem.length > 0 && classic.patchNote !== qsTranslate('ClassicSettings', 'Looking on GitHub for patches made for this disc, by its serial and checksum…') && "
		"(classic.patches = [{ name: '60 FPS', about: 'Patch de Exemplo: 60 imagens por segundo, precisa de um processador mais rápido.' }, "
		"{ name: 'Sem barras pretas, com um nome mesmo muito comprido para a linha', about: 'por alguém' }]).length > 0", DISC_SETTINGS ".close(); dialog.close()", true},
	{"game-discs", "GamesView", "", FIND_DISC("g.discs > 1") "gameDialog.begin([disc])",
		"gameDialog.opened && gameDialog.game.discs > 1", "", true},
	// A European game, with a script of its own.
	{"game-settings-ps1", "GamesView", "gameDialog.contentItem", "classic.openSettings(); classic.values = Object.assign({}, classic.values, { video: 'PAL', "
		"script: '/nada/um-script-de-exemplo-com-um-nome-mesmo-muito-comprido-para-a-linha-onde-aparece.lua' })",
		DISC_SETTINGS ".opened && classic.values.discs > 1", DISC_SETTINGS ".close(); dialog.close()", true},
	{"game-problem", "GamesView", "", "gameDialog.begin([Object.assign({}, games.games[0], { convertible: false, serial: '', "
		"problem: qsTranslate('Messages', 'the cue sheet cannot be followed: a track has no start (INDEX 01)') })])",
		"gameDialog.opened && !gameDialog.allConvertible", "gameDialog.close()", true},
	{"discs-dropped", "", "", "games.findDiscs(['%1/discos/PS2', '%1/discos/PS1', '%1/discos/PS2/Imagem estragada.iso'], false)",
		"discDropDialog.opened && discDropDialog.usable > 3 && discDropDialog.discs.some(d => d.problem.length > 0)", "discDropDialog.close()", true},
	{"converter-failed", "GamesView", "", "root.tab = 1; games.convert(games.games.slice(0, 3).map(g => g.path), false)",
		"root.tab === 1 && Object.keys(games.progress).length > 1 && games.assetsState === 'error'", "root.tab = 0", false},
	// The captures: none read, a PS4's, a PS5's, one shown whole, their removal.
	{"captures-offline", "GamesView", "", "app.selectConsole(" SILENT_CONSOLE "); window.view = 'games'; root.tab = 2", "root.tab === 2 && !app.canUseFtp", "", false},
	{"captures-refused", "GamesView", "", "app.selectConsole(app.consoles[0].address); window.view = 'games'; root.tab = 2; " ASK_WEB("/captures-refused", ""),
		"root.tab === 2 && app.canUseFtp && !captures.busy && !captures.ps5 && (captures.readError.length > 0 || (captures.refresh(), false))", "", false},
	{"captures-details", "GamesView", "", STATE_DETAILS("root", "true"), "captures.readError.length > 0", STATE_DETAILS("root", "false"), false},
	{"captures-empty", "GamesView", "", "window.view = 'games'; root.tab = 2; " ASK_WEB("/captures-empty", ""),
		"root.tab === 2 && app.canUseFtp && !captures.busy && !captures.ps5 && ((captures.scanned && captures.readError.length === 0) || (captures.refresh(), false)) "
		"&& captures.captures.length === 0", "root.tab = 0", false},
	{"captures", "GamesView", "", "app.selectConsole(app.consoles[0].address); window.view = 'games'; root.tab = 2",
		"app.canUseFtp && !captures.busy && !captures.ps5 && (captures.captures.length > 10 || (captures.refresh(), false)) && Object.keys(captures.thumbs).length > 10", "", false},
	{"captures-picked", "CapturesView", "", "captures.captures.forEach(c => root.toggle(c.path))", "pickBar.visible", "", false},
	{"captures-delete", "CapturesView", "", "confirmDelete.open()", "confirmDelete.opened", "confirmDelete.close(); root.picked = ({})", true},
	{"capture", "CapturesView", "", "root.show(captures.captures.findIndex(c => c.kind === 'photo') + 1)", "viewer.opened && viewer.full.length > 0", "viewer.close()", true},
	{"capture-clip", "CapturesView", "", "root.show(captures.captures.findIndex(c => c.kind === 'video')); viewer.failed = true", "viewer.opened", "viewer.close()", true},
	{"captures-ps5", "GamesView", "", "app.selectConsole(" PS5_CONSOLE "); root.tab = 2",
		"app.canUseFtp && captures.ps5 && !captures.busy && (captures.scanned || (captures.refresh(), false)) && captures.captures.length > 3", "app.selectConsole(app.consoles[0].address); root.tab = 0", false},
	// The Store: a console whose FTP does not answer, the apps, their menus and questions, this PC's.
	{"store-offline", "StoreView", "", "app.selectConsole(" SILENT_CONSOLE "); window.view = 'store'",
		"store.apps.length > 1 && !store.loading && store.targetType === 'ps5' && !store.canInstall", "", false},
	{"store", "StoreView", "", "app.selectConsole(" PS5_CONSOLE "); window.view = 'store'",
		"store.apps.length > 1 && !store.loading && store.canInstall", "", false},
	{"store-counted", "StoreView", "", "", "store.countsTotal === 0 && root.shown[0].downloads > 0", "", false},
	{"store-details", "StoreView", "", "root.pick(root.shown[0].titleId)",
		"(root.inspecting || detailsDialog.opened) && store.detail.titleId === root.picked", "detailsDialog.close()", false},
	{"store-checked", "StoreView", "", "if (!root.inspecting) detailsDialog.open(); store.checkHomeScreen(root.picked)",
		"(root.inspecting || detailsDialog.opened) && appInfo.check.verdict !== undefined && !appInfo.checking", "detailsDialog.close()", false},
	{"store-row", "StoreView", "", "rowMenu.ask(Object.assign({}, root.shown[0], { installed: true, installedAs: 'folder', installable: true, update: false }), targetChip)",
		"rowMenu.opened", "rowMenu.close()", true},
	{"store-target", "StoreView", "", "targetChip.clicked()", "targetMenu.opened", "targetMenu.close()", true},
	{"store-source", "StoreView", "",
		"sourceDialog.ask({ name: 'Aplicação de Exemplo com um nome mesmo muito comprido', titleId: 'PPSA00001' }, "
		"['Loja de Exemplo', 'Outra loja de exemplo com um nome comprido', 'Terceira loja'].map((name, i) => "
		"({ storeName: name, store: name, format: i ? 'pkg' : 'folder', version: '1.0.' + i, size: '12,3 MB' })))",
		"sourceDialog.opened", "sourceDialog.close()", true},
	{"store-stores", "StoreView", "", "storesDialog.open(); newStoreField.text = 'loja de exemplo'; addStoreButton.clicked()",
		"storesDialog.opened && storesDialog.message.length > 0", "storesDialog.close()", true},
	{"store-catalog", "StoreView", "", "catalogDialog.ask(); catalogDialog.invalid = true", "catalogDialog.opened", "catalogDialog.close()", true},
	{"store-nothing", "StoreView", "", "root.search = 'nada com este nome'", "root.shown.length === 0", "root.search = ''", false},
	{"store-local", "StoreView", "", "store.setLocalFolder('file://%1/../home/Downloads'); root.filter = 'local'",
		"root.filter === 'local' && !store.localScanning && store.localApps.length > 1", "", false},
	// An app put on the PS5, and ShadowMountPlus not taking the scan: said in the Store and in the transfers.
	{"store-scan-silent", "StoreView", "", ASK_WEB("/scan-refused", "root.filter = 'all'; store.installLocal(store.localApps.find(a => a.titleId === 'PPSA00001').path, true)"),
		"app.shadowMountSilent && store.working.length === 0 && (root.inspecting || detailsDialog.opened || (detailsDialog.open(), false))",
		"detailsDialog.close()", false},
	{"queue-scan-silent", "", "", "window.panelVisible = true", "window.panelShown", "window.panelVisible = false; " ASK_WEB("/job-none", ""), false},
	// What the TV and another PC say they are doing on the PS5, and a file of a newer app's.
	{"queue-others", "", "", ASK_WEB("/others", "window.panelVisible = true; app.checkServicesNow()"),
		"window.panelShown && app.otherDevices.length > 3 && app.otherDevicesUnsure && transferPanel.visible", "", false},
	{"queue-others-end", "", "transferPanel.children[0]", "window.panelVisible = true; list.contentY = Math.max(0, list.contentHeight - list.height)",
		"window.panelShown && list.atYEnd", "window.panelVisible = false; " ASK_WEB("/others-none", ""), false},
	// A PS5 with nexHEN (tests/with-mock-consoles.py): its own queue over the app's.
	// A converted game's cards, as journey() tells them: being made, on its way to another console, and failed there.
	{"queue-conversions", "TransferPanel", "", "tabs.currentIndex = 0; window.panelVisible = true; var shown = Object.assign({}, root.cardData); "
		"[['converting', ''], ['done', 'sending'], ['done', 'error']].forEach(function (one, at) { var c = { id: at, title: 'Jogo de Exemplo com um nome mesmo muito comprido', "
		"platform: 'ps2', state: one[0], stage: 'pack', percent: 42, send: true, install: true, transfer: { stage: one[1], mode: 'install', percent: 42, taskId: 'x' + at, "
		"message: at > 1 ? 'Não há espaço na consola.' : '', console: at > 0 ? 'Quarto PS5' : '' } }; "
		"shown['x' + at] = { kind: 'conversion', c: c, j: root.journey(c), "
		"thumb: { picture: '', icon: 'disc', stage: one[1] || one[0], percent: 42 } }; "
		"cards.insert(at, { key: 'x' + at, kind: 'conversion', section: at < 2 ? 'running' : 'finished', head: at !== 1 }) }); root.cardData = shown; list.contentY = 0",
		"root.cardData.x2 !== undefined && (function seen(at) { return at.visible ? (at.text === '42%' ? 1 : 0) + Array.from(at.children).map(seen)"
		".reduce((a, b) => a + b, 0) : 0 })(column) > 0", "root.rebuild()", false},
	{"queue-nexhen", "", "", "var host = " PS5_CONSOLE ".replace(/\\.124$/, '.125'); app.addConsole('PS5 com nexHEN', host, 'ps5'); app.selectConsole(host); "
		"window.panelVisible = true", "window.panelShown && app.nexHenQueue.length > 5",
		"window.panelVisible = false; app.selectConsole(" PS5_CONSOLE "); app.removeConsole(" PS5_CONSOLE ".replace(/\\.124$/, '.125'))", false},
	{"store-local-empty", "StoreView", "", "root.filter = 'local'; store.setLocalFolder('file://%1/vazia')", "!store.localScanning && store.localApps.length === 0",
		"root.filter = 'all'", false},
	{"store-error", "StoreView", "", "store.stores.forEach(s => store.setStoreEnabled(s.url, s.kind === 'catalog')); store.refresh()",
		"!store.loading && store.apps.length === 0 && store.error.length > 0", "", false},
	{"store-error-details", "StoreView", "", STATE_DETAILS("root", "true"), "store.error.length > 0", STATE_DETAILS("root", "false"), false},
	{"store-all-off", "StoreView", "", "store.stores.forEach(s => store.setStoreEnabled(s.url, false)); store.refresh()",
		"!store.loading && root.storesOn.length === 0", "store.stores.forEach(s => store.setStoreEnabled(s.url, s.address.indexOf('127.') >= 0)); store.refresh()", false},
	// Payloads: a console that does not answer, a PS4's, a PS5's, the library, every menu and window.
	{"payloads-offline", "PayloadsView", "", "app.selectConsole(" SILENT_CONSOLE "); payloads.setTarget(" SILENT_CONSOLE "); window.view = 'payloads'",
		"payloads.target === " SILENT_CONSOLE " && !payloads.online && !payloads.busy", "", false},
	{"payloads", "PayloadsView", "", "payloads.setTarget(app.consoles[0].address)", "payloads.online && !payloads.busy && payloads.folders.some(f => f.files.length > 9)", "", false},
	{"payloads-ps5", "PayloadsView", "", "root.tab = 0; payloads.setTarget(" PS5_CONSOLE ")",
		"root.ps5 && payloads.online && !payloads.busy && payloads.folders.some(f => f.files.length > 1)", "", false},
	{"payload-file", "PayloadsView", "",
		"fileMenu.ask({ name: 'exemplo.elf', path: '/data/etaHEN/payloads/exemplo.elf', sendable: true, port: 9021, source: 'https://example.com/exemplo' }, consoleChip, false)",
		"fileMenu.opened", "fileMenu.close()", true},
	{"payload-consoles", "PayloadsView", "", "consoleChip.clicked()", "consoleMenu.opened", "consoleMenu.close()", true},
	{"payload-rename", "PayloadsView", "", "renameDialog.ask({ name: 'exemplo-menu-com-um-nome-mesmo-muito-comprido-para-a-linha.elf', path: '/data/exemplo.elf' })",
		"renameDialog.opened", "renameDialog.close()", true},
	{"payload-delete", "PayloadsView", "", "deleteDialog.ask({ name: 'exemplo-menu-com-um-nome-mesmo-muito-comprido-para-a-linha.elf', path: '/data/exemplo.elf', critical: true })",
		"deleteDialog.opened", "deleteDialog.close()", true},
	{"payload-editor", "PayloadsView", "", "editor.show('/data/etaHEN/config.ini', 'uma_linha_de_exemplo_com_um_nome_comprido=0\\n'.repeat(40)); editorArea.text += '1'",
		"editor.opened", "editor.close()", true},
	{"payload-order", "PayloadsView", "",
		"orderDialog.listTitle = 'autoload.txt'; orderDialog.files = [{ name: 'outro-exemplo.elf', sendable: true }, { name: 'ainda-outro.elf', sendable: true }]; "
		"orderDialog.show('/data/ps5_autoloader/autoload.txt', 'exemplo.elf\\n!3000\\nexemplo-menu-com-um-nome-mesmo-muito-comprido-para-a-linha.elf\\nem-falta.elf\\nmais-um.elf\\n')",
		"orderDialog.opened && orderSteps.count > 3", "", true},
	{"payload-add-step", "PayloadsView", "", "addStepButton.clicked()", "addStepMenu.opened", "addStepMenu.close(); orderDialog.close()", true},
	{"payload-pc", "PayloadsView", "", "pcPayloadDialog.file = ''; pcPayloadDialog.open()", "pcPayloadDialog.opened", "", true},
	{"payload-pc-file", "PayloadsView", "", "pcPayloadDialog.file = 'file:///home/exemplo/Transferências/exemplo-menu-com-um-nome-mesmo-muito-comprido-para-a-linha.elf'",
		"pcPayloadDialog.opened", "pcPayloadDialog.close()", true},
	{"payload-firmware", "PayloadsView", "", "firmwareDialog.heading = 'Exemplo exemplo-menu-com-um-nome-mesmo-muito-comprido-para-a-linha.elf?'; "
		"firmwareDialog.body = 'Um texto de exemplo tão comprido como o da pergunta: conhece o firmware até 14.22 e esta consola tem o 14.42.'; firmwareDialog.open()",
		"firmwareDialog.opened", "firmwareDialog.close()", true},
	// The longest question: an account activator, set to start by itself.
	{"payload-autostart", "PayloadsView", "", "payloads.setTarget(" PS5_CONSOLE "); root.asksAutoStart('AIO-Activator.elf', '/data/etaHEN/payloads/AIO-Activator.elf')",
		"autoStartDialog.opened", "autoStartDialog.close()", true},
	{"payload-consent", "PayloadsView", "",
		"fetchConsent.ask({ name: 'kstuff-lite', version: '1.0', tag: 'v1.0', origin: 'github.com/exemplo/kstuff-lite', licence: '' }, '')",
		"fetchConsent.opened", "fetchConsent.close()", true},
	{"payload-library-reading", "PayloadsView", "", "window.view = 'payloads'; payloads.setTarget(" PS5_CONSOLE "); " HOLD("root.tab = 1; payloads.refreshCatalog()"), "root.library && payloads.catalogLoading && payloads.catalog.length === 0", RELEASE, false},
	{"payload-library-failed", "PayloadsView", "", "", "root.library && !payloads.catalogLoading && payloads.catalogError.length > 0", "", false},
	{"payload-library-details", "PayloadsView", "", STATE_DETAILS("root", "true"), "root.library && payloads.catalogError.length > 0",
		STATE_DETAILS("root", "false") "; root.tab = 0", false},
	{"payload-library", "PayloadsView", "", "window.view = 'payloads'; payloads.setTarget(" PS5_CONSOLE "); root.tab = 1; payloads.refreshCatalog()",
		"root.library && !payloads.catalogLoading && payloads.catalog.length > 9", "", false},
	{"payload-library-none", "PayloadsView", "", "root.search = 'nada com este nome'", "root.shownPayloads().length === 0", "root.search = ''", false},
	{"payload-install", "PayloadsView", "", "installMenu.ask(payloads.catalog[0], consoleChip)", "installMenu.opened", "installMenu.close(); root.tab = 0", true},
	// The saves: no console, a PS4's (then kept here), each menu and question, the decrypted ones.
	{"saves-offline", "SavesView", "", "app.selectConsole(" SILENT_CONSOLE "); saves.setSource(" SILENT_CONSOLE "); window.view = 'saves'; root.area = 'vault'",
		"!saves.online && !saves.busy", "", false},
	{"saves-reading", "SavesView", "", "window.view = 'saves'; root.area = 'vault'; " HOLD("window.title = 'held'"),
		// Asked once what was being read before is over.
		"window.title === 'held' && !saves.busy && (saves.setSource(app.consoles[0].address), saves.refresh(), window.title = 'reading'), "
		"window.title === 'reading' && saves.busy && root.shown.length === 0", "window.title = 'OrbisLink'; " RELEASE, false},
	{"saves", "SavesView", "", "", "saves.online && !saves.busy && root.shown.length > 3", "", false},
	{"saves-picked", "SavesView", "", "root.pickAll(root.shown)", "selectionBar.visible", "", false},
	{"save-target", "SavesView", "", "targetMenu.openFrom(sendButton)", "targetMenu.opened", "targetMenu.close()", true},
	{"save-source", "SavesView", "", "sourceChip.clicked()", "sourceMenu.opened", "sourceMenu.close()", true},
	{"save-accounts", "SavesView", "", "accountMenu.openFrom(accountButton)", "accountMenu.opened", "accountMenu.close()", true},
	{"save-platform", "SavesView", "", "platformButton.clicked()", "platformMenu.opened", "platformMenu.close()", true},
	{"save-sort", "SavesView", "", "sortButton.clicked()", "sortMenu.opened", "sortMenu.close()", true},
	{"save-pick", "SavesView", "", "pickMenu.openFrom(pickButton)", "pickMenu.opened", "pickMenu.close()", true},
	{"save-details", "SavesView", "", "detailsDialog.ask(root.shown[0])", "detailsDialog.opened && detailsDialog.ready", "detailsDialog.close()", true},
	{"save-details-gone", "SavesView", "", "detailsDialog.ask({ key: 'nada', saveTitle: 'Save 1' })",
		"detailsDialog.opened && detailsDialog.ready && detailsDialog.d.error.length > 0", "detailsDialog.close()", true},
	{"save-link", "SavesView", "", "linkDialog.ask(saves.users[0])", "linkDialog.opened", "linkDialog.close()", true},
	{"save-send", "SavesView", "", "confirmSend.ask(root.selectedKeys(), " PS5_CONSOLE ")", "confirmSend.opened && confirmSend.ready", "confirmSend.close()", true},
	{"save-send-copies", "SavesView", "", "confirmSend.ask([root.shown[0].key], app.consoles[0].address); confirmSend.copies = ["
		"{ name: '20260101-100000', text: confirmSend.copyText({ date: '01/01/2026 10:00:15', size: '104.9 MB', fromConsole: true }) }, "
		"{ name: '', text: confirmSend.copyText({ date: '03/10/2026 18:42:26', size: '104.9 MB', latest: true, onConsole: true, fromConsole: true }) }];"
		" copyBox.currentIndex = 1",
		// The widest row, whole: what the console has is said last.
		"confirmSend.opened && copyBox.visible && !copyBox.contentItem.truncated", "confirmSend.close()", true},
	{"save-send-offline", "SavesView", "", "confirmSend.ask(root.selectedKeys(), " SILENT_CONSOLE ")", "confirmSend.opened && confirmSend.ready && !confirmSend.reachable",
		"confirmSend.close()", true},
	{"save-resign", "SavesView", "", "resignDialog.ask(root.selectedKeys(), 2); resignDialog.account = 'typed'", "resignDialog.opened", "resignDialog.close()", true},
	{"save-resigned", "SavesView", "", "resignProgress.open()", "resignProgress.opened", "resignProgress.close()", true},
	{"saves-kept", "SavesView", "", "saves.backup(root.selectedKeys())", "!saves.busy && root.countWhere(s => s.inVault) > 0", "", false},
	{"save-delete", "SavesView", "", "saves.setSource(" SILENT_CONSOLE ")",
		"!saves.busy && root.shown.length > 0 && (confirmDelete.opened || (root.pickAll(root.shown), confirmDelete.open(), false)) && confirmDelete.lastCopies > 0",
		// Deleted for real: the next size starts with none kept, as this one did.
		"saves.removeFromVault(root.selectedKeys()); confirmDelete.close(); root.selected = ({})", true},
	{"decrypted-none", "SavesView", "", "window.view = 'saves'; root.area = 'decrypted'; saves.refreshDecrypted()", "!saves.decryptedBusy && saves.decryptedSaves.length === 0", "root.area = 'vault'", false},
	{"decrypted", "SavesView", "", "window.view = 'saves'; root.area = 'decrypted'; saves.refreshDecrypted()", "!saves.decryptedBusy && saves.decryptedSaves.length > 2", "", false},
	{"decrypted-name", "DecryptedSavesPanel", "", "nameDialog.ask('rename', panel.items[1])", "nameDialog.opened", "nameDialog.close()", true},
	{"decrypted-delete", "DecryptedSavesPanel", "", "deleteDialog.ask(panel.items[1])", "deleteDialog.opened", "deleteDialog.close()", true},
	{"decrypted-resign", "DecryptedSavesPanel", "",
		"resignDialog.ask(Object.assign({}, panel.items[1], { hasParams: true })); resignDialog.account = 'typed'; patchUser.checked = true; advanced.checked = true",
		"resignDialog.opened", "resignDialog.close()", true},
	{"decrypted-resigned", "DecryptedSavesPanel", "",
		"resultDialog.outcome = { ok: true, message: qsTranslate('SavesController', 'Only the metadata was re-signed.'), name: panel.items[1].name + ' - PlayerOne', "
		"source: panel.items[1].name, accountBefore: '0123456789abcdef', accountAfter: '00000000000000ff', changed: ['ACCOUNT_ID', 'PARAMS'] }; resultDialog.open()",
		"resultDialog.opened", "resultDialog.close()", true},
	{"decrypted-failed", "DecryptedSavesPanel", "",
		"resultDialog.outcome = { ok: false, error: 'param.sfo: No space left on device', source: panel.items[1].name }; resultDialog.open()", "resultDialog.opened", "resultDialog.close()", true},
	{"decrypted-prepare", "DecryptedSavesPanel", "prepareDialog.resources[prepareDialog.resources.length - 1]", "prep.ask(prep.item || saves.decryptedSaves[0]); setup.account = 'typed'; sendAfter.checked = true",
		"setup.opened", "setup.close()", true},
	{"decrypted-preparing", "DecryptedSavesPanel", "prepareDialog.resources[prepareDialog.resources.length - 1]", "progress.outcome = null; progress.sending = true; progress.saveTitle = 'Aventura de Exemplo'; progress.open()",
		"progress.opened", "progress.close()", true},
	{"decrypted-prepared", "DecryptedSavesPanel", "prepareDialog.resources[prepareDialog.resources.length - 1]",
		"progress.outcome = { ok: true, who: 'PlayerOne', encryptedBy: 'Quarto PS5', sent: false, sendMessage: 'Quarto PS5: No route to host' }; progress.open()",
		"progress.opened && progress.done", "progress.close()", true},
	// With no PS5 saved to re-sign or encrypt with (gui_layout_first_*).
	{"save-resign-no-ps5", "SavesView", "", "window.view = 'saves'; resignDialog.ask([], 2)",
		"resignDialog.opened && resignDialog.consoles.length === 0", "resignDialog.close(); root.area = 'decrypted'", true},
	{"decrypted-prepare-no-ps5", "DecryptedSavesPanel", "prepareDialog.resources[prepareDialog.resources.length - 1]",
		"prep.ask({ title: 'Aventura de Exemplo com um nome mesmo muito comprido', name: 'SAVE0001', path: '/nada', titleId: 'CUSA00002' })",
		"setup.opened && setup.consoles.length === 0", "setup.close()", true},
	// The trophies: a PS5's, none read yet, the games, one game, its windows.
	{"trophies-offline", "TrophiesView", "", "app.selectConsole(" SILENT_CONSOLE "); window.view = 'trophies'", "root.visible && !trophies.busy", "", false},
	{"trophies-ps5", "TrophiesView", "", "window.view = 'trophies'; app.selectConsole(" PS5_CONSOLE ")", "trophies.ps5 && !trophies.busy", "", false},
	{"trophies-none", "TrophiesView", "", "app.selectConsole(app.consoles[0].address)", "trophies.scanned && !trophies.busy && !trophies.ps5 && trophies.titles.length === 0", "", false},
	{"trophies", "TrophiesView", "", "app.selectConsole(app.consoles[0].address); window.view = 'trophies'; trophies.refresh()", "!trophies.busy && root.games.length > 3", "", false},
	{"trophies-users", "TrophiesView", "", "userChip.clicked()", "userMenu.opened", "userMenu.close()", true},
	{"trophies-options", "TrophiesView", "", "optionsButton.clicked()", "optionsMenu.opened", "optionsMenu.close()", true},
	{"trophies-game", "TrophiesView", "", "root.openGame(0)", "root.level === 'game' && root.shown.length > 9", "", false},
	{"trophies-game-options", "TrophiesView", "", "optionsButton.clicked()", "optionsMenu.opened", "optionsMenu.close()", true},
	{"trophy", "TrophiesView", "", "bigDialog.open()", "bigDialog.opened", "bigDialog.close()", true},
	{"trophies-compare", "TrophiesView", "", "compareDialog.open()", "compareDialog.opened && compareDialog.rows.length > 1", "compareDialog.close(); root.goBack()", true},
	// ShadowMountPlus: not answering, its games, a move, an upload, what is left of others.
	{"smp-not-ps5", "ShadowMountView", "", "app.selectConsole(app.consoles[0].address); window.view = 'shadowmount'; shadowMount.refresh()", "shadowMount.state === 'not-ps5'", "", false},
	{"smp-silent", "ShadowMountView", "", "app.selectConsole(" SILENT_CONSOLE "); shadowMount.refresh()", "!root.found && !shadowMount.busy && shadowMount.state !== 'not-ps5'", "", false},
	{"smp", "ShadowMountView", "", "app.selectConsole(" PS5_CONSOLE "); window.view = 'shadowmount'; root.tab = 0; shadowMount.refresh()",
		"root.found && !shadowMount.busy && shadowMount.games.length > 4", "", false},
	{"smp-move", "ShadowMountView", "", "var buttons = []; (function find(from) { if (from.objectName === 'smpMoveButton' && from.enabled) buttons.push(from); "
		"for (var i = 0; i < from.children.length; ++i) find(from.children[i]) })(root); buttons[0].clicked()", "moveMenu.opened", "moveMenu.close()", true},
	{"smp-move-confirm", "ShadowMountView", "",
		"moveConfirm.heading = qsTranslate('ShadowMountView', 'Move %' + '1?').arg(shadowMount.games[1].name); moveConfirm.body = shadowMount.games[1].path + '\\n\\n' + shadowMount.games[1].path; "
		"moveConfirm.warning = root.corruptionWarning; moveConfirm.checkText = qsTranslate('ShadowMountView', 'I have a backup and want the internal drive anyway'); moveConfirm.open()",
		"moveConfirm.opened", "moveConfirm.close()", true},
	{"smp-uninstall", "ShadowMountView", "", "uninstallConfirm.heading = qsTranslate('ShadowMountView', 'Uninstall %' + '1?').arg(shadowMount.games[1].name); "
		"uninstallConfirm.body = shadowMount.games[1].path; uninstallConfirm.open()", "uninstallConfirm.opened", "uninstallConfirm.close()", true},
	{"smp-mount", "ShadowMountView", "", "mountConfirm.heading = qsTranslate('ShadowMountView', 'Mount') + ' ' + shadowMount.games[1].name + '?'; mountConfirm.open()",
		"mountConfirm.opened", "mountConfirm.close()", true},
	{"smp-moving", "ShadowMountView", "", ASK_WEB("/job-ours", "shadowMount.move(shadowMount.games[0].titleId, '/data/homebrew', true)"), "root.hasJob && root.job.ours === true", "", false},
	{"smp-moved", "ShadowMountView", "", ASK_WEB("/job-failed", ""), "shadowMount.outcome.length > 0", "shadowMount.dismissOutcome()", false},
	{"smp-elsewhere", "ShadowMountView", "", ASK_WEB("/job-elsewhere", "shadowMount.refresh()"), "root.hasJob && !root.job.ours",
		ASK_WEB("/job-none", "shadowMount.refresh()"), false},
	{"smp-upload", "ShadowMountView", "", "root.tab = 1", "root.tab === 1", "", false},
	{"smp-upload-picked", "ShadowMountView", "", "root.picked = ['file://%1/../home/Downloads/PPSA00003', 'file://%1/jogo-de-exemplo-com-um-nome-mesmo-muito-comprido.exfat']; root.destination = '/data/homebrew'",
		"root.picked.length === 2", "", false},
	{"smp-upload-problem", "ShadowMountView", "", "root.destination = '/nada'", "root.check.problem.length > 0", "root.destination = '/data/homebrew'", false},
	{"smp-internal", "ShadowMountView", "", "internalConfirm.body = qsTranslate('ShadowMountView', '%n item(s) go to %' + '1 on the console\\'s internal drive.', '', 2).arg(root.destination); internalConfirm.open()",
		"internalConfirm.opened", "internalConfirm.close(); root.picked = []", true},
	{"smp-settings", "ShadowMountView", "", "root.tab = 2", "root.tab === 2", "root.tab = 0", false},
	// Settings › Storage: while it looks, what was left, the question, a console that does not answer, and nothing left.
	{"settings-storage-reading", "", "", HOLD("window.openSettings(6)"), "settingsDialog.opened && settingsDialog.section === 6 && leftovers.busy && leftovers.items.length === 0", RELEASE, true},
	{"settings-storage", "", "", "", "settingsDialog.opened && leftovers.scanned && !leftovers.busy && leftovers.items.length > 1", "", true},
	{"settings-storage-delete", "", "settingsDialog.contentItem", "leftoverConfirm.payload = leftovers.items[0].path; leftoverConfirm.body = leftovers.items[0].question; leftoverConfirm.open()",
		"leftoverConfirm.opened", "leftoverConfirm.close()", true},
	{"settings-storage-silent", "", "", "app.selectConsole(" SILENT_CONSOLE ")", "settingsDialog.opened && leftovers.messageIsError && leftovers.message.length > 0 && !leftovers.busy", "", true},
	{"settings-storage-empty", "", "", "app.selectConsole(app.consoles[0].address)",
		"settingsDialog.opened && !leftovers.busy && (leftovers.scanned ? leftovers.items.length === 0 : app.canUseFtp && (leftovers.refresh(), false))",
		"settingsDialog.close(); app.selectConsole(" PS5_CONSOLE ")", true},
	// Files held over the window.
	// The two zones start at the same height, the second time one of them off with the longest reason.
	{"drop", "DropOverlay", "", "root.show(root.width / 2, root.height / 2)", "root.active && ftpZone.contentTop === installZone.contentTop", "root.hide()", false},
	// A PS5 that does not answer: both zones closed, each with its reason.
	{"drop-silent", "DropOverlay", "", "app.selectConsole(" SILENT_CONSOLE "); root.show(root.width / 2, root.height / 2)",
		"root.active && !ftpZone.enabledZone && !installZone.enabledZone && installZone.disabledReason.length > 0 && !/\\n/.test(installZone.disabledReason) "
		"&& ftpZone.contentTop === installZone.contentTop", "root.hide(); app.selectConsole(" PS5_CONSOLE ")", false},
	{"drop-off", "DropOverlay", "", "root.show(root.width / 2, root.height / 2); ftpZone.enabledZone = false; "
		"ftpZone.disabledReason = qsTranslate('orbislink::AppController', 'FTP is not running on the console: nothing answered on %' + '1.').arg('1337, 2121, 21') + ' ' + "
		"qsTranslate('orbislink::AppController', '• On a PS5, load the ftpsrv payload with your payload loader, or from this PC in Payloads → Send from this PC…')",
		"root.active && !ftpZone.enabledZone && ftpZone.contentTop === installZone.contentTop",
		"root.hide(); ftpZone.enabledZone = Qt.binding(function () { return app.canUseFtp }); ftpZone.disabledReason = Qt.binding(function () { return app.ftpHint })", false},
};

// The first item of a QML type under `from`, itself included.
QQuickItem *firstOf(QQuickItem *from, const QString &type)
{
	if(!from || !typeAmong(from, {type}).isEmpty())
		return from;
	for(QQuickItem *child : from->childItems())
		if(QQuickItem *found = firstOf(child, type))
			return found;
	return nullptr;
}

// `script` with the ids of `context`'s file; its value, or `error` set.
QVariant evaluate(QQmlContext *context, const QString &script, QString *error)
{
	if(!context)
	{
		*error = QStringLiteral("not in the window");
		return {};
	}
	QQmlExpression expression(context, nullptr, script);
	const QVariant value = expression.evaluate();
	if(expression.hasError())
		*error = expression.error().toString();
	return value;
}

// A surface's script with the folder and the addresses of this run in it.
QString filledIn(const char *script)
{
	return QStringLiteral("(function () { ")
		+ QString::fromUtf8(script)
			  .replace(QLatin1String("%1"), qEnvironmentVariable("ORBISLINK_LAYOUT_FILES"))
			  .replace(QLatin1String("%2"), qEnvironmentVariable("ORBISLINK_LAYOUT_INSTALLER"))
			  .replace(QLatin1String("%3"), qEnvironmentVariable("ORBISLINK_LAYOUT_KLOG"))
			  .replace(QLatin1String("%4"), qEnvironmentVariable("ORBISLINK_LAYOUT_WEB"))
		+ QStringLiteral(" })()");
}

// Opens a surface and waits (15 s) until it shows, on a page that is in
// sight; what went wrong, or an empty string.
QString openPane(QQuickWindow *window, const PaneSurface &surface, QQmlContext *&context, QPointer<QQuickItem> &root)
{
	QString error;
	const QString where = QString::fromLatin1(surface.where);
	if(where.isEmpty())
		context = qmlContext(window->findChild<QObject *>(QStringLiteral("toast")));
	else
	{
		// The ids of a file are in reach of the items declared in it, not of its own root.
		root = firstOf(window->findChild<QQuickItem *>(QStringLiteral("transfersPane")), where);
		if(!root)
			root = firstOf(window->contentItem(), where);
		context = root && !root->childItems().isEmpty() ? qmlContext(root->childItems().constFirst()) : nullptr;
	}
	if(*surface.inside)
		context = qmlContext(evaluate(context, QString::fromLatin1(surface.inside), &error).value<QObject *>());
	if(error.isEmpty())
		evaluate(context, filledIn(surface.open), &error);
	bool there = false;
	for(int waited = 0; error.isEmpty() && !there && waited < 15000; waited += 50)
	{
		there = evaluate(context, QString::fromUtf8(surface.until), &error).toBool();
		if(!there)
			settle(50);
	}
	if(error.isEmpty() && !there)
		error = QStringLiteral("not shown after 15 s");
	else if(error.isEmpty() && root && !root->isVisible())
		error = where + QStringLiteral(" is not in sight");
	return error;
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
	int faults = 0;
	bool pane = false;
	QString open; // the page open now, for "toast"
	int notices = 0; // each in the next of the four tones
	QSet<QString> openFaults; // and what was found on it, said once
	QObject *toast = window->findChild<QObject *>(QStringLiteral("toast"));
	auto sizeText = [window]() {
		QString text = QStringLiteral("%1x%2").arg(window->width()).arg(window->height());
		if(window->effectiveDevicePixelRatio() != 1)
			text += QStringLiteral("@%1").arg(window->effectiveDevicePixelRatio());
		return text;
	};
	QString size = sizeText();
	// The faults of one page: printed and counted.
	const QString pictures = qEnvironmentVariable("ORBISLINK_LAYOUT_SHOTS");
	auto report = [&](const QString &label, const QStringList &lines) {
		if(!pictures.isEmpty())
			window->grabWindow().save(QStringLiteral("%1/%2-%3.png").arg(pictures, size, QString(label).replace(QLatin1Char(':'), QLatin1Char('-'))));
		faults += int(lines.size());
		say(lines.isEmpty() ? QStringLiteral("Layout %1 %2: clean").arg(label, size)
							: QStringLiteral("Layout %1 %2: %3 fault(s)").arg(label, size).arg(lines.size()));
		for(const QString &line : lines)
			say(QStringLiteral("  ") + line);
	};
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
		// "pane=on": the transfers pane open beside the pages after it;
		// "pane=off" closes it.
		if(page.startsWith(QLatin1String("pane=")))
		{
			pane = page == QLatin1String("pane=on");
			continue;
		}
		// The lists of the drop-downs in sight, one after the other.
		if(page == QLatin1String("combos"))
		{
			QStringList lines;
			QList<QPointer<QQuickItem>> combos;
			std::function<void(QQuickItem *)> find = [&](QQuickItem *item) {
				if(!shown(item))
					return;
				if(!typeAmong(item, {QStringLiteral("StyledCombo")}).isEmpty() && item->isEnabled())
					combos << item;
				for(QQuickItem *child : item->childItems())
					find(child);
			};
			find(window->contentItem());
			for(const QPointer<QQuickItem> &combo : std::as_const(combos))
			{
				QObject *list = combo ? combo->property("popup").value<QObject *>() : nullptr;
				if(!list)
					continue;
				for(QQuickItem *at = combo->parentItem(); at; at = at->parentItem())
					if(inherits(at, "QQuickFlickable") && real(at, "contentHeight") > at->height() + 1)
						at->setProperty("contentY", std::round(std::clamp<qreal>(
							combo->mapToItem(at->property("contentItem").value<QQuickItem *>(), QPointF()).y() - at->height() / 2, 0,
							real(at, "contentHeight") - at->height())));
				settle(50);
				QMetaObject::invokeMethod(list, "open");
				settle(250);
				if(!list->property("visible").toBool())
					lines << QStringLiteral("missing: the list of %1 did not open").arg(describe(combo, QStringLiteral("StyledCombo")));
				lines << check(window, overlayOf(window));
				QMetaObject::invokeMethod(list, "close");
				settle(100);
			}
			if(combos.isEmpty())
				lines << QStringLiteral("missing: no drop-down in sight");
			lines.removeDuplicates();
			report(open + QStringLiteral("+combos"), lines);
			continue;
		}
		// A surface of the transfers pane or of the window, over the page before it.
		if(page.startsWith(QLatin1String("pane:")) || page.startsWith(QLatin1String("win:")))
		{
			const auto surface = std::find_if(std::begin(kPaneSurfaces), std::end(kPaneSurfaces),
				[&page](const PaneSurface &one) { return page.section(QLatin1Char(':'), 1) == QLatin1String(one.name); });
			QQmlContext *context = nullptr;
			QPointer<QQuickItem> root;
			window->setProperty("panelVisible", pane || page.startsWith(QLatin1String("pane:")));
			const QString error = surface == std::end(kPaneSurfaces) ? QStringLiteral("no such surface") : openPane(window, *surface, context, root);
			settle(250);
			const bool notice = page.startsWith(QLatin1String("win:notice-"));
			QStringList lines = error.isEmpty() ? QStringList() : QStringList{QStringLiteral("missing: ") + error};
			if(error.isEmpty())
			{
				lines = check(window, surface->over ? overlayOf(window) : nullptr, notice);
				// What was measured is what was asked for: still there now.
				QString gone;
				if(!evaluate(context, QString::fromUtf8(surface->until), &gone).toBool() || (root && !root->isVisible()))
					lines << QStringLiteral("missing: gone before it was measured");
			}
			report(page, lines);
			open = page;
			QString closing;
			if(context && *surface->close)
				evaluate(context, filledIn(surface->close), &closing);
			// What stays open or changed spoils the surfaces after it.
			if(!closing.isEmpty())
				report(page + QStringLiteral("+close"), {QStringLiteral("missing: ") + closing});
			settle(100);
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
				Q_ARG(QVariant, QStringLiteral("warn error ok info").split(QLatin1Char(' ')).at(notices++ % 4)));
		}
		// "settings" is its first section; "settings:N" another (0-7).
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
			confirm->setProperty("heading", QCoreApplication::translate("StoreView", "Remove %1?").arg(QStringLiteral("Aplicação de Exemplo com um nome comprido")));
			confirm->setProperty("checkText", QCoreApplication::translate("ShadowMountView", "I have a backup and want the internal drive anyway"));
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
		report(label, lines);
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

// Something like a QR code: 10 modules a side, two of them its light border.
#define SMALL_CODE "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAoAAAAKAQAAAAClSfIQAAAAFUlEQVR42mP4f4ABiK4eYHiFSoLFAftzELq2Cl8qAAAAAElFTkSuQmCC"

const RuleCase kRuleCases[] = {
	{"overlap:", 1, "one button over another; what changes once the frame is laid out, before the next is, does not count",
		R"(StyledButton { x: 20; y: 20; text: "Example" }
		StyledButton { x: 20; y: 50; text: "Example" })",
		R"(StyledButton { x: 20; y: 20; text: "Example" }
		StyledButton { id: moved; x: 20; y: 200; text: "Example" }
		onFrameSwapped: { moved.y = 50; Qt.callLater(function () { moved.y = 200 }) })"},
	{"overlap:", 1, "rows over each other in a list filled anew all the time; one still being built is no row yet",
		R"(ListView { id: list; x: 20; y: 20; width: 300; height: 200; spacing: -20; cacheBuffer: 300; model: 30
			delegate: ListRow { width: 290; title: "Example"; StyledButton { chip: true; text: "Example" } }
			Timer { interval: 200; repeat: true; running: true; onTriggered: list.model = list.model === 30 ? 25 : 30 } })",
		R"(ListView { id: list; x: 20; y: 20; width: 300; height: 200; spacing: 0; cacheBuffer: 300; model: 30
			delegate: ListRow { width: 290; title: "Example"; StyledButton { chip: true; text: "Example" } }
			Timer { interval: 200; repeat: true; running: true; onTriggered: list.model = list.model === 30 ? 25 : 30 } })"},
	{"code:", 3, "a QR code of 3.3 pixels a module, smoothed, on black",
		R"(Rectangle { x: 20; y: 20; width: 90; height: 90; color: "black"
			Image { objectName: "qrCode"; anchors.centerIn: parent; width: implicitWidth * 3.3; height: width; source: ")" SMALL_CODE R"(" } })",
		R"(Rectangle { x: 20; y: 20; width: 90; height: 90; color: "white"
			Image { objectName: "qrCode"; anchors.centerIn: parent; width: implicitWidth * 3; height: width; smooth: false; source: ")" SMALL_CODE R"(" } })"},
	{"bar:", 1, "a page's scroll bar put by hand at the window's top, not the list's",
		R"(Flickable { id: list; x: 20; y: 60; width: 200; height: 100; contentHeight: 300; clip: true
			ScrollBar.vertical: ScrollBar { parent: list.parent; x: 230; y: 0; height: list.height; policy: ScrollBar.AlwaysOn } })",
		R"(Flickable { id: list; x: 20; y: 60; width: 200; height: 100; contentHeight: 300; clip: true
			ScrollBar.vertical: ScrollBar { parent: list.parent; x: 230; y: list.y; height: list.height; policy: ScrollBar.AlwaysOn } })"},
	{"disc:", 1, "a heading over the disc beside it",
		R"(Rectangle { x: 20; y: 30; width: 60; height: 60; radius: 30; color: "#333333"; Icon { name: "monitor" } }
		Text { x: 10; y: 20; text: "A heading over it" })",
		R"(Rectangle { x: 20; y: 30; width: 60; height: 60; radius: 30; color: "#333333"; Icon { name: "monitor" } }
		Text { x: 100; y: 40; text: "A heading beside it" }
		Flickable { x: 20; y: 120; width: 200; height: 40; contentHeight: 90; clip: true
			Rectangle { x: 0; y: 10; width: 60; height: 60; radius: 30; color: "#333333"; Icon { name: "monitor" } } }
		Text { x: 20; y: 165; text: "Under a page the disc is scrolled out of" })"},
	{"place:", 1, "one line at the top of the room of two",
		R"(RowLayout { x: 20; y: 20; width: 300; Rectangle { implicitWidth: 24; implicitHeight: 24 }
			Text { Layout.fillWidth: true; Layout.preferredHeight: 2 * contentHeight; text: "One line" } })",
		R"(RowLayout { x: 20; y: 20; width: 300; Rectangle { implicitWidth: 24; implicitHeight: 24 }
			Text { Layout.fillWidth: true; Layout.preferredHeight: 2 * contentHeight; verticalAlignment: Text.AlignVCenter; text: "One line" } })"},
	{"contain: what", 1, "what a drop zone says is higher than it",
		R"(DropZone { x: 20; y: 20; width: 300; height: 120; title: "Example"; glyph: "download"; subtitle: "One line" })",
		R"(DropZone { x: 20; y: 20; width: 300; height: 220; title: "Example"; glyph: "download"; subtitle: "One line" })"},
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
		// So is a card taller than that list, in two goes.
		R"(component FolderCard: Item { Accessible.role: Accessible.Button }
		Item { x: 20; y: 20; width: 220; height: 60; clip: true
			StyledButton { x: 10; y: 10; text: "Example" } }
		Flickable { x: 20; y: 120; width: 200; height: 100; clip: true; contentHeight: 400
			FolderCard { x: 10; y: 20; width: 150; height: 180 }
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
	{"contain:", 1, "a button past its plate's side, in a page that scrolls inside it",
		R"(Plate { x: 20; y: 20; width: 200; height: 100
			Flickable { x: 0; y: 0; width: 300; height: 100; clip: true; contentHeight: 300
				StyledButton { x: 150; y: 90; text: "Example" } } })",
		R"(Plate { x: 20; y: 20; width: 200; height: 100
			Flickable { x: 0; y: 0; width: 200; height: 100; clip: true; contentHeight: 300
				StyledButton { x: 20; y: 90; text: "Example" } } })"},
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
		Menu { x: 210; y: 10; Component.onCompleted: open(); MenuItem { text: "Example" } }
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
	{"cut:", 1, "a second line of text there is no room for",
		R"(Text { x: 20; y: 20; width: 200; height: 20; wrapMode: Text.WordWrap; text: "A line of example text, long enough to take two or three of them" })",
		R"(Text { x: 20; y: 20; width: 200; wrapMode: Text.WordWrap; text: "A line of example text, long enough to take two or three of them" })"},
	{"cover:", 1, "two texts of one line drawn over each other",
		R"(Item { x: 20; y: 20; width: 200; height: 20
			Text { text: "A line of example text" } Text { x: 60; text: "192.0.2.10" } })",
		R"(Item { x: 20; y: 20; width: 300; height: 20
			Text { text: "A line of example text" } Text { x: 220; text: "192.0.2.10" } })"},
	{"bar:", 2, "a dialog's scroll bar over its field and over a line's letters",
		R"(Popup { x: 10; y: 10; width: 300; height: 120; padding: 24; modal: true; visible: true
			contentItem: Flickable { contentHeight: 400; clip: true; ScrollBar.vertical: ScrollBar { }
				StyledField { width: parent.width }
				Text { y: 40; width: parent.width; horizontalAlignment: Text.AlignRight; text: "Example" } } })",
		// In the padding.
		R"(Popup { x: 10; y: 10; width: 300; height: 120; padding: 24; modal: true; visible: true
			contentItem: Flickable { id: view; contentHeight: 400; clip: true
				ScrollBar.vertical: ScrollBar { parent: view.parent; x: view.x + view.width + 4; y: view.y; height: view.height }
				StyledField { width: parent.width }
				Text { y: 40; width: parent.width; horizontalAlignment: Text.AlignRight; text: "Example" } } })"},
	{"modal:", 1, "a modal window open over another modal one",
		R"(Popup { x: 10; y: 10; width: 300; height: 200; modal: true; visible: true }
		Popup { x: 40; y: 40; z: 1; width: 200; height: 80; modal: true; visible: true })",
		// The app's own dialogs: the lower one gives it up.
		R"(GlassDialog { id: lower; title: "Example"; Item { implicitHeight: 100 } }
		GlassDialog { id: upper; size: "small"; title: "Example"; Item { implicitHeight: 40 } }
		Component.onCompleted: { width = 700; height = 480; lower.open(); upper.open() })"},
	{"bar:", 1, "a scroll bar shown with nothing to scroll",
		R"(Flickable { x: 20; y: 20; width: 200; height: 100; contentHeight: 60
			ScrollBar.vertical: ScrollBar { policy: ScrollBar.AlwaysOn } })",
		// The app's own dialog, just opened.
		R"(GlassDialog { id: one; title: "Example"; contentItem: GlassDialog.Body { Item { implicitHeight: 40 } } }
		Component.onCompleted: { width = 700; height = 480; one.open() })"},
	{"dialog:", 1, "a dialog too tall for the window, its last switch squeezed onto the footer's line",
		R"(GlassDialog { id: one; title: "Example"
			contentItem: ColumnLayout { Repeater { model: 9; StyledCheck { text: "Example" } } }
			footer: GlassDialog.Footer { StyledButton { text: "Example" } } }
		Component.onCompleted: one.open())",
		R"(GlassDialog { id: one; title: "Example"
			contentItem: GlassDialog.Body { Repeater { model: 9; StyledCheck { text: "Example" } } }
			footer: GlassDialog.Footer { StyledButton { text: "Example" } } }
		Component.onCompleted: one.open())"},
	{"line:", 1, "a divider left on the card's top edge, the row over it hidden",
		R"(Plate { x: 20; y: 20; width: 200; height: 100
			Rectangle { width: 200; height: 1; color: "#333333" } })",
		R"(Plate { x: 20; y: 20; width: 200; height: 100
			Rectangle { y: 50; width: 200; height: 1; color: "#333333" } })"},
	{"list:", 2, "a list with room for no whole row, and one with no room at all",
		R"(component Lines: ListView { x: 20; width: 200; clip: true; model: 4; delegate: Component { Text { text: "Example"; height: 16 } } }
		Lines { y: 20; height: 12 }
		Lines { y: 80; height: -3; model: 5 })",
		R"(ListView { x: 20; y: 20; width: 200; height: 40; clip: true; model: 4; delegate: Text { text: "Example"; height: 16 } })"},
	{"cut:", 2, "a question cut on its button, and a version broken between two lines",
		R"(StyledButton { x: 20; y: 20; maximumWidth: 100; text: "Forget Quarto PS5?" }
		Text { x: 20; y: 80; width: 70; wrapMode: Text.Wrap; font.pixelSize: 16; text: "Example v0.1.0-dev.1?" })",
		R"(StyledButton { x: 20; y: 20; text: "Forget Quarto PS5?" }
		Text { x: 20; y: 80; width: 130; wrapMode: Text.Wrap; font.pixelSize: 16; text: "Example v0.1.0\u2060-\u2060dev\u2060.\u20601?" })"},
	{"rail:", 1, "the queue's column leaves two of its jobs out of its count",
		R"(component QueueRail: Item { property int jobs: 7 }
		QueueRail { x: 20; y: 20; width: 60; height: 280
			Column { Repeater { model: 3; Rectangle { property string key: "k"; property var thumb: ({}); width: 40; height: 40 } }
				Text { text: "+2" } } })",
		R"(component QueueRail: Item { property int jobs: 7 }
		QueueRail { x: 20; y: 20; width: 60; height: 280
			Column { Repeater { model: 3; Rectangle { property string key: "k"; property var thumb: ({}); width: 40; height: 40 } }
				Text { text: "+4" } } })"},
	{"cover:", 1, "a bar floating over the foot of a list, with room for it under the last row or not",
		R"(Flickable { x: 20; y: 20; width: 200; height: 100; clip: true; contentHeight: 200; bottomMargin: 48
			StyledButton { y: 60; text: "Example" } }
		Plate { x: 20; y: 80; width: 200; height: 40; level: "overlay" })",
		R"(Flickable { x: 20; y: 20; width: 200; height: 52; clip: true; contentHeight: 200
			StyledButton { y: 10; text: "Example" } }
		Plate { x: 20; y: 80; width: 200; height: 40; level: "overlay" })"},
	{"contain:", 1, "an error state with its details open, taller than its room",
		R"(Item { x: 20; y: 100; width: 300; height: 100
			StateView { anchors.centerIn: parent; width: 280; kind: "error"; title: "Example"; details: "Example"; detailsOpen: true } })",
		R"(StateRoom { x: 20; y: 100; width: 300; height: 100; kind: "error"; title: "Example"; details: "Example" })"},
	{"cut:", 1, "an item of the sidebar cut in half by the list it scrolls in",
		R"(component NavItem: Item { width: 48; height: 40 }
		Flickable { x: 20; y: 20; width: 48; height: 100; clip: true; contentHeight: 176
			Column { spacing: 4; Repeater { model: 4; NavItem { } } } })",
		R"(component NavItem: Item { width: 48; height: 40 }
		Flickable { x: 20; y: 20; width: 48; height: 84; clip: true; contentHeight: 176
			Column { spacing: 4; Repeater { model: 4; NavItem { } } } })"},
	// Qt 6.4's StackLayout sizes a page as it is first shown: the tick that
	// went before then leaves its hole, the one that came is over its text.
	{"place:", 1, "a row that keeps its places from before a tick came or went",
		// As Qt 6.4 leaves it on a page that was not in sight; a later one does not, so it is put there by hand.
		R"(RowLayout { x: 20; y: 20; width: 300
			Rectangle { implicitWidth: 14; implicitHeight: 14 }
			Text { id: label; text: "Example"; Layout.fillWidth: true }
			Timer { running: true; interval: 50; onTriggered: label.x = 0 } })",
		R"(PageStack { id: pages; anchors.fill: parent
			Item { }
			ColumnLayout { Repeater { model: 2
				RowLayout { required property int index; Layout.fillWidth: true
					Rectangle { visible: pages.chosen === index; implicitWidth: 14; implicitHeight: 14 }
					Text { text: "Example"; Layout.fillWidth: true } } } }
			property int chosen: 0
			Timer { running: true; interval: 50; onTriggered: pages.chosen = 1 }
			Timer { running: true; interval: 150; onTriggered: pages.currentIndex = 1 } })"},
	{"edge:", 1, "a floating bar across the edge of the picture it is over",
		R"(Rectangle { x: 20; y: 20; width: 300; height: 200; radius: 12; color: "#333333" }
		Item { anchors.fill: parent
			Plate { x: 40; y: 16; width: 260; height: 56; level: "overlay" } })",
		R"(Rectangle { x: 20; y: 20; width: 300; height: 200; radius: 12; color: "#333333" }
		Item { anchors.fill: parent
			Plate { x: 40; y: 28; width: 260; height: 56; level: "overlay" } })"},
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
	{"menu:", 3, "a menu over its own button and the window's edge, a row's text out of line with the others",
		R"(StyledButton { x: 20; y: 200; text: "Example"
			Menu { y: -10; height: 130; margins: 0; Component.onCompleted: open()
				StyledMenuItem { text: "Example" }
				StyledMenuItem { text: "Out of line"; leftPadding: 30 } } })",
		// Only the choice in use has an icon: the column is kept in every row.
		R"(StyledButton { x: 20; y: 200; text: "Example"
			Menu { y: -height - 8; margins: 12; Component.onCompleted: open()
				StyledMenuItem { text: "Example"; iconName: "check" }
				StyledMenuItem { text: "In line" } } })"},
	{"menu:", 1, "a menu that cuts a row and could be wider",
		R"(StyledButton { x: 20; y: 200; text: "Example"
			Menu { y: -height - 8; margins: 12; Component.onCompleted: open()
				background: Rectangle { implicitWidth: 160 }
				StyledMenuItem { text: "Quarto PS5 with an example name" } } })",
		R"(StyledButton { x: 20; y: 200; text: "Example"
			StyledMenu { above: true; Component.onCompleted: open()
				background: Rectangle { implicitWidth: 160 }
				StyledMenuItem { text: "Quarto PS5 with an example name" } } })"},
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
