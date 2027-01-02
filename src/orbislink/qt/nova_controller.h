// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/net/http_client.h"
#include "orbislink/nova/nova_credentials.h"
#include "orbislink/providers/nova_rules.h"
#include "orbislink/qt/lifeline.h"
#include "orbislink/settings/settings_store.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

class QTimer;

namespace orbislink {

class NovaLink;
enum class NovaNotice;
struct NovaReleaseDeps;
struct NovaSetupDeps;
struct NovaSetupResult;
struct NovaSetupTarget;

// Pairing this PC with a console's NOVA Bridge and reading what it grants
// (docs/NOVA_INTEGRATION.md). The pairing is kept in nova-devices.json, next
// to the Remote Play registrations; the secret never reaches QML or the log.
// A console is its Remote Play host-id (the console list's `hostId`), or its
// address while that is not known; the address kept is updated on login.
// In a build without NOVA (ORBISLINK_WITH_NOVA off) `built` is false and every
// call only says so.
class NovaController : public QObject
{
	Q_OBJECT
	Q_PROPERTY(bool built READ built CONSTANT)
	// Where the NOVA it sends comes from, and its licence; empty in a build without NOVA.
	Q_PROPERTY(QString origin READ origin CONSTANT)
	Q_PROPERTY(QString licence READ licence CONSTANT)
	Q_PROPERTY(bool busy READ busy NOTIFY changed)
	// Connect NOVA runs and has not touched the console yet: cancelSetup() stops it.
	Q_PROPERTY(bool cancellable READ cancellable NOTIFY changed)
	// The NOVA Runtime printed a code and waits for it.
	Q_PROPERTY(bool waitingForCode READ waitingForCode NOTIFY changed)
	Q_PROPERTY(QString message READ message NOTIFY changed)
	Q_PROPERTY(bool messageIsError READ messageIsError NOTIFY changed)
	// The addresses of the paired consoles; pairedWith() tells one console.
	Q_PROPERTY(QStringList pairedConsoles READ pairedConsoles NOTIFY changed)
	// The last login's manifest, for `sessionAddress` ("" before one worked).
	Q_PROPERTY(QString sessionAddress READ sessionAddress NOTIFY changed)
	Q_PROPERTY(QString bridgeVersion READ bridgeVersion NOTIFY changed)
	Q_PROPERTY(QStringList grantedScopes READ grantedScopes NOTIFY changed)
	// {id, supported, available, granted, usable, permission, limitations}
	Q_PROPERTY(QVariantList capabilities READ capabilities NOTIFY changed)
	// The NOVA provider's ten after that login ({"status": "supported", …}:
	// PROVIDER.md §6.2); empty before one worked.
	Q_PROPERTY(QVariantMap providerSupport READ providerSupport NOTIFY changed)
	// What that login says of free space (storage.space) and of on-screen
	// notices (console.notify): "missing" (this NOVA has no such function),
	// "off" (turned off on the console), "refused" (this PC's pairing lacks the
	// permission), "unavailable" (not now), "ready", or "" before a login.
	// `…Note` says it in words, "" when ready.
	Q_PROPERTY(QString spaceState READ spaceState NOTIFY changed)
	Q_PROPERTY(QString spaceNote READ spaceNote NOTIFY changed)
	Q_PROPERTY(QString noticeState READ noticeState NOTIFY changed)
	Q_PROPERTY(QString noticeNote READ noticeNote NOTIFY changed)
	// The same of registering this PC for Remote Play with no PIN typed (remoteplay.register).
	Q_PROPERTY(QString registerState READ registerState NOTIFY changed)
	// And of turning the console off or restarting it, of its own queue of installs, and of which enablers run.
	Q_PROPERTY(QString powerState READ powerState NOTIFY changed)
	Q_PROPERTY(QString installsState READ installsState NOTIFY changed)
	Q_PROPERTY(QString enablersState READ enablersState NOTIFY changed)
	Q_PROPERTY(QString sensorsState READ sensorsState NOTIFY changed)
	// While watchDisks() reads them: {disk, state: "space", "absent" or
	// "failed", free, total} each, no number older than 15 s; empty before the
	// first reading ended. It has a signal of its own, sent only when something
	// in it changed: a reading touches nothing else on the screen.
	Q_PROPERTY(QVariantList disks READ disks NOTIFY disksChanged)
	// Read with them, and no older either: the console's own sensors by the protocol's names, "cpu.temperature" and
	// "soc.temperature", in degrees Celsius; only those with a reading.
	Q_PROPERTY(QVariantMap sensors READ sensors NOTIFY sensorsChanged)
	// How the test notice went.
	Q_PROPERTY(bool sendingNotice READ sendingNotice NOTIFY changed)
	Q_PROPERTY(QString noticeMessage READ noticeMessage NOTIFY changed)
	Q_PROPERTY(bool noticeMessageIsError READ noticeMessageIsError NOTIFY changed)
	// The last lines of NOVA's own log, oldest first, once readLog() asked:
	// {time, level, source, message}. `logNote` says why there are none.
	Q_PROPERTY(QVariantList log READ log NOTIFY logChanged)
	Q_PROPERTY(QString logNote READ logNote NOTIFY logChanged)

public:
	// What it needs of the app (AppController), on the GUI thread.
	struct Host
	{
		std::function<const Settings &()> settings;
		std::function<void(const std::function<void(Settings &)> &)> updateSettings;
		// Instead of the real download, for the tests.
		std::function<HttpResponse(const std::string &url, size_t maxBytes, const std::atomic<bool> *cancel)> download;
		// Instead of the PC's clock (ms), for the tests.
		std::function<qint64()> now = nullptr;
		// AppController::mayChangeAt; nothing is asked without it.
		std::function<std::function<bool(std::string *why)>(const std::string &address)> mayChangeAt = nullptr;
		// The turn to send something to the console's loader (PayloadsController::hold): false while another is on its way.
		// Given back with false.
		std::function<bool(bool take)> loaderTurn = nullptr;
		// Whether Remote Play is on with that console: then a NOVA that runs there is replaced only after a question.
		std::function<bool(const QString &address)> inUse = nullptr;
	};
	explicit NovaController(Host host, QObject *parent = nullptr);
	~NovaController() override;

	static bool built();
	static QString origin();
	static QString licence();
	bool busy() const { return busy_; }
	bool cancellable() const { return cancellable_; }
	bool waitingForCode() const { return pairLink_ != nullptr && !busy_; }
	QString message() const { return message_; }
	bool messageIsError() const { return messageIsError_; }
	QStringList pairedConsoles() const { return paired_; }
	QString sessionAddress() const { return sessionAddress_; }
	QString bridgeVersion() const { return bridgeVersion_; }
	QStringList grantedScopes() const { return grantedScopes_; }
	QVariantList capabilities() const { return capabilities_; }
	QVariantMap providerSupport() const { return providerSupport_; }
	enum class Function { Space, Notice, Register, Enablers, Sensors, Power, Installs }; // their names are only in the builds with NOVA
	QString spaceState() const { return functionState(Function::Space); }
	QString spaceNote() const { return functionNote(spaceState(), false); }
	QString noticeState() const { return functionState(Function::Notice); }
	QString noticeNote() const { return functionNote(noticeState(), true); }
	QString registerState() const { return functionState(Function::Register); }
	QString powerState() const { return functionState(Function::Power); }
	QString installsState() const { return functionState(Function::Installs); }
	QString enablersState() const { return functionState(Function::Enablers); }
	QString sensorsState() const { return functionState(Function::Sensors); }
	int sessionPort() const { return sessionPort_; }
	QVariantList disks() const { return disks_; }
	QVariantMap sensors() const { return sensors_; }
	bool readingDisks() const { return readingDisks_; }
	bool sendingNotice() const { return sendingNotice_; }
	QString noticeMessage() const { return noticeMessage_; }
	bool noticeMessageIsError() const { return noticeMessageIsError_; }
	QVariantList log() const { return log_; }
	QString logNote() const { return logNote_; }

	// The NOVA panel (nova/nova_panel.h), again after every changed(). `port`,
	// `release`, `version` and `replaceable` are the status check's (consoleStatusDetails()).
	//   state: "off", "silent" (paired, no answer), "busy", "on", "error"
	//   action, its one button: "" (none), "connect" (none answers: send it),
	//     "pair" (with the NOVA that runs; with the notices' permission when
	//     functionOn() says they are on), "update" (send it, as "connect" does), "install"
	//     (the newest, not known to be newer), "check". After the restart that "install" takes, and "update" with
	//     restartFirst, it is "connect".
	//   agreed: sendAgreed(), so "connect" and "update" ask nothing
	//   orReconnect: beside "connect" and once `agreed`, reconnectNova() works too, with the file kept here
	//   restartFirst: the console has to restart before that can be done
	//   version: of the NOVA that runs, in words; newest: the newest release's
	//     tag, "" while not known
	//   workingOn: the other console's name, while what runs is about that one
	Q_INVOKABLE QVariantMap panel(const QString &consoleId, const QString &address, int port, const QString &release,
		const QString &version, bool replaceable = false) const;
	// Asks GitHub which release is the newest: once an hour, or `now`. Nothing is downloaded and a failure is only in the log.
	Q_INVOKABLE void checkNewest(const QString &consoleId, const QString &address, bool now = false);
	Q_INVOKABLE void readLog(const QString &consoleId, const QString &address, int port);

	// The panel's two switches: whether this PC shows the free space, and whether
	// it sends its notices. On, the console's config.json has to have them on:
	// it is written now when a NOVA answers (`port`), and always before one is
	// sent; functionsWait() is true until NOVA started with them. Off is this
	// PC's own, never the console's: another app may use them. Reading files is
	// never turned on. While something else runs the choice is kept, and written
	// after; one that is still not there at a later login is written then
	// (noticeBridge(), with `ftpPort`). `settings` as for connectNova().
	Q_INVOKABLE void chooseFunctions(const QString &consoleId, const QString &address, int ftpPort, int port,
		bool diskSpace, bool notices, const QString &settings = QString());
	Q_INVOKABLE bool functionOn(const QString &consoleId, const QString &address, bool notices) const;
	Q_INVOKABLE bool functionsWait(const QString &consoleId, const QString &address) const;
	// Turns on, in the console's config.json, the two settings that registering for Remote Play with no PIN typed takes.
	// registerWaits(): NOVA has not started with them yet. registerRefused(): paired for it, and the permission did not come.
	Q_INVOKABLE void allowRegister(const QString &consoleId, const QString &address, int ftpPort,
		const QString &settings = QString());
	Q_INVOKABLE bool registerWaits(const QString &consoleId, const QString &address) const;
	Q_INVOKABLE bool registerRefused(const QString &consoleId, const QString &address) const;
	// The same for letting this PC control the console: turn it off, restart it, and install through its own queue.
	Q_INVOKABLE void allowControl(const QString &consoleId, const QString &address, int ftpPort,
		const QString &settings = QString());
	Q_INVOKABLE bool controlWaits(const QString &consoleId, const QString &address) const;
	Q_INVOKABLE bool controlRefused(const QString &consoleId, const QString &address) const;
	// Who answered the first login there, for a call of one's own (NovaLink).
	provider::NovaIdentity identityOf(const QString &consoleId, const QString &address) const;

	Q_INVOKABLE bool pairedWith(const QString &consoleId, const QString &address) const;
	// Whether `message` is about that console: it stays while another one is chosen.
	Q_INVOKABLE bool saidOf(const QString &consoleId, const QString &address) const;
	// Asks for a 6-digit code: on the console's screen, or in the output of the
	// tool that loaded NOVA (the message says which).
	// `notices`: with the notices permission too, for a PC that may be paired
	// already. That pairing goes on until the new one is complete and stored,
	// and only then does setNotices() come on.
	// `remotePlay`: with the permission to register for Remote Play too, and
	// the ones it has now; the console gives it only for a code on its screen.
	// `control`: the same with the two of allowControl().
	Q_INVOKABLE void beginPairing(const QString &consoleId, const QString &address, int port, bool notices = false,
		bool remotePlay = false, bool control = false);
	Q_INVOKABLE void completePairing(const QString &code);
	// Of a pairing by code only: a running Connect NOVA goes on (cancelSetup()).
	Q_INVOKABLE void cancelPairing();
	// Drops this PC's pairing with that console (here only: the console
	// keeps the device until it is removed there).
	Q_INVOKABLE void forget(const QString &consoleId, const QString &address);
	// Logs in with the stored pairing and reads the manifest again. `port` 0, after a try that
	// could not tell whether one runs: looks again, and sends nothing.
	Q_INVOKABLE void refresh(const QString &consoleId, const QString &address, int port);
	// What the status check saw (port 0: no Bridge answered). Logs in once
	// per console and port when it is paired, after what runs now; refresh() asks again.
	Q_INVOKABLE void noticeBridge(const QString &consoleId, const QString &address, int port, int ftpPort = 0);

	// Reads the free space of that console's disks now and every 5 s, when the
	// login says it may, over one connection kept open until stopDisks() (or the
	// end of the session: forgotten, another console, no Bridge). While that
	// fails it logs in again after a pause that grows from 5 to 60 s.
	Q_INVOKABLE void watchDisks(const QString &consoleId, const QString &address, int port);
	Q_INVOKABLE void stopDisks();
	// What is due now; a timer calls it twice a second while it watches.
	void tickDisks();
	// Which jailbreak its console runs, asked of NOVA for as long as this PC is logged in to the console on the page, and told
	// to provider::consoleRuns(). A timer calls it every 30 s.
	void tickEnablers();
	bool readingEnablers() const { return readingEnablers_; }
	// The notices switch, per console, off by default. Off, nothing is sent.
	// On only where noticeState is "ready".
	Q_INVOKABLE bool noticesOn(const QString &consoleId, const QString &address) const;
	Q_INVOKABLE void setNotices(const QString &consoleId, const QString &address, bool on);
	// Whether its stored pairing has the notices permission (known with no Bridge answering).
	Q_INVOKABLE bool noticesGranted(const QString &consoleId, const QString &address) const;
	Q_INVOKABLE void sendTestNotice(const QString &consoleId, const QString &address, int port);
	// An install or a transfer this app made with that console ended well:
	// its notice, if the switch is on. A failure is only in the log. `port` 0: NOVA's own.
	void jobEnded(const QString &address, bool install, int port = 0);

	// Connect NOVA (nova/nova_setup.h, experimental): sends a NOVA ELF through
	// the jailbreak's ELF loader and pairs through its output. Available in
	// NOVA builds; the ELF is NOVA-HEN's newest release for that console's
	// type (as the console list knows it), or a file the user picks (elfFile:
	// a path or a file: URL). `agreed`: the window that says where NOVA comes
	// from, its licence and what the network sees was just said yes to, which is
	// kept for that console (sendAgreed(); not with a file, whose window says
	// another thing); false works only once it is. When NOVA's settings are not
	// the ones last saved it asks (settingsAsked), and is called again with
	// `settings` "keep" or "saved". `remotePlay`: with the two settings of
	// allowRegister() written beside the LAN access, so they work at once.
	// An older NOVA that runs is replaced, but with Remote Play on it asks (replaceAsked), and is called again with `whileInUse`.
	// `control`: with the settings of allowControl(). `toolbox`: on a PS5, NOVA's toolbox is sent after it, now and after each
	// Connect or Reconnect from then on, unless another enabler runs there.
	Q_INVOKABLE bool setupAvailable(bool ps5) const;
	Q_INVOKABLE bool sendAgreed(const QString &consoleId, const QString &address) const;
	Q_INVOKABLE void connectNova(const QString &consoleId, const QString &address, int ftpPort, bool agreed,
		const QString &elfFile = QString(), bool notices = false, const QString &settings = QString(), bool remotePlay = false,
		bool whileInUse = false, bool control = false, bool toolbox = true);
	// NOVA's toolbox (nova/nova_setup.h) to the PS5 this PC is logged in to. When it cannot be told whether another enabler
	// runs it asks (toolboxAsked), and is called again with `whileUnknown`.
	Q_INVOKABLE void sendToolbox(const QString &consoleId, const QString &address, bool whileUnknown = false);
	// Whether it goes with NOVA there (`toolbox` above; yes until somebody said no).
	Q_INVOKABLE bool toolboxWanted(const QString &consoleId, const QString &address) const;
	// Stops Connect NOVA before it touches the console; later it goes on, and says how it went.
	Q_INVOKABLE void cancelSetup();
	// Whether the last good file for that console is on this PC, and, after
	// the console restarted, that file again and a login with the pairing.
	Q_INVOKABLE bool canReconnect(const QString &consoleId, const QString &address) const;
	// What chooseFunctions() left waiting is written first. `settings` as for connectNova().
	Q_INVOKABLE void reconnectNova(const QString &consoleId, const QString &address, int ftpPort,
		const QString &settings = QString());
	// Deletes the console's devices.json, turns LAN access off, forgets here.
	Q_INVOKABLE void removeNova(const QString &consoleId, const QString &address, int ftpPort, bool confirmed,
		const QString &settings = QString());

signals:
	void changed();
	void disksChanged();
	void sensorsChanged();
	void sensorsRead(); // once for each reading that came, whatever it says
	void logChanged();
	// Every login that worked: refresh(), Connect NOVA, a new pairing.
	void loggedIn();
	// `functions`: what asks is the write of chooseFunctions()'s, which may have waited for a login.
	void settingsAsked(bool functions);
	void replaceAsked();
	void toolboxAsked();
	// The console's queue of installs came to be one this PC may use, or no longer is.
	void installerChanged();
	// Connect, Reconnect or Remove NOVA ended: how, in words. Not when it was stopped, nor for a question.
	void setupEnded(const QString &message, bool error);
	// Connect NOVA found one that runs and that this PC has to pair with: nothing was sent. beginPairing() on that
	// port asks for the code; called from here, it takes the place of the message.
	void runsAlready(int port, bool notices);

private:
#ifdef ORBISLINK_HAS_NOVA
	// Runs one Connect NOVA step off the GUI thread; `job` gets the stage
	// reporting and the pairing store filled in.
	enum class Then { LogIn, Removed, Nothing, Quietly }; // the last two only write config.json
	void runSetup(const QString &consoleId, const QString &address,
		std::function<NovaSetupResult(NovaSetupDeps &)> job, const QString &success, Then then, bool notices = false);
	NovaReleaseDeps releaseDeps(const std::shared_ptr<std::atomic<bool>> &cancel);
	// The notices are wanted, NOVA can show them (as far as is known), and this PC has to pair again for them.
	bool needsPermission(const QString &consoleId, const QString &address) const;
	// What the last login says of the two functions, against what was chosen.
	void settleFunctions(const QString &consoleId, const QString &address);
	NovaSetupTarget setupTarget(const QString &consoleId, const QString &address) const;
	void sendNotice(const QString &consoleId, const QString &address, int port, NovaNotice notice);
	void startToolbox(const QString &consoleId, const QString &address, bool whileUnknown, bool byItself);
	// The console's queue, given to the installers of this app while the last login says that it is ready.
	void offerInstaller(const QString &consoleId, const QString &address, int port);
	// After a pairing that asked for them: on, if the console granted them.
	void turnNoticesOn(const QString &consoleId, const QString &address);
	bool diskFresh(const QString &disk) const;
	bool fresh(qint64 readAt) const; // not too old to show
	void sayDiskFailure(const QString &disk, const std::string &why);
#endif
	const ConsoleEntry *consoleEntry(const QString &consoleId, const QString &address) const;
	void setDisks(const QVariantList &disks);
	void setSensors(const QVariantMap &sensors);
	void watchEnablers(const QString &consoleId, std::shared_ptr<NovaLink> link);
	void stopEnablers();
	void storeNotices(const QString &consoleId, const QString &address, bool on);
	void clearFunctions(const QString &consoleId, const QString &address);
	void updateConsole(const QString &consoleId, const QString &address, const std::function<void(ConsoleEntry &)> &change);
	QString functionState(Function function) const;
	bool granted(const QString &consoleId, const QString &address, const char *scope) const;
	QString functionNote(const QString &state, bool notices) const;
	void say(const QString &text, bool error);
	void loadPaired();
	void clearSession();
	void allow(QSet<QString> &asked, const QString &consoleId, const QString &address, int ftpPort, const QString &settings);
	void logIn(const QString &consoleId, const QString &address, int port);
	// The console on the page answers, and this PC is paired with it and not logged in.
	bool loginDue() const;
	// What waited for the last thing to end: the switches to write, then that login.
	void goOn();

	Host host_;
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
	bool busy_ = false;
	bool cancellable_ = false;
	bool loggingIn_ = false;
	std::shared_ptr<std::atomic<bool>> setupCancel_; // set while Connect NOVA (or Reconnect, Remove) runs
	int generation_ = 0;
	std::shared_ptr<NovaLink> pairLink_;
#ifdef ORBISLINK_HAS_NOVA
	QString pairConsoleId_;
	QString pairAddress_;
	int pairPort_ = 0;
	bool pairNotices_ = false, pairRemotePlay_ = false, pairControl_ = false;
	int tries_ = 0; // wrong codes so far
	qint64 noticesHeldUntil_ = 0; // NOVA asked to wait (ms since the epoch)
#endif
	// A console as the page names it. Its id may come to be known, and its address change, while something runs.
	struct Whom
	{
		QString id, address;
		bool is(const QString &otherId, const QString &otherAddress) const
		{
			return id.isEmpty() || otherId.isEmpty() ? address == otherAddress : id == otherId;
		}
	};
	Whom job_;  // whose is what runs, or ran last
	Whom said_; // whose is the message
	QString message_;
	bool messageIsError_ = false;
	QStringList paired_;
	std::vector<NovaDeviceCredential> pairings_; // without their secrets
	QString noticed_;
	// Consoles ("id|address") with allowRegister()'s settings on and not started with yet, and that refused the permission.
	// shortcut: until the app closes; then the settings are found on already and it says again that NOVA has to start.
	QSet<QString> registerAsked_, registerRefused_;
	QSet<QString> controlAsked_, controlRefused_; // the same of allowControl()
	QString toolboxDue_; // whose NOVA was just connected: the toolbox goes after its login
	QString installerFor_; // the address whose queue this app installs through now
	// The console on the page, while its Bridge answers.
	QString seenId_, seenAddress_;
	QString pageAddress_; // the console on the page, with a NOVA or not
	int seenPort_ = 0, seenFtpPort_ = 0;
	// Whose switches are to be written, and through which port.
	QString saveId_, saveAddress_, saveSettings_;
	int saveFtpPort_ = 0;
	bool saveQuietly_ = false;
	// Besides being replaced: a login that works, one that sees them run, or no more need to pair again.
	enum class Until { Replaced, Login, FunctionsRun, NoNewPairing };
	Until messageUntil_ = Until::Replaced;
	enum class Failure { Setup, LanOff, Login, Refused, Unclear };
	QString failed_; // the console whose last connection or login failed, and how
	Failure failure_ = Failure::Setup;
	QHash<QString, QString> newest_; // by console type
	QHash<QString, qint64> newestAskedAt_;
	QVariantList log_;
	QString logNote_;
	int logGeneration_ = 0;
	QString sessionAddress_;
	int sessionPort_ = 0;
	QString bridgeVersion_;
	QStringList grantedScopes_;
	QVariantList capabilities_;
	QVariantMap providerSupport_;
	// The watched console, "" while none is.
	QString disksAddress_;
	QString disksId_;
	int disksPort_ = 0;
	QTimer *disksTimer_;
	std::shared_ptr<NovaLink> disksLink_; // one reading at a time uses it
	QVariantList disks_;
	QHash<QString, qint64> diskReadAt_; // when each one's answer was asked for
	QVariantMap sensors_;
	qint64 sensorsReadAt_ = 0;
	bool readingDisks_ = false;
	int disksGeneration_ = 0;
	qint64 disksAskedAt_ = 0;
	qint64 disksPause_ = 0; // from one reading's start to the next one's
	int disksFailures_ = 0; // readings that failed in a row
	QSet<QString> disksFailing_; // what the log already said; "" for the whole reading
	QTimer *enablersTimer_;
	QString enablersId_; // whose: the session's console
	std::shared_ptr<NovaLink> enablersLink_; // the login's own: each login makes NOVA write to the console's disk
	bool readingEnablers_ = false;
	int enablersFailures_ = 0; // one after the other
	int enablersGeneration_ = 0;
	bool sendingNotice_ = false;
	QString noticeMessage_;
	bool noticeMessageIsError_ = false;
	// Who answered the first login to each console (its id and address) since
	// the app started; a later login must match it (PROVIDER.md §6.5).
	QHash<QString, provider::NovaIdentity> identities_;
};

} // namespace orbislink
