// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The item that shows a scene drawn with letters: it moves only when it may,
// asks for less when a frame costs too much, and can go at any moment.
#include "orbislink/ascii/ascii_scene.h"
#include "orbislink/qt/ascii_item.h"
#include "test_support.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QQuickWindow>
#include <QThread>

using orbislink::qt::AsciiItem;

namespace {

bool until(const std::function<bool()> &met, int milliseconds = 20000)
{
	QElapsedTimer clock;
	clock.start();
	while(!met() && clock.elapsed() < milliseconds)
		QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 10);
	return met();
}

void wait(int milliseconds)
{
	until([] { return false; }, milliseconds);
}

// Made by hand, as the QML engine would: the values first, then complete.
struct Shown {
	QQuickWindow window;
	AsciiItem *item = nullptr;

	Shown(int width, int height, double letter, bool running)
	{
		window.setColor(Qt::black);
		window.resize(width, height);
		item = new AsciiItem(window.contentItem());
		static_cast<QQmlParserStatus *>(item)->classBegin();
		item->setSize(QSizeF(width, height));
		item->setProperty("scene", QStringLiteral("bonfire"));
		item->setProperty("fontFamily", QStringLiteral("JetBrains Mono"));
		item->setProperty("letterSize", letter);
		item->setProperty("running", running);
		static_cast<QQmlParserStatus *>(item)->componentComplete();
		window.show();
	}
};

int litPixels(const QImage &image)
{
	int lit = 0;
	for(int y = 0; y < image.height(); ++y)
		for(int x = 0; x < image.width(); ++x)
			lit += qGray(image.pixel(x, y)) > 60;
	return lit;
}

} // namespace

ORBISLINK_TEST(the_still_is_drawn_once_and_shown)
{
	Shown shown(360, 300, 10, false);
	CHECK(until([&] { return shown.item->frames() > 0 && !shown.item->busy(); }));
	wait(300);
	const int made = shown.item->frames();
	wait(300);
	CHECK_EQ(shown.item->frames(), made);
	CHECK(shown.item->time() < 0);
	const QImage picture = shown.window.grabWindow();
	CHECK(litPixels(picture) > 500);
	// The fire stands on the foot of the item, not at its top.
	CHECK(litPixels(picture.copy(0, picture.height() / 2, picture.width(), picture.height() / 2))
		> 4 * litPixels(picture.copy(0, 0, picture.width(), picture.height() / 2)));
}

ORBISLINK_TEST(it_moves_while_it_may_and_rests_when_it_may_not)
{
	Shown shown(360, 300, 10, true);
	CHECK(until([&] { return shown.item->frames() > 10; }));
	const double second = shown.item->time();
	CHECK(second > orbislink::ascii::stillSecond("bonfire"));

	shown.item->setProperty("running", false);
	CHECK(until([&] { return !shown.item->busy(); }));
	wait(100);
	int made = shown.item->frames();
	const double stopped = shown.item->time();
	wait(300);
	CHECK_EQ(shown.item->frames(), made);
	// The picture it stopped at stays, and it goes on from there.
	CHECK(shown.item->time() == stopped);
	CHECK(litPixels(shown.window.grabWindow()) > 500);
	shown.item->setProperty("running", true);
	CHECK(until([&] { return shown.item->frames() > made + 5; }));
	CHECK(shown.item->time() > stopped && shown.item->time() < stopped + 20);

	shown.item->setVisible(false);
	CHECK(until([&] { return !shown.item->busy(); }));
	wait(100);
	made = shown.item->frames();
	wait(300);
	CHECK_EQ(shown.item->frames(), made);
}

// The rose goes at the end of its turn: motion turned down just then leaves the rose, and not an empty picture.
ORBISLINK_TEST(with_no_motion_it_is_the_still_wherever_it_had_got_to)
{
	Shown shown(360, 300, 10, true);
	CHECK(until([&] { return shown.item->time() > orbislink::ascii::stillSecond("bonfire"); }));
	shown.item->setProperty("fps", 0);
	CHECK(shown.item->time() < 0);
	CHECK(until([&] { return !shown.item->busy(); }));
	wait(100);
	const QImage still = shown.window.grabWindow();
	Shown fresh(360, 300, 10, false);
	CHECK(until([&] { return fresh.item->frames() > 0 && !fresh.item->busy(); }));
	wait(100);
	CHECK(litPixels(still) > 500 && still == fresh.window.grabWindow());
}

// The same when the window goes behind another just then; elsewhere it stops where it is.
ORBISLINK_TEST(it_does_not_rest_on_an_empty_picture)
{
	Shown shown(360, 300, 10, false);
	shown.item->setProperty("scene", QStringLiteral("bloom"));
	shown.item->setProperty("speed", 8);
	shown.item->setProperty("running", true);
	CHECK(until([&] { return shown.item->time() > 24; }));
	shown.item->setProperty("running", false);
	CHECK(shown.item->time() > 24);
	shown.item->setProperty("running", true);
	CHECK(until([&] { return orbislink::ascii::isBare("bloom", shown.item->time()); }));
	shown.item->setProperty("running", false);
	CHECK(shown.item->time() < 0);
}

ORBISLINK_TEST(an_unknown_scene_draws_nothing)
{
	Shown shown(360, 300, 10, true);
	shown.item->setProperty("scene", QStringLiteral("no such scene"));
	wait(300);
	CHECK_EQ(litPixels(shown.window.grabWindow()), 0);
	shown.item->setProperty("scene", QStringLiteral("bonfire"));
	CHECK(until([&] { return litPixels(shown.window.grabWindow()) > 500; }));
}

ORBISLINK_TEST(frames_that_cost_too_much_bring_it_down)
{
	Shown shown(2400, 1600, 4, true);
	CHECK(until([&] { return shown.item->level() > 0; }, 60000));
}

// What costs is the window here, and not the scene: no more are made than it shows, and it is asked for fewer. After a rest it is
// as asked again, for the machine may not be as busy as it was.
ORBISLINK_TEST(a_window_that_is_slow_to_draw_brings_it_down_until_it_rests)
{
	struct Slow : QQuickPaintedItem {
		using QQuickPaintedItem::QQuickPaintedItem;
		int drawn = 0;
		void paint(QPainter *) override
		{
			++drawn;
			QThread::msleep(40);
		}
	};
	Shown shown(360, 300, 10, true);
	auto *slow = new Slow(shown.window.contentItem());
	slow->setSize(QSizeF(20, 20));
	QObject::connect(shown.item, &AsciiItem::framesChanged, slow, [slow] { slow->update(); });
	CHECK(until([&] { return shown.item->level() > 0; }));
	CHECK(shown.item->frames() - slow->drawn < 5);

	shown.item->setProperty("running", false);
	delete slow;
	shown.item->setProperty("running", true);
	CHECK_EQ(shown.item->level(), 0);
	const int made = shown.item->frames();
	CHECK(until([&] { return shown.item->frames() > made + 100; }));
	CHECK_EQ(shown.item->level(), 0);
}

ORBISLINK_TEST(it_can_go_while_a_frame_is_being_made)
{
	for(int i = 0; i < 30; ++i)
	{
		Shown shown(900, 700, 7, true);
		until([&] { return shown.item->busy() && shown.item->frames() > i % 3; }, 2000);
		delete shown.item;
	}
	wait(200);
}

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
	QGuiApplication app(argc, argv);
	QFontDatabase::addApplicationFont(QStringLiteral(ASCII_FONT));
	return orbislink_test::runAll();
}
