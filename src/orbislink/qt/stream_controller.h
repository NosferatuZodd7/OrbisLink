// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/qt/audio_input.h"
#include "orbislink/qt/audio_output.h"
#include "orbislink/qt/gamepad.h"
#include "orbislink/qt/input_map.h"
#include "orbislink/qt/lifeline.h"
#include "orbislink/qt/stream_capture.h"
#include "orbislink/qt/video_bridge.h"
#include "orbislink/net/link_rate.h"
#include "orbislink/stream/credentials.h"
#include "orbislink/stream/discovery.h"
#include "orbislink/stream/display_block.h"
#include "orbislink/stream/registration.h"
#include "orbislink/settings/settings_store.h"
#include "orbislink/stream/session.h"

#include <QObject>
#include <functional>
#include <QString>
#include <QVariantMap>
#include <map>
#include <memory>
#include <string>

namespace orbislink {

// Remote Play as seen from QML.
//
// Everything chiaki does runs on its threads; here the results are
// forwarded to the UI thread before touching properties.
class StreamController : public QObject
{
	Q_OBJECT
	Q_PROPERTY(bool available READ available CONSTANT)
	Q_PROPERTY(QString consoleState READ consoleState NOTIFY consoleChanged)
	// True while the check is talking to the console, so the button
	// can show it is doing something.
	Q_PROPERTY(bool searching READ searching NOTIFY consoleChanged)
	// The step the one-click connection is at: "", "checking", "waking".
	Q_PROPERTY(QString connectStage READ connectStage NOTIFY connectStageChanged)
	Q_PROPERTY(QString consoleName READ consoleName NOTIFY consoleChanged)
	// The console Remote Play is pointed at (it follows the console in use,
	// except while a session holds it).
	Q_PROPERTY(QString address READ address NOTIFY consoleChanged)
	// The console a session is on (streaming, connecting, waking it, starting
	// again): "" when none. While it holds one, choosing another console moves
	// FTP, the installer and every page to it, and the picture stays.
	Q_PROPERTY(QString sessionAddress READ sessionAddress NOTIFY sessionAddressChanged)
	// PS5 or PS4, from what the console said in discovery.
	Q_PROPERTY(bool consolePs5 READ consolePs5 NOTIFY consoleChanged)
	Q_PROPERTY(QString runningApp READ runningApp NOTIFY consoleChanged)
	// The title ID of the game open on the console ("" at the home screen):
	// its saves are not touched while it runs.
	Q_PROPERTY(QString runningAppTitleId READ runningAppTitleId NOTIFY consoleChanged)
	Q_PROPERTY(bool registered READ registered NOTIFY registrationChanged)
	// The console in use does not answer the search, but this PC is
	// registered on it and it has taken a direct connection before: it
	// "connects directly" rather than "not responding".
	Q_PROPERTY(bool directReachable READ directReachable NOTIFY consoleChanged)
	// The host-id (MAC) of the console in use, once it has answered.
	Q_PROPERTY(QString hostId READ hostId NOTIFY consoleChanged)
	// Every registration of this PC: [{ hostId, name, ps5, accountId }], one
	// per console and account.
	Q_PROPERTY(QVariantList registrations READ registrations NOTIFY registrationChanged)
	// The accounts (base64) this PC is registered with on the console in use.
	Q_PROPERTY(QStringList registeredAccounts READ registeredAccounts NOTIFY registrationChanged)
	Q_PROPERTY(bool registering READ registering NOTIFY registrationChanged)
	Q_PROPERTY(QString sessionState READ sessionState NOTIFY sessionChanged)
	Q_PROPERTY(QString sessionDetail READ sessionDetail NOTIFY sessionChanged)
	Q_PROPERTY(bool streaming READ streaming NOTIFY sessionChanged)
	// The console is showing something it does not stream (a video app such
	// as YouTube, a protected screen): the picture stays dark until it
	// goes back to a game or the home screen.
	Q_PROPERTY(bool cantDisplay READ cantDisplay NOTIFY sessionChanged)
	Q_PROPERTY(int frameWidth READ frameWidth NOTIFY videoChanged)
	Q_PROPERTY(int frameHeight READ frameHeight NOTIFY videoChanged)
	// The measured fps, not the requested ones. What is asked of the console
	// and what it sends can differ, and the second is what you see.
	Q_PROPERTY(int measuredFps READ measuredFps NOTIFY videoChanged)
	// What is asked of the console (the settings): 360, 540, 720 or 1080, and
	// 30 or 60. changeQuality() asks again with other values.
	Q_PROPERTY(int requestedResolution READ requestedResolution NOTIFY qualityChanged)
	Q_PROPERTY(int requestedFps READ requestedFps NOTIFY qualityChanged)
	// Starting again with another picture: the picture stays on screen
	// (black) and the window keeps its full screen meanwhile.
	Q_PROPERTY(bool restarting READ restarting NOTIFY sessionChanged)
	// Of those, the ones after the connection was lost: they can take a minute, so there is a way out.
	Q_PROPERTY(bool returning READ returning NOTIFY sessionChanged)
	// The session in course came back that way: nobody asked for it just now.
	Q_PROPERTY(bool cameBack READ cameBack NOTIFY sessionChanged)
	// Two sessions at once: only one takes the controller, the keyboard and
	// the microphone — the one picked on screen. True when alone.
	Q_PROPERTY(bool inputActive READ inputActive WRITE setInputActive NOTIFY inputActiveChanged)
	// A demonstration (--demo-stream): sessions without a console.
	Q_PROPERTY(bool demo READ demo CONSTANT)
	// The connection during a session, once a second: what this PC's network
	// interface towards the console receives and sends (bytes per second, -1
	// where the system does not say), the picture's own share as chiaki
	// measures it (bytes per second, 0 until known), the console's answer
	// time (ms, -1 until known) and the interface's name.
	Q_PROPERTY(double netDownload READ netDownload NOTIFY netChanged)
	Q_PROPERTY(double netUpload READ netUpload NOTIFY netChanged)
	Q_PROPERTY(double netVideo READ netVideo NOTIFY netChanged)
	Q_PROPERTY(double netPing READ netPing NOTIFY netChanged)
	// The ping, in a word: "good", "fair", "poor" or "unknown".
	Q_PROPERTY(QString netGrade READ netGrade NOTIFY netChanged)
	Q_PROPERTY(QString netInterface READ netInterface NOTIFY netChanged)
	Q_PROPERTY(orbislink::VideoBridge *video READ video CONSTANT)
	// Screenshots and recordings of this session's picture, on this PC.
	Q_PROPERTY(orbislink::StreamCapture *capture READ capture CONSTANT)
	Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)
	// "stopped", "playing", "no-device" or "error" — so the stream does not
	// go silent without an explanation.
	Q_PROPERTY(QString audioState READ audioState NOTIFY audioChanged)
	Q_PROPERTY(QString audioDevice READ audioDevice NOTIFY audioChanged)
	// Microphone: "off", "talking" or "muted". There are deliberately
	// three states and not a boolean — whoever is being heard has to
	// see it at a glance.
	Q_PROPERTY(QString microphoneState READ microphoneState NOTIFY microphoneChanged)
	Q_PROPERTY(QString microphoneDevice READ microphoneDevice NOTIFY microphoneChanged)
	Q_PROPERTY(QString gamepadName READ gamepadName NOTIFY gamepadChanged)
	Q_PROPERTY(bool hardwareDecoder READ hardwareDecoder NOTIFY sessionChanged)
	Q_PROPERTY(bool fullscreenOnConnect READ fullscreenOnConnect NOTIFY settingsApplied)
	// The account Remote Play uses on the console in use (base64): its own
	// registration and its own PIN, never another account's.
	Q_PROPERTY(QString savedAccountId READ accountId NOTIFY settingsApplied)
	Q_PROPERTY(QString accountName READ accountName NOTIFY settingsApplied)
	Q_PROPERTY(QVariantMap keyBindings READ keyBindings NOTIFY keyBindingsChanged)
	// Physical controller button → action ("a" → "cross"…), all of them.
	Q_PROPERTY(QVariantMap padBindings READ padBindings NOTIFY keyBindingsChanged)
	// The actions the physical controller is pressing right now ("cross",
	// "l2", "lstick_left"…), for the key map window to light them up.
	Q_PROPERTY(QStringList padPressed READ padPressed NOTIFY padPressedChanged)
	// The state of the other saved consoles, by address:
	// { state, name, ps5, registered, hostId }.
	Q_PROPERTY(QVariantMap consoleStates READ consoleStates NOTIFY consoleStatesChanged)
	// The network search of the "Add console" window.
	Q_PROPERTY(bool scanning READ scanning NOTIFY scanChanged)
	Q_PROPERTY(QVariantList scanResults READ scanResults NOTIFY scanChanged)

public:
	explicit StreamController(QObject *parent = nullptr);
	~StreamController() override;

	bool available() const { return true; }
	QString consoleState() const { return consoleState_; }
	bool searching() const { return searching_; }
	QString consoleName() const { return consoleName_; }
	// What discovery said; while the console has not answered, what the
	// saved console says it is (a console never seen counts as a PS4).
	bool consolePs5() const { return host_.found ? host_.ps5 : expectedPs5(); }
	QString hostId() const { return QString::fromStdString(host_.id); }
	QVariantList registrations() const;
	QString runningApp() const { return runningApp_; }
	QString runningAppTitleId() const { return runningAppTitleId_; }
	// The console's system version as discovery reports it ("09000000");
	// empty when it did not answer.
	QString systemVersion() const { return host_.found ? QString::fromStdString(host_.systemVersion) : QString(); }
	QString hostAddress() const { return QString::fromStdString(host_.address); }
	bool registered() const { return credentials_.valid; }
	bool directReachable() const
	{
		return consoleState_ == QLatin1String("offline") && credentials_.valid && directConsoles_.contains(address_);
	}
	// The consoles known to take a direct connection (from the settings).
	void setDirectConsoles(const QStringList &addresses);
	bool registering() const { return registering_; }
	QString sessionState() const { return sessionState_; }
	QString sessionDetail() const { return sessionDetail_; }
	bool streaming() const { return streaming_; }
	bool cantDisplay() const { return display_.blocked(); }
	int frameWidth() const { return frameWidth_; }
	int frameHeight() const { return frameHeight_; }
	int measuredFps() const { return measuredFps_; }
	int requestedResolution() const { return resolution_; }
	QString address() const { return address_; }
	QString sessionAddress() const;
	// A session is on the console (see sessionAddress): it keeps its
	// address until it ends.
	bool holdsConsole() const;
	// A demonstration (--demo-stream): the session's steps without a console.
	void setDemo(bool on) { demo_ = on; }
	bool demo() const { return demo_; }
	int requestedFps() const { return fps_; }
	bool restarting() const;
	bool returning() const { return returning_; }
	bool cameBack() const { return cameBack_; }
	// The console chosen for the pages. A session keeps its own when another
	// is chosen, but one that was lost does not come back after that.
	void setConsoleInUse(const QString &address);
	bool inputActive() const { return inputActive_; }
	void setInputActive(bool active);
	double netDownload() const { return netDownload_; }
	double netUpload() const { return netUpload_; }
	double netVideo() const { return netVideo_; }
	double netPing() const { return netPing_; }
	QString netGrade() const { return QString::fromLatin1(latencyGrade(netPing_)); }
	QString netInterface() const { return netInterface_; }
	VideoBridge *video() { return &video_; }
	StreamCapture *capture() { return &capture_; }
	bool muted() const { return audio_.muted(); }
	QString audioState() const { return audio_.state(); }
	QString audioDevice() const { return audio_.deviceName(); }
	// For diagnostics: where the sound stops, stretch by stretch.
	QString audioPipeline() const { return audio_.pipelineSummary(); }
	// What was asked of the console and what it is sending. They differ
	// more often than one would think.
	QString videoSummary() const;
	QString microphoneState() const;
	QString microphoneDevice() const { return microphone_.deviceName(); }
	QString gamepadName() const { return gamepad_.name(); }
	bool hardwareDecoder() const { return hardwareDecoder_; }
	bool fullscreenOnConnect() const { return fullscreenOnConnect_; }
	void setMuted(bool muted);
	// How strong the game's sound was since the last time this was asked, 0 to 1: its low notes (x) and the rest (y).
	Q_INVOKABLE QPointF soundLevel();
	// Turns capture on and off. Muting keeps the connection open and only
	// stops sending, which is what the console expects from a "mute".
	Q_INVOKABLE void setMicrophoneEnabled(bool enabled);
	Q_INVOKABLE void toggleMicrophone();
	Q_INVOKABLE void setMicrophoneMuted(bool muted);

	// Comes from the OrbisLink settings.
	void setAddress(const QString &address);
	// Finds a saved console that may have changed address
	// (AppController::findMovedConsoles); `done` gets where it is now, or an
	// empty address when it is not anywhere else.
	using Locator = std::function<void(const QString &address, std::function<void(const QString &newAddress)> done)>;
	void setLocator(Locator locator) { locator_ = std::move(locator); }
	void applySettings(const Settings &settings);
	QString accountId() const { return accountId_; }
	QString accountName() const;
	QStringList registeredAccounts() const;
	// Which saved account the next connection or registration uses (any of
	// the three forms): its registration on the console, and its PIN.
	Q_INVOKABLE void useAccount(const QString &accountId);

	// Asks the console what state it is in (discovery) and reports the result
	// in a notification: this is what runs when the refresh is requested.
	Q_INVOKABLE void refreshConsole();
	// The same with no word about it, for a screen that follows the console while it is open.
	Q_INVOKABLE void lookAgain();
	// Wakes a console in rest mode.
	Q_INVOKABLE void wakeUp();
	// Registers this PC on the console. The Account ID may come in hexadecimal,
	// decimal or base64 — the conversion is done here, so no path in the
	// interface can send the console a form it refuses.
	Q_INVOKABLE void registerConsole(const QString &pin, const QString &accountIdBase64);
	// Not `typed`: NOVA's PIN, and whoever asked says how it ended (registrationEnded), not a toast.
	void registerConsole(std::string pin, std::string accountId, bool typed = true);
	// The same Account ID in the three forms, so the interface can show the
	// other two while one of them is being typed.
	Q_INVOKABLE QVariantMap accountIdForms(const QString &message) const;
	// For tools that show the raw bytes, and therefore the reverse of the
	// number.
	Q_INVOKABLE QVariantMap accountIdReversed(const QString &message) const;
	Q_INVOKABLE void cancelRegistration();
	Q_INVOKABLE void forgetConsole();
	// Removes this PC's registrations on the console with that host-id
	// (every account's), or only that account's when one is given.
	Q_INVOKABLE void forgetRegistration(const QString &hostId, const QString &accountId = QString());
	Q_INVOKABLE void startStream();
	// One-click connect: asks the console how it is, wakes it if it is in
	// rest mode, waits for it to be ready and connects. If it is not
	// registered yet, asks for registration (registrationNeeded).
	Q_INVOKABLE void connectOneClick();
	Q_INVOKABLE void cancelOneClick();
	QString connectStage() const { return connectStage_; }
	Q_INVOKABLE void stopStream();
	// Asks the console to enter rest mode, then ends the session (the
	// console would end it anyway). Without a connected session it only
	// says so.
	Q_INVOKABLE void restConsole();
	// Asks the console for another picture: the session in course ends and
	// starts again with these (the console only takes them when connecting).
	// The caller keeps them in the settings.
	Q_INVOKABLE void changeQuality(int resolution, int fps);
	// Connects to the console at `address` (registered on this PC), as the
	// cards do: the second session's way in, which has no card of its own.
	Q_INVOKABLE void connectTo(const QString &address);
	// Whether connectTo() would find a registration of this PC on that console.
	Q_INVOKABLE bool canConnectTo(const QString &address) const;
	// The console asked for the account PIN (not the registration one).
	Q_INVOKABLE void sendLoginPin(const QString &pin);
	// The saved PIN of an account ("" when it has none).
	Q_INVOKABLE QString accountPin(const QString &accountId) const;

	// Keyboard: QML hands over the keys while the video has focus.
	// They return true when the key was consumed by the controller.
	Q_INVOKABLE bool keyPressed(int key);
	Q_INVOKABLE bool keyReleased(int key);
	Q_INVOKABLE void releaseAllKeys();

	// The keyboard-as-controller keys, for the map window: action →
	// key code (Qt::Key).
	QVariantMap keyBindings() const;
	// Changes an action's key (if it is taken, the two swap).
	// Returns false for a key that cannot be used (Esc, F9-F12).
	Q_INVOKABLE bool setKeyBinding(const QString &action, int key);
	Q_INVOKABLE void resetKeyBindings();
	QVariantMap padBindings() const;
	QStringList padPressed() const { return padPressed_; }
	// Moves `action` to the physical button `physical`; the two swap.
	Q_INVOKABLE void setPadBinding(const QString &action, const QString &physical);
	// Reads the controller while the key map window is open, even without
	// a session, so its buttons light up there.
	Q_INVOKABLE void setInputPreview(bool on);
	// The key name as the system writes it ("Enter", "Space", "Q").
	Q_INVOKABLE QString keyName(int key) const;

	// Asks each address how its console is, in the background. The
	// result arrives through consoleStates.
	Q_INVOKABLE void probeConsoles(const QStringList &addresses);
	QVariantMap consoleStates() const { return consoleStates_; }

	// Sweeps the local network for consoles.
	Q_INVOKABLE void scanNetwork();
	bool scanning() const { return scanning_; }
	QVariantList scanResults() const { return scanResults_; }

	// Touchpad from the mouse. The coordinates come normalised (0 to 1)
	// so QML does not need to know the size of the controller's touchpad.
	Q_INVOKABLE void touchBegin(double x, double y);
	Q_INVOKABLE void touchMove(double x, double y);
	Q_INVOKABLE void touchEnd();
	Q_INVOKABLE bool touchpadFromMouse() const { return touchpadFromMouse_; }

signals:
	void connectStageChanged();
	void qualityChanged();
	void sessionAddressChanged();
	void inputActiveChanged();
	void netChanged();
	// The console answered but this PC is not registered on it yet.
	void registrationNeeded();
	// The console accepted this PC: the registration dialog closes and the
	// window goes back to the console's card.
	void registrationSucceeded();
	// Each registerConsole() ends here once, also one that never began: the message says why not.
	void registrationEnded(bool ok, const QString &message);
	// Registration told who the console is (its kind and host-id), also
	// when discovery never got an answer from it.
	void consoleIdentified(const QString &address, bool ps5, const QString &hostId);
	void consoleChanged();
	// A console that did not answer the search took a direct connection:
	// whoever stores the settings remembers it.
	void directConnectionWorked(const QString &address);
	void registrationChanged();
	void sessionChanged();
	void videoChanged();
	void mutedChanged();
	void audioChanged();
	void microphoneChanged();
	// Registration succeeded and this Account ID is good. Whoever stores the
	// settings connects to this, so it does not have to be typed again.
	// The console at `address` (Remote Play's, which can be another than the
	// one in use) accepted this account.
	void accountIdAccepted(const QString &address, const QString &accountIdBase64);
	void gamepadChanged();
	void settingsApplied();
	void keyBindingsChanged();
	void padPressedChanged();
	// A physical controller button went down (its SDL name).
	void padButtonDown(const QString &physical);
	void consoleStatesChanged();
	void scanChanged();
	// Request to save the keys in the settings; whoever stores them connects
	// here, and the new map comes back through applySettings().
	void keyBindingsEdited(const std::map<std::string, int> &bindings);
	void padBindingsEdited(const std::map<std::string, std::string> &bindings);
	void notify(const QString &title, const QString &message, bool error);
	void loginPinRequested(bool incorrect);

private:
	void applyHost(const HostInfo &info);
	void loadCredentials();
	bool expectedPs5() const;
	struct PairingSecret; // the PIN and the account id, wiped with their last holder
	void registerWith(const std::shared_ptr<PairingSecret> &secret, int target, bool ps5);
	void endRegistering(bool ok, const QString &message);
	// The console asked for the account PIN: the account's own saved one
	// goes once, otherwise the user is asked.
	void answerLoginPin(bool incorrect);
	// The same as refreshConsole(), with or without a notification at the end.
	void probe(bool reportResult);

	QString address_;
	QStringList directConsoles_;
	QString consoleState_ = QStringLiteral("unknown");
	QString consoleName_;
	QString runningApp_;
	QString runningAppTitleId_;
	QString sessionState_ = QStringLiteral("idle");
	QString sessionDetail_;
	bool registering_ = false;
	bool registeringTyped_ = true;
	bool registeringStopped_ = false; // cancelled while the console was still being asked what it is
	bool streaming_ = false;
	// The "not streaming this screen" notice (chiaki's word, or the picture's).
	DisplayBlock display_;
	int frameWidth_ = 0;
	int frameHeight_ = 0;
	// The size of the last session's picture, kept for the diagnostics.
	int lastFrameWidth_ = 0;
	int lastFrameHeight_ = 0;
	bool lastHardwareDecoder_ = false;
	class QTimer *fpsTimer_ = nullptr;
	// One-click connection.
	void setConnectStage(const QString &stage);
	void oneClickDecide(const HostInfo &info);
	// Discovery got no answer, and the console is not elsewhere either.
	void oneClickWithoutAnswer();
	void oneClickPoll();
	QString connectStage_;
	class QTimer *wakeTimer_ = nullptr;
	int wakeAttempts_ = 0;
	// "Remote Play already in use" right after a session ended: the console
	// is still closing the old one, so the connection is tried again a few
	// times before it counts as a failure.
	class QTimer *inUseRetryTimer_ = nullptr;
	int inUseRetries_ = 0;
	bool retryingInUse_ = false;
	qint64 lastSessionEndMs_ = 0;
	bool retryAfterInUse();
	quint64 oneClickRun_ = 0;
	Locator locator_;
	// The address a one-click connect is looking for its console from: kept
	// through the change of address the search may bring.
	QString locatingFor_;
	qint64 lastFrameCount_ = 0;
	int measuredFps_ = 0;
	void handleSessionState(SessionState state, QString message);
	// Ending because the person asked, or, with a reason to tell, given up.
	bool ending_ = false;
	QString endingWhy_;
	void updateHeld();
	QString heldAddress_;
	bool demo_ = false;
	bool restartWaiting_ = false;
	// Starting again with another picture (changeQuality): asked, or waiting
	// for the console's pause; the generation tells a stale wait apart.
	void restartForQuality();
	void startAgain(const QString &detail);
	void restartNow();
	// The connection was lost in the middle of a game: the session starts again by itself, trying for up to a minute.
	void watchForSilence(); // once a second
	void comeBack();
	void lookBeforeReturning(quint64 generation);
	void giveUpReturning(const HostInfo &info, const QString &why);
	QString consoleInUse_;
	bool returning_ = false;
	bool cameBack_ = false; // the session in course started that way
	uint64_t samplesSeen_ = 0;
	int silentSeconds_ = 0;
	qint64 silentSinceMs_ = 0; // by the clock on the wall, as the next one; the others not
	qint64 lastLookMs_ = 0;
	qint64 returnUntilMs_ = 0;
	int returns_ = 0;
	qint64 returnsSinceMs_ = 0;
	void stopSession();
	void stopFinished();
	quint64 restartGeneration_ = 0;
	bool restartConnecting_ = false;
	QString restartDetail_;
	// Another picture asked while connecting: applied once in.
	bool qualityAfterConnect_ = false;
	int connectedResolution_ = 0;
	int connectedFps_ = 0;
	// The connection readout (see netDownload); sampled with the fps.
	void sampleNet();
	void resetNet();
	double netDownload_ = -1;
	double netUpload_ = -1;
	double netVideo_ = 0;
	double netPing_ = -1;
	QString netInterface_;
	LinkRate netRate_;
	int netTicks_ = 0;
	bool netSampling_ = false;
	bool inputActive_ = true;
	// The quality in the settings, taken when no session holds the console.
	int savedResolution_ = 0;
	int savedFps_ = 0;
	void takeSavedQuality();
	// connectTo(): the console asked for is not looked for elsewhere.
	bool noLocate_ = false;
	bool noLocateNext_ = false;
	std::string accountFor(const std::string &address) const;
	// changeQuality(): start again once the session in course has stopped.
	bool restartPending_ = false;
	int resolution_ = 720;
	int fps_ = 60;
	int bitrateKbps_ = 0;
	bool wantHardware_ = true;
	bool hardwareDecoder_ = false;
	bool fullscreenOnConnect_ = false;
	bool rumbleEnabled_ = true;
	bool touchpadFromMouse_ = true;
	// DualSense features asked of a PS5 (settings), and the triggers' last
	// effects, put back when this session is played again.
	bool dualSenseTriggers_ = true;
	bool dualSenseHaptics_ = true;
	dualsense::TriggerEffects triggers_;
	uint8_t triggerReduction_ = 0;
	int touchId_ = -1;

	// What the keyboard and the controller hold, sent to the console as one.
	void sendInput();
	void padTouch(int finger, bool down, double x, double y);
	void resetInput();
	StreamSession::ControllerState keyState_;
	StreamSession::ControllerState padState_;
	QStringList padPressed_;
	bool inputPreview_ = false;
	void startGamepad();
	void updatePadPressed();
	int padTouchIds_[2] = { -1, -1 };
	// A touchpad click with no finger on the pad (the T key, or a controller
	// whose touches do not come in): a finger is put on the left half first
	// and the click follows a moment later, as on a real pad — PS2 games
	// ignore a click they cannot place (left half: Select).
	bool clickDown_ = false;
	bool clickArmed_ = false;
	int clickTouch_ = -1;
	quint64 clickRun_ = 0;
	QString accountId_;
	// Saved accounts: base64 → name and PIN, from the settings.
	std::map<std::string, std::string> accountNames_;
	std::map<std::string, std::string> accountPins_;
	// Each console's own passcode, by address (empty: none of its own).
	std::map<std::string, std::string> consolePins_;
	// Each console's own account, and the last one any console accepted.
	std::map<std::string, std::string> consoleAccounts_;
	QString lastAccountId_;
	// The host-id each saved console last reported, by address: which
	// accounts are registered on a console is known before it answers.
	std::map<std::string, std::string> consoleHostIds_;
	// "ps4" / "ps5" for each saved console (empty: never answered).
	std::map<std::string, std::string> consoleTypes_;
	// The saved account's PIN was already sent in this session.
	bool loginPinSent_ = false;
	bool searching_ = false;
	bool notifyWhenDone_ = false;
	bool looking_ = false; // lookAgain()

	HostInfo host_;
	StreamCredentials credentials_;
	CredentialStore store_;
	VideoBridge video_;
	AudioOutput audio_;
	AudioInput microphone_;
	Gamepad gamepad_;
	std::unique_ptr<StreamRegistration> registration_;
	// Shared so the thread that stops it keeps it alive on its own.
	std::shared_ptr<StreamSession> session_;
	// After the session: it goes first, closing a recording in course.
	StreamCapture capture_ { &video_ };
	KeyboardMap keyboard_;
	QVariantMap consoleStates_;
	bool probing_ = false;
	bool scanning_ = false;
	QVariantList scanResults_;
	QVariantMap describeHost(const HostInfo &info);
	// For the threads of its own that answer after it may be gone.
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
};

} // namespace orbislink
