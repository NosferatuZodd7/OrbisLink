// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/diagnostics.h"

#include "orbislink/common/log.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/archive_tool.h"
#include "orbislink/qt/converter_tool.h"
#include "orbislink/qt/window_chrome.h"
#include "orbislink/settings/settings_store.h"

#ifdef ORBISLINK_HAS_STREAM
#include "orbislink/stream/credentials.h"
#include "orbislink/stream/stream_trace.h"
#endif

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QLibraryInfo>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTextStream>
#include <QUrl>

namespace orbislink {

namespace {

void heading(QTextStream &out, const QString &message)
{
	out << "\n" << message << "\n" << QString(message.size(), QLatin1Char('-')) << "\n";
}

QString sim(bool value) { return value ? QStringLiteral("yes") : QStringLiteral("no"); }

} // namespace

QString Diagnostics::suggestedFileName(bool redacted)
{
	return (redacted ? QStringLiteral("orbislink-report-redacted-%1.txt") : QStringLiteral("orbislink-diagnostics-%1.txt"))
		.arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
}

QString Diagnostics::redactedReport(AppController *app)
{
	std::vector<std::string> names;
	const auto add = [&names](const QString &name) {
		if(name.trimmed().size() >= 2)
			names.push_back(name.trimmed().toStdString());
	};
	add(QDir::home().dirName());
	add(qEnvironmentVariable("USER"));
	add(qEnvironmentVariable("USERNAME"));
	add(QSysInfo::machineHostName());
	if(app)
	{
		const Settings settings = app->settings();
		for(const ConsoleEntry &console : settings.consoles)
			add(QString::fromStdString(console.name));
		for(const SavedAccount &account : settings.accounts)
			add(QString::fromStdString(account.label));
	}
#ifdef ORBISLINK_HAS_STREAM
	for(const StreamCredentials &credential : CredentialStore(CredentialStore::defaultPath()).all())
		add(QString::fromStdString(credential.nickname));
#endif
	return QStringLiteral("OrbisLink report to share: addresses, MAC addresses, ids and the names this app knows are "
						  "replaced by [ip], [mac], [id], [user] and [name]. Read it before you send it.\n")
		+ QString::fromStdString(redactForSharing(report(app).toStdString(), names));
}

QString Diagnostics::report(AppController *app)
{
	QString message;
	QTextStream out(&message);

	out << "OrbisLink diagnostics\n";
	out << "=====================\n";
	out << "Generated at " << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";

	heading(out, "Versions");
	out << "OrbisLink        " << (app ? app->version() : QStringLiteral("?")) << "\n";
	out << "Qt               " << qVersion() << " (built with " << QT_VERSION_STR << ")\n";
	out << "System           " << QSysInfo::prettyProductName() << " ("
		<< QSysInfo::currentCpuArchitecture() << ")\n";
	out << "Kernel           " << QSysInfo::kernelType() << " " << QSysInfo::kernelVersion()
		<< "\n";
	out << "Qt platform      " << QGuiApplication::platformName() << "\n";
	out << "Title bar        " << WindowChrome::summary() << "\n";
	out << "Privileges       "
		<< (WindowChrome::runningElevated()
				? "ADMINISTRATOR — drag and drop does not work like this"
				: "normal")
		<< "\n";
#ifdef ORBISLINK_HAS_STREAM
	out << "Remote Play      built in\n";
#else
	out << "Remote Play      NOT built into this version\n";
#endif

	heading(out, "Network");
	const std::vector<LocalInterface> interfaces = localInterfaces();
	if(interfaces.empty())
	{
		out << "No network interface found.\n";
	}
	else
	{
		for(const LocalInterface &interface : interfaces)
		{
			out << "  " << QString::fromStdString(interface.name) << "  "
				<< QString::fromStdString(interface.address) << "  mask "
				<< QString::fromStdString(interface.netmask)
				<< (interface.loopback ? "  (loopback)" : "") << "\n";
		}
	}

	if(app)
	{
		heading(out, "Console and services");
		out << "Name             " << app->consoleName() << "\n";
		out << "Address          " << app->consoleAddress() << "\n";
		out << "Kind, firmware   " << (app->installsFromConsole() ? "PS5" : "PS4") << ", "
			<< (app->consoleFirmware().isEmpty() ? QStringLiteral("unknown") : app->consoleFirmware()) << "\n";
		out << "Remote Play      " << app->remotePlayState();
		if(!app->remotePlayHint().isEmpty())
			out << "  — " << app->remotePlayHint();
		out << "\n";
		out << "FTP              " << app->ftpState() << " (port " << app->activeFtpPort() << ")";
		if(!app->ftpHint().isEmpty())
			out << "  — " << app->ftpHint();
		out << "\n";
		// The set port did not greet as FTP: what each usual FTP port said.
		const QString search = app->ftpSearchReport();
		if(!search.isEmpty())
			out << "FTP ports asked\n" << search;
		out << "Installer        " << app->installerState();
		if(!app->installerHint().isEmpty())
			out << "  — " << app->installerHint();
		out << "\n";
		out << "HTTP server      " << app->httpServerAddress() << "\n";
		// PS5 packages: what prepares them to start, and what makes them.
		out << "Titan Core       "
			<< (app->titanCoreReport().isEmpty() ? QStringLiteral("not asked (it is, after a PS5 package installs)")
												 : app->titanCoreReport())
			<< "\n";
		const auto orNone = [](const QString &path) { return path.isEmpty() ? QStringLiteral("none") : path; };
		const QString own = QDir(ConverterTool::ownFolder()).entryList(QDir::Dirs | QDir::NoDotAndDotDot).join(QStringLiteral(", "));
		out << "PS5 converter    chosen: " << orNone(QString::fromStdString(app->settings().packwrightPath)) << "; ps5upload's downloaded: "
			<< orNone(own) << "; Packwright: " << orNone(ConverterTool::findPackwright({})) << "\n";
		const QString sevenZip = ArchiveTool::find();
		out << "7-Zip            " << (!sevenZip.isEmpty() ? sevenZip : QStringLiteral("not found")) << "\n";

		heading(out, "Settings");
		// Only what helps diagnose. The Account ID and the keys are left
		// out on purpose.
		const QVariantMap settings = app->settingsMap();
		static const QStringList secrets { QStringLiteral("streamAccountId"),
			QStringLiteral("accountId") };
		for(auto it = settings.constBegin(); it != settings.constEnd(); ++it)
		{
			if(secrets.contains(it.key()))
				continue;
			out << "  " << it.key().leftJustified(34) << it.value().toString() << "\n";
		}
	}

	// What the console's activator leaves open, when it was read.
	if(app && app->consoleSafety().value(QStringLiteral("state")).toString() == QLatin1String("done"))
	{
		const QVariantMap safety = app->consoleSafety();
		heading(out, "Console safety");
		out << "Activator        " << safety.value(QStringLiteral("activator")).toString() << " "
			<< safety.value(QStringLiteral("version")).toString() << "\n";
		if(!safety.value(QStringLiteral("note")).toString().isEmpty())
			out << "Note             " << safety.value(QStringLiteral("note")).toString() << "\n";
		for(const QVariant &entry : safety.value(QStringLiteral("services")).toList())
		{
			const QVariantMap service = entry.toMap();
			out << "  " << service.value(QStringLiteral("name")).toString().leftJustified(20)
				<< QString::number(service.value(QStringLiteral("port")).toInt()).leftJustified(7)
				<< (service.value(QStringLiteral("enabled")).toBool() ? "on" : "off")
				<< (service.value(QStringLiteral("alwaysOn")).toBool() ? " (always)" : "")
				<< (service.value(QStringLiteral("fromDefault")).toBool() ? " (default)" : "")
				<< (service.value(QStringLiteral("warn")).toBool() ? "  WARNING" : "") << "\n";
		}
		const QVariantMap shadowMount = safety.value(QStringLiteral("shadowMount")).toMap();
		if(!shadowMount.isEmpty())
			out << "ShadowMountPlus  " << shadowMount.value(QStringLiteral("text")).toString() << "\n";
	}

	// Drag and drop is in every build, Remote Play or not.
	if(app)
	{
		heading(out, "Drag and drop");
		out << app->dragSummary() << "\n";
	}

#ifdef ORBISLINK_HAS_STREAM
	heading(out, "Remote Play — video");
	if(app && !app->videoProbe().isEmpty())
		out << app->videoProbe();
	else
		out << "(no information)\n";

	heading(out, "Remote Play — sound path");
	if(app && !app->audioProbe().isEmpty())
		out << app->audioProbe();
	else
		out << "(no information)\n";

	heading(out, "Remote Play — last attempt");
	out << QString::fromStdString(StreamTrace::instance().summary());

	heading(out, "Registered consoles");
	const CredentialStore store(CredentialStore::defaultPath());
	const std::vector<StreamCredentials> registeredOnes = store.all();
	if(registeredOnes.empty())
	{
		out << "None. Without registration there is no Remote Play.\n";
	}
	else
	{
		for(const StreamCredentials &credential : registeredOnes)
		{
			// The keys do not go in here. What matters is knowing that
			// they exist and have the right size.
			out << "  " << QString::fromStdString(credential.nickname) << "  host-id "
				<< QString::fromStdString(credential.hostId) << "  target " << credential.target
				<< "  ps5 " << sim(credential.ps5) << "  regist key "
				<< credential.registKey.size() << " characters"
				<< "  rp_key " << credential.rpKeyHex.size() << " characters\n";
		}
	}
#endif

	heading(out, "Files");
	out << "Settings         " << QString::fromStdString(SettingsStore::defaultSettingsPath())
		<< "\n";
	out << "Log              " << QString::fromStdString(SettingsStore::defaultLogPath()) << "\n";
	out << "Data folder      " << QString::fromStdString(SettingsStore::defaultDirectory())
		<< "\n";

	heading(out, "Log (last lines)");
	const std::vector<std::string> lines = Logger::instance().recent();
	if(lines.empty())
	{
		out << "(empty)\n";
	}
	else
	{
		for(const std::string &line : lines)
			out << QString::fromStdString(line) << "\n";
	}

	out << "\n-- end of diagnostics --\n";
	return message;
}

QString Diagnostics::write(AppController *app, const QString &directory, QString *error, bool redacted)
{
	QString folder = directory;
	if(folder.startsWith(QStringLiteral("file:")))
		folder = QUrl(folder).toLocalFile();
	if(folder.trimmed().isEmpty())
	{
		folder = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
		if(folder.isEmpty() || !QDir(folder).exists())
			folder = QDir::homePath();
	}
	QDir().mkpath(folder);

	const QString path = QDir(folder).filePath(suggestedFileName(redacted));
	QFile file(path);
	if(!file.open(QIODevice::WriteOnly | QIODevice::Text))
	{
		if(error)
			*error = file.errorString();
		return {};
	}
	QTextStream out(&file);
	out.setEncoding(QStringConverter::Utf8);
	out << (redacted ? redactedReport(app) : report(app));
	file.close();
	logInfo("Diagnostics exported to " + path.toStdString());
	return path;
}

} // namespace orbislink
