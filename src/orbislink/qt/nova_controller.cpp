// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/nova_controller.h"

#include "orbislink/common/log.h"
#include "orbislink/nova/nova_credentials.h"
#include "orbislink/providers/console_provider.h"
#include "orbislink/providers/console_said.h"
#include "orbislink/qt/translate_message.h"

#ifdef ORBISLINK_HAS_NOVA
#include "orbislink/nova/nova_installer.h"
#include "orbislink/nova/nova_link.h"
#include "orbislink/nova/nova_panel.h"
#include "orbislink/nova/nova_release.h"
#include "orbislink/nova/nova_setup.h"
#include "orbislink/pkg/pkg_inspector.h"
#include "orbislink/providers/nova_probe.h"
#endif

#include <QCoreApplication>
#include <QDateTime>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <future>
#include <thread>
#include <utility>

namespace orbislink {

namespace {

// Closing the connection can wait on the network: not on this thread.
void letGo(std::shared_ptr<NovaLink> &link)
{
	if(link)
		std::thread([last = std::move(link)]() {}).detach();
	link.reset();
}

#ifdef ORBISLINK_HAS_NOVA
// One that closes on no one's thread, whoever lets go of it last.
std::shared_ptr<NovaLink> looseLink()
{
	return { new NovaLink, [](NovaLink *link) { std::thread([link]() { delete link; }).detach(); } };
}

// The free space, in ms: how often it is read and looked at, the oldest number
// shown, and the longest pause while the console does not answer.
constexpr qint64 kDisksEveryMs = 5000;
constexpr int kDisksTickMs = 500;
constexpr qint64 kDisksOldestMs = 15000;
constexpr qint64 kDisksLongestPauseMs = 60000;
constexpr int kEnablersEveryMs = 30000; // which jailbreak runs: well within the 90 s its word is good for
constexpr qint64 kNewestEveryMs = 3600000; // how often GitHub is asked for the newest release
constexpr size_t kLogLines = 200;

QVariantMap diskRow(const QString &name, const NovaDisk &disk)
{
	QVariantMap row;
	row[QStringLiteral("disk")] = name;
	row[QStringLiteral("state")] = disk.state == NovaDisk::State::Space ? QStringLiteral("space")
		: disk.state == NovaDisk::State::Absent                         ? QStringLiteral("absent")
																		: QStringLiteral("failed");
	if(disk.state == NovaDisk::State::Space)
	{
		row[QStringLiteral("free")] = static_cast<qint64>(disk.freeBytes);
		row[QStringLiteral("total")] = static_cast<qint64>(disk.totalBytes);
	}
	return row;
}

// Whether the console has a function on (functionState()): refused or not now, it is on all the same.
bool runs(const QString &state)
{
	return !state.isEmpty() && state != QLatin1String("off") && state != QLatin1String("missing");
}

const char *panelState(NovaPanelState state)
{
	switch(state)
	{
	case NovaPanelState::NotConnected: return "off";
	case NovaPanelState::NoAnswer: return "silent";
	case NovaPanelState::Working: return "busy";
	case NovaPanelState::Connected: return "on";
	case NovaPanelState::Failed: break;
	}
	return "error";
}

const char *panelAction(NovaPanelAction action)
{
	switch(action)
	{
	case NovaPanelAction::Connect: return "connect";
	case NovaPanelAction::Pair: return "pair";
	case NovaPanelAction::Update: return "update";
	case NovaPanelAction::InstallNewest: return "install";
	case NovaPanelAction::CheckAgain: return "check";
	case NovaPanelAction::None: break;
	}
	return "";
}

// The console cancels a pairing after this many wrong codes (PROTOCOL.md §4.2).
constexpr int kCodeTries = 3;

QString noAnswer()
{
	return NovaController::tr("NOVA did not answer. Check that the console is on, on the same network, and that NOVA is "
							  "running, then try again.");
}

// What a refusal means for the person, by the protocol's code.
QString explain(const NovaLinkResult &result, bool pairing)
{
	if(result.code == "UNAUTHENTICATED")
		return pairing ? NovaController::tr("That is not the right code. Type it again.")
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
		return noAnswer();
	return NovaController::tr("NOVA refused it. What it said is in Log and diagnostics.");
}

// No answer, or the session is over: asked again it may go well. Anything else is a refusal.
bool connectionLost(const NovaLinkResult &result)
{
	return result.code == "TRANSPORT_ERROR" || result.code == "DEADLINE_EXCEEDED" || result.code == "SESSION_EXPIRED";
}

// Not where the code will be: only beginPairing()'s answer says that.
QString askForCode()
{
	return NovaController::tr("Press \"Send NOVA-HEN\" again, or \"Pair\" once it is there: this PC then asks for a code "
							  "and says where to read it.");
}

QString oldPairingStays()
{
	return NovaController::tr("Until then the current pairing goes on working.");
}

// Connect NOVA's outcomes, in plain words (the detail goes to the log only).
// `pairedStays`: this PC was pairing again, and what it has still works.
QString explainSetup(const NovaSetupResult &result, int loaderPort, bool pairedStays = false, int firmware = 0)
{
	switch(result.error)
	{
	case NovaSetupError::None:
	case NovaSetupError::Cancelled: return QString();
	case NovaSetupError::UnknownConsole:
		return NovaController::tr("This app does not know yet whether the console is a PS4 or a PS5, so nothing was "
								  "sent. Turn the console on, on the same network as this PC, and wait until it "
								  "shows as on, or choose a file from this PC.");
	case NovaSetupError::Unreachable:
		return NovaController::tr("GitHub could not be reached, and this PC keeps no NOVA file for this console yet. "
								  "Check this PC's internet connection, or choose a file from this PC.");
	case NovaSetupError::RateLimited:
		return NovaController::tr("GitHub asked to wait before the next download (its rate limit). Nothing was sent. "
								  "Try again later, or choose a file from this PC.");
	case NovaSetupError::NotPublished:
		return NovaController::tr("There is no test version of NOVA for this console yet. Try again later, "
								  "or choose a file from this PC.");
	case NovaSetupError::Download:
		return NovaController::tr("GitHub answered, but NOVA could not be downloaded. "
								  "Nothing was sent. Try again.");
	case NovaSetupError::BadRelease:
		return NovaController::tr("NOVA's newest version is not as it should be (its files and its manifest do "
								  "not agree), so nothing was sent. Wait for the next one, or choose a file from "
								  "this PC.");
	case NovaSetupError::AppTooOld:
		return NovaController::tr("NOVA's newest version needs a newer OrbisLink. Nothing was downloaded or sent: "
								  "update OrbisLink, then send NOVA-HEN again.");
	case NovaSetupError::NovaTooOld:
		return NovaController::tr("NOVA's newest version is too old for this OrbisLink. Nothing was downloaded or "
								  "sent: it is NOVA that has to be updated, so wait for its next version.");
	case NovaSetupError::HashMismatch:
		return NovaController::tr("The NOVA file on GitHub is not the one its release describes (its checksum or its "
								  "size differs), so nothing was sent.");
	case NovaSetupError::ReleaseChanged:
		return NovaController::tr("The file published for this version of NOVA changed since you first downloaded it, "
								  "which a release should never do. Nothing was sent. Wait for the next version.");
	case NovaSetupError::NotAgreed:
		return NovaController::tr("Nothing was sent: say yes first, in the window that says where NOVA comes from.");
	case NovaSetupError::NoKeptFile:
		return NovaController::tr("This PC keeps no good NOVA file for this console (none yet, or it was damaged), so "
								  "nothing was sent. Press \"Send NOVA-HEN\" to download it.");
	case NovaSetupError::LocalFile:
		return NovaController::tr("The chosen file could not be read or is not an ELF, so nothing was sent to the "
								  "console.");
	case NovaSetupError::LanOff:
		return NovaController::tr("NOVA's access from the local network was turned off on the console, so nothing was sent. "
								  "Press \"Send NOVA-HEN\", which turns it on again.");
	case NovaSetupError::JailbreakInactive:
		return NovaController::tr("The console does not answer over FTP: the jailbreak is not active. Run it on the "
								  "console (nexHEN, GoldHEN, etaHEN…) and try again.");
	case NovaSetupError::ConfigRefused:
		return NovaController::tr("NOVA's settings file on the console could not be changed safely, so it was left "
								  "as it is. If NOVA does not start with it, the last good copy this app made, if any, "
								  "is beside it: %1.").arg(QLatin1String(kNovaConfigBackupPath));
	case NovaSetupError::SettingsDiffer:
		return NovaController::tr("NOVA's settings on the console are not the ones last saved. Nothing was changed yet: "
								  "choose which ones stay.");
	case NovaSetupError::SettingsNotKept:
		return NovaController::tr("NOVA's settings did not stay as they were set: another device, or NOVA itself, changed "
								  "them each time. Close OrbisLink on the other devices and try again.");
	case NovaSetupError::Files:
		return NovaController::tr("NOVA's files on the console could not be changed over FTP. Try again.");
	case NovaSetupError::PortClosed:
		return NovaController::tr("The jailbreak is off, or its ELF loader is: nothing answers on port %1, so nothing was sent. "
								  "Turn the console on, run the jailbreak and try again (nexHEN's loader is on port 9021).")
			.arg(loaderPort);
	case NovaSetupError::SendDropped:
		return NovaController::tr("The connection dropped while NOVA was being sent, so it did not arrive whole. Check that the "
								  "console is on and the jailbreak is running, then press \"Send NOVA-HEN\" again.");
	case NovaSetupError::WrongLoader:
		return NovaController::tr("NOVA was sent, but it did not answer.") + QLatin1Char(' ')
			+ (firmware > 0 ? NovaController::tr("The console has system version %1.")
								  .arg(QString::fromStdString(firmwareText(static_cast<uint16_t>(firmware)))) + QLatin1Char(' ')
							: QString())
			+ NovaController::tr("Restart the console, run the jailbreak again and send it once more. If it still does not answer, "
								 "this NOVA may not know the console's system version: wait for a newer one. Or what listens on "
								 "port %1 is not an ELF loader: use your jailbreak's (nexHEN: port 9021).").arg(loaderPort);
	case NovaSetupError::Unclear:
		return NovaController::tr("It cannot be told whether NOVA is running: port %1 of the console gives no clear answer. Nothing "
								  "was sent. Press \"Check again\" in a moment. If it stays so, restart the console, run the "
								  "jailbreak and check again.").arg(kNovaBridgePort);
	case NovaSetupError::NotRunning:
		return NovaController::tr("No NOVA is running on the console now: you can send it.");
	case NovaSetupError::AnotherConsole: return translateMessage(result.detail);
	case NovaSetupError::AnotherRuns:
		return NovaController::tr("The console says that another NOVA is already running, but that one does not answer this PC. "
								  "Restart the console, run the jailbreak again and press \"Send NOVA-HEN\". If that does "
								  "not help, see whether a firewall on this PC or on the network blocks port %1.").arg(kNovaBridgePort);
	// The words of the page's one button: "Send NOVA-HEN" until the status check finds the Bridge, "Pair" after it.
	case NovaSetupError::StartedElsewhere:
	case NovaSetupError::StillRunning:
		return NovaController::tr("NOVA %1 is already running on the console, so no other was started.")
				   .arg(QString::fromStdString(result.bridgeVersion)).simplified()
			+ QLatin1Char(' ') + askForCode()
			+ (result.error == NovaSetupError::StillRunning ? QLatin1Char(' ') + oldPairingStays() : QString());
	case NovaSetupError::RestartFirst:
		return NovaController::tr("There is a newer NOVA, but the one that runs on the console cannot make room for it: this once, "
								  "restart the console, run the jailbreak again and press \"Send NOVA-HEN\". Until then the one "
								  "that runs goes on working.");
	case NovaSetupError::FileUnknown:
		return NovaController::tr("NOVA is running on the console, and a file of yours does not say whether it is a newer version, "
								  "so it was not sent. To use it, restart the console, run the jailbreak again and send it then.");
	case NovaSetupError::InUse:
		return NovaController::tr("Remote Play is on with this console, so the NOVA that runs there was not replaced.");
	case NovaSetupError::NotReplaced:
		return NovaController::tr("NOVA was not updated: the one that runs did not make room for the newer one, and goes on working. "
								  "To update it, restart the console, run the jailbreak again and press \"Send NOVA-HEN\".");
	case NovaSetupError::OldElf:
		return NovaController::tr("The NOVA running on the console is older than this app's. Restart the console, "
								  "then send NOVA-HEN again: the app sends the current version.");
	case NovaSetupError::NoCode:
		return NovaController::tr("NOVA started but did not hand this app a pairing code.") + QLatin1Char(' ') + askForCode()
			+ (pairedStays ? QLatin1Char(' ') + oldPairingStays() : QString());
	case NovaSetupError::Pairing:
		return NovaController::tr("NOVA did not accept this PC. If it was removed on the console, use \"Remove NOVA…\", "
								  "then connect again.");
	case NovaSetupError::OtherEnabler:
		return NovaController::tr("%1 is running on the console, so NOVA's toolbox was not started: two of them at once can hang the "
								  "console. NOVA itself goes on beside it. To use the toolbox, restart the console and run only the "
								  "jailbreak, without %1.").arg(QString::fromStdString(result.other));
	case NovaSetupError::EnablerUnknown:
		return NovaController::tr("NOVA cannot tell whether another HEN is running on the console, so the toolbox was not sent.");
	case NovaSetupError::ToolboxRefused:
		return NovaController::tr("NOVA's toolbox was sent, but it did not start. Why is in Log and diagnostics.");
	case NovaSetupError::NotConfirmed:
		return NovaController::tr("First confirm that NOVA's devices should be removed from the console.");
	}
	return QString();
}

// "keep", "saved", or "" to ask.
NovaSettingsChoice settingsChoice(const QString &name)
{
	return name == QLatin1String("keep") ? NovaSettingsChoice::KeepThere
		: name == QLatin1String("saved") ? NovaSettingsChoice::BringBack
										 : NovaSettingsChoice::Ask;
}

QString stageText(NovaSetupStage stage)
{
	switch(stage)
	{
	case NovaSetupStage::Checking: return NovaController::tr("Checking what runs on the console…");
	case NovaSetupStage::Downloading: return NovaController::tr("Downloading NOVA and checking it…");
	case NovaSetupStage::EnablingLan: return NovaController::tr("Turning on NOVA's LAN access…");
	case NovaSetupStage::TurningOn: return NovaController::tr("Changing NOVA's settings on the console…");
	case NovaSetupStage::Confirming: return NovaController::tr("Confirming…");
	case NovaSetupStage::Sending: return NovaController::tr("Sending NOVA to the console's ELF loader…");
	case NovaSetupStage::Starting: return NovaController::tr("Waiting for NOVA to start…");
	case NovaSetupStage::Pairing: return NovaController::tr("Pairing this PC with NOVA…");
	case NovaSetupStage::LoggingIn: return NovaController::tr("Logging in to NOVA…");
	case NovaSetupStage::Removing: return NovaController::tr("Removing NOVA's devices from the console…");
	}
	return QString();
}
#endif

QString whoIs(const QString &consoleId, const QString &address) { return consoleId + QLatin1Char('|') + address; }

NovaCredentialStore store()
{
	return NovaCredentialStore(NovaCredentialStore::defaultPath());
}

} // namespace

NovaController::NovaController(Host host, QObject *parent) : QObject(parent), host_(std::move(host))
{
	if(!host_.now)
		host_.now = &QDateTime::currentMSecsSinceEpoch;
	disksTimer_ = new QTimer(this);
	connect(disksTimer_, &QTimer::timeout, this, &NovaController::tickDisks);
	enablersTimer_ = new QTimer(this);
	connect(enablersTimer_, &QTimer::timeout, this, &NovaController::tickEnablers);
	connect(this, &NovaController::changed, this, &NovaController::goOn, Qt::QueuedConnection);
	loadPaired();
	// Quitting while it still says "Cancel" cancels: what runs could otherwise change the console on the way out.
	connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &NovaController::cancelSetup);
}

NovaController::~NovaController()
{
	lifeline_->cut();
	letGo(pairLink_);
	letGo(disksLink_);
	letGo(enablersLink_);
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

bool NovaController::saidOf(const QString &consoleId, const QString &address) const
{
	return said_.is(consoleId, address);
}

void NovaController::say(const QString &text, bool error)
{
	message_ = text;
	said_ = job_;
	messageIsError_ = error;
	messageUntil_ = Until::Replaced;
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
	stopEnablers();
	// Its queue stays one of the installers: this app's own follows an install in it on a connection of its own.
	sessionAddress_.clear();
	sessionPort_ = 0;
	bridgeVersion_.clear();
	grantedScopes_.clear();
	capabilities_.clear();
	providerSupport_.clear();
	stopDisks();
	diskReadAt_.clear();
	setDisks({});
	setSensors({});
	noticeMessage_.clear();
	++logGeneration_;
	log_.clear();
	logNote_.clear();
	emit logChanged();
}

void NovaController::beginPairing(const QString &consoleId, const QString &address, int port, bool notices, bool remotePlay,
	bool control)
{
#ifdef ORBISLINK_HAS_NOVA
	if(busy_)
		return;
	cancelPairing();
	job_ = { consoleId, address };
	if(port <= 0 && !address.isEmpty() && sessionAddress_ == address)
		port = sessionPort_; // logged in, and the status check has not looked again since
	if(address.isEmpty() || port <= 0 || port > 65535)
	{
		say(noAnswer(), true);
		return;
	}
	busy_ = true;
	pairConsoleId_ = consoleId;
	pairAddress_ = address;
	pairPort_ = port;
	pairNotices_ = notices;
	pairRemotePlay_ = remotePlay;
	pairControl_ = control;
	// The new pairing takes the place of the old one, with what that one may do.
	notices = notices || granted(consoleId, address, "NOTIFY_CONSOLE");
	remotePlay = remotePlay || granted(consoleId, address, "PAIR_REMOTE_PLAY");
	control = control || granted(consoleId, address, "MANAGE_POWER") || granted(consoleId, address, "MANAGE_INSTALLS");
	tries_ = 0;
	const int generation = ++generation_;
	say(tr("Asking the console for a code…"), false);
	auto link = std::make_shared<NovaLink>();
	std::thread([this, life = lifeline_, link, generation, host = address.toStdString(), port, notices, remotePlay, control]() {
		const NovaLinkResult result =
			link->beginPairing(host, static_cast<uint16_t>(port), "OrbisLink", 5000, notices, remotePlay, control);
		life->post([this, link, generation, result]() {
			if(generation != generation_)
				return;
			busy_ = false;
			const int seconds = static_cast<int>(std::max<int64_t>(1, (result.retryAfterMs + 999) / 1000));
			if(result.ok)
			{
				pairLink_ = link;
				say(link->codeOnScreen()
						? tr("Type the code that is on the console's screen.")
						// Any NOVA can say so once after that tool has gone (§10.7): the next request tells.
						: tr("The code is in the output of the tool you used to load NOVA. If no code reaches you, close "
							 "this window and ask once more. If there is still none, restart the console, run the "
							 "jailbreak again and send NOVA-HEN from this app."),
					false);
			}
			// A NOVA before PROTOCOL.md §10.7 gives a code only on the connection that loaded it.
			else if(result.code == "CAPABILITY_UNAVAILABLE")
				say(tr("NOVA could not show a code on the console's screen. Ask for a new one. If it never does, that NOVA "
					   "is an older version, which gives a code only as it is loaded: restart the console, run the "
					   "jailbreak again and send NOVA-HEN from this app.")
						+ (pairNotices_ && pairedWith(pairConsoleId_, pairAddress_) ? QLatin1Char(' ') + oldPairingStays() : QString()),
					true);
			else if(result.code == "RATE_LIMITED")
				say(tr("The console showed too many codes in the last minute. Wait %n second(s), then ask for a new one.",
						"", seconds),
					true);
			else if(result.code == "CONFLICT")
				say(tr("Another app is pairing with this console now. Let it finish, or wait %n second(s), then ask for "
					   "a new code.",
						"", seconds),
					true);
			else
				say(explain(result, false), true);
		});
	}).detach();
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(port)
	Q_UNUSED(notices)
	Q_UNUSED(remotePlay)
	Q_UNUSED(control)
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
	job_ = { pairConsoleId_, pairAddress_ };
	const int generation = generation_;
	const QString who = pairConsoleId_ + QLatin1Char('|') + pairAddress_;
	say(tr("Checking the code…"), false);
	std::thread([this, life = lifeline_, link = pairLink_, generation, who, code = digits.toStdString(),
					consoleId = pairConsoleId_.toStdString()]() {
		NovaDeviceCredential credential;
		const NovaLinkResult result = link->completePairing(code, &credential);
		credential.consoleId = consoleId;
		// Stored here, off the GUI thread: the secret never crosses to it.
		const bool saved = result.ok && store().save(credential);
		life->post([this, generation, who, result, saved, open = link->pairing()]() {
			if(saved)
				loadPaired();
			if(generation != generation_)
			{
				if(saved) // given up as the console said yes: the new pairing is the one it knows
				{
					if(failed_ == who)
						failed_.clear();
					noticed_.clear(); // a session made with the old one logs in again
					letGo(disksLink_);
					emit changed();
				}
				return;
			}
			busy_ = false;
			if(result.ok)
			{
				pairLink_.reset();
				letGo(disksLink_); // logged in with the pairing this one replaces
				if(!saved)
				{
					say(tr("Paired, but the pairing could not be stored on this PC."), true);
					return;
				}
				if(pairNotices_)
					turnNoticesOn(pairConsoleId_, pairAddress_);
				const QString paired = whoIs(pairConsoleId_, pairAddress_);
				const bool refused = pairRemotePlay_ && !granted(pairConsoleId_, pairAddress_, "PAIR_REMOTE_PLAY");
				if(refused)
					registerRefused_.insert(paired);
				else
					registerRefused_.remove(paired);
				const bool noControl = pairControl_ && !granted(pairConsoleId_, pairAddress_, "MANAGE_POWER")
					&& !granted(pairConsoleId_, pairAddress_, "MANAGE_INSTALLS");
				if(noControl)
					controlRefused_.insert(paired);
				else
					controlRefused_.remove(paired);
				if(refused)
					say(tr("Paired, but NOVA did not give the permission to register for Remote Play."), false); // paired all the same
				else if(noControl)
					say(tr("Paired, but NOVA did not give the permission to control the console."), false);
				else if(pairNotices_ && !noticesGranted(pairConsoleId_, pairAddress_))
					say(tr("Paired, but the console did not give the permission for the notices."), true);
				else
					say(tr("Paired."), false);
				noticed_.clear();
				logIn(pairConsoleId_, pairAddress_, pairPort_);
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
	if((!pairLink_ && !busy_) || setupCancel_)
		return;
	if(loggingIn_) // not a pairing: it ends by itself
	{
		letGo(pairLink_);
		return;
	}
	// A call still running is answered into the void.
	++generation_;
	busy_ = false;
	letGo(pairLink_);
	message_.clear();
	messageIsError_ = false;
	emit changed();
}

void NovaController::cancelSetup()
{
	if(setupCancel_)
		setupCancel_->store(true);
}

void NovaController::forget(const QString &consoleId, const QString &address)
{
	if(busy_)
		return;
	store().forget(consoleId.toStdString(), address.toStdString());
	loadPaired();
	clearFunctions(consoleId, address);
#ifdef ORBISLINK_HAS_NOVA
	offerInstaller(consoleId, address, 0);
#endif
	if(sessionAddress_ == address)
		clearSession();
	noticed_.clear();
	failed_.clear();
	job_ = { consoleId, address };
	say(tr("This PC no longer uses the pairing with %1. Remove the device on the console too.").arg(address), false);
}

bool NovaController::setupAvailable(bool ps5) const
{
	Q_UNUSED(ps5)
	return built();
}

QString NovaController::origin()
{
#ifdef ORBISLINK_HAS_NOVA
	return QLatin1String(kNovaOrigin);
#else
	return QString();
#endif
}

QString NovaController::licence()
{
#ifdef ORBISLINK_HAS_NOVA
	return QLatin1String(kNovaLicence);
#else
	return QString();
#endif
}

bool NovaController::sendAgreed(const QString &consoleId, const QString &address) const
{
	const ConsoleEntry *console = consoleEntry(consoleId, address);
	return console && console->novaAgreed;
}

bool NovaController::canReconnect(const QString &consoleId, const QString &address) const
{
#ifdef ORBISLINK_HAS_NOVA
	return novaElfKept(setupTarget(consoleId, address).console, defaultNovaKeptFolder());
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	return false;
#endif
}

#ifdef ORBISLINK_HAS_NOVA
NovaSetupTarget NovaController::setupTarget(const QString &consoleId, const QString &address) const
{
	NovaSetupTarget target;
	target.consoleId = consoleId.toStdString();
	target.host = address.toStdString();
	if(host_.mayChangeAt)
		target.mayChange = host_.mayChangeAt(target.host);
	if(registerAsked_.contains(whoIs(consoleId, address)))
		target.functions.screenApproval = target.functions.remotePlay = true;
	if(controlAsked_.contains(whoIs(consoleId, address)))
		target.functions.screenApproval = target.functions.power = target.functions.installs = true;
	if(const ConsoleEntry *found = consoleEntry(consoleId, address))
	{
		target.console = found->type;
		// What was turned on and the console's NOVA has not started with yet.
		if(found->novaDiskSpace.value_or(false) && !found->novaDiskSpaceRuns)
			target.functions.diskSpace = target.functions.temperatures = true;
		if(found->novaNoticesAsked)
			target.functions.notices = true;
	}
	return target;
}

void NovaController::runSetup(const QString &consoleId, const QString &address,
	std::function<NovaSetupResult(NovaSetupDeps &)> job, const QString &success, Then then, bool notices)
{
	if(busy_ || address.isEmpty())
		return;
	cancelPairing();
	job_ = { consoleId, address };
	const auto turn = then == Then::LogIn ? host_.loaderTurn : nullptr; // the others send nothing to the loader
	if(turn && !turn(true))
	{
		say(tr("Another action is still running on the console: try again once it is done."), true);
		return;
	}
	busy_ = true;
	const auto cancel = std::make_shared<std::atomic<bool>>(false);
	setupCancel_ = cancel;
	const bool saving = then == Then::Nothing || then == Then::Quietly;
	cancellable_ = then == Then::LogIn; // the others are never stopped halfway
	if(!saving)
		failed_.clear();
	const int generation = ++generation_;
	if(then == Then::Quietly)
		emit changed();
	else
		say(stageText(NovaSetupStage::Checking), false);
	std::thread([this, life = lifeline_, generation, job = std::move(job), success, then, notices, consoleId,
					address, saving, turn, release = releaseDeps(cancel), cancel]() {
		NovaSetupDeps deps;
		deps.release = release;
		deps.credentialsPath = NovaCredentialStore::defaultPath();
		deps.cancel = cancel.get();
		deps.stage = [this, life, generation, then](NovaSetupStage stage) {
			life->post([this, generation, stage, then]() {
				if(generation != generation_ || then == Then::Quietly)
					return;
				if(then == Then::Nothing)
				{
					say(stageText(stage), false);
					return;
				}
				cancellable_ = stage == NovaSetupStage::Checking || stage == NovaSetupStage::Downloading;
				say(cancellable_ ? stageText(stage)
								 : stageText(stage) + QLatin1Char(' ') + tr("Keep OrbisLink open until it ends."),
					false);
			});
		};
		const NovaSetupResult result = job(deps);
		life->post([this, generation, result, success, then, saving, notices, consoleId, address, turn]() {
			if(turn)
				turn(false);
			if(generation != generation_)
				return;
			busy_ = false;
			cancellable_ = false;
			setupCancel_.reset();
			if(saving) // the session, if there is one, goes on
			{
				if(!result.ok()) // asked for again by their buttons only
				{
					registerAsked_.remove(whoIs(consoleId, address));
					controlAsked_.remove(whoIs(consoleId, address));
				}
				// Not asked for just now: said when it wrote, or when it never will by itself.
				if(then == Then::Quietly && !result.wroteConfig
					&& (result.ok() || result.error == NovaSetupError::JailbreakInactive))
				{
					emit changed();
					return;
				}
				say(!result.ok()                          ? explainSetup(result, 0)
						: !functionsWait(consoleId, address) ? QString() // turned off again meanwhile
						: result.wroteConfig                 ? success
															 : tr("NOVA's settings on the console had it on already. If it does not "
																  "work here yet, restart the console, run the jailbreak again and "
																  "send NOVA-HEN."),
					!result.ok());
				messageUntil_ = Until::FunctionsRun;
				if(result.error == NovaSetupError::SettingsDiffer)
					emit settingsAsked(true);
				return;
			}
			loadPaired();
			if(!result.stays) // the login there is goes on with it
			{
				noticed_.clear();
				if(sessionAddress_ == address)
					clearSession();
			}
			if(result.error == NovaSetupError::InUse)
			{
				say(explainSetup(result, 0), true);
				emit replaceAsked();
				return;
			}
			if(result.error == NovaSetupError::SettingsDiffer)
			{
				say(explainSetup(result, 0), true);
				if(then == Then::LogIn && !result.stays)
					messageUntil_ = Until::Login;
				emit settingsAsked(false);
				return;
			}
			const bool ranAlready = result.error == NovaSetupError::StartedElsewhere || result.error == NovaSetupError::StillRunning;
			// With nothing downloaded, whether there is a newer one is not known yet.
			if((ranAlready || (result.ok() && then == Then::LogIn && result.release.tag.empty())) && host_.settings().checkForUpdates)
				checkNewest(consoleId, address);
			if(ranAlready)
			{
				emit runsAlready(kNovaBridgePort, notices);
				if(busy_) // asking for the code
					return;
			}
			const bool again = notices && pairedWith(consoleId, address);
			const bool failed = !result.ok() && result.error != NovaSetupError::Cancelled && result.error != NovaSetupError::NotRunning;
			if(failed && then == Then::LogIn && !result.stays) // before its reason is said: the page reads both at once
			{
				failed_ = consoleId + QLatin1Char('|') + address;
				failure_ = result.error == NovaSetupError::LanOff ? Failure::LanOff
					: result.error == NovaSetupError::Unclear     ? Failure::Unclear
																  : Failure::Setup;
			}
			const ConsoleEntry *console = consoleEntry(consoleId, address);
			say(!result.ok() ? explainSetup(result, NovaSetupTarget().loaderPort, again, console ? console->firmware : 0)
					: result.kept ? tr("GitHub could not be reached, so NOVA was connected with the version kept on this "
									   "PC: %1.").arg(QString::fromStdString(result.release.tag))
					: result.replaced ? tr("NOVA was updated to %1. After the console restarts, press \"Send NOVA-HEN\" again.")
											.arg(QString::fromStdString(result.release.tag))
								  : success,
				failed);
			if(result.ok() || failed)
				emit setupEnded(message_, messageIsError_);
			if(failed && then == Then::LogIn && !result.stays)
			{
				// In these NOVA runs, and what they say to do next holds after a login with the pairing there was.
				const NovaSetupError what = result.error;
				if(what == NovaSetupError::StillRunning || (what == NovaSetupError::NoCode && again))
					messageUntil_ = Until::NoNewPairing;
				else if(what != NovaSetupError::OldElf && what != NovaSetupError::NoCode && what != NovaSetupError::Pairing)
					messageUntil_ = Until::Login;
			}
			if(result.ok() && then == Then::Removed)
				clearFunctions(consoleId, address);
			if(result.ok() && notices)
				turnNoticesOn(consoleId, address);
			if(result.ok() && then == Then::LogIn)
			{
				if(setupTarget(consoleId, address).console == "ps5" && toolboxWanted(consoleId, address))
					toolboxDue_ = whoIs(consoleId, address);
				logIn(consoleId, address, kNovaBridgePort);
			}
		});
	}).detach();
}

NovaReleaseDeps NovaController::releaseDeps(const std::shared_ptr<std::atomic<bool>> &cancel)
{
	NovaReleaseDeps release;
	release.download = [get = host_.download ? host_.download : novaDownload, cancel](const std::string &url,
						   size_t maxBytes) { return get(url, maxBytes, cancel.get()); };
	release.pins = host_.settings().payloadPins;
	release.keptFolder = defaultNovaKeptFolder();
	release.keepPin = [this, life = lifeline_](const payloads::CatalogPayload &payload) {
		life->post([this, payload]() {
			host_.updateSettings([&payload](Settings &s) { payloads::pinOnFirstUse(&s.payloadPins, payload); });
		});
	};
	return release;
}
#endif

void NovaController::connectNova(const QString &consoleId, const QString &address, int ftpPort, bool agreed,
	const QString &elfFile, bool notices, const QString &settings, bool remotePlay, bool whileInUse, bool control, bool toolbox)
{
#ifdef ORBISLINK_HAS_NOVA
	if(ftpPort <= 0 || ftpPort > 65535)
		return;
	const QUrl url(elfFile);
	const std::string picked = (url.isLocalFile() ? url.toLocalFile() : elfFile).toStdString();
	if(agreed && picked.empty())
		updateConsole(consoleId, address, [toolbox](ConsoleEntry &console) {
			console.novaAgreed = true;
			console.novaNoToolbox = !toolbox;
		});
	const bool said = std::exchange(agreed, agreed || sendAgreed(consoleId, address));
	NovaSetupTarget target = setupTarget(consoleId, address);
	if(target.functions.notices && !noticesGranted(consoleId, address))
		notices = true;
	target.notices = notices;
	if(host_.inUse && !whileInUse)
		target.inUse = [this, life = lifeline_, address]() {
			// Remote Play lives on the GUI thread. With no answer in time, as if it were on.
			const auto answer = std::make_shared<std::promise<bool>>();
			std::future<bool> said = answer->get_future();
			life->post([this, address, answer]() { answer->set_value(host_.inUse(address)); });
			return said.wait_for(std::chrono::seconds(5)) != std::future_status::ready || said.get();
		};
	const bool registers = said && remotePlay; // that window says so too
	if(registers)
		target.functions.screenApproval = target.functions.remotePlay = true;
	const bool controls = said && control;
	if(controls)
		target.functions.screenApproval = target.functions.power = target.functions.installs = true;
	target.functions.enablers = true; // read-only, and the app goes by it: with the write of the LAN access, never one of its own
	if(functionOn(consoleId, address, false)) // the same choice; where the free space was on before these came, they come with this write too
		target.functions.temperatures = true;
	runSetup(consoleId, address, [this, life = lifeline_, who = whoIs(consoleId, address), registers, controls, target, picked, ftpPort, agreed,
									 choice = settingsChoice(settings)](NovaSetupDeps &deps) {
		// Waited for only once it is on the console: a try that ends before leaves nothing to be written later.
		deps.stage = [this, life, who, registers, controls, next = deps.stage](NovaSetupStage stage) {
			if((registers || controls) && stage == NovaSetupStage::Sending)
				life->post([this, who, registers, controls]() {
					if(registers)
						registerAsked_.insert(who);
					if(controls)
						controlAsked_.insert(who);
				});
			next(stage);
		};
		deps.settings = choice;
		deps.files = novaFtpFiles(target.host, static_cast<uint16_t>(ftpPort), target.mayChange);
		return orbislink::connectNova(target, picked, agreed, deps);
	}, tr("NOVA is connected. After the console restarts, press \"Send NOVA-HEN\" again."), Then::LogIn, notices);
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(ftpPort)
	Q_UNUSED(agreed)
	Q_UNUSED(elfFile)
	Q_UNUSED(notices)
	Q_UNUSED(settings)
	Q_UNUSED(remotePlay)
	Q_UNUSED(whileInUse)
	Q_UNUSED(control)
	Q_UNUSED(toolbox)
	say(tr("This build of OrbisLink has no NOVA support."), true);
#endif
}

void NovaController::reconnectNova(const QString &consoleId, const QString &address, int ftpPort,
	const QString &settings)
{
#ifdef ORBISLINK_HAS_NOVA
	if(ftpPort <= 0 || ftpPort > 65535)
		return;
	runSetup(consoleId, address, [target = setupTarget(consoleId, address), ftpPort, agreed = sendAgreed(consoleId, address),
									 choice = settingsChoice(settings)](NovaSetupDeps &deps) {
		if(!agreed)
		{
			NovaSetupResult refused;
			refused.error = NovaSetupError::NotAgreed;
			return refused;
		}
		deps.settings = choice;
		deps.files = novaFtpFiles(target.host, static_cast<uint16_t>(ftpPort), target.mayChange);
		return orbislink::reconnectNova(target, deps);
	}, tr("NOVA is connected again."), Then::LogIn);
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(ftpPort)
	Q_UNUSED(settings)
	say(tr("This build of OrbisLink has no NOVA support."), true);
#endif
}

void NovaController::removeNova(const QString &consoleId, const QString &address, int ftpPort, bool confirmed,
	const QString &settings)
{
#ifdef ORBISLINK_HAS_NOVA
	if(ftpPort <= 0 || ftpPort > 65535)
		return;
	runSetup(consoleId, address, [target = setupTarget(consoleId, address), ftpPort, confirmed,
									 choice = settingsChoice(settings)](NovaSetupDeps &deps) {
		deps.settings = choice;
		deps.files = novaFtpFiles(target.host, static_cast<uint16_t>(ftpPort), target.mayChange);
		return orbislink::removeNova(target, confirmed, deps);
	}, tr("NOVA's devices were removed from the console and its LAN access is off. Restart the console to finish."),
		Then::Removed);
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(ftpPort)
	Q_UNUSED(confirmed)
	Q_UNUSED(settings)
	say(tr("This build of OrbisLink has no NOVA support."), true);
#endif
}

void NovaController::refresh(const QString &consoleId, const QString &address, int port)
{
	if(!busy_ && messageIsError_ && saidOf(consoleId, address))
		say(QString(), false);
#ifdef ORBISLINK_HAS_NOVA
	if(port <= 0 && failure_ == Failure::Unclear && failed_ == whoIs(consoleId, address))
		return runSetup(consoleId, address, [target = setupTarget(consoleId, address)](NovaSetupDeps &deps) {
			return lookForNova(target, deps);
		}, tr("NOVA is connected."), Then::LogIn);
#endif
	logIn(consoleId, address, port);
}

bool NovaController::loginDue() const
{
	const QString who = seenId_ + QLatin1Char('|') + seenAddress_;
	return built() && seenPort_ > 0 && failed_ != who && pairedWith(seenId_, seenAddress_)
		&& (sessionAddress_ != seenAddress_ || noticed_ != who + QLatin1Char(':') + QString::number(seenPort_));
}

void NovaController::goOn()
{
#ifdef ORBISLINK_HAS_NOVA
	if(busy_ || pairLink_)
		return;
	const NovaSettingsChoice choice = settingsChoice(std::exchange(saveSettings_, QString()));
	if(const int ftpPort = std::exchange(saveFtpPort_, 0); ftpPort > 0 && functionsWait(saveId_, saveAddress_))
		runSetup(saveId_, saveAddress_, [target = setupTarget(saveId_, saveAddress_), ftpPort, choice](NovaSetupDeps &deps) {
			deps.settings = choice;
			deps.files = novaFtpFiles(target.host, static_cast<uint16_t>(ftpPort), target.mayChange);
			return setNovaFunctions(target.functions, deps);
		}, tr("Saved on the console, and a copy of the old settings was kept. NOVA reads them only as it starts: restart the "
			  "console, run the jailbreak again and send NOVA-HEN."), saveQuietly_ ? Then::Quietly : Then::Nothing);
	else if(loginDue())
		logIn(seenId_, seenAddress_, seenPort_);
	else if(!toolboxDue_.isEmpty() && !sessionAddress_.isEmpty())
	{
		// Once it is logged in, and only if that is still the console on the page.
		const QString due = std::exchange(toolboxDue_, QString());
		if(due == whoIs(seenId_, seenAddress_) && seenAddress_ == sessionAddress_)
			startToolbox(seenId_, seenAddress_, false, true);
	}
#endif
}

// What was said of anything else stays: "Paired.", or a Remove that failed.
void NovaController::logIn(const QString &consoleId, const QString &address, int port)
{
#ifdef ORBISLINK_HAS_NOVA
	if(busy_ || port <= 0 || port > 65535 || !pairedWith(consoleId, address))
		return;
	busy_ = true;
	job_ = { consoleId, address };
	noticed_ = consoleId + QLatin1Char('|') + address + QLatin1Char(':') + QString::number(port);
	failed_.clear();
	loggingIn_ = true;
	emit changed();
	std::thread([this, life = lifeline_, id = consoleId.toStdString(), consoleId, address, port]() {
		const std::string host = address.toStdString();
		NovaDeviceCredential credential = store().load(id, host);
		NovaSessionInfo session;
		const std::shared_ptr<NovaLink> link = looseLink();
		const NovaLinkResult result = link->login(host, static_cast<uint16_t>(port), credential, &session, 5000, true);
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
		life->post([this, consoleId, address, port, result, session, moved, link]() {
			if(moved)
				loadPaired();
			busy_ = loggingIn_ = false;
			const QString who = consoleId + QLatin1Char('|') + address;
			if(!result.ok)
			{
				failed_ = who;
				failure_ = result.code == "UNAUTHENTICATED" ? Failure::Refused : Failure::Login;
				if(sessionAddress_ == address)
					clearSession();
				say(explain(result, false), true);
				messageUntil_ = Until::Login;
				return;
			}
			// The provider that answered the first login must answer every
			// later one; another one is dropped and detected anew.
			const auto known = identities_.constFind(who);
			const std::string change =
				known == identities_.constEnd() ? std::string() : provider::novaIdentityChange(*known, session.identity);
			if(!change.empty())
			{
				identities_.remove(who);
				failed_ = who;
				failure_ = Failure::Login;
				if(sessionAddress_ == address)
					clearSession();
				say(tr("What answers on the NOVA port of %1 is no longer what this PC logged in to (%2). Check "
					"again to detect it anew.").arg(address, QString::fromStdString(change)), true);
				messageUntil_ = Until::Login;
				return;
			}
			identities_.insert(who, session.identity);
			if(sessionAddress_ != address)
				clearSession(); // no other console's numbers under this one's name
			sessionAddress_ = address;
			sessionPort_ = port;
			disksPause_ = 0; // it answers: read now
			disksFailures_ = 0;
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
			settleFunctions(consoleId, address);
			watchEnablers(consoleId, link);
			offerInstaller(consoleId, address, port);
			// Chosen while no NOVA answered, and another app loaded this one.
			if(saveFtpPort_ == 0 && seenId_ == consoleId && seenAddress_ == address && functionsWait(consoleId, address))
			{
				saveId_ = consoleId;
				saveAddress_ = address;
				saveFtpPort_ = seenFtpPort_;
				saveQuietly_ = true;
			}
			if(saidOf(consoleId, address)
				&& (messageUntil_ == Until::Login || (messageUntil_ == Until::FunctionsRun && !functionsWait(consoleId, address))
					|| (messageUntil_ == Until::NoNewPairing && !needsPermission(consoleId, address))))
				say(QString(), false);
			else
				emit changed();
			emit loggedIn();
			tickDisks();
		});
	}).detach();
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(port)
#endif
}

void NovaController::noticeBridge(const QString &consoleId, const QString &address, int port, int ftpPort)
{
	pageAddress_ = address;
	if(enablersLink_ && address != sessionAddress_) // another console is on the page
	{
		stopEnablers();
		noticed_.clear(); // back on that one, it logs in again
	}
	if(port <= 0)
	{
		// The Bridge went away: what it granted is not shown as current, nor a login that failed.
		noticed_.clear();
		seenPort_ = 0; // of whichever console: the page is on this one now
		registerRefused_.remove(whoIs(consoleId, address)); // the next NOVA may give it
		controlRefused_.remove(whoIs(consoleId, address));
		const bool failed = (failure_ == Failure::Login || failure_ == Failure::Refused)
			&& failed_ == consoleId + QLatin1Char('|') + address;
		const bool session = sessionAddress_ == address;
		if(failed)
			failed_.clear();
		if(session)
			clearSession();
		if(failed || session)
			emit changed();
		return;
	}
	// One was found, so what was said of not knowing whether one runs is over, paired or not.
	if(!busy_ && failure_ == Failure::Unclear && failed_ == whoIs(consoleId, address))
	{
		failed_.clear();
		if(saidOf(consoleId, address) && messageUntil_ == Until::Login)
			say(QString(), false);
		else
			emit changed();
	}
	// It came back, or the page changed: a failure from before says nothing of this one.
	if((seenId_ != consoleId || seenAddress_ != address || seenPort_ != port) && pairedWith(consoleId, address)
		&& failed_ == consoleId + QLatin1Char('|') + address)
		failed_.clear();
	seenId_ = consoleId;
	seenAddress_ = address;
	seenPort_ = port;
	seenFtpPort_ = ftpPort > 0 && ftpPort <= 65535 ? ftpPort : 0;
	goOn();
}

#ifdef ORBISLINK_HAS_NOVA
bool NovaController::needsPermission(const QString &consoleId, const QString &address) const
{
	const ConsoleEntry *console = consoleEntry(consoleId, address);
	return console && console->novaNoticesAsked && !noticesGranted(consoleId, address)
		&& (address.isEmpty() || sessionAddress_ != address || runs(noticeState()));
}
#endif

QVariantMap NovaController::panel(const QString &consoleId, const QString &address, int port, const QString &release,
	const QString &version, bool replaceable) const
{
	QVariantMap map;
#ifdef ORBISLINK_HAS_NOVA
	const std::string type = setupTarget(consoleId, address).console;
	NovaPanelFacts facts;
	facts.session = !address.isEmpty() && sessionAddress_ == address;
	facts.answers = port > 0 || facts.session; // the status check comes a little after a login
	facts.paired = pairedWith(consoleId, address);
	const bool elsewhere = busy_ && !job_.is(consoleId, address);
	facts.busy = busy_ ? !elsewhere : seenId_ == consoleId && seenAddress_ == address && loginDue();
	facts.failed = failed_ == consoleId + QLatin1Char('|') + address;
	facts.refused = facts.failed && failure_ == Failure::Refused;
	facts.unclear = facts.failed && failure_ == Failure::Unclear;
	facts.needsPermission = needsPermission(consoleId, address);
	facts.running = release.toStdString();
	facts.runningBase = version.toStdString();
	facts.replaceable = replaceable;
	// The file is kept for every console of that type, the yes is of this one. And only Connect turns LAN access on again.
	if(sendAgreed(consoleId, address) && (!facts.failed || failure_ != Failure::LanOff))
		facts.kept = keptNovaTag(type, defaultNovaKeptFolder());
	facts.newest = newest_.value(QString::fromStdString(type)).toStdString();
	const NovaPanelView view = novaPanelView(facts);
	map[QStringLiteral("state")] = QLatin1String(panelState(view.state));
	map[QStringLiteral("action")] = QLatin1String(panelAction(view.action));
	map[QStringLiteral("orReconnect")] = view.orReconnect;
	map[QStringLiteral("agreed")] = sendAgreed(consoleId, address);
	map[QStringLiteral("restartFirst")] = view.restartFirst;
	map[QStringLiteral("version")] = view.upToDev2 ? tr("%1, dev.2 or earlier").arg(version)
		: release.isEmpty()                         ? version
													: release;
	map[QStringLiteral("newest")] = QString::fromStdString(facts.newest);
	const ConsoleEntry *other = elsewhere ? consoleEntry(job_.id, job_.address) : nullptr;
	map[QStringLiteral("workingOn")] = !elsewhere ? QString()
		: other && !other->name.empty()           ? QString::fromStdString(other->name)
												  : job_.address;
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(port)
	Q_UNUSED(release)
	Q_UNUSED(version)
	Q_UNUSED(replaceable)
#endif
	return map;
}

void NovaController::checkNewest(const QString &consoleId, const QString &address, bool now)
{
#ifdef ORBISLINK_HAS_NOVA
	const std::string console = setupTarget(consoleId, address).console;
	const QString type = QString::fromStdString(console);
	const auto asked = newestAskedAt_.constFind(type);
	const qint64 age = asked == newestAskedAt_.constEnd() ? kNewestEveryMs : host_.now() - *asked;
	if(type.isEmpty() || (!now && age >= 0 && age < kNewestEveryMs))
		return;
	newestAskedAt_[type] = host_.now();
	const auto cancel = std::make_shared<std::atomic<bool>>(false); // never set: a few seconds at most
	std::thread([this, life = lifeline_, console, type, release = releaseDeps(cancel)]() {
		const NovaSetupResult result = newestNovaRelease(console, release);
		life->post([this, type, result]() {
			const QString tag = QString::fromStdString(result.release.tag);
			if(!result.ok() || newest_.value(type) == tag)
				return;
			newest_[type] = tag;
			emit changed();
		});
	}).detach();
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(now)
#endif
}

void NovaController::readLog(const QString &consoleId, const QString &address, int port)
{
#ifdef ORBISLINK_HAS_NOVA
	if(port <= 0 || port > 65535 || address.isEmpty() || sessionAddress_ != address)
		return;
	const int generation = ++logGeneration_;
	logNote_ = tr("Reading…");
	emit logChanged();
	std::thread([this, life = lifeline_, generation, id = consoleId.toStdString(), host = address.toStdString(), port,
					known = identities_.value(consoleId + QLatin1Char('|') + address)]() {
		std::vector<NovaLogLine> lines;
		const NovaLinkResult result =
			NovaLink().readLog(host, static_cast<uint16_t>(port), store().load(id, host), known, kLogLines, &lines);
		life->post([this, generation, result, lines = std::move(lines)]() {
			if(generation != logGeneration_)
				return;
			log_.clear();
			for(const NovaLogLine &line : lines)
				log_.append(QVariantMap { { QStringLiteral("time"), QString::fromStdString(line.time) },
					{ QStringLiteral("level"), QString::fromStdString(line.level) },
					{ QStringLiteral("source"), QString::fromStdString(line.source) },
					{ QStringLiteral("message"), QString::fromStdString(line.message) } });
			logNote_ = result.ok ? QString() : explain(result, false);
			emit logChanged();
		});
	}).detach();
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(port)
#endif
}

void NovaController::updateConsole(const QString &consoleId, const QString &address,
	const std::function<void(ConsoleEntry &)> &change)
{
	const ConsoleEntry *entry = consoleEntry(consoleId, address);
	if(!entry)
		return;
	host_.updateSettings([index = entry - host_.settings().consoles.data(), &change](
							 Settings &s) { change(s.consoles[static_cast<size_t>(index)]); });
}

void NovaController::clearFunctions(const QString &consoleId, const QString &address)
{
	registerAsked_.remove(whoIs(consoleId, address));
	controlAsked_.remove(whoIs(consoleId, address));
	updateConsole(consoleId, address, [](ConsoleEntry &console) { console.forgetNova(); });
}

bool NovaController::functionOn(const QString &consoleId, const QString &address, bool notices) const
{
	const ConsoleEntry *console = built() ? consoleEntry(consoleId, address) : nullptr;
	return console && (notices ? console->novaNotices || console->novaNoticesAsked
							   : console->novaDiskSpace.value_or(console->novaDiskSpaceRuns));
}

bool NovaController::functionsWait(const QString &consoleId, const QString &address) const
{
#ifdef ORBISLINK_HAS_NOVA
	const NovaFunctions waiting = setupTarget(consoleId, address).functions;
	// Refused: on there, and it is the pairing that lacks the permission.
	return waiting.diskSpace || waiting.remotePlay || waiting.power || (waiting.notices && !(sessionAddress_ == address && runs(noticeState())));
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	return false;
#endif
}

void NovaController::allow(QSet<QString> &asked, const QString &consoleId, const QString &address, int ftpPort, const QString &settings)
{
#ifdef ORBISLINK_HAS_NOVA
	if(ftpPort <= 0 || ftpPort > 65535 || address.isEmpty())
		return;
	asked.insert(whoIs(consoleId, address));
	saveId_ = consoleId;
	saveAddress_ = address;
	saveFtpPort_ = ftpPort;
	saveSettings_ = settings;
	saveQuietly_ = false;
	emit changed();
	goOn();
#else
	Q_UNUSED(asked)
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(ftpPort)
	Q_UNUSED(settings)
#endif
}

void NovaController::allowRegister(const QString &consoleId, const QString &address, int ftpPort, const QString &settings)
{
	allow(registerAsked_, consoleId, address, ftpPort, settings);
}

void NovaController::allowControl(const QString &consoleId, const QString &address, int ftpPort, const QString &settings)
{
	allow(controlAsked_, consoleId, address, ftpPort, settings);
}

bool NovaController::controlWaits(const QString &consoleId, const QString &address) const
{
	return controlAsked_.contains(whoIs(consoleId, address));
}

bool NovaController::controlRefused(const QString &consoleId, const QString &address) const
{
	return controlRefused_.contains(whoIs(consoleId, address));
}

bool NovaController::toolboxWanted(const QString &consoleId, const QString &address) const
{
	const ConsoleEntry *console = consoleEntry(consoleId, address);
	return !console || !console->novaNoToolbox;
}

void NovaController::sendToolbox(const QString &consoleId, const QString &address, bool whileUnknown)
{
#ifdef ORBISLINK_HAS_NOVA
	startToolbox(consoleId, address, whileUnknown, false);
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(whileUnknown)
#endif
}

#ifdef ORBISLINK_HAS_NOVA
void NovaController::offerInstaller(const QString &consoleId, const QString &address, int port)
{
	const bool ready = port > 0 && sessionAddress_ == address && installsState() == QLatin1String("ready");
	const std::string host = address.toStdString();
	if(!ready && !provider::novaInstaller(host))
		return;
	provider::setNovaInstaller(host, !ready ? nullptr
		: makeNovaInstaller(host, static_cast<uint16_t>(port),
			[id = consoleId.toStdString(), host]() { return store().load(id, host); }, identityOf(consoleId, address)));
	emit installerChanged();
}

// `byItself`: after a Connect, which went well whatever comes of this.
void NovaController::startToolbox(const QString &consoleId, const QString &address, bool whileUnknown, bool byItself)
{
	if(busy_ || address.isEmpty() || setupTarget(consoleId, address).console != "ps5")
		return;
	cancelPairing();
	job_ = { consoleId, address };
	if(host_.loaderTurn && !host_.loaderTurn(true))
	{
		if(!byItself)
			say(tr("Another action is still running on the console: try again once it is done."), true);
		return;
	}
	busy_ = true;
	const QString before = byItself ? message_ : QString();
	const auto cancel = std::make_shared<std::atomic<bool>>(false);
	setupCancel_ = cancel;
	const int generation = ++generation_;
	say(tr("Looking for what runs on the console, before NOVA's toolbox is sent…"), false);
	std::thread([this, life = lifeline_, generation, consoleId, address, whileUnknown, byItself, before, cancel,
					target = setupTarget(consoleId, address), release = releaseDeps(cancel)]() {
		NovaSetupDeps deps;
		deps.release = release;
		deps.credentialsPath = NovaCredentialStore::defaultPath();
		deps.cancel = cancel.get();
		deps.stage = [this, life, generation](NovaSetupStage stage) {
			life->post([this, generation, stage]() {
				if(generation == generation_ && stage != NovaSetupStage::Checking)
					say(stage == NovaSetupStage::Downloading ? tr("Downloading NOVA's toolbox and checking it…")
							: stage == NovaSetupStage::Sending ? tr("Sending NOVA's toolbox to the console…")
															   : tr("Waiting for NOVA's toolbox to start…"),
						false);
			});
		};
		const NovaSetupResult result = sendNovaToolbox(target, whileUnknown, deps);
		life->post([this, generation, consoleId, address, byItself, before, result]() {
			if(host_.loaderTurn)
				host_.loaderTurn(false);
			if(generation != generation_)
				return;
			busy_ = false;
			setupCancel_.reset();
			const QString lead = before.isEmpty() ? QString() : before + QLatin1Char(' ');
			if(result.ok())
				say(lead + tr("NOVA's toolbox runs on the console: an install under way ends even with this PC turned off, and its menu is in "
							  "the console's Settings."), false);
			else if(result.error == NovaSetupError::EnablerUnknown && !byItself)
			{
				say(explainSetup(result, 0), false);
				emit toolboxAsked();
				return;
			}
			// A release from before it, or a try nobody asked for: NOVA is connected all the same.
			else if(byItself && result.error != NovaSetupError::OtherEnabler && result.error != NovaSetupError::ToolboxRefused)
				say(before, false);
			else if(result.error == NovaSetupError::NotPublished)
				say(tr("There is no test version of NOVA's toolbox yet. Try again later."), true);
			else
				say(lead + explainSetup(result, NovaSetupTarget().loaderPort), !byItself && result.error != NovaSetupError::OtherEnabler);
			if(result.ok())
				logIn(consoleId, address, kNovaBridgePort); // the queue is one of NOVA's functions from now on
		});
	}).detach();
}
#endif

bool NovaController::registerWaits(const QString &consoleId, const QString &address) const
{
	return registerAsked_.contains(whoIs(consoleId, address));
}

bool NovaController::registerRefused(const QString &consoleId, const QString &address) const
{
	return registerRefused_.contains(whoIs(consoleId, address));
}

provider::NovaIdentity NovaController::identityOf(const QString &consoleId, const QString &address) const
{
	return identities_.value(whoIs(consoleId, address));
}

void NovaController::chooseFunctions(const QString &consoleId, const QString &address, int ftpPort, int port,
	bool diskSpace, bool notices, const QString &settings)
{
#ifdef ORBISLINK_HAS_NOVA
	updateConsole(consoleId, address, [&](ConsoleEntry &entry) {
		entry.novaDiskSpace = diskSpace;
		entry.novaNoticesAsked = notices && !entry.novaNotices;
		entry.novaNotices = notices && entry.novaNotices;
	});
	if(sessionAddress_ == address)
		settleFunctions(consoleId, address);
	if(port > 0 && ftpPort > 0 && ftpPort <= 65535)
	{
		saveId_ = consoleId;
		saveAddress_ = address;
		saveFtpPort_ = ftpPort;
		saveSettings_ = settings;
		saveQuietly_ = false;
	}
	if(messageUntil_ == Until::NoNewPairing && saidOf(consoleId, address) && !needsPermission(consoleId, address))
	{
		failed_.clear();
		say(QString(), false); // turned off again
	}
	if(messageUntil_ == Until::FunctionsRun && saidOf(consoleId, address) && !functionsWait(consoleId, address))
		say(QString(), false); // turned off again
	emit changed();
	goOn();
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(ftpPort)
	Q_UNUSED(port)
	Q_UNUSED(diskSpace)
	Q_UNUSED(notices)
	Q_UNUSED(settings)
#endif
}

#ifdef ORBISLINK_HAS_NOVA
void NovaController::settleFunctions(const QString &consoleId, const QString &address)
{
	// Runs with them, or has no such function; refused once already, it says nothing of them.
	const QString who = whoIs(consoleId, address);
	if(registerState() != QLatin1String("off") && !registerRefused_.contains(who))
		registerAsked_.remove(who);
	if(powerState() != QLatin1String("off") && !controlRefused_.contains(who))
		controlAsked_.remove(who);
	const ConsoleEntry *console = consoleEntry(consoleId, address);
	if(!console)
		return;
	const QString space = spaceState(), notices = noticeState();
	const bool noSpace = space == QLatin1String("missing") && console->novaDiskSpace.value_or(false);
	const bool wanted = console->novaNotices || console->novaNoticesAsked;
	// Off there, or on and this PC's pairing lacks the permission: they wait. A NOVA without them ends that.
	const bool ready = wanted && notices == QLatin1String("ready");
	const bool asked = wanted && (notices == QLatin1String("off") || notices == QLatin1String("refused"));
	const bool settled = notices == QLatin1String("unavailable")
		|| (console->novaNotices == ready && console->novaNoticesAsked == asked);
	if(settled && !noSpace && console->novaDiskSpaceRuns == runs(space))
		return;
	updateConsole(consoleId, address, [&](ConsoleEntry &entry) {
		entry.novaDiskSpaceRuns = runs(space);
		if(noSpace)
			entry.novaDiskSpace.reset();
		if(!settled)
		{
			entry.novaNotices = ready;
			entry.novaNoticesAsked = asked;
		}
	});
}
#endif

const ConsoleEntry *NovaController::consoleEntry(const QString &consoleId, const QString &address) const
{
	const std::string id = consoleId.toStdString();
	const std::string where = address.toStdString();
	// The entry at that address with that host-id; else the first there, as the panel shows.
	const ConsoleEntry *found = nullptr;
	for(const ConsoleEntry &console : host_.settings().consoles)
		if(console.address == where && (!found || (found->hostId != id && console.hostId == id)))
			found = &console;
	return found;
}

QString NovaController::functionState(Function function) const
{
#ifdef ORBISLINK_HAS_NOVA
	const QString capability = function == Function::Space ? QStringLiteral("storage.space")
		: function == Function::Notice					   ? QStringLiteral("console.notify")
		: function == Function::Enablers				   ? QStringLiteral("system.enablers")
		: function == Function::Sensors				   ? QStringLiteral("telemetry.metrics")
		: function == Function::Power				   ? QStringLiteral("power.off")
		: function == Function::Installs			   ? QStringLiteral("installs.queue")
														   : QStringLiteral("remoteplay.register");
	if(sessionAddress_.isEmpty())
		return QString();
	for(const QVariant &entry : capabilities_)
	{
		const QVariantMap row = entry.toMap();
		if(row.value(QStringLiteral("id")).toString() != capability)
			continue;
		return !row.value(QStringLiteral("supported")).toBool() ? QStringLiteral("off")
			: !row.value(QStringLiteral("granted")).toBool()    ? QStringLiteral("refused")
			: !row.value(QStringLiteral("available")).toBool()  ? QStringLiteral("unavailable")
															   : QStringLiteral("ready");
	}
	return QStringLiteral("missing");
#else
	Q_UNUSED(function)
	return QString();
#endif
}

QString NovaController::functionNote(const QString &state, bool notices) const
{
#ifdef ORBISLINK_HAS_NOVA
	if(state == QLatin1String("missing"))
		return tr("The NOVA on this console does not have this function. It needs a newer NOVA.");
	if(state == QLatin1String("off"))
		return tr("This NOVA has the function, but it is turned off on the console. To turn it on, set \"%1\" to true "
				  "under \"features\" in %2, then start NOVA again.")
			.arg(notices ? QStringLiteral("notify") : QStringLiteral("disk_space"), QLatin1String(kNovaConfigPath));
	if(state == QLatin1String("refused"))
		return notices ? tr("This NOVA has the function turned on, but this PC was paired without the permission for it "
							"(NOTIFY_CONSOLE). To use it, pair again.")
					   : tr("This NOVA has the function turned on, but this PC was paired without the permission for it "
							"(READ_TELEMETRY). Forget this PC and pair it again.");
	if(state == QLatin1String("unavailable"))
		return tr("This NOVA has the function turned on, but cannot use it right now. Check again later.");
#else
	Q_UNUSED(state)
	Q_UNUSED(notices)
#endif
	return QString();
}

void NovaController::watchEnablers(const QString &consoleId, std::shared_ptr<NovaLink> link)
{
#ifdef ORBISLINK_HAS_NOVA
	const bool elsewhere = !pageAddress_.isEmpty() && pageAddress_ != sessionAddress_;
	if(elsewhere)
		noticed_.clear(); // back on this one, it logs in again
	if(elsewhere || functionState(Function::Enablers) != QLatin1String("ready"))
		return stopEnablers();
	// What it said before this login stays until it is read again.
	++enablersGeneration_;
	readingEnablers_ = false;
	letGo(enablersLink_);
	enablersLink_ = std::move(link);
	enablersId_ = consoleId;
	enablersFailures_ = 0;
	enablersTimer_->start(kEnablersEveryMs);
	tickEnablers();
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(link)
#endif
}

void NovaController::stopEnablers()
{
	enablersTimer_->stop();
	readingEnablers_ = false;
	++enablersGeneration_; // one still being read is answered into the void
	letGo(enablersLink_);
	if(!sessionAddress_.isEmpty())
		provider::consoleRuns(sessionAddress_.toStdString(), {});
}

void NovaController::tickEnablers()
{
#ifdef ORBISLINK_HAS_NOVA
	if(!enablersLink_ || readingEnablers_)
		return;
	readingEnablers_ = true;
	std::thread([this, life = lifeline_, link = enablersLink_, generation = enablersGeneration_, id = enablersId_.toStdString(),
					host = sessionAddress_.toStdString(), port = sessionPort_,
					known = identities_.value(whoIs(enablersId_, sessionAddress_))]() {
		NovaEnablers told;
		const NovaLinkResult result = link->readEnablers(host, static_cast<uint16_t>(port), store().load(id, host), known, &told);
		life->post([this, generation, host, result, told]() {
			if(generation != enablersGeneration_)
				return;
			readingEnablers_ = false;
			provider::consoleRuns(host, told.running()); // nobody, when it did not answer
			if(!result.ok && enablersFailures_ == 0)
				logWarning("NOVA Bridge: which jailbreak runs: " + result.code + ": " + result.message);
			enablersFailures_ = result.ok ? 0 : enablersFailures_ + 1;
			// Asked again it logs in first, and each login makes NOVA write to the console's disk.
			if(result.ok || connectionLost(result))
				enablersTimer_->start(kEnablersEveryMs << std::clamp(enablersFailures_ - 1, 0, 4));
			else
				stopEnablers(); // a refusal: until the next login
		});
	}).detach();
#endif
}

void NovaController::watchDisks(const QString &consoleId, const QString &address, int port)
{
#ifdef ORBISLINK_HAS_NOVA
	if(port <= 0 || port > 65535 || address.isEmpty() || sessionAddress_ != address
		|| (disksTimer_->isActive() && disksId_ == consoleId && disksAddress_ == address && disksPort_ == port))
		return;
	stopDisks();
	// Shown again soon: what there was, at once. Later: as the first time.
	if(std::none_of(disks_.cbegin(), disks_.cend(),
		   [this](const QVariant &row) { return diskFresh(row.toMap().value(QStringLiteral("disk")).toString()); }))
		setDisks({});
	if(disksAddress_ != address)
		disksFailing_.clear();
	disksId_ = consoleId;
	disksAddress_ = address;
	disksPort_ = port;
	disksFailures_ = 0;
	disksPause_ = std::min(disksPause_, kDisksEveryMs);
	disksTimer_->start(kDisksTickMs);
	// Once the window has settled: another console in use changes its id, its address and its port one after the other.
	QMetaObject::invokeMethod(this, &NovaController::tickDisks, Qt::QueuedConnection);
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(port)
#endif
}

void NovaController::stopDisks()
{
	disksTimer_->stop();
	readingDisks_ = false;
	++disksGeneration_; // one still being read is answered into the void
	letGo(disksLink_);
}

void NovaController::setDisks(const QVariantList &disks)
{
	if(disks == disks_)
		return;
	disks_ = disks;
	emit disksChanged();
}

void NovaController::setSensors(const QVariantMap &sensors)
{
	if(sensors == sensors_)
		return;
	sensors_ = sensors;
	emit sensorsChanged();
}

void NovaController::tickDisks()
{
#ifdef ORBISLINK_HAS_NOVA
	if(!disksTimer_->isActive())
		return;
	// No old number stays, whatever the console does. An empty USB place that is not read is still no news.
	QVariantList disks = disks_;
	for(QVariant &row : disks)
	{
		const QVariantMap disk = row.toMap();
		const QString name = disk.value(QStringLiteral("disk")).toString();
		if(!diskFresh(name)
			&& !(name.startsWith(QLatin1String("usb")) && disk.value(QStringLiteral("state")) == QLatin1String("absent")))
			row = diskRow(name, NovaDisk());
	}
	setDisks(disks);
	if(!fresh(sensorsReadAt_))
		setSensors({});

	const qint64 now = host_.now();
	// Either without the other: the free space may be turned off, and a NOVA may have no sensors.
	const bool withDisks = spaceState() == QLatin1String("ready"), withSensors = sensorsState() == QLatin1String("ready");
	// A clock set back does not hold the next reading.
	if(readingDisks_ || (!withDisks && !withSensors) || (now >= disksAskedAt_ && now - disksAskedAt_ < disksPause_))
		return;
	readingDisks_ = true;
	disksAskedAt_ = now;
	disksPause_ = kDisksEveryMs; // until it is answered: hidden and shown again, the card does not log in at once
	if(!disksLink_)
		disksLink_ = std::make_shared<NovaLink>();
	std::thread([this, life = lifeline_, link = disksLink_, generation = disksGeneration_, id = disksId_.toStdString(),
					host = disksAddress_.toStdString(), port = disksPort_, now,
					withDisks, withSensors,
					known = identities_.value(disksId_ + QLatin1Char('|') + disksAddress_)]() {
		std::vector<NovaDisk> read;
		const NovaDeviceCredential saved = store().load(id, host);
		NovaLinkResult result;
		if(withDisks)
			result = link->readDisks(host, static_cast<uint16_t>(port), saved, known, &read);
		// A console without them costs the disks nothing: what fails here is only not shown.
		NovaReadings told;
		bool sensed = false;
		if(withSensors && (result.ok || !withDisks))
		{
			const NovaLinkResult asked = link->readSensors(host, static_cast<uint16_t>(port), saved, known, &told);
			sensed = asked.ok;
			if(!withDisks)
				result = asked;
		}
		life->post([this, generation, now, result, read, sensed, told, withDisks]() {
			if(generation != disksGeneration_)
				return;
			if(sensed)
			{
				QVariantMap sensors;
				for(const auto &[name, value] : told)
					sensors.insert(QString::fromStdString(name), value);
				sensorsReadAt_ = now;
				setSensors(sensors);
				emit sensorsRead();
			}
			readingDisks_ = false;
			sayDiskFailure(QString(), result.ok ? std::string() : result.code + ": " + result.message);
			disksFailures_ = result.ok ? 0 : disksFailures_ + 1;
			// No answer, or the session over: soon again, then less and less. A refusal is not taken back in seconds.
			disksPause_ = result.ok ? kDisksEveryMs
				: connectionLost(result)
				? std::min(kDisksEveryMs << std::min(disksFailures_ - 1, 4), kDisksLongestPauseMs)
				: kDisksLongestPauseMs;
			disksPause_ = std::max<qint64>(disksPause_, result.retryAfterMs);
			QVariantList disks;
			for(const NovaDisk &disk : read)
			{
				const QString name = QString::fromStdString(disk.name);
				const bool failed = disk.state == NovaDisk::State::Failed;
				const bool unanswered = failed && !result.ok; // the connection was lost first: no news of this disk
				if(!unanswered)
					sayDiskFailure(name, failed ? disk.error : std::string());
				// One failure is not worth a flicker: what it said stays for its 15 s.
				const auto before = std::find_if(disks_.cbegin(), disks_.cend(),
					[&name](const QVariant &row) { return row.toMap().value(QStringLiteral("disk")) == name; });
				if(!failed)
					diskReadAt_[name] = now;
				if(before != disks_.cend() && (unanswered || (failed && diskFresh(name))))
					disks.append(*before);
				else if(!unanswered || !name.startsWith(QLatin1String("usb")))
					disks.append(diskRow(name, disk));
			}
			if(!read.empty())
				setDisks(disks);
			else if(withDisks && disks_.isEmpty()) // never read: the two that are always listed say so
				setDisks({ diskRow(QStringLiteral("internal"), NovaDisk()), diskRow(QStringLiteral("external"), NovaDisk()) });
		});
	}).detach();
#endif
}

#ifdef ORBISLINK_HAS_NOVA
bool NovaController::diskFresh(const QString &disk) const
{
	const auto readAt = diskReadAt_.constFind(disk);
	return readAt != diskReadAt_.constEnd() && fresh(*readAt);
}

bool NovaController::fresh(qint64 readAt) const
{
	const qint64 age = host_.now() - readAt;
	return age >= 0 && age <= kDisksOldestMs - kDisksTickMs; // the next look is a tick away
}

void NovaController::sayDiskFailure(const QString &disk, const std::string &why)
{
	const std::string what = "NOVA Bridge: free space" + (disk.isEmpty() ? std::string() : " of " + disk.toStdString());
	if(why.empty())
	{
		if(disksFailing_.remove(disk))
			logInfo(what + " is read again.");
	}
	else if(!disksFailing_.contains(disk))
	{
		disksFailing_.insert(disk);
		logWarning(what + ": " + why);
	}
}
#endif

bool NovaController::noticesOn(const QString &consoleId, const QString &address) const
{
	const ConsoleEntry *console = built() ? consoleEntry(consoleId, address) : nullptr;
	return console && console->novaNotices;
}

bool NovaController::noticesGranted(const QString &consoleId, const QString &address) const
{
	return granted(consoleId, address, "NOTIFY_CONSOLE");
}

bool NovaController::granted(const QString &consoleId, const QString &address, const char *scope) const
{
#ifdef ORBISLINK_HAS_NOVA
	const std::string id = consoleId.toStdString();
	const std::string where = address.toStdString();
	return std::any_of(pairings_.cbegin(), pairings_.cend(), [&](const NovaDeviceCredential &pairing) {
		return pairing.isFor(id, where)
			&& std::count(pairing.grantedScopes.cbegin(), pairing.grantedScopes.cend(), scope) > 0;
	});
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(scope)
	return false;
#endif
}

void NovaController::storeNotices(const QString &consoleId, const QString &address, bool on)
{
	if(noticesOn(consoleId, address) == on && functionOn(consoleId, address, true) == on)
		return;
	updateConsole(consoleId, address, [on](ConsoleEntry &console) {
		console.novaNotices = on;
		console.novaNoticesAsked = false;
	});
}

void NovaController::setNotices(const QString &consoleId, const QString &address, bool on)
{
	if(!on || (sessionAddress_ == address && noticeState() == QLatin1String("ready")))
		storeNotices(consoleId, address, on);
	noticeMessage_.clear();
	emit changed(); // refused too: the switch goes back
}

#ifdef ORBISLINK_HAS_NOVA
void NovaController::turnNoticesOn(const QString &consoleId, const QString &address)
{
	if(noticesGranted(consoleId, address))
		storeNotices(consoleId, address, true);
}

void NovaController::sendNotice(const QString &consoleId, const QString &address, int port, NovaNotice notice)
{
	if(sendingNotice_ || port <= 0 || port > 65535 || !noticesOn(consoleId, address) || !pairedWith(consoleId, address))
		return;
	const bool test = notice == NovaNotice::Test;
	sendingNotice_ = true;
	noticeMessage_.clear();
	emit changed();
	std::thread([this, life = lifeline_, id = consoleId.toStdString(), host = address.toStdString(), port, notice, test,
					portuguese = host_.settings().language == "pt_PT",
					known = identities_.value(consoleId + QLatin1Char('|') + address)]() {
		const NovaLinkResult result =
			NovaLink().sendNotice(host, static_cast<uint16_t>(port), store().load(id, host), known, notice, portuguese);
		if(!result.ok)
			logInfo("NOVA Bridge: notice not sent: " + result.code + ": " + result.message);
		life->post([this, result, test]() {
			sendingNotice_ = false;
			if(result.code == "RATE_LIMITED")
				noticesHeldUntil_ = QDateTime::currentMSecsSinceEpoch() + result.retryAfterMs;
			if(test)
			{
				noticeMessageIsError_ = !result.ok;
				noticeMessage_ = result.ok ? tr("Sent. Look at the TV: NOVA does not say whether it showed.")
					: result.code == "RATE_LIMITED"
					? tr("NOVA shows only a few notices a minute, and there were enough of them. Try again in %n second(s).",
						  "", static_cast<int>(std::max<int64_t>(1, (result.retryAfterMs + 999) / 1000)))
					: tr("The notice was not sent. What NOVA said is in Log and diagnostics.");
			}
			emit changed();
		});
	}).detach();
}
#endif

void NovaController::sendTestNotice(const QString &consoleId, const QString &address, int port)
{
#ifdef ORBISLINK_HAS_NOVA
	sendNotice(consoleId, address, port, NovaNotice::Test);
#else
	Q_UNUSED(consoleId)
	Q_UNUSED(address)
	Q_UNUSED(port)
#endif
}

void NovaController::jobEnded(const QString &address, bool install, int port)
{
#ifdef ORBISLINK_HAS_NOVA
	const ConsoleEntry *console = consoleEntry(QString(), address);
	if(!console || QDateTime::currentMSecsSinceEpoch() < noticesHeldUntil_)
		return;
	sendNotice(QString::fromStdString(console->hostId), address, port > 0 ? port : kNovaBridgePort,
		install ? NovaNotice::InstallFinished : NovaNotice::TransferFinished);
#else
	Q_UNUSED(address)
	Q_UNUSED(install)
	Q_UNUSED(port)
#endif
}

} // namespace orbislink
