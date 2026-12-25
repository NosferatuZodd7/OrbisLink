// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/confirm_selftest.h"

#include "orbislink/common/log.h"
#include "orbislink/qt/app_controller.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <cstdio>

namespace orbislink::confirmselftest {
namespace {

void say(const QString &line)
{
	fputs((line + QLatin1Char('\n')).toUtf8().constData(), stdout);
	fflush(stdout);
}

// Counts the dialog's confirmed(var) signal.
class Counter : public QObject
{
	Q_OBJECT
public:
	using QObject::QObject;
	int count = 0;
public slots:
	void hit(const QVariant &) { ++count; }
};

void settle()
{
	for(int i = 0; i < 20; ++i)
		QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

// A payload of this PC, from the Payloads page and from the library: the
// warning shows whatever the file's name, which never turns the button off.
void payloadFromThisPc(QObject *root)
{
	QObject *send = root->findChild<QObject *>(QStringLiteral("pcPayloadDialog"));
	QObject *run = root->findChild<QObject *>(QStringLiteral("runPayloadDialog"));
	QObject *warning = send ? send->findChild<QObject *>(QStringLiteral("pcPayloadWarning")) : nullptr;
	QObject *button = send ? send->findChild<QObject *>(QStringLiteral("pcPayloadSend")) : nullptr;
	QObject *runButton = run ? run->findChild<QObject *>(QStringLiteral("confirmAccept")) : nullptr;
	if(!warning || !button || !runButton)
	{
		say(QStringLiteral("Payload from this PC: missing"));
		return;
	}
	const auto on = [](QObject *item) { return QLatin1String(item->property("enabled").toBool() ? "on" : "off"); };
	QMetaObject::invokeMethod(send, "open");
	for(const char *file : { "", "Relapse.js", "y2jb.lua", "byepervisor.elf", "umtx.jar", "payload.bin" })
	{
		send->setProperty("file", *file ? QStringLiteral("file:///home/PlayerOne/") + QLatin1String(file) : QString());
		settle();
		say(QStringLiteral("Payload from this PC \"%1\": %2, Send %3").arg(QLatin1String(file),
			warning->property("visible").toBool() ? warning->property("text").toString() : QStringLiteral("no warning"),
			on(button)));
	}
	QMetaObject::invokeMethod(send, "close");
	// The library's button asks first: nothing is sent by it.
	QMetaObject::invokeMethod(run->parent(), "run", Q_ARG(QVariant, QStringLiteral("runPayload")), Q_ARG(QVariant, -1));
	settle();
	say(QStringLiteral("Payload from the library: %1, Run %2").arg(run->property("visible").toBool()
			? run->property("warning").toString() : QStringLiteral("not asked"), on(runButton)));
	QMetaObject::invokeMethod(run, "close");
	settle();
}

// The first download of a tool of the library: its question opens and says
// where it comes from, which version and its licence.
void firstDownload(QObject *root)
{
	QObject *consent = root->findChild<QObject *>(QStringLiteral("fetchConsent"));
	if(!consent)
	{
		say(QStringLiteral("First download: missing"));
		return;
	}
	const QString origin = QStringLiteral("https://github.com/etaHEN/etaHEN");
	const QVariantMap tool { { QStringLiteral("name"), QStringLiteral("etaHEN") },
		{ QStringLiteral("version"), QStringLiteral("2.5B") }, { QStringLiteral("tag"), QStringLiteral("2.5B") },
		{ QStringLiteral("origin"), origin }, { QStringLiteral("licence"), QStringLiteral("GPL-3.0") } };
	QMetaObject::invokeMethod(consent, "ask", Q_ARG(QVariant, tool), Q_ARG(QVariant, QString()));
	settle();
	const QString body = consent->property("body").toString();
	say(QStringLiteral("First download of etaHEN: %1, its origin, version and licence %2")
			.arg(QLatin1String(consent->property("visible").toBool() ? "asked" : "not asked"),
				QLatin1String(body.contains(origin) && body.contains(QStringLiteral("2.5B"))
						&& body.contains(QStringLiteral("GPL-3.0")) ? "said" : "not said")));
	QMetaObject::invokeMethod(consent, "close");
	settle();
}

} // namespace

void run(QQmlApplicationEngine &engine)
{
	QObject *dialog = nullptr;
	QQuickWindow *window = nullptr;
	for(QObject *root : engine.rootObjects())
		if(!dialog)
		{
			dialog = root->findChild<QObject *>(QStringLiteral("storeRemoveConfirm"));
			window = qobject_cast<QQuickWindow *>(root);
		}
	if(!dialog || !window)
	{
		say(QStringLiteral("Confirm dialog: missing"));
		return;
	}
	QObject *cancel = dialog->findChild<QObject *>(QStringLiteral("confirmCancel"));
	QObject *accept = dialog->findChild<QObject *>(QStringLiteral("confirmAccept"));
	QObject *consent = dialog->findChild<QObject *>(QStringLiteral("confirmConsent"));
	if(!cancel || !accept || !consent)
	{
		say(QStringLiteral("Confirm dialog: buttons missing"));
		return;
	}
	Counter counter;
	QObject::connect(dialog, SIGNAL(confirmed(QVariant)), &counter, SLOT(hit(QVariant)));
	const auto visible = [dialog]() { return dialog->property("visible").toBool(); };

	dialog->setProperty("payload", QStringLiteral("PPSA00000"));
	QMetaObject::invokeMethod(dialog, "open");
	settle();
	say(QStringLiteral("Confirm dialog: %1, focus on %2")
			.arg(QLatin1String(visible() ? "open" : "closed"),
				QLatin1String(cancel->property("activeFocus").toBool() ? "Cancel" : "another control")));
	// A copy to another console waits for this before it changes the one in use.
	const bool notedOpen = AppController::windowOpen();

	QKeyEvent press(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
	QKeyEvent release(QEvent::KeyRelease, Qt::Key_Escape, Qt::NoModifier);
	QCoreApplication::sendEvent(window, &press);
	QCoreApplication::sendEvent(window, &release);
	settle();
	say(QStringLiteral("Confirm dialog after Esc: %1, %2 confirmed")
			.arg(QLatin1String(visible() ? "open" : "closed"))
			.arg(counter.count));

	say(QStringLiteral("Confirm dialog noted by the app: %1 while open, %2 once closed")
			.arg(QLatin1String(notedOpen ? "yes" : "no"), QLatin1String(AppController::windowOpen() ? "yes" : "no")));

	// Enter on the focused Cancel cancels too.
	QMetaObject::invokeMethod(dialog, "open");
	settle();
	QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
	QCoreApplication::sendEvent(window, &enter);
	settle();
	say(QStringLiteral("Confirm dialog after Enter on Cancel: %1, %2 confirmed")
			.arg(QLatin1String(visible() ? "open" : "closed"))
			.arg(counter.count));

	QMetaObject::invokeMethod(dialog, "open");
	settle();
	QMetaObject::invokeMethod(accept, "clicked");
	settle();
	say(QStringLiteral("Confirm dialog after Confirm: %1, %2 confirmed")
			.arg(QLatin1String(visible() ? "open" : "closed"))
			.arg(counter.count));

	dialog->setProperty("checkText", QStringLiteral("I have a backup"));
	QMetaObject::invokeMethod(dialog, "open");
	settle();
	const bool offBefore = !accept->property("enabled").toBool();
	consent->setProperty("checked", true);
	settle();
	const bool onAfter = accept->property("enabled").toBool();
	say(QStringLiteral("Confirm dialog consent: %1")
			.arg(QLatin1String(offBefore && onAfter ? "off until ticked" : "not enforced")));
	QMetaObject::invokeMethod(dialog, "close");
	dialog->setProperty("checkText", QString());
	settle();

	// Whatever the window does, the store's C++ side refuses without `confirmed`.
	QObject *store = engine.rootContext()->contextProperty(QStringLiteral("store")).value<QObject *>();
	if(store)
	{
		QMetaObject::invokeMethod(store, "uninstall", Q_ARG(QString, QStringLiteral("PPSA00000")), Q_ARG(bool, false));
		bool refused = false;
		for(const std::string &line : Logger::instance().recent(20))
			refused = refused || line.find("Store: removal refused") != std::string::npos;
		say(QStringLiteral("Store removal without confirmed: %1").arg(QLatin1String(refused ? "refused" : "not refused")));
	}

	payloadFromThisPc(window);
	firstDownload(window);
}

} // namespace orbislink::confirmselftest

#include "confirm_selftest.moc"
