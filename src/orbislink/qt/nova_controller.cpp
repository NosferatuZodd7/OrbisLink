// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/nova_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/nova/nova_credentials.h"

#ifdef ORBISLINK_HAS_NOVA
#include "orbislink/nova/nova_link.h"
#include "orbislink/nova/nova_setup.h"
#include "orbislink/providers/nova_probe.h"
#endif

#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <thread>

namespace orbislink {

namespace {

#ifdef ORBISLINK_HAS_NOVA
// The console cancels a pairing after this many wrong codes (PROTOCOL.md §4.2).
constexpr int kCodeTries = 3;

// What a refusal means for the person, by the protocol's code.
QString explain(const NovaLinkResult &result, bool pairing)
{
	if(result.code == "UNAUTHENTICATED")
		return pairing ? NovaController::tr("That is not the code the NOVA Runtime printed. Type it again.")
					   : NovaController::tr("The console no longer knows this PC: pair it again.");
	if(result.code == "RATE_LIMITED")
	{
		const int seconds = static_cast<int>(std::max<int64_t>(1, (result.retryAfterMs + 999) / 1000));
		return result.retryAfterMs > 0
			? NovaController::tr("Too many wrong tries: the console asks to wait %n second(s) before the next.", "",
				  seconds)
			: NovaController::tr("Too many wrong tries: the console asks to wait before the next.");
	}
	if(result.code == "NOT_FOUND" && pairing)
		return NovaController::tr("The pairing expired on the console. Ask for a new code.");
	// What the bridge or the network said stays in the log; the person gets what to check.
	logWarning("NOVA Bridge: " + result.code + (result.message.empty() ? "" : ": " + result.message));
	if(result.code == "TRANSPORT_ERROR" || result.code == "DEADLINE_EXCEEDED")
		return NovaController::tr("The NOVA Bridge did not answer. Check that the console is on, on the same network, "
								  "and that NOVA is running, then try again.");
	return NovaController::tr("The NOVA Bridge refused it. What it said is in Log and diagnostics.");
}

// Connect NOVA's outcomes, in plain words (the detail goes to the log only).
QString explainSetup(const NovaSetupResult &result, int loaderPort)
{
	switch(result.error)
	{
	case NovaSetupError::None: return QString();
	case NovaSetupError::NotPublished:
		return NovaController::tr("Choose a NOVA file first: NOVA-HEN has not published a release that this app can "
								  "check.");
	case NovaSetupError::LocalFile:
		return NovaController::tr("The chosen file could not be read or is not an ELF, so nothing was sent to the "
								  "console.");
	case NovaSetupError::Download:
		return NovaController::tr("NOVA could not be downloaded from NOVA-HEN's releases. Check this PC's internet "
								  "connection and try again.");
	case NovaSetupError::HashMismatch:
		return NovaController::tr("The downloaded NOVA file is not the one this app expects (its checksum differs), "
								  "so it was not sent to the console.");
	case NovaSetupError::LanNotConfirmed:
		return NovaController::tr("First confirm that NOVA's traffic is not encrypted and that you will use it only "
								  "on your home network.");
	case NovaSetupError::JailbreakInactive:
		return NovaController::tr("The console does not answer over FTP: the jailbreak is not active. Run it on the "
								  "console (nexHEN, GoldHEN, etaHEN…) and try again.");
	case NovaSetupError::ConfigRefused:
		return NovaController::tr("NOVA's settings file on the console could not be changed safely, so it was left "
								  "as it is.");
	case NovaSetupError::Files:
		return NovaController::tr("NOVA's files on the console could not be changed over FTP. Try again.");
	case NovaSetupError::PortClosed:
		return NovaController::tr("Port %1 is closed or the console is not answering. Check that the jailbreak's "
								  "ELF loader is running (nexHEN: port 9021).").arg(loaderPort);
	case NovaSetupError::WrongLoader:
		return NovaController::tr("The console took the file but NOVA did not start. What listens on port %1 may "
								  "not be an ELF loader: use your jailbreak's ELF loader (nexHEN: port 9021).")
			.arg(loaderPort);
	case NovaSetupError::StartedElsewhere:
		return NovaController::tr("NOVA is already running on the console, but it was not started by this app, so "
								  "it cannot pair here. Restart the console, run the jailbreak again, then connect "
								  "NOVA from this app.");
	case NovaSetupError::OldElf:
		return NovaController::tr("The NOVA running on the console is older than this app's. Restart the console, "
								  "then connect NOVA again so the app sends the current version.");
	case NovaSetupError::NoCode:
		return NovaController::tr("NOVA started but did not hand this app a pairing code. Restart the console and "
								  "try again.");
	case NovaSetupError::Pairing:
		return NovaController::tr("NOVA did not accept this PC. If it was removed on the console, use \"Remove NOVA "
								  "and forget devices\", then connect again.");
	case NovaSetupError::NotConfirmed:
		return NovaController::tr("First confirm that NOVA's devices should be removed from the console.");
	}
	return QString();
}

QString stageText(NovaSetupStage stage)
{
	switch(stage)
	{
	case NovaSetupStage::Checking: return NovaController::tr("Checking what runs on the console…");
	case NovaSetupStage::Downloading: return NovaController::tr("Downloading NOVA and checking it…");
	case NovaSetupStage::EnablingLan: return NovaController::tr("Turning on NOVA's LAN access…");
	case NovaSetupStage::Sending: return NovaController::tr("Sending NOVA to the console's ELF loader…");
	case NovaSetupStage::Starting: return NovaController::tr("Waiting for NOVA to start…");
	case NovaSetupStage::Pairing: return NovaController::tr("Pairing this PC with NOVA…");
	case NovaSetupStage::LoggingIn: return NovaController::tr("Logging in to NOVA…");
	case NovaSetupStage::Removing: return NovaController::tr("Removing NOVA's devices from the console…");
	}
	return QString();
}

NovaSetupTarget setupTarget(const QString &consoleId, const QString &address)
{
	NovaSetupTarget target;
	target.consoleId = consoleId.toStdString();
	target.host = address.toStdString();
	return target;
}
#endif

NovaCredentialStore store()
{
	return NovaCredentialStore(NovaCredentialStore::defaultPath());
}

} // namespace

NovaController::NovaController(QObject *parent) : QObject(parent)
{
	loadPaired();
}

NovaController::~NovaController()
{
	lifeline_->cut();
	// Closing the connection can wait on the network: not on the way out.
	if(pairLink_)
		std::thread([link = std::move(pairLink_)]() {}).detach();
}

bool NovaController::built()
{
#ifdef ORBISLINK_HAS_NOVA
	return true;
#else
	return false;
#endif
}

bool NovaController::pairedWith(const QString &consoleId, const QString &address) const
{
	const std::string id = consoleId.toStdString();
	const std::string where = address.toStdString();
	return std::any_of(pairings_.cbegin(), pairings_.cend(),
		[&](const NovaDeviceCredential &pairing) { return pairing.isFor(id, where); });
}

void NovaController::say(const QString &text, bool error)
{
	message_ = text;
	messageIsError_ = error;
	emit changed();
}

void NovaController::loadPaired()
{
	paired_.clear();
	pairings_.clear();
	for(NovaDeviceCredential credential : store().all())
	{
		credential.deviceSecret.clear(); // only who and where, on this thread
		paired_.append(QString::fromStdString(credential.address));
		pairings_.push_back(std::move(credential));
	}
}

void NovaController::clearSession()
{
	sessionAddress_.clear();
	bridgeVersion_.clear();
	grantedScopes_.clear();
	capabilities_.clear();
	providerSupport_.clear();
}

void NovaController::beginPairing(const QString &consoleId, const QString &address, int port)
{
#ifdef ORBISLINK_HAS_NOVA
	if(busy_ || address.isEmpty() || port <= 0 || port > 65535)
		return;
	cancelPairing();
	busy_ = true;
	pairConsoleId_ = consoleId;
	pairAddress_ = address;
	pairPort_ = port;
	tries_ = 0;
	const int generation = ++generation_;
	say(tr("Asking the console for a code…"), false);
	auto link = std::make_shared<NovaLink>();
	std::thread([this, life = lifeline_, link, generation, host = address.toStdString(), port]() {
		const NovaLinkResult result = link->beginPairing(host, static_cast<uint16_t>(port), "OrbisLink");
		life->post([this, link, generation, result]() {
			if(generation != generation_)
				return;
			busy_ = false;
			if(result.ok)
			{
				pairLink_ = link;
				say(tr("Enter the 6-digit code printed by the NOVA Runtime (in the output of the tool you used to load it)."), false);
			}
			else
				say(explain(result, false), true);
		});
	}).detach();
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(port)
	say(tr("This build of OrbisLink has no NOVA support."), true);
#endif
}

void NovaController::completePairing(const QString &code)
{
#ifdef ORBISLINK_HAS_NOVA
	const QString digits = code.trimmed();
	if(busy_ || !pairLink_)
		return;
	if(digits.size() != 6 || !std::all_of(digits.cbegin(), digits.cend(), [](QChar c) { return c.isDigit(); }))
	{
		say(tr("The code has 6 digits."), true);
		return;
	}
	busy_ = true;
	const int generation = generation_;
	say(tr("Checking the code…"), false);
	std::thread([this, life = lifeline_, link = pairLink_, generation, code = digits.toStdString(),
					consoleId = pairConsoleId_.toStdString()]() {
		NovaDeviceCredential credential;
		const NovaLinkResult result = link->completePairing(code, &credential);
		credential.consoleId = consoleId;
		// Stored here, off the GUI thread: the secret never crosses to it.
		const bool saved = result.ok && store().save(credential);
		life->post([this, generation, result, saved, open = link->pairing()]() {
			if(generation != generation_)
				return;
			busy_ = false;
			if(result.ok)
			{
				pairLink_.reset();
				loadPaired();
				if(!saved)
				{
					say(tr("Paired, but the pairing could not be stored on this PC."), true);
					return;
				}
				say(tr("Paired."), false);
				noticed_.clear();
				refresh(pairConsoleId_, pairAddress_, pairPort_);
				return;
			}
			// Asked to wait: not a wrong code, and the pairing stays.
			if(result.code == "UNAUTHENTICATED")
				++tries_;
			if(open && tries_ < kCodeTries)
			{
				say(explain(result, true), true);
				return;
			}
			pairLink_.reset();
			say(result.code == "UNAUTHENTICATED"
					? tr("The console cancelled the pairing after three wrong codes. Ask for a new code.")
					: explain(result, true),
				true);
		});
	}).detach();
#else
	Q_UNUSED(code)
#endif
}

void NovaController::cancelPairing()
{
	if(!pairLink_ && !busy_)
		return;
	// A call still running is answered into the void.
	++generation_;
	busy_ = false;
	if(pairLink_)
		std::thread([link = std::move(pairLink_)]() {}).detach();
	pairLink_.reset();
	message_.clear();
	messageIsError_ = false;
	emit changed();
}

void NovaController::forget(const QString &consoleId, const QString &address)
{
	if(busy_)
		return;
	store().forget(consoleId.toStdString(), address.toStdString());
	loadPaired();
	if(sessionAddress_ == address)
		clearSession();
	noticed_.clear();
	say(tr("This PC no longer uses the pairing with %1. Remove the device on the console too.").arg(address), false);
}

bool NovaController::setupAvailable(bool ps5) const
{
	Q_UNUSED(ps5)
	return built();
}

bool NovaController::releasePinned(bool ps5) const
{
#ifdef ORBISLINK_HAS_NOVA
	return pinnedNovaElf(ps5).pinned();
#else
	Q_UNUSED(ps5)
	return false;
#endif
}

#ifdef ORBISLINK_HAS_NOVA
void NovaController::runSetup(const QString &consoleId, const QString &address,
	std::function<NovaSetupResult(NovaSetupDeps &)> job, const QString &success, bool login)
{
	if(busy_ || address.isEmpty())
		return;
	cancelPairing();
	busy_ = true;
	const int generation = ++generation_;
	say(stageText(NovaSetupStage::Checking), false);
	std::thread([this, life = lifeline_, generation, job = std::move(job), success, login, consoleId, address]() {
		NovaSetupDeps deps;
		deps.credentialsPath = NovaCredentialStore::defaultPath();
		deps.stage = [this, life, generation](NovaSetupStage stage) {
			life->post([this, generation, stage]() {
				if(generation == generation_)
					say(stageText(stage), false);
			});
		};
		const NovaSetupResult result = job(deps);
		life->post([this, generation, result, success, login, consoleId, address]() {
			if(generation != generation_)
				return;
			busy_ = false;
			loadPaired();
			noticed_.clear();
			if(sessionAddress_ == address)
				clearSession();
			say(result.ok() ? success : explainSetup(result, NovaSetupTarget().loaderPort), !result.ok());
			if(result.ok() && login)
				refresh(consoleId, address, kNovaBridgePort);
		});
	}).detach();
}
#endif

void NovaController::connectNova(const QString &consoleId, const QString &address, bool ps5, int ftpPort,
	bool lanConfirmed, const QString &elfFile)
{
#ifdef ORBISLINK_HAS_NOVA
	if(ftpPort <= 0 || ftpPort > 65535)
		return;
	NovaElfRelease release = pinnedNovaElf(ps5);
	if(!elfFile.isEmpty())
	{
		const QUrl url(elfFile);
		release.localFile = (url.isLocalFile() ? url.toLocalFile() : elfFile).toStdString();
	}
	runSetup(consoleId, address, [target = setupTarget(consoleId, address), release, ftpPort, lanConfirmed](
										 NovaSetupDeps &deps) {
		deps.files = novaFtpFiles(target.host, static_cast<uint16_t>(ftpPort));
		deps.download = novaDownload;
		return orbislink::connectNova(target, release, lanConfirmed, deps);
	}, tr("NOVA is connected. After the console restarts, use \"Reconnect NOVA\"."), true);
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(ps5)
	Q_UNUSED(ftpPort)
	Q_UNUSED(lanConfirmed)
	Q_UNUSED(elfFile)
	say(tr("This build of OrbisLink has no NOVA support."), true);
#endif
}

void NovaController::reconnectNova(const QString &consoleId, const QString &address, bool ps5)
{
#ifdef ORBISLINK_HAS_NOVA
	runSetup(consoleId, address, [target = setupTarget(consoleId, address), ps5](NovaSetupDeps &deps) {
		deps.download = novaDownload;
		return orbislink::reconnectNova(target, pinnedNovaElf(ps5), deps);
	}, tr("NOVA is connected again."), true);
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(ps5)
	say(tr("This build of OrbisLink has no NOVA support."), true);
#endif
}

void NovaController::removeNova(const QString &consoleId, const QString &address, int ftpPort, bool confirmed)
{
#ifdef ORBISLINK_HAS_NOVA
	if(ftpPort <= 0 || ftpPort > 65535)
		return;
	runSetup(consoleId, address, [target = setupTarget(consoleId, address), ftpPort, confirmed](NovaSetupDeps &deps) {
		deps.files = novaFtpFiles(target.host, static_cast<uint16_t>(ftpPort));
		return orbislink::removeNova(target, confirmed, deps);
	}, tr("NOVA's devices were removed from the console and its LAN access is off. Restart the console to finish."),
		false);
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(ftpPort)
	Q_UNUSED(confirmed)
	say(tr("This build of OrbisLink has no NOVA support."), true);
#endif
}

void NovaController::refresh(const QString &consoleId, const QString &address, int port)
{
#ifdef ORBISLINK_HAS_NOVA
	if(busy_ || port <= 0 || port > 65535 || !pairedWith(consoleId, address))
		return;
	busy_ = true;
	noticed_ = consoleId + QLatin1Char('|') + address + QLatin1Char(':') + QString::number(port);
	const int generation = ++generation_;
	emit changed();
	std::thread([this, life = lifeline_, generation, id = consoleId.toStdString(), consoleId, address, port]() {
		const std::string host = address.toStdString();
		NovaDeviceCredential credential = store().load(id, host);
		NovaSessionInfo session;
		NovaLink link;
		const NovaLinkResult result = link.login(host, static_cast<uint16_t>(port), credential, &session);
		// It answered as this PC's console: where it is now (and its host-id,
		// once known) is kept with the pairing.
		bool moved = false;
		if(result.ok && (credential.address != host || (credential.consoleId.empty() && !id.empty())))
		{
			credential.address = host;
			if(!id.empty())
				credential.consoleId = id;
			moved = store().save(credential);
		}
		life->post([this, generation, consoleId, address, result, session, moved]() {
			if(moved)
				loadPaired();
			if(generation != generation_)
			{
				if(moved)
					emit changed();
				return;
			}
			busy_ = false;
			if(!result.ok)
			{
				if(sessionAddress_ == address)
					clearSession();
				say(explain(result, false), true);
				return;
			}
			// The provider that answered the first login must answer every
			// later one; another one is dropped and detected anew.
			const QString who = consoleId + QLatin1Char('|') + address;
			const auto known = identities_.constFind(who);
			const std::string change =
				known == identities_.constEnd() ? std::string() : provider::novaIdentityChange(*known, session.identity);
			if(!change.empty())
			{
				identities_.remove(who);
				if(sessionAddress_ == address)
					clearSession();
				say(tr("What answers on the NOVA port of %1 is no longer what this PC logged in to (%2). Check "
					"again to detect it anew.").arg(address, QString::fromStdString(change)), true);
				return;
			}
			identities_.insert(who, session.identity);
			sessionAddress_ = address;
			bridgeVersion_ = QString::fromStdString(session.bridgeVersion);
			grantedScopes_.clear();
			for(const std::string &scope : session.grantedScopes)
				grantedScopes_.append(QString::fromStdString(scope));
			capabilities_.clear();
			for(const NovaCapability &capability : session.capabilities)
			{
				QVariantMap row;
				row[QStringLiteral("id")] = QString::fromStdString(capability.id);
				row[QStringLiteral("supported")] = capability.supported;
				row[QStringLiteral("available")] = capability.available;
				row[QStringLiteral("granted")] = capability.granted;
				row[QStringLiteral("usable")] = capability.usable();
				row[QStringLiteral("permission")] = QString::fromStdString(capability.permission);
				QStringList limitations;
				for(const std::string &limitation : capability.limitations)
					limitations.append(QString::fromStdString(limitation));
				row[QStringLiteral("limitations")] = limitations;
				capabilities_.append(row);
			}
			std::map<std::string, bool> manifest;
			for(const NovaCapability &capability : session.capabilities)
				manifest[capability.id] = capability.supported;
			providerSupport_.clear();
			for(const auto &[capability, support] : provider::novaSupport(manifest, session.bridgeVersion))
				providerSupport_[QString::fromLatin1(provider::toString(capability))] =
					QString::fromLatin1(provider::toString(support));
			// "Paired." stays; an earlier failure does not.
			if(messageIsError_)
				say(QString(), false);
			else
				emit changed();
		});
	}).detach();
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(port)
#endif
}

void NovaController::noticeBridge(const QString &consoleId, const QString &address, int port)
{
	if(port <= 0)
	{
		// The Bridge went away: what it granted is not shown as current.
		if(sessionAddress_ == address)
		{
			clearSession();
			emit changed();
		}
		noticed_.clear();
		return;
	}
	const QString key = consoleId + QLatin1Char('|') + address + QLatin1Char(':') + QString::number(port);
	if(!built() || busy_ || pairLink_ || noticed_ == key || !pairedWith(consoleId, address))
		return;
	refresh(consoleId, address, port);
}

} // namespace orbislink
