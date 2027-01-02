// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/ascii_item.h"

#include "orbislink/ascii/ascii_scene.h"

#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QQuickWindow>
#include <QSemaphore>
#include <QThreadPool>

#include <cmath>
#include <cstring>

namespace orbislink::qt {

namespace {

// What each level asks for: the most frames a second, and how much larger the
// letters are. A level is left behind when a frame takes more than half of
// the time it has.
struct Level {
	int fps;
	qreal letters;
};
constexpr Level kLevels[] = { { 60, 1 }, { 30, 1 }, { 20, 1 }, { 20, 1.4 } };
constexpr int kLastLevel = int(std::size(kLevels)) - 1;
// Frames looked at before a level is judged: the first ones also pay for the letters.
constexpr int kTrial = 40;

// Their own threads: an item that goes waits for its frame, and not for what else the app does.
QThreadPool &scenesPool()
{
	static QThreadPool pool;
	return pool;
}

} // namespace

// Used by one frame at a time; the pictures change hands between frames.
struct AsciiItem::Studio {
	// What was asked for.
	QString name;
	int columns = 0, rows = 0;
	QFont font;
	QSize letter; // in device pixels
	double seconds = 0;
	ascii::Look look;

	// Kept from one frame to the next.
	QString madeName;
	QFont madeFont;
	QSize madeLetter;
	int madeColumns = 0, madeRows = 0;
	std::unique_ptr<ascii::Scene> scene;
	std::vector<std::uint8_t> letters;
	std::vector<ascii::Cell> cells;
	QImage back, front;
	QSemaphore made; // one for each frame finished

	void letterPictures()
	{
		const int w = letter.width(), h = letter.height();
		letters.assign(std::size_t(95) * w * h, 0);
		const QFontMetricsF metrics(font);
		QImage one(w, h, QImage::Format_Alpha8);
		for(int i = 1; i < 95; ++i)
		{
			one.fill(0);
			QPainter painter(&one);
			painter.setFont(font);
			painter.setPen(Qt::black);
			painter.drawText(QPointF(0, (h + metrics.ascent() - metrics.descent()) / 2), QString(QChar(' ' + i)));
			painter.end();
			for(int y = 0; y < h; ++y)
				std::memcpy(&letters[(std::size_t(i) * h + y) * w], one.constScanLine(y), w);
		}
	}

	void make()
	{
		if(madeName != name)
			scene = ascii::makeScene(name.toStdString());
		if(madeFont != font || madeLetter != letter)
			letterPictures();
		if(!scene)
		{
			madeName = name;
			madeFont = font;
			madeLetter = letter;
			return;
		}
		if(madeName != name || madeColumns != columns || madeRows != rows || madeLetter != letter)
		{
			scene->resize(columns, rows, float(letter.width()) / letter.height());
			cells.assign(std::size_t(columns) * rows, {});
		}
		const QSize size(columns * letter.width(), rows * letter.height());
		if(back.size() != size)
			back = QImage(size, QImage::Format_ARGB32_Premultiplied);
		madeName = name;
		madeFont = font;
		madeLetter = letter;
		madeColumns = columns;
		madeRows = rows;
		scene->draw(seconds, look, cells.data());
		ascii::paint(cells.data(), columns, rows, { letter.width(), letter.height(), letters.data() },
			reinterpret_cast<std::uint32_t *>(back.bits()), int(back.bytesPerLine() / 4));
	}
};

AsciiItem::AsciiItem(QQuickItem *parent) : QQuickPaintedItem(parent), studio_(std::make_unique<Studio>())
{
	setOpaquePainting(false);
	setAntialiasing(false);
	timer_.setTimerType(Qt::PreciseTimer);
	connect(&timer_, &QTimer::timeout, this, &AsciiItem::tick);
	connect(this, &AsciiItem::changed, this, &AsciiItem::settle);
}

AsciiItem::~AsciiItem()
{
	// A frame under way, a few milliseconds at most.
	if(busy_)
		studio_->made.acquire();
}

void AsciiItem::componentComplete()
{
	QQuickPaintedItem::componentComplete();
	settle();
}

void AsciiItem::geometryChange(const QRectF &to, const QRectF &from)
{
	QQuickPaintedItem::geometryChange(to, from);
	if(to.size() != from.size())
		settle();
}

void AsciiItem::itemChange(ItemChange change, const ItemChangeData &data)
{
	QQuickPaintedItem::itemChange(change, data);
	if(change == ItemVisibleHasChanged || change == ItemSceneChange || change == ItemDevicePixelRatioHasChanged)
		settle();
}

// The timer as it should be now, and one frame with what changed.
void AsciiItem::settle()
{
	if(!isComponentComplete())
		return;
	const bool runs = running_ && fps_ > 0 && isVisible() && window() && width() > 0 && height() > 0;
	if(runs)
	{
		const int interval = std::max(1, 1000 / std::min(fps_, kLevels[level_].fps));
		if(!timer_.isActive() && level_ > 0)
		{
			// It had stopped: the machine may not be as busy as it was.
			level_ = measured_ = late_ = 0;
			cost_ = 0;
			emit levelChanged();
			return settle();
		}
		if(!timer_.isActive() || timer_.interval() != interval)
			timer_.start(interval);
		if(!clock_.isValid())
			clock_.start();
	}
	else
	{
		timer_.stop();
		clock_.invalidate();
		if(fps_ <= 0 || ascii::isBare(scene_.toStdString(), time_))
			time_ = -1; // no motion at all, or nothing to stop at: the one still picture
	}
	ask();
}

void AsciiItem::tick()
{
	if(busy_ || !shown_)
		return;
	if(time_ < 0)
		time_ = ascii::stillSecond(scene_.toStdString());
	const qint64 since = clock_.restart();
	if(since > timer_.interval() * 1.5)
		++late_;
	// A long stall (a busy machine) does not jump the scene ahead.
	time_ += std::min(0.1, since / 1000.0) * speed_;
	ask();
}

void AsciiItem::ask()
{
	if(!isVisible() || !window() || width() <= 0 || height() <= 0 || scene_.isEmpty())
		return;
	if(busy_)
	{
		again_ = true;
		return;
	}
	Studio &studio = *studio_;
	const qreal ratio = window()->effectiveDevicePixelRatio();
	QFont font(fontFamily_);
	font.setPixelSize(std::max(4, qRound(letterSize_ * kLevels[level_].letters * ratio)));
	font.setHintingPreference(QFont::PreferFullHinting);
	studio.name = scene_;
	studio.font = font;
	studio.letter = QSize(std::max(1, qRound(QFontMetricsF(font).horizontalAdvance(QLatin1Char('M')))),
		std::max(1, qRound(font.pixelSize() * 1.12)));
	// Whole letters: what does not fit stays empty at the edges.
	studio.columns = std::max(1, int(width() * ratio) / studio.letter.width());
	studio.rows = std::max(1, int(height() * ratio) / studio.letter.height());
	studio.seconds = time_ < 0 ? ascii::stillSecond(scene_.toStdString()) : time_;
	studio.look = { float(intensity_), float(particles_), float(glow_) };
	busy_ = true;
	// The item outlives the frame: its destructor waits for `made`.
	scenesPool().start([this, &studio] {
		QElapsedTimer spent;
		spent.start();
		studio.make();
		const double milliseconds = spent.nsecsElapsed() / 1e6;
		QMetaObject::invokeMethod(this, [this, milliseconds] { arrived(milliseconds); }, Qt::QueuedConnection);
		studio.made.release();
	});
}

void AsciiItem::arrived(double milliseconds)
{
	Studio &studio = *studio_;
	studio.made.acquire();
	busy_ = false;
	if(studio.scene)
		std::swap(studio.back, studio.front);
	else
		studio.front = QImage();
	++frames_;
	emit framesChanged();
	shown_ = false;
	update();

	if(again_)
	{
		again_ = false;
		ask();
	}
	if(!timer_.isActive())
		return;
	// Judged by what frames cost here, and by how many came late because the
	// window was not done with the one before. A hidden window makes one late.
	if(++measured_ > kTrial / 4)
		cost_ = cost_ == 0 ? milliseconds : cost_ * 0.9 + milliseconds * 0.1;
	if(measured_ < kTrial)
		return;
	const bool slow = cost_ > timer_.interval() * 0.5 || late_ > measured_ / 2;
	measured_ = late_ = 0;
	if(slow && level_ < kLastLevel)
	{
		++level_;
		cost_ = 0;
		emit levelChanged();
		settle();
	}
}

void AsciiItem::paint(QPainter *painter)
{
	// The window's thread is stopped while this runs, and the pool thread
	// never touches `front`.
	shown_ = true;
	const QImage &picture = studio_->front;
	if(picture.isNull() || !window())
		return;
	// Pixel for pixel, in the middle, standing on the item's foot.
	const qreal ratio = window()->effectiveDevicePixelRatio();
	const QSizeF size(picture.width() / ratio, picture.height() / ratio);
	painter->setCompositionMode(QPainter::CompositionMode_Source);
	painter->drawImage(QRectF(QPointF(std::floor((width() - size.width()) / 2 * ratio) / ratio, height() - size.height()), size),
		picture);
}

} // namespace orbislink::qt
