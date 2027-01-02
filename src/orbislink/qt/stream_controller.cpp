// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/stream_controller.h"

#include "orbislink/net/lan_scan.h"
#include "orbislink/net/link_rate.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/stream/discovery.h"

#include "orbislink/qt/frame_image.h"
#include "orbislink/qt/translate_message.h"
#include "orbislink/stream/account_id.h"
#include "orbislink/stream/stream_trace.h"
#include "orbislink/common/util.h"

#include <QDateTime>
#include <QKeySequence>
#include <QTimer>

#include "orbislink/common/log.h"

#include <QMetaObject>
#include <algorithm>
#include <chrono>
#include <thread>
#include <QSet>
#include <set>
#include <map>

#include <chiaki/common.h>
#include <chiaki/controller.h>

namespace orbislink {

namespace {

// The same Account ID in the three forms, so QML can show the other
// two while one of them is being typed.
QVariantMap formsFromAccountId(const AccountId &id)
{
	QVariantMap keyMap;
	keyMap[QStringLiteral("valid")] = id.valid;
	keyMap[QStringLiteral("base64")] = QString::fromStdString(id.base64);
	keyMap[QStringLiteral("hex")] = QString::fromStdString(id.hex);
	keyMap[QStringLiteral("decimal")] = QString::fromStdString(id.decimal);
	keyMap[QStringLiteral("format")] = QString::fromStdString(id.format);
	keyMap[QStringLiteral("error")] = translateMessage(id.error);
	return keyMap;
}

} // namespace

namespace {

// Longer than a Wi-Fi network takes to change from one access point to another.
constexpr int kSilentSeconds = 8;
// A session that came back by itself, and nothing came yet: slower than one that was playing.
constexpr int kSilentBackSeconds = 20;
constexpr qint64 kReturnForMs = 60000;
// More losses than this in that time are not one bad moment of the network.
constexpr int kReturnsAtMost = 5;
constexpr qint64 kReturnsWithinMs = 600000;

// For how long something takes: the clock on the wall can be set back or ahead meanwhile.
qint64 steadyMs()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
}

QString stateName(HostState state)
{
	switch(state)
	{
		case HostState::Ready: return QStringLiteral("ready");
		case HostState::Standby: return QStringLiteral("standby");
		case HostState::Unknown: break;
	}
	return QStringLiteral("unknown");
}

} // namespace

StreamController::StreamController(QObject *parent)
	: QObject(parent), store_(CredentialStore::defaultPath()),
	  registration_(std::make_unique<StreamRegistration>()),
	  session_(std::make_shared<StreamSession>())
{
	// Every captured frame goes to chiaki's encoder. Capture runs on the
	// interface thread (QAudioSource signals), and the session protects
	// itself with its own mutex.
	microphone_.setFrameCallback([this](const int16_t *pcm, size_t samples) {
		session_->sendMicrophoneFrame(pcm, samples);
	});

	session_->setStateCallback([this](SessionState state, const std::string &detail) {
		const QString slug = QString::fromLatin1(sessionStateName(state));
		const QString message = translateMessage(detail);
		QMetaObject::invokeMethod(
			this, [this, state, message]() { handleSessionState(state, message); }, Qt::QueuedConnection);
	});

	session_->setFrameCallback([this](AVFrame *frame) { video_.presentFrame(frame); });

	// Recording: the session hands the stream as it arrives to the recorder,
	// which asks the console for a keyframe when it starts. A weak pointer:
	// the recorder's thread must not keep a finished session alive.
	session_->setEncodedSink(capture_.recorder());
	capture_.setKeyframeRequest([weak = std::weak_ptr<StreamSession>(session_)]() {
		if(std::shared_ptr<StreamSession> session = weak.lock())
			session->requestKeyframe();
	});
	connect(&capture_, &StreamCapture::notify, this, &StreamController::notify);

	session_->setDisplayCallback([this](bool blocked) {
		QMetaObject::invokeMethod(
			this,
			[this, blocked]() {
				if(!display_.setBlocked(blocked))
					return;
				logInfo(blocked ? "Remote Play: the console is showing something it does not stream."
								: "Remote Play: the console is streaming the picture again.");
				emit sessionChanged();
				if(blocked)
					emit notify(tr("Remote Play"),
						tr("The console is showing something it does not stream, such as a video app "
						   "(YouTube, Netflix…). Close it or go back to the home screen and the picture "
						   "comes back."),
						false);
			},
			Qt::QueuedConnection);
	});

	session_->setRumbleCallback([this](uint8_t left, uint8_t right) {
		QMetaObject::invokeMethod(
			this, [this, left, right]() { gamepad_.rumble(left, right); },
			Qt::QueuedConnection);
	});

	// The adaptive triggers: kept, and on the controller only while this
	// session is the one played.
	session_->setTriggerEffectsCallback([this](const dualsense::TriggerEffects &effects, uint8_t reduction) {
		QMetaObject::invokeMethod(
			this,
			[this, effects, reduction]() {
				if(!streaming_)
					return;
				triggers_ = effects;
				triggerReduction_ = reduction;
				if(inputActive_)
					gamepad_.setTriggerEffects(effects, reduction);
			},
			Qt::QueuedConnection);
	});

	// An audio failure must not stay as just a line in the log: notify.
	connect(&audio_, &AudioOutput::failed, this, [this](const QString &reason) {
		emit audioChanged();
		emit notify(tr("Sound"),
			tr("%1 The video carries on; you will not hear the game.").arg(reason), true);
	});
	connect(&audio_, &AudioOutput::started, this, [this](const QString &device) {
		emit audioChanged();
		logInfo("Remote Play sound through " + device.toStdString());
	});

	session_->setAudioCallbacks(
		[this](unsigned int channels, unsigned int rate) { audio_.configure(channels, rate); },
		[this](const int16_t *pcm, size_t samples) { audio_.write(pcm, samples); });

	session_->setLoginPinCallback([this](bool incorrect) {
		QMetaObject::invokeMethod(
			this, [this, incorrect]() { answerLoginPin(incorrect); },
			Qt::QueuedConnection);
	});

	// The physical controller is only read during the session.
	connect(&gamepad_, &Gamepad::stateChanged, this,
		[this](const StreamSession::ControllerState &state) {
			padState_ = state;
			updatePadPressed();
			// With two sessions, only the one played gets the controller (the
			// key map's drawing still lights up).
			if(inputActive_)
				sendInput();
		});
	connect(&gamepad_, &Gamepad::buttonDown, this, &StreamController::padButtonDown);
	connect(&gamepad_, &Gamepad::touchChanged, this, &StreamController::padTouch);
	connect(&gamepad_, &Gamepad::connectedChanged, this, &StreamController::gamepadChanged);

	connect(&video_, &VideoBridge::firstFrame, this, [this](int width, int height) {
		frameWidth_ = lastFrameWidth_ = width;
		frameHeight_ = lastFrameHeight_ = height;
		emit videoChanged();

		// The console may send less than it was asked for without telling
		// anyone. A non-Pro PS4 does not do 1080p: chiaki lowers the request
		// by itself (video_profile_auto_downgrade) and the stream comes out
		// at 720p. Without this, whoever chose 1080p is left looking at the
		// same picture as always thinking the setting is useless.
		if(height > 0 && resolution_ > 0 && height < resolution_)
		{
			const QString received = tr("%1×%2").arg(width).arg(height);
			if(resolution_ == 1080 && height == 720)
			{
				emit notify(tr("Remote Play"),
					tr("You asked for 1080p and the console is sending %1. Remote Play on a PS4 that is not a "
						"Pro does not go above 720p, and the request is downgraded automatically.").arg(received),
					false);
			}
			else
			{
				emit notify(tr("Remote Play"),
					tr("You asked for %1p and the console is sending %2.")
						.arg(resolution_).arg(received),
					false);
			}
		}
	});

	// Measured fps, once per second. It is the only honest way to answer
	// "is this really at 60?": count what reaches the screen.
	fpsTimer_ = new QTimer(this);
	fpsTimer_->setInterval(1000);
	connect(fpsTimer_, &QTimer::timeout, this, [this]() {
		const qint64 now = video_.framesDelivered();
		measuredFps_ = static_cast<int>(now - lastFrameCount_);
		lastFrameCount_ = now;
		emit videoChanged();
		// The picture is back even when chiaki never says so. The picture is
		// only read while the notice is up.
		const std::optional<PictureSample> picture
			= display_.blocked() ? pictureSampleFromVideoFrame(video_.lastFrame()) : std::nullopt;
		if(display_.framesInSecond(measuredFps_, picture ? &*picture : nullptr))
		{
			logInfo("Remote Play: frames are coming again; the console is streaming the picture.");
			emit sessionChanged();
		}
		sampleNet();
		watchForSilence();
	});
}

StreamController::~StreamController()
{
	lifeline_->cut();
	// The stream no longer reaches the recorder; a recording in course is
	// finished when capture_ goes, right after the session stops below.
	session_->setEncodedSink(nullptr);
	if(session_)
		session_->stop();
}

// What the session says, on the interface thread (from chiaki's callback, or
// a demonstration's).
void StreamController::handleSessionState(SessionState state, QString message)
{
	// Ended by the person, or given up: what was already on its way does not
	// change that, nor start it again.
	if(ending_)
	{
		// The end can be said twice: the reason is told once.
		if((state != SessionState::Stopped && state != SessionState::Failed)
			|| sessionState_ == QLatin1String("failed"))
			return;
		if(!endingWhy_.isEmpty())
		{
			state = SessionState::Failed;
			message = endingWhy_;
		}
		else if(state == SessionState::Failed)
		{
			state = SessionState::Stopped;
			message.clear();
		}
	}
	// It was the console that ended the session, and not the network.
	if(state == SessionState::Failed && returning_ && restartPending_)
		restartPending_ = returning_ = false;
	// Not back yet: again in a moment, while there is time and waiting can help.
	if(state == SessionState::Failed && returning_ && restartConnecting_
		&& steadyMs() < returnUntilMs_ && !session_->lastRefusalWasForGood())
	{
		logInfo("Remote Play: not back yet (" + message.toStdString() + "); trying again.");
		restartConnecting_ = false;
		sessionState_ = QStringLiteral("failed");
		startAgain(restartDetail_);
		return;
	}
	if(state == SessionState::Failed && !returning_ && retryAfterInUse())
	{
		updateHeld();
		return;
	}
	if(sessionState_ == QLatin1String("connected")
		&& (state == SessionState::Stopped || state == SessionState::Failed))
		lastSessionEndMs_ = QDateTime::currentMSecsSinceEpoch();
	sessionState_ = QString::fromLatin1(sessionStateName(state));
	const bool ended = state == SessionState::Stopped || state == SessionState::Failed;
	// The session started again is in, or did not make it: the restart is
	// over (a failure is then told as any other).
	if(restartConnecting_ && (state == SessionState::Connected || ended))
		restartConnecting_ = false;
	if(state == SessionState::Connected)
	{
		cameBack_ = returning_;
		if(!cameBack_)
			returns_ = 0;
	}
	if(state == SessionState::Connected || (ended && !restarting()))
		returning_ = false;
	// Ending because it starts again with another picture: said so, not
	// "session ended". And that the connection was lost, until it is back.
	sessionDetail_ = (ended && restarting()) || returning_ ? restartDetail_ : message;
	const bool wasStreaming = streaming_;
	streaming_ = state == SessionState::Connected;
	if(streaming_)
	{
		// The account the console just let in becomes this
		// console's usual one: the picker offers it first.
		if(!wasStreaming && !credentials_.accountId.empty())
			emit accountIdAccepted(address_, QString::fromStdString(credentials_.accountId));
		// In without the console answering the search: it is
		// one of those that only take a direct connection.
		if(!wasStreaming && consoleState_ != QLatin1String("ready")
			&& consoleState_ != QLatin1String("standby") && !directConsoles_.contains(address_))
		{
			directConsoles_.append(address_);
			emit directConnectionWorked(address_);
			emit consoleChanged();
		}
		if(inputActive_)
			startGamepad();
		hardwareDecoder_ = lastHardwareDecoder_ = session_->usingHardwareDecoder();
		capture_.setLabel(consoleName_);
		lastFrameCount_ = video_.framesDelivered();
		measuredFps_ = 0;
		resetNet();
		sampleNet();
		samplesSeen_ = 0;
		silentSeconds_ = 0;
		silentSinceMs_ = lastLookMs_ = QDateTime::currentMSecsSinceEpoch();
		if(fpsTimer_)
			fpsTimer_->start();
	}
	else
	{
		// The triggers let go with the session, even while the map window
		// keeps reading the controller.
		triggers_ = {};
		gamepad_.clearTriggerEffects();
		if(!inputPreview_)
			gamepad_.stop();
		hardwareDecoder_ = false;
		touchEnd();
		resetInput();
		if(fpsTimer_)
			fpsTimer_->stop();
		measuredFps_ = 0;
		resetNet();
	}
	if(state == SessionState::Stopped || state == SessionState::Failed)
	{
		// A recording ends with the session, its file finished.
		capture_.sessionEnded();
		// The microphone goes with the session: chiaki's stream is
		// closed and must not get any more frames.
		microphone_.stop();
		session_->stopMicrophone();
		emit microphoneChanged();
		display_.reset();
		audio_.stop();
		video_.clear();
		frameWidth_ = frameHeight_ = 0;
		emit videoChanged();
	}
	emit sessionChanged();
	updateHeld();
	// Starting again with another picture: the end is part of it, not a
	// failure to tell (stopFinished() starts it again).
	if(ended && restarting())
		return;
	// Another picture was asked while this one was connecting: now that it is
	// in, it starts again with that one.
	if(streaming_ && qualityAfterConnect_)
	{
		qualityAfterConnect_ = false;
		if(resolution_ != connectedResolution_ || fps_ != connectedFps_)
			restartForQuality();
		return;
	}
	if(state == SessionState::Failed)
		emit notify(tr("Remote Play"), message, true);
}

bool StreamController::restarting() const
{
	return restartPending_ || restartWaiting_ || restartConnecting_;
}

// The session in course has let go of the console (stop() returned, so its
// last state is in): one asked to start again with another picture does so
// a moment later, the console's own pause between two sessions.
void StreamController::stopFinished()
{
	if(!restartPending_)
		return;
	restartPending_ = false;
	restartWaiting_ = true;
	const quint64 generation = ++restartGeneration_;
	updateHeld();
	emit sessionChanged();
	QTimer::singleShot(demo_ ? 300 : returning_ ? 1500 : 800, this, [this, generation]() {
		if(!restartWaiting_ || generation != restartGeneration_)
			return;
		if(returning_ && !demo_)
			lookBeforeReturning(generation);
		else
			restartNow();
	});
}

void StreamController::restartNow()
{
	restartWaiting_ = false;
	// Until the new session is in, it is still the restart: the stage and
	// the full screen stay.
	restartConnecting_ = true;
	if(!streaming_ && sessionState_ != QLatin1String("connecting"))
	{
		// Not started after all (its registration was removed meanwhile): the
		// text of the restart does not stay.
		sessionState_ = QStringLiteral("stopped");
		sessionDetail_.clear();
		startStream();
	}
	if(sessionState_ != QLatin1String("connecting"))
		restartConnecting_ = returning_ = false;
	updateHeld();
	emit sessionChanged();
}

void StreamController::watchForSilence()
{
	if(demo_ || restarting() || ending_)
		return;
	const uint64_t heard = session_->samplesHeard();
	// Silence says nothing before the first sample (a start can be slow, but
	// not one that was playing a moment ago), nor while the console shows
	// what it does not stream.
	const bool silent = heard == samplesSeen_ && (heard > 0 || cameBack_) && !display_.blocked();
	samplesSeen_ = heard;
	silentSeconds_ = silent ? silentSeconds_ + 1 : 0;
	// Since the second before: a PC that slept got its last sample then, and
	// only counts it now.
	if(!silent)
		silentSinceMs_ = lastLookMs_;
	lastLookMs_ = QDateTime::currentMSecsSinceEpoch();
	if(silentSeconds_ >= (heard > 0 ? kSilentSeconds : kSilentBackSeconds))
		comeBack();
}

void StreamController::comeBack()
{
	silentSeconds_ = 0;
	const qint64 now = steadyMs();
	// One that came back and brought nothing is still the same return, in the
	// same minute.
	if(samplesSeen_ > 0)
	{
		if(returns_ == 0 || now - returnsSinceMs_ > kReturnsWithinMs) // steadyMs() may start with the PC: 0 is no time
		{
			returnsSinceMs_ = now;
			returns_ = 0;
		}
		++returns_;
		returnUntilMs_ = now + kReturnForMs;
	}
	if(returns_ > kReturnsAtMost || now > returnUntilMs_)
	{
		ending_ = true;
		endingWhy_ = tr("The connection to the console keeps being lost. Check this PC's network and "
			"the console's.");
		stopSession();
		return;
	}
	logInfo("Remote Play: no picture nor sound for " + std::to_string(kSilentSeconds) + " s; the session starts again.");
	returning_ = true;
	startAgain(tr("The connection was lost. Going back to the game…"));
}

void StreamController::setConsoleInUse(const QString &address)
{
	const bool changed = address != consoleInUse_;
	consoleInUse_ = address;
	if(changed && returning_ && address != address_)
		stopStream();
}

// The console is asked first how it is: one put to rest meanwhile is not woken, nor waited for.
void StreamController::lookBeforeReturning(quint64 generation)
{
	const std::string address = address_.toStdString();
	std::thread([this, life = lifeline_, address, generation]() {
		const HostInfo info = StreamDiscovery::peek(address, 1500);
		life->post([this, info, generation]() {
			if(!restartWaiting_ || generation != restartGeneration_)
				return;
			// By the clock on the wall, which goes on while this PC sleeps:
			// hours later, nobody is waiting for the game to come back.
			if(QDateTime::currentMSecsSinceEpoch() - silentSinceMs_ > 2 * kReturnForMs)
				giveUpReturning(info, tr("The connection was lost some time ago, perhaps while this PC was asleep. "
					"Connect again to go on playing."));
			else if(info.found && info.state == HostState::Standby)
				giveUpReturning(info, tr("The connection was lost, and the console is in rest mode now."));
			// Some never answer this and only take a direct connection.
			else if(info.found || directConsoles_.contains(address_))
				restartNow();
			else if(steadyMs() >= returnUntilMs_)
				giveUpReturning(info, tr("The connection was lost, and the console did not answer for a minute."));
			else
			{
				restartPending_ = true;
				stopFinished();
			}
		});
	}).detach();
}

void StreamController::giveUpReturning(const HostInfo &info, const QString &why)
{
	// Its card says the same as the notice.
	applyHost(info);
	restartPending_ = restartWaiting_ = restartConnecting_ = returning_ = false;
	++restartGeneration_;
	sessionState_ = QStringLiteral("failed");
	sessionDetail_ = why;
	updateHeld();
	emit sessionChanged();
	emit notify(tr("Remote Play"), why, true);
}

void StreamController::restartForQuality()
{
	logInfo("Remote Play: asking for " + std::to_string(resolution_) + "p at " + std::to_string(fps_)
		+ " fps; the session starts again.");
	startAgain(tr("Starting again at %1p, %2 fps…").arg(resolution_).arg(fps_));
}

void StreamController::startAgain(const QString &detail)
{
	restartDetail_ = sessionDetail_ = detail;
	restartPending_ = true;
	updateHeld();
	emit sessionChanged();
	stopSession();
}

bool StreamController::holdsConsole() const
{
	// Looking for a console that moved does not hold it: finding it moves the
	// console in use, and Remote Play has to follow it there.
	const bool connectingStage = !connectStage_.isEmpty() && connectStage_ != QLatin1String("locating");
	return streaming_ || sessionState_ == QLatin1String("connecting") || restarting() || connectingStage
		|| (inUseRetryTimer_ && inUseRetryTimer_->isActive());
}

QString StreamController::sessionAddress() const
{
	return holdsConsole() ? address_ : QString();
}

void StreamController::updateHeld()
{
	const QString held = sessionAddress();
	if(held == heldAddress_)
		return;
	heldAddress_ = held;
	// Let go: the next connection uses the quality saved meanwhile.
	if(held.isEmpty())
		takeSavedQuality();
	emit sessionAddressChanged();
}

void StreamController::takeSavedQuality()
{
	if(savedResolution_ <= 0 || (resolution_ == savedResolution_ && fps_ == savedFps_))
		return;
	resolution_ = savedResolution_;
	fps_ = savedFps_;
	emit qualityChanged();
}

void StreamController::setAddress(const QString &address)
{
	if(address_ == address)
		return;
	address_ = address;
	// A one-click connect looking for its console survives the change of
	// address that finding it brings (the search's answer decides).
	const QString locating = locatingFor_;
	cancelOneClick();
	locatingFor_ = locating;
	// What was known belonged to the previous console: the name, state, type
	// and registration key. Keeping it until the new one answered made the
	// new one's card show the old one's data (and store it as its own).
	HostInfo fresh;
	fresh.address = address.toStdString();
	applyHost(fresh);
	consoleState_ = QStringLiteral("unknown");
	emit consoleChanged();
	// No notice: the card already shows what the console answered, and an
	// error notification just for choosing a console that is off looked
	// like something had gone wrong.
	probe(false);
}

void StreamController::applySettings(const Settings &settings)
{
	// A session in course keeps the picture it asked for (the other session's
	// choice is saved for the next connection, not forced on this one).
	// It is kept aside and taken once the session lets go (updateHeld).
	savedResolution_ = settings.streamResolution;
	savedFps_ = settings.streamFps;
	if(!holdsConsole())
		takeSavedQuality();
	bitrateKbps_ = settings.streamBitrateKbps;
	wantHardware_ = settings.streamHardwareDecode;
	fullscreenOnConnect_ = settings.streamFullscreenOnConnect;
	rumbleEnabled_ = settings.streamRumble;
	touchpadFromMouse_ = settings.streamTouchpadFromMouse;
	capture_.setFolder(QString::fromStdString(settings.streamCapturesFolder));
	gamepad_.setRumbleEnabled(rumbleEnabled_);
	dualSenseTriggers_ = settings.streamTriggerEffects;
	dualSenseHaptics_ = settings.streamHaptics;
	gamepad_.setDualSenseFeatures(dualSenseTriggers_, dualSenseHaptics_);
	// The Account ID Remote Play's console already accepted; if it has not
	// accepted any yet, the last one any console accepted. Its own console
	// (address_), not the one in use: while a session holds one, another can
	// be in use, and starting again must not take that one's account.
	// While a session holds its console, the account it went in with stays:
	// another console chosen meanwhile, or any other setting, does not swap
	// it (nor the registration loaded below).
	const bool keepSession = holdsConsole();
	if(!keepSession)
	{
		accountId_ = QString::fromStdString(settings.streamAccountId);
		for(const ConsoleEntry &console : settings.consoles)
			if(console.address == address_.toStdString() && !console.accountId.empty())
				accountId_ = QString::fromStdString(console.accountId);
	}
	accountNames_.clear();
	accountPins_.clear();
	for(const SavedAccount &account : settings.accounts)
	{
		accountNames_[account.accountId] = account.label;
		accountPins_[account.accountId] = account.remotePlayPin;
	}
	// Registrations made before each account had its own belong to the
	// account the console registered with (the one stored with it).
	consoleHostIds_.clear();
	consolePins_.clear();
	consoleTypes_.clear();
	consoleAccounts_.clear();
	lastAccountId_ = QString::fromStdString(settings.streamAccountId);
	for(const ConsoleEntry &console : settings.consoles)
	{
		consoleAccounts_[console.address] = console.accountId;
		consoleHostIds_[console.address] = console.hostId;
		consoleTypes_[console.address] = console.type;
		consolePins_[console.address] = console.remotePlayPin;
		if(!console.hostId.empty() && !console.accountId.empty())
			store_.adopt(console.hostId, console.accountId);
	}
	if(!keepSession)
		loadCredentials();
	emit registrationChanged();
	keyboard_.setBindings(settings.keyboardBindings);
	gamepad_.setButtonMap(settings.padBindings);
	emit settingsApplied();
	emit keyBindingsChanged();
}

QVariantMap StreamController::keyBindings() const
{
	QVariantMap keyMap;
	for(const auto &pair : keyboard_.bindings())
		keyMap.insert(QString::fromStdString(pair.first), pair.second);
	return keyMap;
}

bool StreamController::setKeyBinding(const QString &action, int key)
{
	KeyboardMap::Bindings fresh = keyboard_.bindings();
	if(!KeyboardMap::rebind(fresh, action.toStdString(), key))
		return false;
	emit keyBindingsEdited(fresh);
	return true;
}

void StreamController::resetKeyBindings()
{
	emit keyBindingsEdited({});
	emit padBindingsEdited({});
}

QVariantMap StreamController::padBindings() const
{
	QVariantMap map;
	for(const auto &pair : gamepad_.buttonMap())
		map.insert(QString::fromStdString(pair.first), QString::fromStdString(pair.second));
	return map;
}

void StreamController::setPadBinding(const QString &action, const QString &physical)
{
	// Only what differs from the defaults is kept.
	emit padBindingsEdited(PadMap::changes(
		PadMap::remapped(gamepad_.buttonMap(), action.toStdString(), physical.toStdString())));
}

void StreamController::startGamepad()
{
	// In a session, its own console; before one, whether there is a PS5 at all.
	gamepad_.start(streaming_ ? credentials_.ps5
							  : std::any_of(consoleTypes_.begin(), consoleTypes_.end(),
									[](const auto &console) { return console.second == "ps5"; }));
}

void StreamController::setInputPreview(bool on)
{
	inputPreview_ = on;
	if(on)
		startGamepad();
	else if(!streaming_ || !inputActive_)
		gamepad_.stop();
}

void StreamController::updatePadPressed()
{
	QStringList pressed;
	for(const KeyboardMap::Action &action : KeyboardMap::actions())
		if(action.button != 0 && (padState_.buttons & action.button))
			pressed << QString::fromLatin1(action.id);
	// The triggers and sticks, past a dead zone.
	constexpr int kStick = 16000;
	if(padState_.l2 > 40)
		pressed << QStringLiteral("l2");
	if(padState_.r2 > 40)
		pressed << QStringLiteral("r2");
	if(padState_.leftX < -kStick)
		pressed << QStringLiteral("lstick_left");
	if(padState_.leftX > kStick)
		pressed << QStringLiteral("lstick_right");
	if(padState_.leftY < -kStick)
		pressed << QStringLiteral("lstick_up");
	if(padState_.leftY > kStick)
		pressed << QStringLiteral("lstick_down");
	if(padState_.rightX < -kStick)
		pressed << QStringLiteral("rstick_left");
	if(padState_.rightX > kStick)
		pressed << QStringLiteral("rstick_right");
	if(padState_.rightY < -kStick)
		pressed << QStringLiteral("rstick_up");
	if(padState_.rightY > kStick)
		pressed << QStringLiteral("rstick_down");
	if(pressed != padPressed_)
	{
		padPressed_ = pressed;
		emit padPressedChanged();
	}
}

QString StreamController::keyName(int key) const
{
	switch(key)
	{
	// QKeySequence spells these out in full; they fit better like this
	// on the keyboard drawing.
		case Qt::Key_Return: return QStringLiteral("Enter");
		case Qt::Key_Backspace: return QStringLiteral("⌫");
		case Qt::Key_Up: return QStringLiteral("↑");
		case Qt::Key_Down: return QStringLiteral("↓");
		case Qt::Key_Left: return QStringLiteral("←");
		case Qt::Key_Right: return QStringLiteral("→");
		case Qt::Key_Space: return tr("Space");
		default: return QKeySequence(key).toString(QKeySequence::NativeText);
	}
}

void StreamController::loadCredentials()
{
	// The chosen account's own registration on this console, never
	// another account's. With no account at all, the console's as before.
	const std::string account = accountId_.toStdString();
	// A console that does not answer discovery (some PS4s never do) is
	// still found by the host-id its registration stored.
	std::string hostId = host_.id;
	if(hostId.empty())
	{
		const auto known = consoleHostIds_.find(address_.toStdString());
		if(known != consoleHostIds_.end())
			hostId = known->second;
	}
	credentials_ = account.empty() ? store_.load(hostId) : store_.load(hostId, account);
}

bool StreamController::expectedPs5() const
{
	const auto known = consoleTypes_.find(address_.toStdString());
	return known != consoleTypes_.end() && known->second == "ps5";
}

QString StreamController::accountName() const
{
	const auto found = accountNames_.find(accountId_.toStdString());
	return found == accountNames_.end() ? QString() : accountLabel(found->second);
}

QStringList StreamController::registeredAccounts() const
{
	QStringList out;
	std::string hostId = host_.id;
	if(hostId.empty())
	{
		const auto known = consoleHostIds_.find(address_.toStdString());
		if(known != consoleHostIds_.end())
			hostId = known->second;
	}
	if(hostId.empty())
		return out;
	for(const StreamCredentials &credentials : store_.forHost(hostId))
		if(!credentials.accountId.empty())
			out << QString::fromStdString(credentials.accountId);
	return out;
}

QString StreamController::accountPin(const QString &accountId) const
{
	const AccountId parsed = parseAccountId(accountId.toStdString());
	const auto found = accountPins_.find(parsed.valid ? parsed.base64 : accountId.toStdString());
	return found == accountPins_.end() ? QString() : accountLabel(found->second);
}

void StreamController::useAccount(const QString &accountId)
{
	const AccountId parsed = parseAccountId(accountId.toStdString());
	const QString chosen = parsed.valid ? QString::fromStdString(parsed.base64) : accountId.trimmed();
	if(chosen == accountId_)
		return;
	accountId_ = chosen;
	loadCredentials();
	emit settingsApplied();
	emit registrationChanged();
}

void StreamController::setDirectConsoles(const QStringList &addresses)
{
	if(addresses == directConsoles_)
		return;
	directConsoles_ = addresses;
	emit consoleChanged();
}

void StreamController::answerLoginPin(bool incorrect)
{
	// The console's own passcode, or else this account's — and only once: a
	// PIN the console refused is not sent again, and another account's is
	// never tried.
	const auto own = consolePins_.find(address_.toStdString());
	const bool consoleHasPin = own != consolePins_.end() && own->second.size() == 4;
	const QString pin = consoleHasPin ? QString::fromStdString(own->second) : accountPin(accountId_);
	if(!incorrect && !loginPinSent_ && pin.length() == 4)
	{
		loginPinSent_ = true;
		logInfo(consoleHasPin
			? "Remote Play: the console asked for its PIN; sending the one saved for this console."
			: "Remote Play: the console asked for the account's PIN; sending the one saved for this account.");
		session_->setLoginPin(pin.toStdString());
		return;
	}
	emit loginPinRequested(incorrect);
}

void StreamController::applyHost(const HostInfo &info)
{
	host_ = info;
	consoleState_ = info.found ? stateName(info.state) : QStringLiteral("offline");
	consoleName_ = QString::fromStdString(info.name);
	runningApp_ = QString::fromStdString(info.runningAppName);
	runningAppTitleId_ = QString::fromStdString(info.runningAppTitleId);
	loadCredentials();
	emit consoleChanged();
	emit registrationChanged();
}

QVariantMap StreamController::describeHost(const HostInfo &info)
{
	QVariantMap status;
	status[QStringLiteral("state")] = info.found ? stateName(info.state) : QStringLiteral("offline");
	status[QStringLiteral("name")] = QString::fromStdString(info.name);
	status[QStringLiteral("address")] = QString::fromStdString(info.address);
	status[QStringLiteral("ps5")] = info.ps5;
	status[QStringLiteral("registered")] = info.found && store_.load(info.id).valid;
	status[QStringLiteral("hostId")] = QString::fromStdString(info.id);
	return status;
}

void StreamController::probeConsoles(const QStringList &addresses)
{
	if(probing_ || addresses.isEmpty())
		return;
	probing_ = true;
	std::vector<std::string> items;
	for(const QString &address : addresses)
		items.push_back(address.toStdString());
	std::thread([this, life = lifeline_, items]() {
		std::vector<HostInfo> replies;
		for(const std::string &address : items)
		{
			HostInfo info = StreamDiscovery::peek(address, 1200);
			info.address = address;
			replies.push_back(info);
		}
		life->post(
			[this, replies]() {
				probing_ = false;
				for(const HostInfo &info : replies)
					consoleStates_[QString::fromStdString(info.address)] = describeHost(info);
				emit consoleStatesChanged();
			});
	}).detach();
}

void StreamController::scanNetwork()
{
	if(scanning_)
		return;
	scanning_ = true;
	scanResults_.clear();
	emit scanChanged();
	std::thread([this, life = lifeline_]() {
		// Beside Remote Play's own search, the ports a jailbroken console
		// opens — GoldHEN's, nexHEN's or ftpsrv's FTP (2121), etaHEN's or
		// OnionHEN's plugin (1337), Remote Package Installer or etaHEN's
		// DPI v2 (12800) — so one with Remote Play turned off is
		// found too.
		std::map<std::string, std::set<uint16_t>> ports;
		std::thread sweep([&ports]() {
			std::vector<std::string> hosts = lanTargets(localInterfaces()).hosts;
			if(hosts.size() > 512)
				hosts.resize(512);
			for(const uint16_t port : { uint16_t(2121), uint16_t(1337), uint16_t(12800) })
				for(const std::string &host : hostsWithPort(hosts, port, 900))
					ports[host].insert(port);
		});
		const std::vector<HostInfo> found = StreamDiscovery::scan(3000);
		sweep.join();
		life->post(
			[this, found, ports]() {
				scanning_ = false;
				scanResults_.clear();
				QSet<QString> seen;
				for(const HostInfo &info : found)
				{
					QVariantMap row = describeHost(info);
					const auto open = ports.find(info.address);
					if(open != ports.end() && !open->second.empty())
						row[QStringLiteral("ftpPort")] = *open->second.begin();
					row[QStringLiteral("kind")] = info.ps5 ? QStringLiteral("ps5") : QStringLiteral("ps4");
					scanResults_.append(row);
					seen.insert(QString::fromStdString(info.address));
				}
				for(const auto &entry : ports)
				{
					const QString address = QString::fromStdString(entry.first);
					if(seen.contains(address))
						continue;
					const std::set<uint16_t> &open = entry.second;
					// The installer alone is a PS4's, port 1337 alone a PS5's
					// FTP; both together, or 2121 alone, could be either.
					const bool ps5Ftp = open.count(1337) > 0;
					const QString kind = open.count(12800) ? (ps5Ftp ? QString() : QStringLiteral("ps4"))
						: ps5Ftp ? QStringLiteral("ps5") : QString();
					QVariantMap row;
					row[QStringLiteral("state")] = QStringLiteral("ftp");
					row[QStringLiteral("name")] = QString();
					row[QStringLiteral("address")] = address;
					row[QStringLiteral("ps5")] = kind == QLatin1String("ps5");
					row[QStringLiteral("kind")] = kind;
					row[QStringLiteral("registered")] = false;
					row[QStringLiteral("hostId")] = QString();
					row[QStringLiteral("ftpPort")] = open.count(1337) ? 1337 : open.count(2121) ? 2121 : 0;
					row[QStringLiteral("installer")] = open.count(12800) > 0;
					scanResults_.append(row);
				}
				emit scanChanged();
			});
	}).detach();
}

void StreamController::refreshConsole() { probe(true); }

void StreamController::lookAgain()
{
	if(address_.isEmpty() || looking_ || searching_ || holdsConsole())
		return;
	looking_ = true;
	std::thread([this, life = lifeline_, address = address_.toStdString()]() {
		HostInfo info = StreamDiscovery::peek(address, 1200);
		if(!info.found) // one reply that is lost is not a console turned off
			info = StreamDiscovery::peek(address, 1200);
		life->post([this, info, address]() {
			looking_ = false;
			if(address != address_.toStdString() || searching_ || holdsConsole())
				return;
			if(consoleState_ != (info.found ? stateName(info.state) : QStringLiteral("offline")))
				applyHost(info);
		});
	}).detach();
}

void StreamController::probe(bool reportResult)
{
	// Always say something: when the address is missing and when it ends. A
	// silent check looks like it does nothing.
	if(address_.isEmpty())
	{
		if(reportResult)
			emit notify(tr("Search"),
				tr("The console IP address is missing. Set it in the settings."), true);
		return;
	}
	// A check requested while one is already running is not lost: the
	// running one reports at the end instead.
	notifyWhenDone_ = notifyWhenDone_ || reportResult;
	if(searching_)
		return;
	searching_ = true;
	emit consoleChanged();

	const std::string address = address_.toStdString();
	std::thread([this, life = lifeline_, address]() {
		const HostInfo info = StreamDiscovery::probe(address, 1500);
		life->post(
			[this, info, address]() {
				searching_ = false;
				const bool announce = notifyWhenDone_;
				notifyWhenDone_ = false;
				// Meanwhile another console was selected: this reply no longer
				// belongs to it. Ask the new one.
				if(address != address_.toStdString())
				{
					emit consoleChanged();
					probe(announce);
					return;
				}
				applyHost(info);
				if(!announce)
					return;
				if(!info.found)
				{
					emit notify(tr("Search"),
						tr("The console at %1 did not answer. Is it on, on the same network, and with Remote Play "
							"enabled?").arg(address_),
						true);
					return;
				}
				const QString name = QString::fromStdString(info.name);
				if(consoleState() == QLatin1String("standby"))
					emit notify(tr("Search"),
						tr("%1 found, in rest mode. Click its box to wake it.")
							.arg(name.isEmpty() ? address_ : name),
						false);
				else
					emit notify(tr("Search"),
						tr("%1 found and ready.").arg(name.isEmpty() ? address_ : name),
						false);
			});
	}).detach();
}

void StreamController::wakeUp()
{
	if(!credentials_.valid)
	{
		emit notify(tr("Remote Play"),
			tr("Register the console first: without the registration key it ignores the request."), true);
		return;
	}
	const std::string address = address_.toStdString();
	const uint64_t credential = credentials_.wakeupCredential();
	const bool ps5 = credentials_.ps5;
	std::thread([this, life = lifeline_, address, credential, ps5]() {
		std::string err;
		const bool ok = StreamDiscovery::wakeup(address, credential, ps5, &err);
		const QString message = ok
			? tr("Request sent. The console takes a few seconds to wake up.")
			: translateMessage(err);
		life->post(
			[this, ok, message]() {
				emit notify(tr("Wake the console"), message, !ok);
				// No notice: just woken, it is normal not to answer yet.
				if(ok)
					probe(false);
			});
	}).detach();
}

QString StreamController::videoSummary() const
{
	QString message;
	message += QStringLiteral("  requested    %1p, %2 fps%3\n")
		.arg(resolution_)
		.arg(fps_)
		.arg(bitrateKbps_ > 0 ? QStringLiteral(", %1 kbps").arg(bitrateKbps_)
							  : QStringLiteral(", automatic bitrate"));
	if(frameWidth_ > 0)
	{
		message += QStringLiteral("  arriving     %1×%2, %3 fps measured\n")
			.arg(frameWidth_).arg(frameHeight_).arg(measuredFps_);
		if(frameHeight_ < resolution_)
			message += QStringLiteral("  => the console lowered the resolution; a PS4 that is "
									"not a Pro does not go above 720p\n");
	}
	else if(lastFrameWidth_ > 0)
	{
		message += QStringLiteral("  arriving     (no session now; the last one was %1×%2)\n")
			.arg(lastFrameWidth_).arg(lastFrameHeight_);
	}
	else
	{
		message += QStringLiteral("  arriving     (no frame yet)\n");
	}
	message += QStringLiteral("  decoding     %1\n")
		.arg(hardwareDecoder_ || (!streaming_ && lastHardwareDecoder_)
			? QStringLiteral("graphics card")
			: QStringLiteral("processor"));
	return message;
}

QVariantMap StreamController::accountIdForms(const QString &message) const
{
	return formsFromAccountId(parseAccountId(message.toStdString()));
}

QVariantMap StreamController::accountIdReversed(const QString &message) const
{
	const AccountId parsed = parseAccountId(message.toStdString());
	return formsFromAccountId(parsed.valid ? reverseAccountIdBytes(parsed) : parsed);
}

struct StreamController::PairingSecret
{
	std::string pin, account;
	~PairingSecret()
	{
		wipeText(&pin);
		wipeText(&account);
	}
};

void StreamController::registerConsole(const QString &pin, const QString &accountIdBase64)
{
	registerConsole(pin.trimmed().toStdString(), accountIdBase64.toStdString());
}

void StreamController::endRegistering(bool ok, const QString &message)
{
	registering_ = false;
	registration_->forget();
	if(registeringTyped_)
		emit notify(tr("Registration"), message, !ok && !registeringStopped_);
	if(ok)
		emit registrationSucceeded();
	emit registrationEnded(ok, message);
	emit registrationChanged();
}

void StreamController::registerConsole(std::string pin, std::string accountId, bool typed)
{
	const auto secret = std::make_shared<PairingSecret>();
	secret->pin.swap(pin);
	secret->account.swap(accountId);
	if(registering_)
		return;
	registeringStopped_ = false;
	registeringTyped_ = typed;
	if(address_.isEmpty())
	{
		endRegistering(false, tr("Set the console's IP address first."));
		return;
	}

	// Without discovery the target is unknown — and without a target chiaki
	// speaks the wrong protocol. If nobody asked yet, ask off the UI
	// thread and come back here.
	if(!host_.found)
	{
		const std::string address = address_.toStdString();
		registering_ = true;
		emit registrationChanged();
		std::thread([this, life = lifeline_, address, secret]() {
			const HostInfo info = StreamDiscovery::probe(address, 1500);
			life->post(
				[this, info, address, secret]() {
					// Another console meanwhile: that one's PIN is not for it.
					if(registeringStopped_ || address_.toStdString() != address)
					{
						endRegistering(false, translateMessage("Registration cancelled."));
						return;
					}
					applyHost(info);
					if(info.found)
					{
						registerWith(secret, info.target, info.ps5);
						return;
					}
					// Some PS4s never answer discovery and still register
					// and stream: registration has its own search, which
					// the console answers while it shows the PIN. It goes
					// ahead as the kind of console saved, on the system
					// version every console with a PIN to show has.
					const bool ps5 = expectedPs5();
					const int target = ps5 ? static_cast<int>(CHIAKI_TARGET_PS5_1)
										   : static_cast<int>(CHIAKI_TARGET_PS4_10);
					const std::string note = std::string("Remote Play: the console did not answer discovery; "
						"registering it as a ") + (ps5 ? "PS5" : "PS4") + " all the same.";
					StreamTrace::instance().note(note);
					logInfo(note);
					registerWith(secret, target, ps5);
				});
		}).detach();
		return;
	}
	registerWith(secret, host_.target, host_.ps5);
}

void StreamController::registerWith(const std::shared_ptr<PairingSecret> &secret, int target, bool ps5)
{
	// What comes in here may be hexadecimal, decimal or already base64: it
	// is converted here, so no path in the interface can send the console
	// a form it does not understand.
	AccountId account = parseAccountId(secret->account);
	if(!account.valid)
	{
		endRegistering(false, translateMessage(account.error));
		return;
	}

	StreamRegistration::Request request;
	request.address = address_.toStdString();
	request.accountIdBase64 = account.base64;
	request.pin = QByteArray::fromRawData(secret->pin.data(), static_cast<qsizetype>(secret->pin.size())).toUInt(); // no copy of it
	request.typed = registeringTyped_;
	request.target = target;
	request.ps5 = ps5;

	if(request.target == 0)
	{
		endRegistering(false,
			tr("The console answered but did not report its system version. Click its box to search again."));
		return;
	}

	std::string err;
	// Always stored in base64, whatever form it was typed in: it is the
	// only one the console accepts, and this way there are not two things
	// stored under the same name.
	secret->account.swap(account.base64);
	const bool started = registration_->start(
		request,
		[this, life = lifeline_, secret, address = address_](bool ok, StreamCredentials credentials, std::string error) {
			const QString message = translateMessage(error);
			life->post(
				[this, ok, credentials, message, secret, address]() {
					if(ok)
					{
						const QString accountToSave = QString::fromStdString(secret->account);
						// The registration belongs to the account it was made with.
						StreamCredentials stored = credentials;
						stored.accountId = secret->account;
						if(address_ == address)
							credentials_ = stored;
						store_.save(stored);
						// The console told its host-id while registering:
						// kept, so its registration is found again even if
						// it never answers discovery.
						if(!stored.hostId.empty())
						{
							consoleHostIds_[address.toStdString()] = stored.hostId;
							consoleTypes_[address.toStdString()] = stored.ps5 ? "ps5" : "ps4";
							emit consoleIdentified(address, stored.ps5, QString::fromStdString(stored.hostId));
						}
						// Stored only after the console accepts it: a wrong
						// ID does not get in the way of the next attempt.
						if(!accountToSave.isEmpty())
						{
							if(address_ == address)
								accountId_ = accountToSave;
							emit accountIdAccepted(address, accountToSave);
							emit settingsApplied();
						}
					}
					endRegistering(ok, ok
							? tr("Console registered. The Account ID is saved — next time you only need the PIN.") : message);
				});
		},
		&err);
	for(std::string *text : { &secret->pin, &account.base64, &account.hex, &account.decimal, &request.accountIdBase64 })
		wipeText(text);

	if(!started)
	{
		endRegistering(false, translateMessage(err));
		return;
	}
	registering_ = true;
	emit registrationChanged();
}

void StreamController::cancelRegistration()
{
	if(!registering_)
		return;
	registeringStopped_ = true;
	registration_->cancel();
}

void StreamController::forgetConsole()
{
	if(!credentials_.valid)
		return;
	forgetRegistration(QString::fromStdString(credentials_.hostId),
		QString::fromStdString(credentials_.accountId));
}

QVariantList StreamController::registrations() const
{
	QVariantList items;
	for(const StreamCredentials &credentials : store_.all())
	{
		QVariantMap entry;
		entry[QStringLiteral("hostId")] = QString::fromStdString(credentials.hostId);
		entry[QStringLiteral("name")] = QString::fromStdString(credentials.nickname);
		entry[QStringLiteral("ps5")] = credentials.ps5;
		entry[QStringLiteral("accountId")] = QString::fromStdString(credentials.accountId);
		const auto name = accountNames_.find(credentials.accountId);
		entry[QStringLiteral("accountName")] = name == accountNames_.end()
			? QString() : accountLabel(name->second);
		items.append(entry);
	}
	return items;
}

void StreamController::forgetRegistration(const QString &hostId, const QString &accountId)
{
	const std::string id = hostId.toStdString();
	const std::string account = accountId.toStdString();
	if(id.empty() || !store_.forget(id, account))
		return;
	if(iequals(credentials_.hostId, id) && (account.empty() || credentials_.accountId == account))
		credentials_ = {};
	emit registrationChanged();
	emit notify(tr("Remote Play"), tr("Registration removed from this PC."), false);
}

bool StreamController::retryAfterInUse()
{
	// Only right after a session of ours ended: an "in use" out of the
	// blue is somebody else playing, and that is said straight away.
	const qint64 sinceEnd = QDateTime::currentMSecsSinceEpoch() - lastSessionEndMs_;
	if(!session_->lastFailureWasInUse() || lastSessionEndMs_ == 0 || sinceEnd > 30000
		|| inUseRetries_ >= 8)
		return false;
	++inUseRetries_;
	logInfo("Remote Play: the console is still closing the last session, trying again ("
		+ std::to_string(inUseRetries_) + ").");
	sessionState_ = QStringLiteral("connecting");
	sessionDetail_ = tr("The console is still closing the last session — trying again…");
	emit sessionChanged();
	if(!inUseRetryTimer_)
	{
		inUseRetryTimer_ = new QTimer(this);
		inUseRetryTimer_->setSingleShot(true);
		inUseRetryTimer_->setInterval(1500);
		connect(inUseRetryTimer_, &QTimer::timeout, this, [this]() {
			retryingInUse_ = true;
			startStream();
			retryingInUse_ = false;
		});
	}
	inUseRetryTimer_->start();
	return true;
}

void StreamController::startStream()
{
	if(!retryingInUse_)
		inUseRetries_ = 0;
	loginPinSent_ = false;
	if(streaming_)
	{
		emit notify(tr("Remote Play"), tr("The session is already running."), false);
		return;
	}
	if(address_.isEmpty())
	{
		emit notify(tr("Remote Play"),
			tr("The console IP address is missing. Set it in the settings."), true);
		return;
	}
	if(!credentials_.valid && !demo_)
	{
		emit notify(tr("Remote Play"),
			tr("Register the console first: click its box and follow the steps."), true);
		return;
	}
	ending_ = false;
	endingWhy_.clear();
	// Say it is connecting before blocking to think: the click must get
	// an immediate response.
	sessionState_ = QStringLiteral("connecting");
	sessionDetail_ = returning_ ? restartDetail_ : tr("Connecting to %1…").arg(address_);
	emit sessionChanged();
	updateHeld();
	// A demonstration (--demo-stream): the session's steps without a
	// console, to see and test the interface around it.
	if(demo_)
	{
		QTimer::singleShot(400, this, [this]() {
			if(sessionState_ == QLatin1String("connecting"))
				handleSessionState(SessionState::Connected, QString());
		});
		return;
	}

	StreamSession::Config config;
	config.address = address_.toStdString();
	config.credentials = credentials_;
	config.settings.resolution = resolution_;
	config.settings.fps = fps_;
	connectedResolution_ = resolution_;
	connectedFps_ = fps_;
	config.settings.bitrateKbps = static_cast<unsigned int>(bitrateKbps_);
	config.settings.hardwareDecoder = wantHardware_;
	config.settings.dualSenseTriggers = dualSenseTriggers_;
	config.settings.dualSenseHaptics = dualSenseHaptics_;

	std::string err;
	if(!session_->start(config, &err))
	{
		sessionState_ = QStringLiteral("failed");
		sessionDetail_ = translateMessage(err);
		emit sessionChanged();
		updateHeld();
		emit notify(tr("Remote Play"), sessionDetail_, true);
	}
}

void StreamController::setConnectStage(const QString &stage)
{
	if(connectStage_ == stage)
		return;
	connectStage_ = stage;
	emit connectStageChanged();
	updateHeld();
}

void StreamController::connectOneClick()
{
	if(streaming_ || sessionState_ == QLatin1String("connecting") || !connectStage_.isEmpty() || restarting())
		return;
	if(demo_)
	{
		startStream();
		return;
	}
	if(address_.isEmpty())
	{
		emit notify(tr("Remote Play"),
			tr("The console IP address is missing. Set it in the settings."), true);
		return;
	}
	// Each click is its own run: a reply from a cancelled run, or from
	// another console, no longer decides anything.
	const quint64 run = ++oneClickRun_;
	noLocate_ = noLocateNext_;
	noLocateNext_ = false;
	setConnectStage(QStringLiteral("checking"));
	const std::string address = address_.toStdString();
	std::thread([this, life = lifeline_, address, run]() {
		const HostInfo info = StreamDiscovery::probe(address, 1500);
		life->post(
			[this, info, address, run]() {
				if(run != oneClickRun_ || address != address_.toStdString())
					return;
				applyHost(info);
				oneClickDecide(info);
			});
	}).detach();
}

void StreamController::oneClickDecide(const HostInfo &info)
{
	if(!info.found)
	{
		// The router may have given it another address: it is looked for
		// on the network first (by its host-id and hardware address, never a
		// guess). Found elsewhere, the settings follow it, this controller is
		// moved to the new address, and the connection starts again there.
		if(locator_ && locatingFor_.isEmpty() && !noLocate_)
		{
			const QString from = address_;
			locatingFor_ = from;
			setConnectStage(QStringLiteral("locating"));
			locator_(from, [this, life = lifeline_, from](const QString &to) {
				if(!life->alive() || locatingFor_ != from)
					return;
				locatingFor_.clear();
				if(!to.isEmpty() && address_ == to)
				{
					logInfo("Remote Play: the console is now at " + to.toStdString() + "; connecting there.");
					setConnectStage(QString());
					connectOneClick();
					return;
				}
				if(address_ != from || connectStage_ != QLatin1String("locating"))
					return;
				oneClickWithoutAnswer();
			});
			return;
		}
		oneClickWithoutAnswer();
		return;
	}
	if(!credentials_.valid)
	{
		setConnectStage(QString());
		emit registrationNeeded();
		return;
	}
	if(info.state == HostState::Standby)
	{
		// Wake it once and then ask every two seconds, until it says it
		// is ready.
		if(connectStage_ != QLatin1String("waking"))
		{
			setConnectStage(QStringLiteral("waking"));
			wakeAttempts_ = 0;
			const std::string address = address_.toStdString();
			const uint64_t credential = credentials_.wakeupCredential();
			const bool ps5 = credentials_.ps5;
			std::thread([address, credential, ps5]() {
				StreamDiscovery::wakeup(address, credential, ps5, nullptr);
			}).detach();
		}
		if(!wakeTimer_)
		{
			wakeTimer_ = new QTimer(this);
			wakeTimer_->setSingleShot(true);
			wakeTimer_->setInterval(2000);
			connect(wakeTimer_, &QTimer::timeout, this, &StreamController::oneClickPoll);
		}
		wakeTimer_->start();
		return;
	}
	if(info.state != HostState::Ready)
	{
		setConnectStage(QString());
		emit notify(tr("Connect"), tr("The console answered but did not say whether it is ready. Try "
			"again in a moment."), true);
		return;
	}
	setConnectStage(QString());
	startStream();
}

void StreamController::oneClickWithoutAnswer()
{
	setConnectStage(QString());
	// No answer to discovery is not the end: some PS4s never answer it and
	// still register and stream. Unregistered: registration opens, as it
	// does for a console that answers. Registered: the connection is tried
	// directly, and it says itself if the console is not there.
	if(!credentials_.valid)
	{
		logInfo("Remote Play: no answer to discovery; opening registration all the same.");
		emit registrationNeeded();
		return;
	}
	logInfo("Remote Play: no answer to discovery; connecting directly with the stored registration.");
	startStream();
}

void StreamController::oneClickPoll()
{
	if(connectStage_ != QLatin1String("waking"))
		return;
	// A console takes about twenty seconds to wake up; after a minute it
	// is not going to wake up by itself.
	if(++wakeAttempts_ > 30)
	{
		setConnectStage(QString());
		emit notify(tr("Connect"),
			tr("The console did not wake up. Check in its settings that it can be turned on over the "
				"network (Stay Connected to the Internet / Enable Turning On from Network)."),
			true);
		return;
	}
	const quint64 run = oneClickRun_;
	const std::string address = address_.toStdString();
	std::thread([this, life = lifeline_, address, run]() {
		const HostInfo info = StreamDiscovery::peek(address, 1500);
		life->post(
			[this, info, address, run]() {
				if(run != oneClickRun_ || address != address_.toStdString()
					|| connectStage_ != QLatin1String("waking"))
					return;
				if(!info.found)
				{
					// Midway through booting it may stop answering for a bit.
					wakeTimer_->start();
					return;
				}
				applyHost(info);
				oneClickDecide(info);
			});
	}).detach();
}

void StreamController::cancelOneClick()
{
	++oneClickRun_;
	locatingFor_.clear();
	if(wakeTimer_)
		wakeTimer_->stop();
	setConnectStage(QString());
}

void StreamController::stopStream()
{
	// The microphone does not outlive the session: if it stayed open, the
	// microphone light would stay on with nothing on the other end.
	microphone_.stop();
	session_->stopMicrophone();
	emit microphoneChanged();

	// Ending while waiting to try again: there is no session to stop,
	// only the wait.
	if(inUseRetryTimer_ && inUseRetryTimer_->isActive())
	{
		inUseRetryTimer_->stop();
		inUseRetries_ = 0;
		sessionState_ = QStringLiteral("stopped");
		sessionDetail_ = QString();
		emit sessionChanged();
		updateHeld();
		return;
	}
	// Ending while starting again with another picture: it does not start
	// again. While waiting, there is no session left to stop.
	qualityAfterConnect_ = false;
	if(restarting())
	{
		const bool waiting = restartWaiting_;
		restartPending_ = restartWaiting_ = restartConnecting_ = returning_ = false;
		++restartGeneration_;
		// Closed already, or its failure is in: nothing more comes to say that
		// it ended.
		if(waiting || sessionState_ == QLatin1String("failed"))
		{
			sessionState_ = QStringLiteral("stopped");
			sessionDetail_ = QString();
		}
		emit sessionChanged();
		updateHeld();
		if(waiting)
			return;
	}
	ending_ = true;
	stopSession();
}

void StreamController::restConsole()
{
	if(!demo_ && !session_->gotoBed())
	{
		emit notify(tr("Rest mode"), tr("There is no connected session to send the request through."), true);
		return;
	}
	stopStream();
}

void StreamController::stopSession()
{
	if(demo_)
	{
		QTimer::singleShot(200, this, [this]() {
			handleSessionState(SessionState::Stopped, QString());
			stopFinished();
		});
		return;
	}
	// chiaki's stop waits for its threads; off the UI thread so the
	// window does not freeze. The thread holds its own reference: the
	// controller may be gone first. Once it returns, every state the session
	// published is in (queued before this), and stopFinished() can start
	// again without a late "stopped" ending the new session.
	std::thread([session = session_, life = lifeline_, this]() {
		session->stop();
		life->post([this]() { stopFinished(); });
	}).detach();
}

void StreamController::setInputActive(bool active)
{
	if(inputActive_ == active)
		return;
	inputActive_ = active;
	if(active)
	{
		if(streaming_)
		{
			startGamepad();
			// The console only sends effects when they change: this
			// session's last ones go back on the triggers.
			if(!triggers_.isOff())
				gamepad_.setTriggerEffects(triggers_, triggerReduction_);
		}
	}
	else
	{
		// Nothing held down on this console while the other is played: every
		// key, button, stick, trigger and finger let go of there (the console
		// keeps the last state it was sent), and the microphone talks to one
		// console only.
		keyboard_.clear();
		touchEnd();
		gamepad_.clearTriggerEffects();
		if(streaming_)
		{
			for(int &touch : padTouchIds_)
				if(touch >= 0)
					session_->stopTouch(touch);
			if(clickTouch_ >= 0)
				session_->stopTouch(clickTouch_);
		}
		resetInput();
		if(streaming_)
			session_->sendController({});
		if(!inputPreview_)
			gamepad_.stop();
		if(microphone_.active())
			setMicrophoneEnabled(false);
	}
	emit inputActiveChanged();
}

void StreamController::connectTo(const QString &address)
{
	const QString target = address.trimmed();
	if(target.isEmpty() || holdsConsole() || restarting())
		return;
	setAddress(target);
	// Its own console's account and registration (setAddress only clears
	// what was known of the one before): the account saved with it, else one
	// that has a registration there.
	accountId_ = QString::fromStdString(accountFor(target.toStdString()));
	loadCredentials();
	emit registrationChanged();
	// A second session has no registration dialog of its own: registering is
	// done from the console's card.
	if(!credentials_.valid && !demo_)
	{
		emit notify(tr("Remote Play"),
			tr("Register this PC on that console first, from its card, then connect a second session."), true);
		return;
	}
	// Pointed at its console on purpose: if it does not answer, it is not
	// looked for elsewhere (that would move the console in use).
	noLocateNext_ = true;
	connectOneClick();
}

std::string StreamController::accountFor(const std::string &address) const
{
	std::string hostId;
	const auto known = consoleHostIds_.find(address);
	if(known != consoleHostIds_.end())
		hostId = known->second;
	if(hostId.empty() && address == address_.toStdString())
		hostId = host_.id;
	const auto saved = consoleAccounts_.find(address);
	const std::string preferred = saved != consoleAccounts_.end() && !saved->second.empty()
		? saved->second : lastAccountId_.toStdString();
	if(hostId.empty() || store_.load(hostId, preferred).valid)
		return preferred;
	for(const StreamCredentials &one : store_.forHost(hostId))
		if(one.valid && !one.accountId.empty())
			return one.accountId;
	return preferred;
}

bool StreamController::canConnectTo(const QString &address) const
{
	if(demo_)
		return true;
	const std::string target = address.trimmed().toStdString();
	std::string hostId;
	const auto known = consoleHostIds_.find(target);
	if(known != consoleHostIds_.end())
		hostId = known->second;
	if(hostId.empty() && target == address_.toStdString())
		hostId = host_.id;
	if(hostId.empty())
		return false;
	const std::string account = accountFor(target);
	return account.empty() ? store_.load(hostId).valid : store_.load(hostId, account).valid;
}

void StreamController::changeQuality(int resolution, int fps)
{
	if(!validStreamQuality(resolution, fps))
		return;
	if(resolution == resolution_ && fps == fps_)
		return;
	resolution_ = resolution;
	fps_ = fps;
	emit qualityChanged();
	// Starting again already: it starts with these (startStream reads them).
	if(restarting())
	{
		restartDetail_ = tr("Starting again at %1p, %2 fps…").arg(resolution_).arg(fps_);
		sessionDetail_ = restartDetail_;
		emit sessionChanged();
		return;
	}
	// Connecting: once in, it starts again with these.
	if(!streaming_ && (sessionState_ == QLatin1String("connecting") || !connectStage_.isEmpty()))
	{
		qualityAfterConnect_ = true;
		return;
	}
	// No session: the next one uses them.
	if(!streaming_)
		return;
	restartForQuality();
}

void StreamController::resetNet()
{
	netDownload_ = netUpload_ = -1;
	netVideo_ = 0;
	netPing_ = -1;
	netInterface_.clear();
	netRate_.reset();
	netTicks_ = 0;
	emit netChanged();
}

void StreamController::sampleNet()
{
	if(!streaming_)
		return;
	const std::string address = address_.toStdString();
	netVideo_ = session_->videoMbps() * 1000000.0 / 8.0;
	if(netPing_ < 0)
		netPing_ = session_->connectRttMs();
	emit netChanged();

	// Off the interface thread (listing the network adapters can take tens of
	// milliseconds on Windows): this PC's interface towards the console, its
	// counters as rates; and every three seconds the console's answer time,
	// the same small question the console check asks.
	if(netSampling_)
		return;
	netSampling_ = true;
	const bool ping = (netTicks_++ % 3) == 0;
	std::thread([this, life = lifeline_, address, ping]() {
		const LinkCounters counters = linkCountersForConsole(address);
		const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count();
		const HostInfo info = ping ? StreamDiscovery::peek(address, 1000) : HostInfo();
		life->post([this, counters, now, info, ping, address]() {
			netSampling_ = false;
			if(!streaming_ || address != address_.toStdString())
				return;
			if(counters.ok)
			{
				const QString name = QString::fromStdString(counters.name);
				// Another interface answering now: its totals are not the
				// last one's.
				if(name != netInterface_)
					netRate_.reset();
				netInterface_ = name;
				netRate_.sample(counters.received, counters.sent, static_cast<int64_t>(now));
				netDownload_ = netRate_.download();
				netUpload_ = netRate_.upload();
			}
			if(ping && info.found && info.replyMs >= 0)
				netPing_ = info.replyMs;
			emit netChanged();
		});
	}).detach();
}

void StreamController::setMuted(bool muted)
{
	if(audio_.muted() == muted)
		return;
	audio_.setMuted(muted);
	emit mutedChanged();
}

QPointF StreamController::soundLevel()
{
	if(demo_)
		return streaming_ && !audio_.muted() ? QPointF(0.8, 0.6) : QPointF();
	const SoundLevel::Levels levels = audio_.takeLevel();
	return QPointF(levels.low, levels.rest);
}

QString StreamController::microphoneState() const
{
	if(!microphone_.active() || !session_->microphoneActive())
		return QStringLiteral("off");
	return session_->microphoneMuted() ? QStringLiteral("muted")
									   : QStringLiteral("talking");
}

void StreamController::setMicrophoneEnabled(bool enabled)
{
	if(!enabled)
	{
		microphone_.stop();
		session_->stopMicrophone();
		emit microphoneChanged();
		return;
	}

	if(!streaming_)
	{
		emit notify(tr("Microphone"), tr("Start Remote Play first."), true);
		return;
	}
	// With two sessions, the microphone goes to the one picked on screen.
	if(!inputActive_)
		return;

	// The console first: if it refuses, there is no point opening the
	// machine's microphone and leaving the light on without sending anything.
	std::string err;
	if(!session_->startMicrophone(&err))
	{
		emit notify(tr("Microphone"),
			tr("The console did not accept the microphone: %1").arg(translateMessage(err)), true);
		return;
	}

	QString captureError;
	if(!microphone_.start(&captureError))
	{
		session_->stopMicrophone();
		emit notify(tr("Microphone"), captureError, true);
		emit microphoneChanged();
		return;
	}
	emit notify(tr("Microphone"),
		tr("Talking to the console (%1).").arg(microphone_.deviceName()), false);
	emit microphoneChanged();
}

void StreamController::toggleMicrophone()
{
	setMicrophoneEnabled(!microphone_.active());
}

void StreamController::setMicrophoneMuted(bool muted)
{
	session_->setMicrophoneMuted(muted);
	emit microphoneChanged();
}

bool StreamController::keyPressed(int key)
{
	if(!streaming_ || !inputActive_ || !keyboard_.press(key))
		return false;
	keyState_ = keyboard_.state();
	sendInput();
	return true;
}

bool StreamController::keyReleased(int key)
{
	if(!keyboard_.release(key))
		return false;
	keyState_ = keyboard_.state();
	sendInput();
	return true;
}

void StreamController::releaseAllKeys()
{
	// On losing focus release everything: otherwise a key stays stuck and
	// the character keeps walking by itself on the other side.
	if(keyboard_.empty())
		return;
	keyboard_.clear();
	keyState_ = keyboard_.state();
	sendInput();
}

namespace {

// Keyboard and controller together: buttons from both, the stronger
// trigger, and each stick from whichever is pushing it.
StreamSession::ControllerState merged(const StreamSession::ControllerState &keys,
	const StreamSession::ControllerState &pad)
{
	StreamSession::ControllerState state = pad;
	state.buttons |= keys.buttons;
	state.l2 = std::max(keys.l2, pad.l2);
	state.r2 = std::max(keys.r2, pad.r2);
	if(keys.leftX != 0)
		state.leftX = keys.leftX;
	if(keys.leftY != 0)
		state.leftY = keys.leftY;
	if(keys.rightX != 0)
		state.rightX = keys.rightX;
	if(keys.rightY != 0)
		state.rightY = keys.rightY;
	return state;
}

// How long the finger rests on the pad before the click, and after it.
constexpr int kClickSettleMs = 60;

} // namespace

void StreamController::sendInput()
{
	if(!streaming_)
		return;
	StreamSession::ControllerState state = merged(keyState_, padState_);
	const bool click = (state.buttons & CHIAKI_CONTROLLER_BUTTON_TOUCHPAD) != 0;
	if(click && !clickDown_)
	{
		clickDown_ = true;
		const bool fingerDown = touchId_ >= 0 || padTouchIds_[0] >= 0 || padTouchIds_[1] >= 0;
		clickArmed_ = fingerDown;
		logInfo(fingerDown ? "Remote Play: touchpad click (finger already on the pad)."
						   : "Remote Play: touchpad click, finger placed on the left half (Select).");
		if(!fingerDown)
		{
			clickTouch_ = session_->startTouch(StreamSession::kTouchpadWidth / 4,
				StreamSession::kTouchpadHeight / 2);
			const quint64 run = ++clickRun_;
			QTimer::singleShot(kClickSettleMs, this, [this, run]() {
				if(run != clickRun_ || !clickDown_)
					return;
				clickArmed_ = true;
				sendInput();
			});
		}
	}
	else if(!click && clickDown_)
	{
		clickDown_ = false;
		clickArmed_ = false;
		if(clickTouch_ >= 0)
		{
			// The click goes up first (below), the finger a moment later.
			const int id = clickTouch_;
			clickTouch_ = -1;
			const quint64 run = ++clickRun_;
			QTimer::singleShot(kClickSettleMs, this, [this, run, id]() {
				if(run == clickRun_)
					session_->stopTouch(id);
			});
		}
	}
	if(!clickArmed_)
		state.buttons &= ~CHIAKI_CONTROLLER_BUTTON_TOUCHPAD;
	session_->sendController(state);
}

void StreamController::padTouch(int finger, bool down, double x, double y)
{
	if(finger < 0 || finger > 1)
		return;
	int &id = padTouchIds_[finger];
	// With two sessions, the controller's touchpad is the played one's too.
	if(!streaming_ || !inputActive_)
	{
		if(streaming_ && id >= 0)
			session_->stopTouch(id);
		id = -1;
		return;
	}
	const uint16_t px = static_cast<uint16_t>(std::clamp(x, 0.0, 1.0) * (StreamSession::kTouchpadWidth - 1));
	const uint16_t py = static_cast<uint16_t>(std::clamp(y, 0.0, 1.0) * (StreamSession::kTouchpadHeight - 1));
	if(down && id < 0)
		id = session_->startTouch(px, py);
	else if(down)
		session_->moveTouch(id, px, py);
	else if(id >= 0)
	{
		session_->stopTouch(id);
		id = -1;
	}
}

void StreamController::resetInput()
{
	keyState_ = {};
	padState_ = {};
	padTouchIds_[0] = padTouchIds_[1] = -1;
	clickDown_ = clickArmed_ = false;
	clickTouch_ = -1;
	++clickRun_;
}


namespace {

uint16_t toTouchpad(double normalised, uint16_t maximum)
{
	if(normalised < 0.0)
		normalised = 0.0;
	if(normalised > 1.0)
		normalised = 1.0;
	return static_cast<uint16_t>(normalised * maximum);
}

} // namespace

void StreamController::touchBegin(double x, double y)
{
	if(!streaming_ || !touchpadFromMouse_ || touchId_ >= 0)
		return;
	touchId_ = session_->startTouch(toTouchpad(x, StreamSession::kTouchpadWidth),
		toTouchpad(y, StreamSession::kTouchpadHeight));
}

void StreamController::touchMove(double x, double y)
{
	if(!streaming_ || touchId_ < 0)
		return;
	session_->moveTouch(touchId_, toTouchpad(x, StreamSession::kTouchpadWidth),
		toTouchpad(y, StreamSession::kTouchpadHeight));
}

void StreamController::touchEnd()
{
	if(touchId_ < 0)
		return;
	session_->stopTouch(touchId_);
	touchId_ = -1;
}

void StreamController::sendLoginPin(const QString &pin)
{
	session_->setLoginPin(pin.trimmed().toStdString());
}

} // namespace orbislink
