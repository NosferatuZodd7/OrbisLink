// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/stay_awake.h"

#include "orbislink/common/log.h"

#ifdef ORBISLINK_HAS_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QString>
#endif

#ifdef _WIN32
#include <windows.h>
#endif

namespace orbislink {

#ifdef ORBISLINK_HAS_DBUS
namespace {

struct Service
{
	const char *name, *path, *release;
};
// KDE, Xfce, MATE and others; then GNOME, whose 4 is "do not suspend".
const Service kServices[] = {
	{ "org.freedesktop.PowerManagement.Inhibit", "/org/freedesktop/PowerManagement/Inhibit", "UnInhibit" },
	{ "org.gnome.SessionManager", "/org/gnome/SessionManager", "Uninhibit" },
};

QDBusMessage callTo(int which, const char *method)
{
	const Service &service = kServices[which];
	return QDBusMessage::createMethodCall(QLatin1String(service.name), QLatin1String(service.path),
		QLatin1String(service.name), QLatin1String(method));
}

} // namespace
#endif

void StayAwake::keep(bool awake)
{
	if(awake == kept_)
		return;
	kept_ = awake;
#ifdef _WIN32
	if(SetThreadExecutionState(awake ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED : ES_CONTINUOUS) == 0)
		logWarning("Windows did not take the request about sleeping.");
#elif defined(ORBISLINK_HAS_DBUS)
	QDBusConnection bus = QDBusConnection::sessionBus();
	if(!awake)
	{
		if(asked_ >= 0)
			bus.send(callTo(asked_, kServices[asked_].release) << cookie_);
		asked_ = -1;
		return;
	}
	for(int which = 0; which < 2 && asked_ < 0; ++which)
	{
		QDBusMessage call = callTo(which, "Inhibit");
		call << QStringLiteral("OrbisLink");
		if(which == 1)
			call << 0u; // no window
		call << QStringLiteral("Files are being copied, converted or installed");
		if(which == 1)
			call << 4u;
		const QDBusMessage reply = bus.call(call, QDBus::Block, 1000);
		if(reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
			continue;
		asked_ = which;
		cookie_ = reply.arguments().first().toUInt();
	}
	if(asked_ < 0)
		logInfo("The desktop takes no request to keep the PC awake.");
#endif
}

} // namespace orbislink
