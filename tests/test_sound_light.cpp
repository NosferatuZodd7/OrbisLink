// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The light that follows the game's sound: what the sound output tells of it, and SoundLight.qml moved by the game's
// pictures, with sessions stood in for.
#include "orbislink/qt/audio_output.h"
#include "test_support.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QThread>

#include <vector>

using namespace orbislink;

namespace {

constexpr const char *kSession = R"(import QtQml
QtObject {
	property point level
	property int asked: 0
	property QtObject video: QtObject { signal delivered() }
	function soundLevel() { ++asked; return level }
	function picture() { video.delivered() }
})";

constexpr const char *kLight = R"(import QtQuick
SoundLight { width: 400; height: 300; sessions: [stream, stream2].filter(one => one) })";

} // namespace

ORBISLINK_TEST(what_is_muted_is_silence)
{
	AudioOutput output;
	const std::vector<int16_t> loud(960, 20000);
	output.write(loud.data(), 480); // before the console told the format
	CHECK(output.takeLevel().rest == 0);
	output.configure(2, 48000);
	output.write(loud.data(), 480);
	CHECK(output.takeLevel().rest > 0.2);
	output.setMuted(true);
	output.write(loud.data(), 480);
	const SoundLevel::Levels muted = output.takeLevel();
	CHECK(muted.low == 0 && muted.rest == 0);
}

ORBISLINK_TEST(it_moves_with_the_pictures_and_never_at_once)
{
	QQmlEngine engine;
	const auto make = [&engine](const char *qml) {
		QQmlComponent component(&engine);
		component.setData(qml, QUrl(QStringLiteral("qrc:/qml/Test.qml")));
		QObject *made = component.create();
		if(!made)
			std::printf("%s\n", qPrintable(component.errorString()));
		CHECK(made);
		return made;
	};
	const QScopedPointer<QObject> app(make("import QtQml\nQtObject { property string backgroundUrl: \"\" }"));
	const QScopedPointer<QObject> stream(make(kSession)), stream2(make(kSession));
	engine.rootContext()->setContextProperty(QStringLiteral("softwareRendering"), true);
	engine.rootContext()->setContextProperty(QStringLiteral("app"), app.data());
	engine.rootContext()->setContextProperty(QStringLiteral("stream"), stream.data());
	engine.rootContext()->setContextProperty(QStringLiteral("stream2"), stream2.data());
	const QScopedPointer<QObject> light(make(kLight));
	QCoreApplication::processEvents();

	// No picture, no change, whatever the sound.
	stream->setProperty("level", QPointF(1, 0));
	QThread::msleep(150);
	QCoreApplication::processEvents();
	CHECK_EQ(stream->property("asked").toInt(), 0);
	CHECK(light->property("low").toDouble() == 0);

	// 60 pictures a second for `ms`: how long `name` took to reach `end`, and never faster than it may.
	const auto play = [&](const char *name, double end, int ms) {
		QElapsedTimer since;
		since.start();
		qint64 at = 0, reached = -1;
		double was = light->property(name).toDouble();
		while(since.elapsed() < ms)
		{
			QThread::msleep(16);
			QMetaObject::invokeMethod(stream2.data(), "picture");
			QCoreApplication::processEvents();
			const double now = light->property(name).toDouble();
			CHECK(now - was <= 0.25 + 1e-9 && was - now <= 0.08 + 1e-9); // what a tenth of a second may bring
			was = now;
			at = since.elapsed();
			if(reached < 0 && std::abs(now - end) < 1e-9)
				reached = at;
		}
		return reached;
	};
	stream->setProperty("level", QPointF());
	play("low", 0, 150);
	stream->setProperty("level", QPointF(1, 0));
	const qint64 up = play("low", 1, 900);
	CHECK(up >= 350);
	CHECK(light->property("rest").toDouble() == 0);
	CHECK(stream->property("asked").toInt() <= 12); // ten times a second, not at each picture

	// The louder of the two sessions counts; and back, slower.
	stream->setProperty("level", QPointF(0, 0.2));
	stream2->setProperty("level", QPointF(0, 0.6));
	const qint64 down = play("low", 0, 2000);
	CHECK(down >= 1150);
	CHECK(std::abs(light->property("rest").toDouble() - 0.6) < 1e-9);

	// After a picture that stood still, a step and no jump: to know the sound, then to follow it.
	stream->setProperty("level", QPointF(1, 0));
	for(int i = 0; i < 2; ++i)
	{
		QThread::msleep(600);
		QMetaObject::invokeMethod(stream2.data(), "picture");
		QCoreApplication::processEvents();
	}
	CHECK(light->property("low").toDouble() > 0 && light->property("low").toDouble() <= 0.5 + 1e-9);
}

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QGuiApplication app(argc, argv);
	const QQuickItem linked; // Ubuntu's linker leaves out a library nothing here names, and SoundLight.qml needs Qt Quick
	return orbislink_test::runAll();
}
