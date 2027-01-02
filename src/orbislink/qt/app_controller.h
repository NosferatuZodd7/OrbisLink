// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/console/console_manager.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/http/local_http_server.h"
#include "orbislink/library/activity_keeper.h"
#include "orbislink/net/console_locator.h"
#include "orbislink/net/send_budget.h"
#include "orbislink/net/who_answers.h"
#include "orbislink/providers/nexhen_queue.h"
#include "orbislink/providers/provider_router.h"
#include "orbislink/qt/ftp_model.h"
#include "orbislink/qt/lifeline.h"
#include "orbislink/qt/queue_model.h"
#include "orbislink/queue/install_queue.h"
#include "orbislink/queue/saved_queues.h"
#include "orbislink/settings/settings_store.h"
#include "orbislink/shadowmount/smp_client.h"
#include "orbislink/update/update_checker.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <list>
#include <set>
#include <memory>

namespace orbislink {

enum class ServeMove;

// Bridge between the core (its own threads) and QML (the UI thread).
// The core does not know Qt: this is where listeners are forwarded to
// signals, always marshalled to the UI thread.
class AppController : public QObject
{
	Q_OBJECT
	Q_PROPERTY(QString consoleName READ consoleName NOTIFY settingsChanged)
	Q_PROPERTY(QString consoleAddress READ consoleAddress NOTIFY settingsChanged)
	// The saved consoles: [{ name, address, active, type, hostId }].
	Q_PROPERTY(QVariantList consoles READ consoles NOTIFY settingsChanged)
	// The saved PSN Account IDs: [{ label, accountId, usedBy }], accountId in
	// base64 and usedBy the names of the consoles that use it.
	Q_PROPERTY(QVariantList accounts READ accounts NOTIFY settingsChanged)
	Q_PROPERTY(QString remotePlayState READ remotePlayState NOTIFY statusChanged)
	Q_PROPERTY(QString remotePlayHint READ remotePlayHint NOTIFY statusChanged)
	Q_PROPERTY(QString ftpState READ ftpState NOTIFY statusChanged)
	Q_PROPERTY(QString ftpHint READ ftpHint NOTIFY statusChanged)
	Q_PROPERTY(QString installerState READ installerState NOTIFY statusChanged)
	Q_PROPERTY(QString installerHint READ installerHint NOTIFY statusChanged)
	Q_PROPERTY(QString installerHelpTitle READ installerHelpTitle NOTIFY statusChanged)
	// How to turn an installer on, for the jailbreak the console in use runs,
	// or for each one when it is not known which: a line each.
	Q_PROPERTY(QString installerWays READ installerWays NOTIFY statusChanged)
	// The same for its FTP server.
	Q_PROPERTY(QString ftpWays READ ftpWays NOTIFY statusChanged)
	Q_PROPERTY(QString installerHelpText READ installerHelpText NOTIFY statusChanged)
	Q_PROPERTY(bool canInstallDirectly READ canInstallDirectly NOTIFY statusChanged)
	// A PS5: a package already on it installs by its path there.
	Q_PROPERTY(bool installsFromConsole READ installsFromConsole NOTIFY settingsChanged)
	// The Qt the app runs on, for the credits.
	Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
	// The FFmpeg in use and its licence, as it says them; "" without Remote Play.
	Q_PROPERTY(QString ffmpegVersion READ ffmpegVersion CONSTANT)
	// How opaque a page shown over Remote Play is (overlayMinOpacity to 1).
	Q_PROPERTY(double overlayOpacity READ overlayOpacity NOTIFY settingsChanged)
	Q_PROPERTY(double overlayMinOpacity READ overlayMinOpacity CONSTANT)
	// The console's firmware as Remote Play discovery reports it: "9.00",
	// and as a number to compare with a package's (0x0900; 0 unknown).
	Q_PROPERTY(QString consoleFirmware READ consoleFirmware NOTIFY consoleFirmwareChanged)
	Q_PROPERTY(bool canUseFtp READ canUseFtp NOTIFY statusChanged)
	Q_PROPERTY(bool queuePaused READ queuePaused NOTIFY queueStateChanged)
	Q_PROPERTY(QString pauseReason READ pauseReason NOTIFY queueStateChanged)
	// The queue waits for Remote Package Installer to be opened on the console.
	Q_PROPERTY(bool waitingForInstaller READ waitingForInstaller NOTIFY queueStateChanged)
	// The console went to rest, say: its uploads go on by themselves too.
	Q_PROPERTY(bool waitingForFtp READ waitingForFtp NOTIFY queueStateChanged)
	Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)
	Q_PROPERTY(QString httpServerAddress READ httpServerAddress NOTIFY statusChanged)
	Q_PROPERTY(QString ftpPath READ ftpPath NOTIFY ftpPathChanged)
	Q_PROPERTY(bool ftpBusy READ ftpBusy NOTIFY ftpBusyChanged)
	// Why the folder on screen could not be listed (empty when it was): an
	// empty folder and one that could not be opened are not the same.
	Q_PROPERTY(QString ftpListError READ ftpListError NOTIFY ftpListErrorChanged)
	// What is being deleted on the console from the file list: their paths,
	// each row showing its own progress.
	Q_PROPERTY(QStringList ftpDeleting READ ftpDeleting NOTIFY ftpDeletingChanged)
	// The folder on screen: { folders, files, bytes (its files' sizes), free
	// (the room left on its disk, -1 when the server does not say) }.
	Q_PROPERTY(QVariantMap ftpSpace READ ftpSpace NOTIFY ftpSpaceChanged)
	// The FTP uploads not finished yet, for the file list to show them where
	// they are going: [{name, directory, percent, sending}].
	Q_PROPERTY(QVariantList ftpUploads READ ftpUploads NOTIFY ftpUploadsChanged)
	// For the consoles not in use: address → whether their FTP port answered
	// the last time it was tried (see probeFtp). The console in use has
	// ftpState instead.
	Q_PROPERTY(QVariantMap ftpReachable READ ftpReachable NOTIFY ftpReachableChanged)
	// Which jailbreak each console with FTP runs: "GoldHEN", "etaHEN",
	// "nexHEN", "OnionHEN" or "HEN" (not known which), by address.
	Q_PROPERTY(QVariantMap jailbreaks READ jailbreaks NOTIFY ftpReachableChanged)
	// The version of that enabler, by address, when its FTP greeting gives
	// one ("2.4b18"); none otherwise.
	Q_PROPERTY(QVariantMap henVersions READ henVersions NOTIFY ftpReachableChanged)
	// Why it is not known which, or that only its folder says it, by address;
	// none for a jailbreak that answered.
	Q_PROPERTY(QVariantMap jailbreakNotes READ jailbreakNotes NOTIFY ftpReachableChanged)
	// Where each local file stands in the queue, by its path (normalised
	// with transferKey): { stage: "sending" | "installing" | "sent" |
	// "installed" | "error" | "cancelled", percent, message, and once over
	// "fromConsole": installed there from its own copy, which stays; "unfinished": a send of it, maybe an older one, failed or
	// was cancelled and can be tried again: when the last of those ended (seconds since 1970; 0 when it is not known) }.
	Q_PROPERTY(QVariantMap transfers READ transfers NOTIFY transfersChanged)
	Q_PROPERTY(bool downloadActive READ downloadActive NOTIFY downloadChanged)
	Q_PROPERTY(QString downloadName READ downloadName NOTIFY downloadChanged)
	Q_PROPERTY(double downloadProgress READ downloadProgress NOTIFY downloadChanged)
	// The transfer is a move between two disks of the console, through this PC.
	Q_PROPERTY(bool downloadMoving READ downloadMoving NOTIFY downloadChanged)
	// The transfer under way is a copy on the console (not a move).
	Q_PROPERTY(bool downloadCopying READ downloadCopying NOTIFY downloadChanged)
	// The files of it on their way: [{ name, percent }].
	Q_PROPERTY(QVariantList downloadFiles READ downloadFiles NOTIFY downloadChanged)
	// How many files of the console in use are copied at the same time, 1 to ftpMostAtOnce; used at once.
	Q_PROPERTY(int ftpAtOnce READ ftpAtOnce WRITE setFtpAtOnce NOTIFY settingsChanged)
	Q_PROPERTY(int ftpMostAtOnce READ ftpMostAtOnce CONSTANT)
	// Settings → Advanced mode for FTP (protected areas, server commands).
	Q_PROPERTY(bool ftpAdvancedMode READ ftpAdvancedMode NOTIFY settingsChanged)
	Q_PROPERTY(QStringList ftpShortcuts READ ftpShortcuts NOTIFY ftpShortcutsChanged)
	// Remote Play picture: "fit" (as the console sends it), "4:3" or "fill".
	Q_PROPERTY(QString streamAspect READ streamAspect WRITE setStreamAspect NOTIFY streamAspectChanged)
	// Two Remote Play sessions at once: "side", "stacked" or "pip". Kept.
	Q_PROPERTY(QString streamLayout READ streamLayout WRITE setStreamLayout NOTIFY streamLayoutChanged)
	// Personalisation: the colours changed on top of the theme, and the
	// saved looks ({ name, theme, colors }).
	Q_PROPERTY(QVariantMap themeColors READ themeColors NOTIFY themeColorsChanged)
	Q_PROPERTY(QVariantList themePresets READ themePresets NOTIFY themePresetsChanged)
	// Controller profiles: [{ name, keyboard }], and the one in use ("" for none).
	Q_PROPERTY(QVariantList controllerProfiles READ controllerProfiles NOTIFY controllerProfilesChanged)
	Q_PROPERTY(QString controllerProfile READ controllerProfile NOTIFY controllerProfilesChanged)
	// A custom look is in use (colours on top of the theme), and which
	// saved look it is, if it is one.
	Q_PROPERTY(bool customLook READ customLook NOTIFY themeColorsChanged)
	Q_PROPERTY(QString activePreset READ activePreset NOTIFY themeColorsChanged)
	// A picture of one's own behind the glass: the blurred version the
	// window shows (a file URL; empty: the room the app comes with), how out
	// of focus it is, whether the colours come from it, what it is made of
	// ({ average, primary, secondary }), and the light moving over it.
	Q_PROPERTY(QString backgroundUrl READ backgroundUrl NOTIFY backgroundChanged)
	Q_PROPERTY(int backgroundBlur READ backgroundBlur NOTIFY backgroundChanged)
	Q_PROPERTY(bool backgroundPalette READ backgroundPalette NOTIFY backgroundChanged)
	Q_PROPERTY(QVariantMap backgroundTones READ backgroundTones NOTIFY backgroundChanged)
	Q_PROPERTY(bool backgroundMotion READ backgroundMotion NOTIFY backgroundChanged)
	Q_PROPERTY(bool soundLight READ soundLight NOTIFY backgroundChanged)
	// The card about OrbisLink TV under the consoles (Settings › General).
	Q_PROPERTY(bool showSiblingTip READ showSiblingTip WRITE setShowSiblingTip NOTIFY showSiblingTipChanged)
	Q_PROPERTY(bool showTechnicalDetails READ showTechnicalDetails WRITE setShowTechnicalDetails NOTIFY showTechnicalDetailsChanged)
	// The Orbit theme's animation: "on", "reduced" or "off".
	Q_PROPERTY(QString backgroundAnimation READ backgroundAnimation NOTIFY backgroundChanged)
	// The scene of the themes that have one (Ember, Bloom):
	// { shown, sparks, glow, speed, light }, as Settings::Scene.
	Q_PROPERTY(QVariantMap scene READ scene NOTIFY backgroundChanged)
	Q_PROPERTY(orbislink::QueueModel *queue READ queue CONSTANT)
	// What other devices have on their way or waiting on these consoles, as they say: title, who ("tv", "pc", "phone"), state,
	// percent (-1: not known), console (empty: the one in use), silent (no news of it).
	Q_PROPERTY(QVariantList otherDevices READ otherDevices NOTIFY otherDevicesChanged)
	// Something they left there cannot be read.
	Q_PROPERTY(bool otherDevicesUnsure READ otherDevicesUnsure NOTIFY otherDevicesChanged)
	Q_PROPERTY(orbislink::FtpModel *files READ files CONSTANT)
	Q_PROPERTY(QString version READ version CONSTANT)
	// True when the application was built with Remote Play.

	// Updates: "idle", "checking", "available", "downloading",
	// "ready", "up-to-date" or "error".
	Q_PROPERTY(QString updateState READ updateState NOTIFY updateChanged)
	Q_PROPERTY(QString updateMessage READ updateMessage NOTIFY updateChanged)
	Q_PROPERTY(QString updateVersion READ updateVersion NOTIFY updateChanged)
	Q_PROPERTY(QString updateNotes READ updateNotes NOTIFY updateChanged)
	Q_PROPERTY(QString updatePageUrl READ updatePageUrl NOTIFY updateChanged)
	Q_PROPERTY(bool updateCanInstall READ updateCanInstall NOTIFY updateChanged)
	Q_PROPERTY(double updateProgress READ updateProgress NOTIFY updateChanged)
	// On the testing channel: a stable version newer than the one in use
	// (empty when there is none), offered apart from the test builds.
	Q_PROPERTY(QString stableUpdateVersion READ stableUpdateVersion NOTIFY updateChanged)
	// nexHEN's own queue on the console in use (its package server), as
	// maps { id, label, target, state, percent, message }: read while the
	// installs panel shows it (refreshNexHenQueue). On a PS5 without what
	// a card of this app's tells (toldByItsCard).
	Q_PROPERTY(QVariantList nexHenQueue READ nexHenQueue NOTIFY nexHenQueueChanged)
	Q_PROPERTY(bool nexHenPresent READ nexHenPresent NOTIFY statusChanged)
	// The console's health and safety, from its activator's own settings,
	// read only (checkConsoleSafety): { state: "" | "reading" | "done",
	// activator, version, read, note, warnings, services: [{ name, key, port,
	// enabled, fromDefault, alwaysOn, warn, caution, what }] }; in builds with
	// the console environment also shadowMount: { state, text, lan }.
	Q_PROPERTY(QVariantMap consoleSafety READ consoleSafety NOTIFY consoleSafetyChanged)
	// ShadowMountPlus's API did not answer the last scan this app asked of
	// the console in use; "Start ShadowMountPlus again" (startShadowMount)
	// is then offered. Nothing starts it on its own.
	Q_PROPERTY(bool shadowMountSilent READ shadowMountSilent NOTIFY shadowMountChanged)
	Q_PROPERTY(bool shadowMountStarting READ shadowMountStarting NOTIFY shadowMountChanged)
	// The last start found no copy of its file on the console: the payload
	// list it would be downloaded from, named before anything is downloaded
	// ("" otherwise).
	Q_PROPERTY(QString shadowMountDownloadFrom READ shadowMountDownloadFrom NOTIFY shadowMountChanged)
	// ORBISLINK_WITH_CONSOLE_ENV: etaHEN's and ShadowMountPlus's settings in
	// "Health and safety", and the firmware advice (firmwareAdvice).
	Q_PROPERTY(bool consoleEnvBuilt READ consoleEnvBuilt CONSTANT)

public:
	explicit AppController(QObject *parent = nullptr);
	~AppController() override;
	// The settings and what each console still has to do, written: when the app closes, before what may take long.
	std::vector<SavedQueue> saveForNextTime();

	QString consoleName() const;
	QString consoleAddress() const;
	QVariantList consoles() const;
	QVariantList accounts() const;
	QString remotePlayState() const;
	QString remotePlayHint() const;
	QString ftpState() const;
	QString ftpHint() const;
	QString installerState() const;
	// What to do when the console's installer or FTP is not running.
	QString installerHelpKind() const;
	QString installerHelpTitle() const;
	QString installerHelpText() const;
	QString installerWays() const;
	QString ftpWays() const;
	QString ftpHelpTitle() const;
	QString ftpHelpText() const;
	QString installerHint() const;
	bool canInstallDirectly() const;
	bool installsFromConsole() const { return activeIsPs5(); }
	QString qtVersion() const { return QString::fromLatin1(qVersion()); }
	QString ffmpegVersion() const;
	double overlayOpacity() const { return settings_.overlayOpacity; }
	// Below this a page over the picture can no longer be read.
	static double overlayMinOpacity() { return Settings::kOverlayMinOpacity; }
	// Kept once the slider is let go (not at each step of a drag).
	Q_INVOKABLE void setOverlayOpacity(double opacity);
	QString consoleFirmware() const;
	bool canUseFtp() const;
	// Neither its FTP nor its installer answers (ftpState() says it of a PS4 only).
	bool consoleAway() const;
	// The console in use is a PS5 (by the type that was stored).
	bool activeIsPs5() const { return activeConsoleType() == "ps5"; }
	// The same, going by its jailbreak while its type is not known: for what is said, not for how a package is sent.
	bool activeTakenForPs5() const;
	// "ps4", "ps5", or empty while it is not known.
	std::string activeConsoleType() const;
	// A provider router for the console in use that knows what the last
	// check found: for a page's own action, off the GUI thread.
	std::shared_ptr<provider::ProviderRouter> installerRouter() const;
	// The Files tab's pinned folders of the console in use: a PS4's or a PS5's.
	std::vector<std::string> &pinnedFolders();
	const std::vector<std::string> &pinnedFolders() const;
	// The FTP port of the console in use (the PS4 one or the PS5 one).
	uint16_t activeFtpPort() const;
	uint16_t activeInstallerPort() const;
	// What the ports asked for FTP said the last time it was looked for
	// beyond the set port, one line each, for the diagnostics.
	QString ftpSearchReport() const;
	// The Account ID of the console in use, or the last accepted one if it
	// does not have one yet.
	std::string activeAccountId() const;
	bool queuePaused() const;
	QString pauseReason() const;
	bool waitingForInstaller() const;
	bool waitingForFtp() const;
	QString statusMessage() const { return statusMessage_; }
	QString httpServerAddress() const;
	QString ftpPath() const { return ftpPath_; }
	bool ftpBusy() const { return ftpBusy_; }
	QString ftpListError() const { return ftpListError_; }
	QStringList ftpDeleting() const { return ftpDeleting_; }
	QVariantMap ftpSpace() const { return ftpSpace_; }
	QVariantList ftpUploads() const { return ftpUploads_; }
	QVariantMap ftpReachable() const { return ftpReachable_; }
	QVariantMap jailbreaks() const;
	QVariantMap henVersions() const;
	QVariantMap jailbreakNotes() const;
	// "ps4" or "ps5" for a console that never answered Remote Play, from its
	// jailbreak; "" while none was looked for, or when it runs on both.
	QString kindFromJailbreak(const QString &address) const;
	// All that is known of it; with no name when none was found.
	provider::Jailbreak jailbreakAt(const QString &address) const { return jailbreaks_.value(address); }
	QVariantMap transfers() const { return transfers_; }
	// The same news of one send (sendTo's id): its upload, then the install made of it. Told with transfersChanged.
	QVariantMap transferOfTask(const QString &id) const { return ofTasks_.value(id).toMap(); }
	static QString transferKey(const QString &localPath);
	bool downloadActive() const { return downloadActive_; }
	QString downloadName() const { return downloadName_; }
	double downloadProgress() const { return downloadProgress_; }
	bool downloadMoving() const { return downloadMoving_; }
	bool downloadCopying() const { return downloadCopying_; }
	QVariantList downloadFiles() const { return downloadFiles_; }
	int ftpAtOnce() const { return settingsFor(settings_, settings_.consoleAddress).ftpMaxConnections; }
	void setFtpAtOnce(int files);
	static int ftpMostAtOnce() { return FtpClient::kMostAtOnce; }
	QStringList ftpShortcuts() const;
	QString streamAspect() const { return QString::fromStdString(settings_.streamAspect); }
	QString streamLayout() const { return QString::fromStdString(settings_.streamLayout); }
	void setStreamLayout(const QString &layout);
	void setStreamAspect(const QString &aspect);
	// Remote Play's picture as chosen during a session (the stream bar): kept
	// in the settings for the next one. The stream controller asks the
	// console itself (StreamController::changeQuality).
	Q_INVOKABLE void setStreamQuality(int resolution, int fps);
	QVariantMap themeColors() const;
	QVariantList themePresets() const;
	// An empty colour puts the theme's own back.
	Q_INVOKABLE void setThemeColor(const QString &key, const QString &color);
	Q_INVOKABLE void resetThemeColors();
	// Saves the theme and colours in use under `name` (replacing one with
	// the same name); applying one brings both back.
	Q_INVOKABLE void saveThemePreset(const QString &name);
	Q_INVOKABLE void applyThemePreset(const QString &name);
	Q_INVOKABLE void deleteThemePreset(const QString &name);
	bool customLook() const { return !settings_.themeColors.empty(); }
	QString backgroundUrl() const;
	int backgroundBlur() const { return settings_.backgroundBlur; }
	bool backgroundPalette() const { return settings_.backgroundPalette; }
	QVariantMap backgroundTones() const;
	bool backgroundMotion() const { return settings_.backgroundMotion; }
	bool soundLight() const { return settings_.soundLight; }
	QString backgroundAnimation() const { return QString::fromStdString(settings_.backgroundAnimation); }
	QVariantMap scene() const;
	// The picture chosen (a file URL or path) goes behind the glass. False,
	// with a notice, when it cannot be read.
	Q_INVOKABLE bool chooseBackground(const QString &file);
	// Back to the room the app comes with.
	Q_INVOKABLE void clearBackground();
	Q_INVOKABLE void setBackgroundBlur(int strength);
	Q_INVOKABLE void setBackgroundPalette(bool fromPicture);
	Q_INVOKABLE void setBackgroundMotion(bool moving);
	Q_INVOKABLE void setSoundLight(bool follows);
	bool showSiblingTip() const { return settings_.showSiblingTip; }
	Q_INVOKABLE void setShowSiblingTip(bool show);
	bool showTechnicalDetails() const { return settings_.showTechnicalDetails; }
	Q_INVOKABLE void setShowTechnicalDetails(bool show);
	Q_INVOKABLE void setBackgroundAnimation(const QString &mode);
	// One of the scene's values by its name.
	Q_INVOKABLE void setScene(const QString &name, const QVariant &value);
	QString activePreset() const { return QString::fromStdString(settings_.activePreset); }
	// The "custom" button: the chosen saved look, or the colours set aside.
	// False when there is none yet (the Personalisation page should open).
	Q_INVOKABLE bool applyCustomLook();
	QueueModel *queue() { return &queueModel_; }
	QVariantList otherDevices() const { return otherDevices_; }
	bool otherDevicesUnsure() const { return otherDevicesUnsure_; }
	FtpModel *files() { return &ftpModel_; }
	QString version() const;
	// The settings in effect, for whoever needs all of them (the
	// Remote Play controller).
	const Settings &settings() const { return settings_; }
	// The ShadowMountPlus move followed on the console at `address` (empty:
	// none any more), saved at once.
	void setShadowMountMove(const std::string &address, const std::map<std::string, std::string> &move);
	// How to reach the console's FTP right now, for whoever needs a
	// connection of its own (the save vault).
	FtpClient::Config ftpClientConfig() const;
	// The same for any saved console (its address): the one in use as
	// above, another on its own address and its kind's FTP port.
	FtpClient::Config ftpClientConfigFor(const std::string &address) const;
	// What is told and heard of the other devices on the console at that address; null for one not in the list.
	std::shared_ptr<library::ActivityKeeper> activityAt(const std::string &address) const;
	// Why something asked for now is not done: another device is at it. From any thread.
	static QString otherIsAtIt(const library::ActivityJob &whose);
	// Who sends or deletes something on that console now, this app included, in words; "" when nobody does, as far as it is
	// known. `installing`: the title of what the console installs by itself.
	QString atWorkAt(const QString &address, QString *installing) const;
	// The same to copy files out of it: a PS5's as they are on its disk (Config::asStored).
	FtpClient::Config ftpCopyConfigFor(const std::string &address) const;
	// Whether that console's FTP answers: the services say for the one in
	// use, the last probe for the others.
	bool ftpAnswers(const std::string &address) const;
	// The jobs of the console now in use, waiting and past: of that one, whichever is in use when it is called. From any thread.
	std::function<std::vector<QueueTask>()> queueTasks() const;
	QString uploadDirectory() const;
	// Changes settings that need nothing rebuilt (folders remembered by
	// other parts of the app) and saves them.
	void updateSettings(const std::function<void(Settings &)> &change);
	// Stores the PSN Account ID, so it does not have to be typed every time.
	// The account a console accepted (or was given on its card): kept with
	// that console (the one at `address`; the one in use when empty) and as
	// the last used.
	Q_INVOKABLE void rememberAccountId(const QString &address, const QString &accountId);

	// Dropping files: mode 0 = direct install, 1 = FTP upload — into the
	// folder open in the Files tab, which is what the drop zone says.
	Q_INVOKABLE void dropUrls(const QList<QUrl> &urls, int mode);
	// `directory`: where an FTP upload goes (empty: the upload folder).
	Q_INVOKABLE void addPaths(const QStringList &paths, int mode, const QString &directory = QString());
	// Installs a .pkg that is already on the console (a PS5), by its path.
	Q_INVOKABLE void installFromConsole(const QString &remotePath);
	// The answer to uploadConflicts: one {index, action, name} per file that
	// was already on the console; action is "overwrite", "rename" (to name)
	// or "skip". The other files of the drop go as they were.
	Q_INVOKABLE void resolveUploadConflicts(const QVariantList &decisions);
	Q_INVOKABLE void checkServicesNow();
	// The services checked now; `search` also looks for the console at once
	// when it is not where it was saved (a check asked for by hand), else the
	// search keeps its own pace (a queue waiting for the installer asks every
	// few seconds, which must not search the network every few seconds).
	void checkServices(bool search);
	// The Remote Play state comes from chiaki (StreamController), not from
	// the periodic check: this is how it reaches the status bar indicator.
	Q_INVOKABLE void reportRemotePlayState(const QString &state, const QString &detail);
	// The system version discovery reported for a console ("09000000");
	// empty when it did not answer. Only the console in use's counts.
	void reportConsoleFirmware(const QString &address, const QString &systemVersion);
	// The consoles that took a direct Remote Play connection without
	// answering the search, and noting one more.
	QStringList directConsoles() const;
	void rememberDirectConsole(const QString &address);
	// What to know before a package goes to the console in use: an
	// official package, or one that needs a newer firmware than this PS4's
	// (`category` as the package says it: "gd", "gp"…). Empty when there is
	// nothing to say.
	Q_INVOKABLE QString packageWarning(bool official, int requiredFirmware, const QString &category,
		bool ps5Package = false) const;
	// What starts a PS5 fake package on a console of that firmware (0: not known):
	// kstuff up to 11.60, kstuff-ng or the Titan Core payload on 12.00–13.60,
	// a kstuff made for 14.x on 14.00–14.42 (kstuff-ng 1.06 has a file of its
	// own for it, and nexHEN 2.00 has both). To be read again with kstuff-ng 1.07.
	Q_INVOKABLE QString ps5StartHint(uint16_t version) const;
	// What else to say before that console is put in rest mode: on a PS5 known
	// to have firmware 14.00 or newer, what users report. Else empty.
	Q_INVOKABLE QString restModeWarning(const QString &address) const;
	// The last time Titan Core was asked about an install: whether it
	// answered, its version and what it said (for the diagnostics).
	QString titanCoreReport() const { return titanCoreReport_; }
	// A Remote Play session on screen (StreamController says so): work that
	// would load the console's network (an automatic save backup, a console
	// switch) waits for it to end.
	bool streaming() const { return streaming_; }
	void setStreaming(bool on)
	{
		streaming_ = on;
		sendBudget().setPlaying(on);
	}
	// The consoles Remote Play sessions are on (none, one or two): they can
	// be others than the one in use. Their networks are the busy ones.
	QStringList streamingAddresses() const { return streamingAddresses_; }
	void setStreamingAddresses(const QStringList &addresses) { streamingAddresses_ = addresses; }
	// A session streams from this console (not just any).
	bool streamingOn(const QString &address) const
	{
		return streaming_ && !address.isEmpty() && streamingAddresses_.contains(address);
	}
	// A job of the console in use is under way; those that wait, or are paused, stay with their console.
	bool queueBusy() const;
	// Any console of the list still has something to do.
	bool workLeft() const;
	// Work elsewhere (a conversion, a download) whose result is sent to that
	// console once it is made: the console stays in the list until then.
	void setSendsPending(std::function<bool(const std::string &console)> check) { sendsPending_ = std::move(check); }
	// What runs now and stops without this PC, each in a few words: the PC is kept awake for it, and closing asks first.
	QStringList underWay() const;
	// What runs in the other controllers, for underWay().
	void setOtherWork(std::function<QStringList()> check) { otherWork_ = std::move(check); }
	// What to ask before the window closes; "" when nothing stops with it, or nobody is there to answer.
	Q_INVOKABLE QString closingQuestion() const;
	// The app is being ended, and not by its window: by itself (an update), or with the session.
	void endsByItself();
	// A dialog or a menu is open (a tooltip does not count): the app does not
	// change the console in use by itself under a question about it.
	Q_INVOKABLE static bool windowOpen();
	// QML reports here every time a drag enters, leaves or is dropped.
	//
	// Without counters there is no telling Windows not delivering the event
	// (an elevated application, for example) apart from us refusing it. With
	// them, zero drags seen is an answer, not a guess.
	Q_INVOKABLE void noteDrag(const QString &eventName, bool withFiles);
	QString dragSummary() const;
	// Diagnostics need to ask Remote Play how the audio path is doing, but
	// AppController does not know StreamController (there is not always
	// one). It keeps only the question, not who answers it.
	void setAudioProbe(std::function<QString()> probe);
	QString audioProbe() const;
	void setVideoProbe(std::function<QString()> probe);
	QString videoProbe() const;
	Q_INVOKABLE void cancelTask(const QString &id);
	// The other consoles this app is still to send that same package to, by name; and given up on all of them.
	Q_INVOKABLE QStringList alsoGoingTo(const QString &id) const;
	Q_INVOKABLE void cancelEverywhere(const QString &id);
	// One the console refused for a task this app did not start asks first
	// (foreignTaskAsked), and goes on only with `clearForeignTask`.
	Q_INVOKABLE void retryTask(const QString &id, bool clearForeignTask = false);
	Q_INVOKABLE void removeTask(const QString &id);
	QVariantList nexHenQueue() const { return nexHenQueue_; }
	// nexHEN's package server answered at the last check.
	bool nexHenPresent() const;
	// Reads nexHEN's queue again, off the GUI thread.
	Q_INVOKABLE void refreshNexHenQueue();
	// "pause", "resume", "cancel", "retry" or "remove" for its item `id`, or
	// "clear" (its finished items).
	Q_INVOKABLE void nexHenQueueAction(const QString &action, int id);
	// Every finished task (installed, sent, failed, cancelled) off the panel.
	Q_INVOKABLE void clearFinishedTasks();
	// Folders pinned at the top of the Files tab (ftpShortcuts).
	Q_INVOKABLE bool isFtpPinned(const QString &path) const;
	Q_INVOKABLE void pinFtpFolder(const QString &path);
	Q_INVOKABLE void unpinFtpFolder(const QString &path);
	// Drops the finished tasks (sent, installed, failed, cancelled) of one
	// file: a conversion card that goes away takes its queue tasks along.
	void removeFinishedTasksOf(const QString &localPath);
	// The same for one send (sendTo) alone, with the install that came of it.
	void removeFinishedSend(const QString &send);
	// A converted game: over FTP into `directory` and, with `install`,
	// installed once there and the copy on the console deleted after it. To `console` (its identifier), whichever is in
	// use by now; to the one in use when empty. Its task in the queue (transferOfTask); "" when the queue did not take it, with
	// why in the app's language.
	QString sendTo(const QString &pkg, const QString &directory, bool install, const std::string &console = std::string(),
		QString *why = nullptr);
	// What was got ready for `console`, put in its queue to install, whichever is in use by now.
	// False: it is no longer in the list, and it was said.
	bool installOn(const std::string &console, const QStringList &packages);
	// The identifier of the console in use; empty before there is any.
	std::string consoleInUse() const { return consoleAt(settings_.consoleAddress); }
	// The identifier of the console of the list at `address`, and where one of the list is now; empty for none.
	std::string consoleAt(const std::string &address) const;
	std::string addressOf(const std::string &console) const;
	// A job of the queue shown that is of a console other than the one in use.
	bool isOfAnotherConsole(const QString &taskId) const;
	// Files to copy to the console in use that are not in the queue yet: there may be one of that name there.
	QStringList aboutToUpload() const;
	std::string consoleOf(const QString &taskId) const; // its identifier; empty when no queue has the job
	// Whether `what`, stopped half way, may go on: only with its own console in use (or none of its own). Says why not.
	bool mayGoOnHere(const std::string &console, const QString &what);
	// One that waits for another device goes all the same.
	Q_INVOKABLE void goOverOther(const QString &id);
	Q_INVOKABLE void moveTaskUp(const QString &id);
	Q_INVOKABLE void moveTaskDown(const QString &id);
	// Of every console: there is one button for all.
	Q_INVOKABLE void pauseQueue();
	Q_INVOKABLE void resumeQueue();

	Q_INVOKABLE void ftpNavigate(const QString &path);
	Q_INVOKABLE void ftpRefresh();
	Q_INVOKABLE void ftpUp();
	// Files, or folders with everything in them, one after the other:
	// [{ path, isDirectory }]; each row shows it going.
	Q_INVOKABLE void ftpDeleteMany(const QVariantList &items, const QString &console); // the address they were chosen at
	Q_INVOKABLE void ftpMakeDirectory(const QString &name);
	Q_INVOKABLE void ftpRename(const QString &path, const QString &newName);
	// The folders inside `path` on the console, for the folder picker,
	// without touching the file list; the answer comes in ftpFoldersListed.
	Q_INVOKABLE void ftpListFolders(const QString &path);
	// Creates a folder (full path) on the console; the answer comes in
	// ftpFolderCreated.
	Q_INVOKABLE void ftpCreateFolder(const QString &path);
	// Starts dragging a row of the FTP list (localUrl: its copy on the PC,
	// if there is one).
	Q_INVOKABLE void startFtpDrag(const QString &remotePath, const QString &localUrl);
	// Moves a file or folder to another folder of the console.
	Q_INVOKABLE void ftpMove(const QString &path, const QString &destinationDir);
	// Several, as many at the same time as ftpAtOnce says.
	Q_INVOKABLE void ftpMoveMany(const QStringList &paths, const QString &destinationDir);
	// The same, copied: the original stays. Through this PC (the consoles'
	// servers have no copy command); into the same folder it gets a new
	// name ("name copy").
	Q_INVOKABLE void ftpCopyMany(const QStringList &paths, const QString &destinationDir);
	// SITE CHMOD on each of [{ path, isDirectory }] — `mode` octal ("755",
	// "777") — and, when asked, on everything inside the folders.
	Q_INVOKABLE void ftpChmod(const QVariantList &items, const QString &mode, bool everythingInside);
	// A small text file of the console (up to 1 MB) to read and change:
	// ftpTextLoaded brings it, ftpTextSaved says it went back.
	Q_INVOKABLE void ftpLoadText(const QString &path);
	Q_INVOKABLE void ftpSaveText(const QString &path, const QString &text);
	// A command of the console's FTP server itself (Advanced mode only):
	// "MTRW" (ftpsrv: /system writable) or "KILL" (ftpsrv: stops itself).
	Q_INVOKABLE void ftpServerCommand(const QString &command);
	bool ftpAdvancedMode() const { return settings_.ftpAdvancedMode; }
	// A file of the console, to the local cache that feeds dragging out.
	Q_INVOKABLE void ftpPrepareForDrag(const QString &remotePath, const QString &name, qint64 size);
	// Local URL of the file if it is already cached with the right size, otherwise empty.
	Q_INVOKABLE QString cachedFileUrl(const QString &remotePath, qint64 size) const;
	Q_INVOKABLE void cancelDownload();
	Q_INVOKABLE QString defaultDownloadDirectory() const;
	Q_INVOKABLE void openLocalFolder(const QString &path) const;
	Q_INVOKABLE void copyToClipboard(const QString &text) const;
	Q_INVOKABLE void setFtpUploadDirectory(const QString &path);

	// One-off check of an address not saved yet: the settings dialog calls
	// this while the IP is typed, without touching the settings in effect.
	// FTP is looked for on the other usual ports too (2120 only with `ps5`).
	Q_INVOKABLE void probeConsole(const QString &address, int ftpPort, int installerPort, bool ps5 = false);

	// Diagnostics: the live log in the window, and the report in a file
	// that can be attached to a message.
	Q_INVOKABLE QStringList recentLog(int lines = 300) const;
	Q_INVOKABLE QString diagnosticsReport() const;
	// The console in use as this app last found it, read-only and only from
	// what it already talks to (see ConsoleStatus.qml): { ftpPort,
	// ftpGreeting, ftpServer, ftpServerVersion, installerPort, freeSpace:
	// [{ disk, bytes }], freeSpaceRefused, titanCore, providers: [{ id, name,
	// present, version, detectedBy, capabilitiesUnknown, capabilities: [{ id,
	// support, reach, port, note }] }], novaPort, novaRelease, novaReplaceable and novaVersion
	// (what NOVA says it is), installVia: { id, name, port, why } }. Nothing is asked of the console for it.
	Q_INVOKABLE QVariantMap consoleStatusDetails() const;
	Q_INVOKABLE QString exportDiagnostics(const QString &directory = QString());
	// The same with addresses, MAC addresses, ids and names taken out, for
	// sharing; only when the user asks for it.
	Q_INVOKABLE QString exportSharedReport(const QString &directory = QString());
	QVariantMap consoleSafety() const { return consoleSafety_; }
	// Reads the activator's settings file over FTP (nexHEN's config.ini;
	// with the console environment also etaHEN's and ShadowMountPlus's, and
	// asks ShadowMountPlus's API its version), read only, off the GUI thread.
	// What a look for ShadowMountPlus found, in a sentence (the console
	// status and its own page say the same).
	static QString shadowMountText(const smp::Probe &found);
	Q_INVOKABLE void checkConsoleSafety();
	static bool consoleEnvBuilt();
	// What this app's firmware table says about the console in use, with no
	// network: { built, known, firmware, covered, names, warn, namesLatest,
	// latest, tableDate, stale, error }.
	Q_INVOKABLE QVariantMap firmwareAdvice() const;
	bool shadowMountSilent() const { return !shadowMountSilentAt_.isEmpty()
		&& shadowMountSilentAt_ == QString::fromStdString(settings_.consoleAddress); }
	bool shadowMountStarting() const { return shadowMountStarting_; }
	QString shadowMountDownloadFrom() const { return shadowMountSilent() ? shadowMountDownloadFrom_ : QString(); }
	// Sends ShadowMountPlus's file on the console to its ELF loader. With
	// `download` (a second click, once shadowMountDownloadFrom said from
	// where), the payload library's pinned copy when the console has none.
	Q_INVOKABLE void startShadowMount(bool download = false);
	// Whether ShadowMountPlus's API answered a scan this app asked of
	// `address`; safe from any thread.
	void noteShadowMountAnswer(const std::string &address, bool answered);
	Q_INVOKABLE void copyDiagnosticsToClipboard();
	Q_INVOKABLE QString logFilePath() const;
	Q_INVOKABLE void setStreamVerbose(bool verbose);
	Q_INVOKABLE bool streamVerbose() const { return streamVerbose_; }

	// Updates. Checking and downloading happen off the interface thread;
	// the state arrives through updateChanged().
	Q_INVOKABLE void checkForUpdatesNow(bool silentWhenUpToDate = false);
	// Downloads the installer, confirms the SHA-256 when one is published,
	// and runs it. On systems without a published installer, opens the page.
	Q_INVOKABLE void installUpdate();
	Q_INVOKABLE void openUpdatePage() const;
	Q_INVOKABLE void dismissUpdate();
	// Leaves the test builds for the stable channel (saved) and offers the
	// newer stable version found by the last check, as any update is.
	Q_INVOKABLE void switchToStableUpdate();
	QString stableUpdateVersion() const { return stableUpdateVersion_; }
	// Only for screenshots (--demo-update): fills in the fields from a
	// sample reply, through the same code path the real reply
	// follows.
	// `state`: "available", "downloading", "error", or "stable" (a stable version newer than this test build).
	Q_INVOKABLE void loadDemoUpdate(const QString &state = QStringLiteral("available"));
	QString updateState() const { return updateState_; }
	QString updateMessage() const { return updateMessage_; }
	QString updateVersion() const { return updateVersion_; }
	QString updateNotes() const { return updateNotes_; }
	QString updatePageUrl() const { return updatePageUrl_; }
	bool updateCanInstall() const { return !updateAssetUrl_.isEmpty(); }
	double updateProgress() const { return updateProgress_; }

	Q_INVOKABLE QVariantMap settingsMap() const;
	Q_INVOKABLE void applySettings(const QVariantMap &values);
	// Switches to the console with this address (it must be in the list), at any time: what is under way goes on, each
	// job on its own console, and so does a Remote Play session.
	Q_INVOKABLE void selectConsole(const QString &address);
	// A network error as it came, in plain words (translate_message.h).
	Q_INVOKABLE QString plainNetworkError(const QString &raw) const;
	// Adds a console to the list and, with `select`, switches to it. If the
	// address is already there, it is just selected.
	// `type` is "ps4", "ps5" or empty (unknown).
	// `startMode` is "remoteplay" or "ftp" (see ConsoleEntry::startMode).
	Q_INVOKABLE void addConsole(const QString &name, const QString &address,
		const QString &type = QString(), bool select = true,
		const QString &startMode = QString());
	// Chooses what a click on the console's card starts: "remoteplay" or "ftp".
	Q_INVOKABLE void setConsoleStartMode(const QString &address, const QString &startMode);
	// The console provider the console's installs go through: "auto" or a
	// provider's id. For the console in use it applies at once, without a
	// restart (an install under way keeps its provider).
	Q_INVOKABLE void setConsoleProvider(const QString &address, const QString &providerId);
	// What the person says it is, and a look at it at once. Not against what the console says itself.
	Q_INVOKABLE void setConsoleKind(const QString &address, bool ps5);
	// The installer's port of the console in use, and a look at it at once. 9090 only on a PS5.
	Q_INVOKABLE void useInstallerPort(int port);
	// "Prepare the console" is open: with the console gone quiet, NOVA is asked again at the next check.
	Q_INVOKABLE void lookAgain();
	// Which NOVA runs is asked at the next check, without waiting for its minute: one was just sent.
	void askNovaAgain();
	// Every console provider, in the order Automatic tries them: id, name
	// and the versions checked. Asks the console nothing.
	Q_INVOKABLE QVariantList consoleProviders() const;
	// The console's own Remote Play PIN: 8 digits (the pairing PIN it shows,
	// filled in when registering), 4 (the passcode it asks for when
	// connecting), or empty for none (then the account's is used). Returns
	// false, with the reason in the status bar, when it is neither.
	Q_INVOKABLE bool setConsolePin(const QString &address, const QString &pin);
	// Opens the file browser on the console in use: the panel shows the
	// files, in the upload folder, freshly listed.
	Q_INVOKABLE void openFiles();
	// Tries the FTP port of these consoles (each on its own port: PS4 or
	// PS5), in the background; the answers land in ftpReachable.
	Q_INVOKABLE void probeFtp(const QStringList &addresses);
	// The dialog with how to turn an installer on (serviceHelp).
	Q_INVOKABLE void showInstallerHelp();
	// The same with nothing offered. `silentLoader`: a console whose ELF loader did not answer either, which it then says.
	void sayInstallerHelp(const std::string &silentLoader = std::string());
	// Installs on that PS5 go through nexHEN as far as this PC knows, and nothing says that it runs, or another.
	bool goesByNexHen(const std::string &address) const;
	// The installer that console's installs wait for has not answered yet.
	bool installerSilent(const std::string &address) const;
	void loaderAnswers(const std::string &address);
	// nexHenIsOff came to nothing, and that console was not the one in use: said once it is.
	void helpNotSaid(const std::string &address);
	// Remembers the type of a console that answered, to show it even when
	// it is off. Only saves if it changed.
	Q_INVOKABLE void rememberConsoleType(const QString &address, bool ps5,
		const QString &hostId = QString());
	// A saved console that stopped answering at its address may only have
	// been given another one by the router. It is looked for on the network
	// by who it is (net/console_locator.h); found elsewhere, its address is
	// changed and a notice says so. `urgent` skips the wait between searches;
	// `done` gets each address asked about and where that console is now
	// (empty: not found anywhere else).
	using LocateDone = std::function<void(const QString &oldAddress, const QString &newAddress)>;
	void findMovedConsoles(const QStringList &addresses, bool urgent, LocateDone done = {});
	// Remote Play's search of the network (when Remote Play is built in): the
	// consoles that answered it, with their host-ids.
	void setNetworkSearch(std::function<std::vector<Sighting>()> search) { networkSearch_ = std::move(search); }
	// The host-id of the console that answers at an address (when Remote Play is built in). Set before the first AppController,
	// whose queues start with it: they change nothing on a console that is not theirs.
	static inline WhoAnswers::Ask askWho;
	// WhoAnswers::mayChange of the console saved at `address` now, to be asked later and from any thread: for work that goes
	// neither over the queue nor by FTP.
	std::function<bool(std::string *why)> mayChangeAt(const std::string &address) const;
	// The same for what was got ready for a console of the list, which may have left it meanwhile.
	std::function<bool(std::string *why)> mayInstallOn(const std::string &console) const;
	// No looking around the network while a session streams.
	void setStreamBusy(bool busy) { streamBusy_ = busy; }
	// The line in the status bar.
	void setStatusMessage(const QString &message);
	// Changes the name and IP of a saved console (the one in use or any
	// other). Returns false, with the reason in the status bar, when the
	// new IP is empty or already belongs to another console.
	Q_INVOKABLE bool updateConsole(const QString &oldAddress, const QString &name,
		const QString &address);
	// Saves an Account ID (base64) under a name, with its own Remote Play PIN
	// (digits, or empty for none). With `oldAccountId` it edits that entry,
	// and the consoles using it follow. Returns false, with the reason in
	// the status bar, when the ID is empty or already saved, or the PIN is
	// not 4 or 8 digits.
	Q_INVOKABLE bool saveAccount(const QString &oldAccountId, const QString &label,
		const QString &accountId, const QString &remotePlayPin = QString());
	// Removes a saved Account ID; the consoles using it are left without one.
	Q_INVOKABLE void removeAccount(const QString &accountId);
	// Chooses which saved Account ID a console registers with ("" for none).
	Q_INVOKABLE void setConsoleAccount(const QString &address, const QString &accountId);
	// Removes a console from the list. If it is the one in use, the next
	// one takes its place; the last console cannot be removed.
	// Its jobs end with it: a screen asks staysInList first.
	Q_INVOKABLE void removeConsole(const QString &address);
	// Why a console cannot leave the list now, or nothing: it is in use, and what is on its way to it would go to the next one.
	Q_INVOKABLE QString staysInList(const QString &address) const;
	// Saves only the theme. applySettings rebuilds all the services (queue,
	// HTTP server, console manager) — changing theme in the middle of an
	// install would stop the transfer.
	Q_INVOKABLE void setTheme(const QString &theme);
	// Saves only what the update check needs, for the same reason:
	// pressing "Check now" must not touch anything else.
	// Saves the keyboard-as-controller keys (action → key), without
	// rebuilding the services.
	void saveKeyBindings(const std::map<std::string, int> &bindings);
	void savePadBindings(const std::map<std::string, std::string> &bindings);
	// Named layouts of the controller's buttons (and, if asked, the
	// keyboard's keys). Each returns false when the name is empty or taken,
	// or the profile is not there. See settings_store.h.
	QVariantList controllerProfiles() const;
	QString controllerProfile() const { return QString::fromStdString(settings_.activeControllerProfile); }
	Q_INVOKABLE bool createControllerProfile(const QString &name, bool withKeyboard);
	Q_INVOKABLE bool renameControllerProfile(const QString &from, const QString &to);
	Q_INVOKABLE bool deleteControllerProfile(const QString &name);
	Q_INVOKABLE bool useControllerProfile(const QString &name);
	Q_INVOKABLE void restoreControllerDefaults();
	Q_INVOKABLE void saveUpdateSettings(bool checkForUpdates, const QString &repository,
		const QString &channel);

signals:
	void ftpShortcutsChanged();
	void streamAspectChanged();
	void streamLayoutChanged();
	void themeColorsChanged();
	void themePresetsChanged();
	void controllerProfilesChanged();
	void backgroundChanged();
	void settingsChanged();
	void showSiblingTipChanged();
	void showTechnicalDetailsChanged();
	// A new log line, already masked. The diagnostics window connects to
	// this to show what happens in real time.
	void logLine(const QString &level, const QString &text);
	void statusChanged();
	void nexHenQueueChanged();
	void consoleSafetyChanged();
	void shadowMountChanged();
	void consoleFirmwareChanged();
	void queueStateChanged();
	void otherDevicesChanged();
	void statusMessageChanged();
	void ftpPathChanged();
	void ftpFoldersListed(const QString &path, const QStringList &folders, const QString &error);
	void ftpTextLoaded(const QString &path, const QString &text, const QString &error);
	void ftpTextSaved(const QString &path, const QString &error);
	void ftpFolderCreated(const QString &path, const QString &error);
	void ftpBusyChanged();
	void ftpListErrorChanged();
	void ftpDeletingChanged();
	void ftpSpaceChanged();
	void ftpUploadsChanged();
	void ftpReachableChanged();
	void transfersChanged();
	// Some of the files dropped for FTP already exist in the upload folder:
	// [{index, name, localSize, remoteSize, suggestion}]. The window asks
	// what to do and answers with resolveUploadConflicts. `otherConsole` is the name of the one they go to, when it is not
	// the one in use.
	void uploadConflicts(const QVariantList &conflicts, const QString &otherConsole);
	// Files were queued: the panel shows where they can be followed —
	// "queue" for installs, "files" for FTP uploads.
	void showPanel(const QString &which);
	void notify(const QString &title, const QString &message, bool error);
	// A long job came to its end (an install or upload, a conversion, a copy
	// to this PC, a store install, a download): with the window in the
	// background, a system notification says so.
	void jobFinished(const QString &title, const QString &message, bool error);
	// An install, or the last of the transfers under way, that this app made
	// with that console ended well (NovaController's notices).
	void consoleJobEnded(const QString &address, bool install);
	// A feature needs the installer ("installer" on a PS5, "rpi" on a PS4)
	// or FTP ("ftp") and it is not running: what to do, for a window to show.
	void serviceHelp(const QString &kind, const QString &title, const QString &text);
	// An install on that console needs its installer, and nexHEN, which is that, does not run.
	void nexHenIsOff(const QString &address);
	// Disc images, or folders that may hold some, dropped to install: the
	// window looks for PS1/PS2 discs in them (games.findDiscs) and asks.
	// `nothingElse`: no package came with them.
	void discsDropped(const QStringList &paths, bool nothingElse);
	// Trying the job again would remove a task of the console that this app
	// did not start: for a window to ask (see retryTask).
	void foreignTaskAsked(const QString &id, const QString &title);
	// `ftpPort` is where FTP answered (0 when it did not): another port
	// than the one asked for when FTP turned up there.
	void consoleProbed(const QString &address, bool ftpOk, bool installerOk,
		const QString &detail, int ftpPort);
	void downloadChanged();
	// Emitted when a file is ready in the local cache: FtpBrowser can then
	// drag it out of the window.
	void dragFileReady(const QString &remotePath, const QString &localUrl);
	void updateChanged();
	// Emitted when there is a new version and the check was not silent:
	// the window opens the dialog from here.
	void updateAvailable(const QString &version);

private:
	void rebuildBackends();
	// Makes (once) the blurred version of the chosen picture for the blur
	// in use, and forgets the others.
	void prepareBackdrop();
	QString backdropPath_;
	// Says why a click did nothing, instead of swallowing it silently.
	// Returns false when the operation cannot go ahead.
	bool ftpReady(const QString &operation);
	void resumeWhenInstallerIsBack();
	void sayWaitingHelp(const std::string &console, const InstallQueue &queue);
	void refreshQueueModel();
	// Whether one of `jobs` follows that item of the PS5 in use, or ended as it did.
	bool toldByItsCard(const provider::NexHenItem &item, const std::vector<QueueTask> &jobs);
	void setFtpBusy(bool busy);
	static QStringList collectPkgFiles(const QStringList &paths);
	// .iso, .bin, .img or .cue: a disc image the PS1/PS2 converter may take.
	static bool isDiscImageName(const QString &fileName);
	// Reads each queued package's icon, and what to know about it (its
	// firmware, an official package), on a worker thread.
	void readPackageFacts(const QStringList &paths, const QStringList &taskIds);
	// Folders dropped to go over FTP: every file in them, with their tree,
	// under `baseDir` (the folder open in the file list, or the upload folder).
	void enqueueFolderUploads(const QStringList &folders, const QString &baseDir);
	// `console` is the one it was asked for: by the time an answer comes from
	// it, another may be in use.
	void enqueueFiles(const std::string &console, const QStringList &files, TransferMode mode,
		const std::vector<std::string> &remoteNames = {}, const QString &directory = QString(),
		const std::set<std::string> &replaced = {});
	// Lists the folder the files go to and, for those already there, asks first.
	void checkUploadConflicts(const QStringList &files, const QString &directory);
	struct UploadQuestion
	{
		QStringList files;
		std::string console;
		QString directory;
		std::map<std::string, int64_t> there = {}; // the names in that folder when it was listed, and their sizes
		int64_t listedAt = 0; // in Unix seconds
	};
	void askAboutNames(const UploadQuestion &question, bool next); // next: it had waited for the one before
	void askNextQuestion();
	// The folder an upload goes to and its name there.
	std::pair<QString, QString> uploadLandsAt(const QueueTask &task) const;
	// What the pages show for that console's jailbreak; nullptr: nothing.
	void setJailbreak(const QString &address, const provider::Jailbreak *jailbreak);
	void refreshFtpListing(bool announce);

	Settings settings_;
	SettingsStore store_;
	ConsoleStatus status_;

	// All that works for one console: its checks, its installer, its FTP and
	// its queue. A job is in the queue of its console from the start, and goes
	// to no other, whatever the screen shows.
	struct ConsolePost
	{
		uint64_t number = 0; // never used again: late news of one that is over finds nobody
		ConsoleEntry entry; // as it was when this was made
		bool gone = false;  // no longer in the list: only what is over is here
		std::shared_ptr<ConsoleManager> console;
		std::shared_ptr<provider::ProviderRouter> installer;
		std::shared_ptr<FtpClient> ftp;
		std::shared_ptr<library::ActivityKeeper> activity; // what this app says there of its queue, and what the other devices say
		std::shared_ptr<library::ActivityKeeper::Besides> besides; // what the Store or the Library does there, also once that one ended
		std::shared_ptr<InstallQueue> queue; // last: it uses the others
		uint16_t installerPort = 0; // what the installer was made with
		bool ps5 = false;
	};
	std::map<std::string, ConsolePost> posts_; // by the console's identifier
	// Each post as the settings have it now, and stopped once a console not in use has nothing left to do. No install is
	// stopped for it: true when one is waited for, and this is called again by itself.
	bool settle();
	QTimer settleAgain_;
	// Its work is still at another address than the one typed for it: when it says itself that it has the new one, and no
	// longer the old, what it was at waits for nothing there.
	void goWhereTyped(const std::string &console);
	// Its work is at an address that the console left: a question to the silent address may take 10 s to end, and the
	// window does not wait for it.
	void moveOnceStopped(const std::string &console);
	std::set<std::string> moving_;
	bool asSettings(const ConsolePost &post, const ConsoleEntry &console) const;
	std::string served_; // the settings the file server was started with
	// A check under way ends once the console answers, or is given up on some seconds later: the window waits for neither.
	void endChecks(const std::shared_ptr<ConsoleManager> &console);
	std::vector<std::future<void>> ending_;
	void endActivity(const std::shared_ptr<library::ActivityKeeper> &activity);
	void readOthers();
	QString shownName(const ConsolePost &post) const; // with its address, when another has the same
	QVariantList otherDevices_;
	bool otherDevicesUnsure_ = false;
	const std::shared_ptr<WhoAnswers> who_ = std::make_shared<WhoAnswers>(askWho);
	void knowConsoles(); // who_, as the settings have them now
	uint64_t lastPost_ = 0;
	// A third console at once makes each one later and none sooner where the network is the limit.
	const std::shared_ptr<SendTurns> sendTurns_ = std::make_shared<SendTurns>(2);
	ConsolePost *postNumber(uint64_t number);
	bool pausedByPerson_ = false;
	void pauseByPerson(InstallQueue &queue);
	void installerIsBack(InstallQueue &queue); // what waited for it goes on
	std::vector<SavedQueue> stopPosts(); // what each still had, as it was before
	std::vector<SavedQueue> queuesNow() const;
	std::vector<SavedQueue> keepQueues(); // writes them all, and waits for the disk; what was written
	QTimer keepSoon_;
	std::future<void> keeping_; // the write that keepSoon_ began
	bool oldQueueLeft_ = false; // what the version before left is loaded, and its file does not say so yet
	void makePost(const SavedQueue &saved);
	void movePost(const ConsoleEntry &console);
	void useConsole();
	void serveFiles();
	// Whether this PC's address changed under the file server.
	ServeMove fileServerMove() const;
	void takeStatus(uint64_t number, const ConsoleStatus &status);
	// Its FTP answered on another port than the one saved: that one is kept
	// in the settings and used from now on.
	void adoptFtpPort(ConsolePost &post, uint16_t port);
	// nexHEN's on a PS5: its package server was found there, with nothing on the set port.
	void adoptInstallerPort(uint64_t post, uint16_t port);
	// Saved as the other kind than what the console says it is.
	void correctConsoleType(uint64_t post);
	// The ports found by this post are still its console's to keep.
	bool answersForItsConsole(const ConsolePost &post) const;
	static bool unfinished(const InstallQueue &queue);
	static bool takingOff(const InstallQueue &queue);
	InstallQueue *queueWith(const QString &taskId) const;
	// Each unfinished job with the package of that one, that one too.
	std::vector<std::pair<const ConsolePost *, std::string>> jobsOfItsPackage(const QString &id) const;
	// That console's queue, to put a job in; nullptr, and a notice, when it
	// is no longer in the list. workIfAny() after, for the job to go.
	std::shared_ptr<InstallQueue> queueFor(const std::string &console);
	void workIfAny(const std::string &console);
	void removeFinished(const std::function<bool(const QueueTask &)> &which);
	bool consoleIsPs5(const std::string &address) const;
	provider::ProviderFacts providerFacts(const ConsoleStatus &status) const;
	std::shared_ptr<provider::ProviderRouter> routerFor(const Settings &its) const;

	// The post of the console in use. Shared with the threads that use them:
	// a thread still talking to the console keeps its client alive when the
	// services are rebuilt.
	std::shared_ptr<ConsoleManager> console_;
	std::unique_ptr<LocalHttpServer> httpServer_;
	// Installs go through the console providers (Automatic: the best one for each action).
	std::shared_ptr<provider::ProviderRouter> installer_;
	std::shared_ptr<FtpClient> ftp_;
	std::shared_ptr<InstallQueue> queue_;

	QueueModel queueModel_;
	FtpModel ftpModel_;
	QString statusMessage_;
	QString queuedMessage_; // said of files put in the queue: no longer true once nothing is on its way
	QString ftpPath_ = QStringLiteral("/data/pkg/");
	bool ftpBusy_ = false;
	QString ftpListError_;
	void setFtpListError(const QString &error)
	{
		if(ftpListError_ == error)
			return;
		ftpListError_ = error;
		emit ftpListErrorChanged();
	}
	QStringList ftpDeleting_;
	// Asked to list while a listing was under way.
	bool ftpRelist_ = false;
	QVariantMap ftpSpace_;
	// The room left on each disk of the console (its first folders, "/data",
	// "/mnt/usb0"), and when it was asked: not asked at every listing.
	QHash<QString, QPair<qint64, qint64>> ftpFree_;
	void updateFtpSpace(const std::vector<FtpEntry> &entries);
	bool installerRecheckPending_ = false;
	QVariantList ftpUploads_;
	// The uploads whose start the file list was read again for.
	QSet<QString> uploadsListed_;
	QVariantMap ftpReachable_;
	QHash<QString, provider::Jailbreak> jailbreaks_;
	// Until when each other console's is kept without asking again (epoch, ms).
	QHash<QString, qint64> jailbreakKeptUntil_;
	QVariantList nexHenQueue_;
	std::set<std::string> nexHenTold_; // the ended items a card told, which may be cleared or tried again since
	QVariantMap consoleSafety_;
	QString shadowMountSilentAt_;
	bool shadowMountStarting_ = false;
	QString shadowMountDownloadFrom_;
	std::atomic<bool> nexHenAsking_ { false };
	QVariantMap transfers_, ofTasks_;
	// The console whose files the list shows: when the console in use
	// changes, the previous one's listing must not stay on screen.
	std::string listedConsole_;
	bool probingFtp_ = false;
	// Following consoles that change address (findMovedConsoles).
	void checkConsoleAddresses(const QStringList &only, bool urgent, LocateDone done);
	void relocateConsoles(std::map<std::string, std::string> moved);
	void learnConsoleMac(const std::string &address, const std::string &mac);
	struct LocateWait
	{
		int64_t nextMs = 0;
		int64_t delayMs = 0;
	};
	// Per saved address: when a console that does not answer is looked for
	// again. The wait grows (2, 5, 12 … up to 30 minutes), so a console that
	// is simply off does not have the network searched every minute.
	std::map<std::string, LocateWait> locateWaits_;
	bool locating_ = false;
	bool streamBusy_ = false;
	QStringList streamingAddresses_;
	std::vector<std::pair<QStringList, LocateDone>> locateWaiters_;
	std::function<std::vector<Sighting>()> networkSearch_;
	// The FTP drops waiting for an answer about the names already taken: the first is asked now, and the others are
	// looked at again when their turn comes, since what goes before them takes names too.
	std::deque<UploadQuestion> uploadQuestions_;
	std::list<UploadQuestion> uploadChecks_; // the console is being looked at for their names

	// What to do about the wait for the installer was said: once per wait.
	std::map<std::string, bool> waitingHelpSaid_; // by the id of each console whose queue waits; false: nothing was said after all
	std::string silentLoader_; // sayInstallerHelp
	// Only the most recent check matters: earlier ones are discarded when
	// they arrive, so the result never contradicts what is on screen.
	std::atomic<uint64_t> probeGeneration_ { 0 };
	bool streamVerbose_ = false;
	int dragsSeen_ = 0;
	int dragsDropped_ = 0;
	int dragsRefused_ = 0;
	std::function<QString()> audioProbe_;
	std::function<QString()> videoProbe_;
	// The last Remote Play state StreamController reported, to restore it
	// after the services are rebuilt.
	QString lastRemotePlayState_;
	uint16_t consoleFirmware_ = 0;
	// What each queued package said about itself, to say again what to know
	// about it once the console's firmware is known (or another console).
	struct PackageFacts
	{
		bool official = false;
		int requiredFirmware = 0;
		QString category;
		QString title;
		QString warning; // the last one said
		bool ps5 = false; // a PS5 package
	};
	// A PS5 package installed on the console in use: Titan Core, when it
	// runs there (port 8097), is asked to look for it and its progress
	// preparing it to start is shown on the job's card; without it, what
	// starts it on this firmware.
	void followPs5Install(const QString &taskId, const QString &titleId, const std::string &address);
	// A PS5 game image copied where ShadowMountPlus looks: it is asked to
	// look now (its API, else started again); its card says what happened.
	void handImageToShadowMount(const QString &taskId, const QString &remotePath, const std::string &address);
	// A line under a job's card (and its conversion card's), on the UI thread.
	void setTaskNote(const QString &taskId, const QString &text);
	QSet<QString> ps5Followed_;
	QString titanCoreReport_;
	bool streaming_ = false;
	std::function<bool(const std::string &console)> sendsPending_;
	std::function<QStringList()> otherWork_;
	bool sessionEnds_ = false;
	QHash<QString, PackageFacts> packageFacts_;
	void refreshPackageWarnings();
	QString lastRemotePlayDetail_;

	void startDownload(const QString &remotePath, const QString &name, const QString &localPath,
		bool forDrag, qint64 listedSize);
	static QString dragCacheDirectory();
	QString cachePathFor(const QString &remotePath) const;
	QHash<QString, qint64> dragListedSize_; // of a PS5: the size listed as each came whole
	static QString uniqueLocalPath(const QString &wanted);

	bool downloadActive_ = false;
	QString downloadName_;
	double downloadProgress_ = 0.0;
	bool downloadMoving_ = false;
	bool downloadCopying_ = false;
	QVariantList downloadFiles_;
	// How many files at the same time each console is copied, by its identifier: shared with its FTP clients, which look
	// at it before each file.
	mutable std::map<std::string, std::shared_ptr<std::atomic<int>>> atOnce_;
	void askAtOnce(FtpClient::Config *config, const std::string &address) const; // gives it to `config`
	void tellAtOnce(); // as the settings have them now
	// Its server took no more than `most`: said once for each number asked for, when it is the last word.
	void tookFewer(const std::string &console);
	std::set<std::string> tookTold_;
	// Move or copy on the console (ftpMoveMany / ftpCopyMany).
	void transferOnConsole(const QStringList &paths, const QString &destinationDir, bool copy);
	// Each download's own flag, shared with its thread.
	std::shared_ptr<std::atomic<bool>> downloadCancel_ = std::make_shared<std::atomic<bool>>(false);

	void setUpdateState(const QString &state, const QString &message);
	bool updateWaitsForWork();
	QString updateState_ = QStringLiteral("idle");
	QString updateMessage_;
	QString updateVersion_;
	QString updateNotes_;
	QString updatePageUrl_;
	QString updateAssetUrl_;
	QString updateAssetName_;
	QString updateAssetSha256_;
	QString updateAssetSha256Url_;
	int64_t updateAssetSize_ = 0;
	double updateProgress_ = 0.0;
	std::atomic<bool> updateBusy_ { false };
	QString stableUpdateVersion_;
	ReleaseInfo stableRelease_;
	// For the threads of its own that answer after it may be gone.
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
};

} // namespace orbislink
