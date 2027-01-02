// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The PC kept awake, against a made up desktop on a bus of this test's own (dbus-run-session).
#include "orbislink/qt/stay_awake.h"
#include "test_support.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QThread>

#include <atomic>
#include <functional>

using namespace orbislink;

namespace {

std::atomic<int> held { 0 }, flags { 0 };

class Kde : public QObject
{
	Q_OBJECT
	Q_CLASSINFO("D-Bus Interface", "org.freedesktop.PowerManagement.Inhibit")
public slots:
	uint Inhibit(const QString &, const QString &) { return ++held, 7u; }
	void UnInhibit(uint cookie) { held -= cookie == 7u; }
};

class Gnome : public QObject
{
	Q_OBJECT
	Q_CLASSINFO("D-Bus Interface", "org.gnome.SessionManager")
public slots:
	uint Inhibit(const QString &, uint, const QString &, uint what) { return flags = static_cast<int>(what), ++held, 9u; }
	void Uninhibit(uint cookie) { held -= cookie == 9u; }
};

// On a connection and a thread of its own, as the desktop is.
template <typename Desktop> void onADesktop(const char *name, const char *path, const std::function<void()> &check)
{
	QThread thread;
	QObject there;
	there.moveToThread(&thread);
	thread.start();
	QMetaObject::invokeMethod(&there, [&]() {
		QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("desktop"));
		auto *desktop = new Desktop;
		desktop->setParent(&there);
		CHECK(bus.registerObject(QLatin1String(path), desktop, QDBusConnection::ExportAllSlots));
		CHECK(bus.registerService(QLatin1String(name)));
	}, Qt::BlockingQueuedConnection);
	check();
	QMetaObject::invokeMethod(&there, [&]() {
		qDeleteAll(there.children());
		QDBusConnection::disconnectFromBus(QStringLiteral("desktop"));
	}, Qt::BlockingQueuedConnection);
	thread.quit();
	thread.wait();
}

bool letGo() // told without waiting for the desktop
{
	for(int i = 0; i < 300 && held != 0; ++i)
		QThread::msleep(10);
	return held == 0;
}

void isKeptAndLetGo()
{
	{
		StayAwake awake;
		awake.keep(false);
		CHECK_EQ(held.load(), 0);
		awake.keep(true);
		awake.keep(true);
		CHECK_EQ(held.load(), 1);
		awake.keep(false);
		CHECK(letGo());
		awake.keep(true);
		CHECK_EQ(held.load(), 1);
	}
	CHECK(letGo()); // and as the app closes
}

} // namespace

ORBISLINK_TEST(the_pc_is_kept_awake_only_while_asked)
{
	onADesktop<Kde>("org.freedesktop.PowerManagement.Inhibit", "/org/freedesktop/PowerManagement/Inhibit", isKeptAndLetGo);
	onADesktop<Gnome>("org.gnome.SessionManager", "/org/gnome/SessionManager", isKeptAndLetGo);
	CHECK_EQ(flags.load(), 4); // against sleep only: the screen may turn off
	StayAwake nobody;
	nobody.keep(true);
	nobody.keep(false);
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	return orbislink_test::runAll();
}

#include "test_stay_awake.moc"
