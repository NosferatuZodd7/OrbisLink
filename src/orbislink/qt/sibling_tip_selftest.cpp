// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/sibling_tip_selftest.h"

#include "orbislink/settings/settings_store.h"

#include <QDesktopServices>
#include <QQmlApplicationEngine>
#include <QUrl>
#include <cstdio>

namespace orbislink::siblingtipselftest {
namespace {

// Stands in for the browser: Qt.openUrlExternally lands here.
class UrlCatcher : public QObject
{
	Q_OBJECT
public:
	using QObject::QObject;
	QStringList urls;
public slots:
	void open(const QUrl &url) { urls << url.toString(); }
};

QObject *find(QQmlApplicationEngine &engine, const char *name)
{
	for(QObject *root : engine.rootObjects())
		if(QObject *found = root->findChild<QObject *>(QLatin1String(name)))
			return found;
	return nullptr;
}

void say(const QString &line)
{
	fputs((line + QLatin1Char('\n')).toUtf8().constData(), stdout);
	fflush(stdout);
}

const char *saved()
{
	Settings settings;
	SettingsStore(SettingsStore::defaultSettingsPath()).load(&settings);
	return settings.showSiblingTip ? "on" : "off";
}

void click(QQmlApplicationEngine &engine, const char *name)
{
	if(QObject *button = find(engine, name))
		QMetaObject::invokeMethod(button, "clicked");
	else
		say(QStringLiteral("Sibling tip: %1 missing").arg(QLatin1String(name)));
}

void steps(QQmlApplicationEngine &engine, const UrlCatcher *catcher)
{
	QObject *tip = find(engine, "siblingTip");
	if(!tip)
	{
		say(QStringLiteral("Sibling tip: missing"));
		return;
	}
	const auto state = [tip]() {
		return QLatin1String(tip->property("visible").toBool() ? "shown" : "hidden");
	};
	say(QStringLiteral("Sibling tip: %1").arg(state()));
	if(!tip->property("visible").toBool())
		return;

	click(engine, "siblingTipCard");
	QObject *details = find(engine, "siblingTipDetails");
	say(QStringLiteral("Sibling tip details: %1")
			.arg(QLatin1String(details && details->property("visible").toBool() ? "open" : "closed")));
	click(engine, "siblingTipLink");
	say(QStringLiteral("Sibling tip link: %1").arg(catcher->urls.join(QLatin1Char(' '))));
	click(engine, "siblingTipDontShow");
	say(QStringLiteral("Sibling tip after \"Don't show again\": %1, saved %2")
			.arg(state(), QLatin1String(saved())));

	QObject *toggle = find(engine, "siblingTipSwitch");
	if(toggle)
		toggle->setProperty("checked", true);
	say(QStringLiteral("Sibling tip after the setting: %1, saved %2").arg(state(), QLatin1String(saved())));
	click(engine, "siblingTipClose");
	say(QStringLiteral("Sibling tip after the close button: %1, saved %2").arg(state(), QLatin1String(saved())));
}

} // namespace

void run(QQmlApplicationEngine &engine)
{
	UrlCatcher catcher;
	QDesktopServices::setUrlHandler(QStringLiteral("https"), &catcher, "open");
	QDesktopServices::setUrlHandler(QStringLiteral("http"), &catcher, "open");
	steps(engine, &catcher);
	QDesktopServices::unsetUrlHandler(QStringLiteral("https"));
	QDesktopServices::unsetUrlHandler(QStringLiteral("http"));
}

} // namespace orbislink::siblingtipselftest

#include "sibling_tip_selftest.moc"
