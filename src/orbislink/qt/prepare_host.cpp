// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/prepare_host.h"

#include "orbislink/qt/app_controller.h"
#include "orbislink/qt/nova_controller.h"
#ifdef ORBISLINK_HAS_STREAM
#include "orbislink/qt/stream_controller.h"
#endif

#include <algorithm>

namespace orbislink {

namespace {

const ConsoleEntry *inUse(const AppController *app)
{
	for(const ConsoleEntry &console : app->settings().consoles)
		if(console.address == app->settings().consoleAddress)
			return &console;
	return nullptr;
}

QString hostIdOf(const ConsoleEntry *console) { return console ? QString::fromStdString(console->hostId) : QString(); }

#ifdef ORBISLINK_HAS_STREAM
// Remote Play follows the console in use, but for a session that holds another.
void streamFacts(const AppController *app, const StreamController *stream, PrepareFacts *facts)
{
	facts->streamBuilt = true;
	if(stream->address() == app->consoleAddress())
	{
		facts->registered = stream->registered();
		const QString state = stream->consoleState();
		facts->seen = state == QLatin1String("ready") ? PrepareFacts::Seen::On
			: state == QLatin1String("standby")       ? PrepareFacts::Seen::Rest
			: state == QLatin1String("offline")       ? PrepareFacts::Seen::Silent
													  : PrepareFacts::Seen::Unknown;
		return;
	}
	const QString id = hostIdOf(inUse(app));
	const QVariantList all = stream->registrations();
	facts->registered = !id.isEmpty() && std::any_of(all.cbegin(), all.cend(), [&id](const QVariant &one) {
		return one.toMap().value(QStringLiteral("hostId")).toString().compare(id, Qt::CaseInsensitive) == 0;
	});
	facts->sessionElsewhere = stream->holdsConsole();
}
#endif

} // namespace

PrepareController::Host prepareHost(AppController *app, NovaController *nova, StreamController *stream)
{
	struct Last
	{
		QString address;
		bool ftp = false, installs = false;
	};
	PrepareController::Host host;
	host.facts = [app, nova, stream, last = std::make_shared<Last>()]() {
		PrepareFacts facts;
		const ConsoleEntry *console = inUse(app);
		facts.chosen = console != nullptr;
		facts.novaBuilt = NovaController::built();
#ifdef ORBISLINK_HAS_STREAM
		if(stream)
			streamFacts(app, stream, &facts);
#else
		Q_UNUSED(stream)
#endif
		if(!console)
			return facts;
		const QString address = app->consoleAddress(), id = hostIdOf(console);
		const QVariantMap details = app->consoleStatusDetails();
		const provider::Jailbreak runs = app->jailbreakAt(address);
		const provider::ConsoleSaid said = provider::consoleSaid(console->address);
		facts.kind = said.sure ? said.kind
			: !console->type.empty() ? console->type
			: runs.name == "GoldHEN" ? "ps4"
			: runs.name == "etaHEN" || runs.name == "OnionHEN" ? "ps5" // nexHEN runs on both
															   : "";
		facts.kindByPerson = !console->type.empty() && console->hostId.empty() && !said.sure;
		facts.goldHen = said.kind == "ps4";
		const QString ftpState = app->ftpState();
		facts.checked = ftpState != QLatin1String("unknown") && ftpState != QLatin1String("checking");
		if(facts.checked)
			*last = { address, app->canUseFtp(), app->canInstallDirectly() };
		// Being asked again, every few seconds: what it said last stands until it answers.
		facts.checked = last->address == address;
		facts.ftp = facts.checked && last->ftp;
		facts.installs = facts.checked && last->installs;
		facts.installerPort = app->activeInstallerPort();
		const int novaPort = details.value(QStringLiteral("novaPort")).toInt();
		facts.jailbreakName = runs.name;
		facts.nexHenFolder = std::find(runs.folders.begin(), runs.folders.end(), "nexHEN") != runs.folders.end();
		facts.jailbreak = facts.ftp || facts.installs || novaPort > 0 || app->jailbreaks().contains(address);
		if(!facts.novaBuilt)
			return facts;
		const QVariantMap panel = nova->panel(id, address, novaPort, details.value(QStringLiteral("novaRelease")).toString(),
			details.value(QStringLiteral("novaVersion")).toString(), details.value(QStringLiteral("novaReplaceable")).toBool());
		facts.novaState = panel.value(QStringLiteral("state")).toString().toStdString();
		facts.novaAction = panel.value(QStringLiteral("action")).toString().toStdString();
		facts.novaReplaces = !panel.value(QStringLiteral("restartFirst")).toBool();
		// A login outlives the console that was turned off: nothing tells it.
		const bool gone = facts.checked && !facts.jailbreak;
		if(gone && facts.novaState == "on")
			facts.novaState = "silent";
		if(nova->sessionAddress() == address && !gone)
			facts.registerState = nova->registerState().toStdString();
		facts.registerWaits = nova->registerWaits(id, address);
		facts.registerRefused = nova->registerRefused(id, address);
		return facts;
	};
	host.console = [app, nova]() {
		PrepareController::Console shown;
		const ConsoleEntry *console = inUse(app);
		if(!console)
			return shown;
		const QVariantMap details = app->consoleStatusDetails();
		const QVariantMap via = details.value(QStringLiteral("installVia")).toMap();
		shown.id = hostIdOf(console);
		shown.address = app->consoleAddress();
		shown.name = console->name.empty() ? shown.address : QString::fromStdString(console->name);
		shown.firmware = app->consoleFirmware();
		shown.jailbreakVersion = QString::fromStdString(app->jailbreakAt(shown.address).version);
		shown.installVia = via.value(QStringLiteral("name")).toString();
		shown.installPort = via.value(QStringLiteral("port")).toInt();
		if(shown.installPort <= 0)
			shown.installPort = app->activeInstallerPort();
		shown.ftpPort = details.value(QStringLiteral("ftpPort")).toInt();
		if(shown.ftpPort <= 0)
			shown.ftpPort = app->activeFtpPort();
		shown.novaPort = details.value(QStringLiteral("novaPort")).toInt();
		shown.novaVersion = nova->sessionAddress() == shown.address ? nova->bridgeVersion() : QString();
		shown.novaMessage = nova->saidOf(shown.id, shown.address) ? nova->message() : QString();
		return shown;
	};
	host.ways = [app](bool installer) { return installer ? app->installerWays() : app->ftpWays(); };
	host.identity = [app, nova]() { return nova->identityOf(hostIdOf(inUse(app)), app->consoleAddress()); };
#ifdef ORBISLINK_HAS_STREAM
	host.registerConsole = [app, stream](const std::string &pin, const std::string &accountId) {
		if(!stream || stream->registering() || stream->address() != app->consoleAddress())
			return false;
		stream->registerConsole(pin, accountId, false);
		return true;
	};
	host.cancelRegistering = [stream]() {
		if(stream)
			stream->cancelRegistration();
	};
#else
	host.registerConsole = [](const std::string &, const std::string &) { return false; };
	host.cancelRegistering = []() {};
#endif
	return host;
}

} // namespace orbislink
