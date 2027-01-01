// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The Orbit background: the scene is the reference prototype's (same seed,
// same positions), each frame depends only on t, what is drawn stays in
// bounds, the animation stops when it should, and the static frame renders
// the same picture at three window sizes.
#include "test_support.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>
#include <QGuiApplication>
#include <QJSEngine>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>

#include <cmath>

namespace {

QJSEngine &engine()
{
	static QJSEngine &js = *new QJSEngine; // never taken down: the application is gone by then, and Qt 6.10 needs it
	return js;
}

QJSValue orbit()
{
	static QJSValue &module = *new QJSValue(engine().importModule(QStringLiteral(ORBIT_QML_DIR "/Orbit.mjs")));
	if(module.isError())
		orbislink_test::failCheck("Orbit.mjs loads", __FILE__, __LINE__, module.toString().toStdString());
	return module;
}

QJSValue eval(const QString &code)
{
	const QJSValue value = engine().evaluate(code, QStringLiteral("test.js"));
	if(value.isError())
		orbislink_test::failCheck("evaluate", __FILE__, __LINE__, (value.toString() + QStringLiteral(" line ") + value.property(QStringLiteral("lineNumber")).toString()).toStdString());
	return value;
}

// A Context2D that records every call: the drawing as data.
QJSValue recorder()
{
	return eval(QStringLiteral(R"js((function () {
		var log = [];
		function gradient(args) {
			return { args: args, addColorStop: function (o, c) { log.push(['stop', o, c]); } };
		}
		var ctx = {
			log: log,
			createRadialGradient: function (x0, y0, r0, x1, y1, r1) {
				log.push(['rg', x0, y0, r0, x1, y1, r1]); return gradient([x0, y0, r0, x1, y1, r1]); },
			createLinearGradient: function (x0, y0, x1, y1) {
				log.push(['lg', x0, y0, x1, y1]); return gradient([x0, y0, x1, y1]); },
			beginPath: function () {},
			closePath: function () { log.push(['close']); },
			moveTo: function (x, y) { log.push(['m', x, y]); },
			lineTo: function (x, y) { log.push(['l', x, y]); },
			arc: function (x, y, r) { log.push(['a', x, y, r]); },
			fillRect: function (x, y, w, h) { log.push(['r', x, y, w, h]); },
			fill: function () { log.push(['f', String(ctx.fillStyle.args || ctx.fillStyle), ctx.globalCompositeOperation]); },
			stroke: function () { log.push(['s', String(ctx.strokeStyle), ctx.lineWidth, ctx.globalCompositeOperation]); }
		};
		return ctx;
	})())js"));
}

// Draws one frame on a recorder; returns the log as JSON and the polygon count.
QString drawn(double t, int w, int h, const char *palette, bool loop, int *polygons = nullptr)
{
	QJSValue ctx = recorder();
	const QJSValue count = orbit().property(QStringLiteral("render")).call({ ctx, t, w, h,
		orbit().property(QStringLiteral("PALETTES")).property(QString::fromLatin1(palette)), loop });
	if(count.isError())
		orbislink_test::failCheck("render", __FILE__, __LINE__, count.toString().toStdString());
	if(polygons)
		*polygons = count.toInt();
	return engine().globalObject().property(QStringLiteral("JSON")).property(QStringLiteral("stringify"))
		.call({ ctx.property(QStringLiteral("log")) }).toString();
}

bool closeTo(const QJSValue &value, double expected)
{
	return std::fabs(value.toNumber() - expected) < 1e-12;
}

} // namespace

ORBISLINK_TEST(the_scene_is_the_prototypes)
{
	// Values printed by the reference prototype (orbit.html) for seed 7.
	const QJSValue rod = orbit().property(QStringLiteral("RODS")).property(0);
	CHECK(closeTo(rod.property(QStringLiteral("a")), -0.04701944882981479));
	CHECK(closeTo(rod.property(QStringLiteral("len")), 2.2245652338140642));
	CHECK(closeTo(rod.property(QStringLiteral("lift")), 0.12452424488728865));
	const QJSValue star = orbit().property(QStringLiteral("STARS")).property(149);
	CHECK(closeTo(star.property(QStringLiteral("x")), 0.1483630787115544));
	CHECK(closeTo(star.property(QStringLiteral("f")), 0.8693848473019898));

	const QJSValue satellites = orbit().property(QStringLiteral("satellites"));
	QJSValue live = satellites.call({ 5.0, false });
	CHECK(closeTo(live.property(0).property(0), -0.0973929656945578));
	CHECK(closeTo(live.property(0).property(1), 0.8340118917302519));
	CHECK(closeTo(live.property(10).property(2), -0.6183925217852875));
	CHECK(closeTo(satellites.call({ 37.25, false }).property(3).property(0), -0.007300842845417321));
	QJSValue loop = satellites.call({ 5.0, true });
	CHECK(closeTo(loop.property(0).property(0), 0.541640127379378));
	CHECK(closeTo(loop.property(10).property(1), 0.3863549982199706));
	CHECK(closeTo(satellites.call({ 37.25, true }).property(3).property(0), -1.0862733489452696));
}

ORBISLINK_TEST(each_frame_depends_only_on_t)
{
	const QString a = drawn(7.3, 1280, 720, "graphite", true);
	CHECK(a.size() > 10000);
	CHECK(a == drawn(7.3, 1280, 720, "graphite", true));
	CHECK(a != drawn(7.4, 1280, 720, "graphite", true));
	CHECK(a != drawn(7.3, 1280, 720, "indigo", true));
	// The loop: frame CYCLE is frame 0 again.
	const QJSValue start = orbit().property(QStringLiteral("satellites")).call({ 0.0, true });
	const QJSValue end = orbit().property(QStringLiteral("satellites")).call({ double(16), true });
	for(int i = 0; i < 11; ++i)
		for(int axis = 0; axis < 3; ++axis)
			CHECK(std::fabs(start.property(i).property(axis).toNumber() - end.property(i).property(axis).toNumber()) < 1e-9);
	// Same seed, same sequence.
	const QJSValue first = orbit().property(QStringLiteral("rng")).call({ 7 });
	const QJSValue second = orbit().property(QStringLiteral("rng")).call({ 7 });
	for(int i = 0; i < 5; ++i)
		CHECK(first.call().toNumber() == second.call().toNumber());
}

ORBISLINK_TEST(the_drawing_stays_in_bounds)
{
	const QJSValue satellites = orbit().property(QStringLiteral("satellites"));
	const QJSValue check = eval(QStringLiteral(R"js((log, w, h) => {
		for (const e of JSON.parse(log)) {
			if (e[0] !== 'm' && e[0] !== 'l' && e[0] !== 'a' && e[0] !== 'r') continue;
			const x = e[1] / w, y = e[2] / h;
			if (!isFinite(x) || !isFinite(y) || x < -0.5 || x > 1.5 || y < -0.5 || y > 1.5)
				return JSON.stringify(e);
		}
		return '';
	})js"));
	const int sizes[][2] = { { 1280, 720 }, { 1920, 1080 }, { 800, 600 }, { 720, 1280 } };
	for(const auto &size : sizes)
	{
		for(double t = 0; t < 16; t += 0.4)
		{
			int polygons = 0;
			const QString outside = check.call({ drawn(t, size[0], size[1], "graphite", true, &polygons),
				size[0], size[1] }).toString();
			if(!outside.isEmpty())
				orbislink_test::failCheck("in bounds", __FILE__, __LINE__, outside.toStdString());
			// Light: about ninety polygons a frame.
			CHECK(polygons >= 80 && polygons <= 100);
		}
	}
	// The satellites stay on the invisible orb (radius 1.09), in the ring or not.
	for(double t = 0; t < 32; t += 0.25)
	{
		const QJSValue at = satellites.call({ t, false });
		for(int i = 0; i < 11; ++i)
		{
			const QJSValue p = at.property(i);
			const double r = std::hypot(p.property(0).toNumber(), p.property(1).toNumber(), p.property(2).toNumber());
			CHECK(std::fabs(r - 1.09) < 1e-9);
		}
	}
}

ORBISLINK_TEST(the_animation_stops_when_it_should)
{
	const QJSValue rate = orbit().property(QStringLiteral("frameRate"));
	auto fps = [&](const char *setting, bool streaming, bool minimised, bool hidden) {
		return rate.call({ QString::fromLatin1(setting), streaming, minimised, hidden }).toInt();
	};
	CHECK_EQ(fps("on", false, false, false), 30);
	CHECK_EQ(fps("reduced", false, false, false), 15);
	CHECK_EQ(fps("off", false, false, false), 0);
	for(const char *setting : { "on", "reduced", "off" })
	{
		CHECK_EQ(fps(setting, true, false, false), 0);  // Remote Play streams
		CHECK_EQ(fps(setting, false, true, false), 0);  // minimised
		CHECK_EQ(fps(setting, false, false, true), 0);  // hidden
	}
}

ORBISLINK_TEST(the_still_background_at_three_sizes)
{
	QQuickView view;
	view.setResizeMode(QQuickView::SizeRootObjectToView);
	view.setSource(QUrl::fromLocalFile(QStringLiteral(ORBIT_QML_DIR "/OrbitBackground.qml")));
	CHECK(view.status() == QQuickView::Ready);
	QQuickItem *root = view.rootObject();
	CHECK(root != nullptr);
	root->setProperty("fps", 0);
	QQuickItem *canvas = root->findChild<QQuickItem *>(QStringLiteral("canvas"));
	CHECK(canvas != nullptr);
	// Painted where the test waits for it (the app paints on its own thread,
	// which a grab cannot wait for).
	canvas->setProperty("renderStrategy", 0); // Canvas.Immediate
	view.show();
	// One frame drawn, then the window as it shows it.
	auto frame = [&]() {
		const int before = root->property("frames").toInt();
		QMetaObject::invokeMethod(canvas, "requestPaint");
		QElapsedTimer wait;
		wait.start();
		while(root->property("frames").toInt() == before && wait.elapsed() < 5000)
		{
			QCoreApplication::processEvents();
			view.grabWindow();
		}
		CHECK(root->property("frames").toInt() > before);
		return view.grabWindow();
	};

	const QSize sizes[] = { { 1280, 720 }, { 1920, 1080 }, { 2560, 1440 } };
	for(const QSize &size : sizes)
	{
		view.resize(size);
		const QImage still = frame();
		if(qEnvironmentVariableIsSet("ORBIT_SAVE_STILL"))
			still.save(QStringLiteral("orbit-still-%1.png").arg(size.width()));
		CHECK(still.size() == size);
		// The same frame again, pixel for pixel.
		CHECK(frame() == still);
		// Not a flat fill: a lit middle in a darker, vignetted edge.
		auto luma = [&](double fx, double fy, double fw, double fh) {
			const QRect area(int(fx * size.width()), int(fy * size.height()),
				int(fw * size.width()), int(fh * size.height()));
			double sum = 0;
			int count = 0;
			for(int y = area.top(); y <= area.bottom(); y += 4)
				for(int x = area.left(); x <= area.right(); x += 4, ++count)
					sum += qGray(still.pixel(x, y));
			return sum / count;
		};
		const double middle = luma(0.3, 0.3, 0.4, 0.4), corner = luma(0, 0, 0.08, 0.08);
		CHECK(middle > corner + 8);
		CHECK(corner < 40);
	}

	// The palette recolours it.
	const QImage graphite = frame();
	QJSValue palettes = view.engine()->importModule(QStringLiteral(ORBIT_QML_DIR "/Orbit.mjs"))
		.property(QStringLiteral("PALETTES"));
	root->setProperty("scenePalette", palettes.property(QStringLiteral("indigo")).toVariant());
	CHECK(frame() != graphite);

	// Frames it really draws a second, running, and the time a frame takes
	// when it runs flat out: offscreen, software renderer, this machine.
	// Printed, not checked.
	auto run = [&](int fps, int seconds) {
		root->setProperty("fps", fps);
		const int before = root->property("frames").toInt();
		QElapsedTimer clock;
		clock.start();
		QEventLoop loop;
		QTimer::singleShot(seconds * 1000, &loop, &QEventLoop::quit);
		loop.exec();
		root->setProperty("fps", 0);
		return (root->property("frames").toInt() - before) * 1000.0 / double(clock.elapsed());
	};
	for(const QSize &size : { QSize(1280, 720), QSize(1920, 1080) })
	{
		view.resize(size);
		frame();
		const double at30 = run(30, 2), at15 = run(15, 2), flat = run(1000, 2);
		std::printf("       Orbit %dx%d (offscreen, software, painted on the interface thread): %.1f fps set to 30, %.1f set to 15, "
			"flat out %.1f fps = %.1f ms a frame\n", size.width(), size.height(), at30, at15, flat, 1000.0 / flat);
	}
}

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
	QGuiApplication app(argc, argv);
	return orbislink_test::runAll();
}
