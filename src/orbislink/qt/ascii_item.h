// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A scene drawn with letters (orbislink/ascii/ascii_scene.h) as a QML item.
//
// Each frame is worked out on a pool thread, one at a time, into a picture
// kept ready; the window's thread only shows it, so a slow machine gets fewer
// frames and never a slow window. When frames cost too much the item itself
// asks for fewer, and then for larger letters (`level`).
#ifndef ORBISLINK_QT_ASCII_ITEM_H
#define ORBISLINK_QT_ASCII_ITEM_H

#include <QElapsedTimer>
#include <QQuickPaintedItem>
#include <QTimer>

#include <memory>

namespace orbislink::qt {

class AsciiItem : public QQuickPaintedItem
{
	Q_OBJECT
	// A name of orbislink::ascii::sceneNames(); nothing is drawn for another.
	Q_PROPERTY(QString scene MEMBER scene_ NOTIFY changed)
	// Off, the picture on screen stays (the scene's own still, when none was drawn).
	Q_PROPERTY(bool running MEMBER running_ NOTIFY changed)
	// The most frames a second; `level` may bring it down.
	Q_PROPERTY(int fps MEMBER fps_ NOTIFY changed)
	Q_PROPERTY(qreal speed MEMBER speed_ NOTIFY changed)
	Q_PROPERTY(qreal intensity MEMBER intensity_ NOTIFY changed)
	Q_PROPERTY(qreal particles MEMBER particles_ NOTIFY changed)
	Q_PROPERTY(qreal glow MEMBER glow_ NOTIFY changed)
	// The letters: a fixed-width family, and a letter's height in this item's units.
	Q_PROPERTY(QString fontFamily MEMBER fontFamily_ NOTIFY changed)
	Q_PROPERTY(qreal letterSize MEMBER letterSize_ NOTIFY changed)
	// 0 is as asked; each step up costs less (see kLevels). `frames` counts
	// the pictures made, for the tests and the measurements.
	Q_PROPERTY(int level READ level NOTIFY levelChanged)
	Q_PROPERTY(int frames READ frames NOTIFY framesChanged)

public:
	explicit AsciiItem(QQuickItem *parent = nullptr);
	~AsciiItem() override;

	void paint(QPainter *painter) override;
	int level() const { return level_; }
	int frames() const { return frames_; }
	// The scene's clock, in seconds.
	double time() const { return time_; }
	// A frame is being made.
	bool busy() const { return busy_; }

signals:
	void changed();
	void levelChanged();
	void framesChanged();

protected:
	void geometryChange(const QRectF &to, const QRectF &from) override;
	void itemChange(ItemChange change, const ItemChangeData &data) override;
	void componentComplete() override;

private:
	struct Studio; // what the pool thread works with
	void settle();
	void tick();
	void ask();
	void arrived(double milliseconds);

	QString scene_;
	bool running_ = true;
	int fps_ = 60;
	qreal speed_ = 1, intensity_ = 1, particles_ = 1, glow_ = 1;
	QString fontFamily_;
	qreal letterSize_ = 12;

	std::unique_ptr<Studio> studio_;
	QTimer timer_;
	QElapsedTimer clock_;
	double time_ = -1; // not started: the first frame is the scene's still
	bool busy_ = false;
	bool again_ = false; // something changed while a frame was being made
	bool shown_ = true;  // the last one made is on screen: until then there is no use for another
	int level_ = 0;
	int frames_ = 0;
	double cost_ = 0; // milliseconds a frame takes, evened out
	int measured_ = 0;
	int late_ = 0; // of those
};

} // namespace orbislink::qt

#endif
