// SPDX-License-Identifier: AGPL-3.0-or-later

#include "orbislink/qt/nova_console_controller.h"

#ifdef ORBISLINK_HAS_NOVA
#include "orbislink/common/log.h"
#include "orbislink/nova/nova_credentials.h"
#include "orbislink/nova/nova_installer.h"
#include "orbislink/nova/nova_link.h"
#include "orbislink/qt/translate_message.h"

#include <chrono>
#include <thread>
#endif

#include <QTimer>

namespace orbislink {

#ifdef ORBISLINK_HAS_NOVA
namespace {

NovaDeviceCredential credentialOf(const QString &consoleId, const QString &address)
{
	return NovaCredentialStore(NovaCredentialStore::defaultPath()).load(consoleId.toStdString(), address.toStdString());
}

QString stateOf(const NovaInstall &install)
{
	switch(install.state)
	{
	case NovaInstall::State::Waiting: return QStringLiteral("waiting");
	case NovaInstall::State::Installing: return QStringLiteral("installing");
	case NovaInstall::State::Installed: return QStringLiteral("installed");
	case NovaInstall::State::Failed: return QStringLiteral("failed");
	case NovaInstall::State::Cancelled: return QStringLiteral("cancelled");
	case NovaInstall::State::Handed: break;
	}
	return QStringLiteral("handed");
}

QVariantMap rowOf(const NovaInstall &install)
{
	const QString path = QString::fromStdString(install.path);
	return { { QStringLiteral("id"), QString::fromStdString(install.id) },
		{ QStringLiteral("title"), install.title.empty() ? path.section(QLatin1Char('/'), -1) : QString::fromStdString(install.title) },
		{ QStringLiteral("size"), static_cast<qint64>(install.size) },
		{ QStringLiteral("state"), stateOf(install) },
		{ QStringLiteral("percent"), install.progress < 0 ? -1 : static_cast<int>(install.progress * 100) },
		{ QStringLiteral("by"), QString::fromStdString(install.addedBy) },
		{ QStringLiteral("why"), install.state == NovaInstall::State::Failed ? translateMessage(novaInstallProblem(install)) : QString() } };
}

// Why NOVA did not do it, by the protocol's code; what it said is in the log.
QString refused(const NovaLinkResult &result)
{
	logWarning("NOVA Bridge: " + result.code + (result.message.empty() ? "" : ": " + result.message));
	if(result.code == "TRANSPORT_ERROR" || result.code == "DEADLINE_EXCEEDED" || result.code == "SESSION_EXPIRED")
		return NovaConsoleController::tr("NOVA's answer did not come, so it is not known whether this was done: look before you try again.");
	if(result.code == "RATE_LIMITED")
		return NovaConsoleController::tr("NOVA asks to wait a little: try again in a minute.");
	if(result.code == "CONFLICT")
		return NovaConsoleController::tr("NOVA is busy with something on the console, or is already turning it off: try again once it is done.");
	return NovaConsoleController::tr("NOVA refused it. What it said is in Log and diagnostics.");
}

} // namespace
#endif

NovaConsoleController::NovaConsoleController(Host host, QObject *parent)
	: QObject(parent), host_(std::move(host)), installsTimer_(new QTimer(this))
{
	connect(installsTimer_, &QTimer::timeout, this, &NovaConsoleController::tickInstalls);
}

NovaConsoleController::~NovaConsoleController()
{
	lifeline_->cut();
	stopInstalls();
}

void NovaConsoleController::watchInstalls(const QString &consoleId, const QString &address, int port)
{
#ifdef ORBISLINK_HAS_NOVA
	if(port <= 0 || port > 65535 || address.isEmpty()
		|| (installsTimer_->isActive() && installsId_ == consoleId && installsAddress_ == address && installsPort_ == port))
		return;
	const bool same = installsAddress_ == address;
	stopInstalls();
	if(!same)
	{
		installs_.clear();
		installsNote_.clear();
		paused_ = false;
	}
	known_ = false;
	installsId_ = consoleId;
	installsAddress_ = address;
	installsPort_ = port;
	missed_ = 0;
	installsTimer_->start(host_.installsEveryMs);
	emit installsChanged();
	QMetaObject::invokeMethod(this, &NovaConsoleController::tickInstalls, Qt::QueuedConnection);
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(port)
#endif
}

void NovaConsoleController::stopInstalls()
{
	installsTimer_->stop();
	reading_ = acting_ = false;
	actions_.clear();
	++installsGeneration_; // one still being read is answered into the void
#ifdef ORBISLINK_HAS_NOVA
	if(installsLink_) // closed on no one's thread: it may be waiting for an answer
		std::thread([link = std::move(installsLink_)]() mutable { link.reset(); }).detach();
#endif
	installsLink_.reset();
}

void NovaConsoleController::queueAction(const QString &action, const QString &id)
{
	if(!installsTimer_->isActive())
		return;
	actions_ << qMakePair(action, id);
	installsNote_.clear();
	emit installsChanged();
	tickInstalls();
}

void NovaConsoleController::tickInstalls()
{
#ifdef ORBISLINK_HAS_NOVA
	if(reading_ || !installsTimer_->isActive())
		return;
	NovaQueueAction action = NovaQueueAction::List;
	QString id;
	if((acting_ = !actions_.isEmpty()))
	{
		const QPair<QString, QString> wanted = actions_.takeFirst();
		id = wanted.second;
		action = wanted.first == QLatin1String("cancel") ? NovaQueueAction::Cancel
			: wanted.first == QLatin1String("pause")     ? NovaQueueAction::Pause
			: wanted.first == QLatin1String("resume")    ? NovaQueueAction::Resume
			: wanted.first == QLatin1String("clear")     ? NovaQueueAction::Clear
														 : NovaQueueAction::List;
	}
	reading_ = true;
	if(!installsLink_)
		installsLink_ = std::make_shared<NovaLink>();
	std::thread([this, life = lifeline_, link = installsLink_, generation = installsGeneration_, action, id = id.toStdString(),
					host = installsAddress_.toStdString(), port = installsPort_, saved = credentialOf(installsId_, installsAddress_),
					known = host_.identity ? host_.identity(installsId_, installsAddress_) : provider::NovaIdentity()]() {
		NovaInstalls told;
		const NovaLinkResult result = link->installs(host, static_cast<uint16_t>(port), saved, known, action, id, &told);
		life->post([this, generation, action, result, told]() {
			if(generation != installsGeneration_)
				return;
			reading_ = acting_ = false;
			if(result.ok)
			{
				installs_.clear();
				for(const NovaInstall &install : told.rows)
					installs_ << rowOf(install);
				paused_ = told.paused;
				known_ = true;
				missed_ = 0;
			}
			else
			{
				if(action != NovaQueueAction::List)
					installsNote_ = refused(result);
				// What it said stays for two readings that did not come, and then it is old.
				known_ = known_ && ++missed_ < 3;
			}
			emit installsChanged();
			if(!actions_.isEmpty())
				tickInstalls();
		});
	}).detach();
#endif
}

QVariantMap NovaConsoleController::beforePower(const QString &address) const
{
	QString installing;
	const QString blocked = host_.atWork ? host_.atWork(address, &installing) : QString();
	if(installsAddress_ == address && known_)
		for(const QVariant &row : installs_)
			if(row.toMap().value(QStringLiteral("state")) == QLatin1String("installing"))
				installing = row.toMap().value(QStringLiteral("title")).toString();
	return { { QStringLiteral("blocked"), blocked }, { QStringLiteral("installing"), installing } };
}

void NovaConsoleController::sayPower(const QString &message, bool failed, bool busy)
{
	powerMessage_ = message;
	powerFailed_ = failed;
	powerBusy_ = busy;
	emit powerChanged();
}

void NovaConsoleController::power(const QString &consoleId, const QString &address, int port, bool restart)
{
#ifdef ORBISLINK_HAS_NOVA
	if(powerBusy_ || address.isEmpty() || port <= 0 || port > 65535)
		return;
	powerAddress_ = address;
	if(const QString blocked = beforePower(address).value(QStringLiteral("blocked")).toString(); !blocked.isEmpty())
		return sayPower(blocked, true, false);
	sayPower(restart ? tr("Asking the console to restart…") : tr("Asking the console to turn off…"), false, true);
	if(host_.endStreams)
		host_.endStreams(address);
	std::thread([life = lifeline_, this, host = address.toStdString(), port, restart, saved = credentialOf(consoleId, address),
					known = host_.identity ? host_.identity(consoleId, address) : provider::NovaIdentity(), state = host_.state,
					answers = host_.answers, every = host_.lookEveryMs, offWithin = host_.offWithinMs, backWithin = host_.backWithinMs]() {
		const auto say = [&](const QString &message, bool failed, bool busy) {
			life->post([this, message, failed, busy]() { sayPower(message, failed, busy); });
		};
		const NovaLinkResult asked =
			NovaLink().power(host, static_cast<uint16_t>(port), saved, known, restart ? NovaPower::Restart : NovaPower::TurnOff);
		if(!asked.ok)
			return say(refused(asked), true, false);
		say(restart ? tr("NOVA is restarting the console. Waiting for it to stop answering…")
					: tr("NOVA is turning the console off. Waiting for it to stop answering…"), false, true);
		// From here on only what the network shows: that it was asked is not that it was done.
		const auto now = []() { return std::chrono::steady_clock::now(); };
		const auto wait = [&]() {
			std::this_thread::sleep_for(std::chrono::milliseconds(every));
			return life->alive();
		};
		const auto asleep = now() + std::chrono::milliseconds(offWithin);
		QString last;
		for(int silent = 0; silent < 2;)
		{
			if(!wait())
				return;
			silent = answers(host, port) || (last = state(host)) == QLatin1String("ready") ? 0 : silent + 1;
			if(silent < 2 && now() > asleep)
				return say(tr("The console still answers after a minute: look at what its screen says."), true, false);
		}
		if(!restart)
			return say(last == QLatin1String("standby") ? tr("The console is in rest mode.")
														: tr("The console no longer answers: it is off, or about to be."), false, false);
		say(tr("The console no longer answers. Waiting for it to come back…"), false, true);
		const auto back = now() + std::chrono::milliseconds(backWithin);
		while(state(host) != QLatin1String("ready"))
			if(!wait())
				return;
			else if(now() > back)
				return say(tr("The console was not seen coming back yet: look at it. If it is on, run the jailbreak again."), true, false);
		say(tr("The console is back on. Run the jailbreak again, and then Reconnect here."), false, false);
	}).detach();
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(port)
	Q_UNUSED(restart)
#endif
}

} // namespace orbislink
