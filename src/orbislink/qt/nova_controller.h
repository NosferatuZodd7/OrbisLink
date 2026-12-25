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
	Q_PROPERTY(bool busy READ busy NOTIFY changed)
	// Connect NOVA runs and has not touched the console yet: cancelSetup() stops it.
	Q_PROPERTY(bool cancellable READ cancellable NOTIFY changed)
	// The console Connect, Reconnect or Remove NOVA runs on, "" for none: `message` says how far it is.
	Q_PROPERTY(QString setupAddress READ setupAddress NOTIFY changed)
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
	// While watchDisks() reads them: {disk, state: "space", "absent" or
	// "failed", free, total} each, no number older than 15 s; empty before the
	// first reading ended. It has a signal of its own, sent only when something
	// in it changed: a reading touches nothing else on the screen.
	Q_PROPERTY(QVariantList disks READ disks NOTIFY disksChanged)
	// How the test notice went.
	Q_PROPERTY(bool sendingNotice READ sendingNotice NOTIFY changed)
	Q_PROPERTY(QString noticeMessage READ noticeMessage NOTIFY changed)
	Q_PROPERTY(bool noticeMessageIsError READ noticeMessageIsError NOTIFY changed)
	// NOVA-HEN's releases: whether the user agreed to download one (each new
	// one asks again), and whether newer ones may come without asking.
	Q_PROPERTY(bool agreed READ agreed NOTIFY changed)
	Q_PROPERTY(bool autoUpdate READ autoUpdate NOTIFY changed)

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
	};
	explicit NovaController(Host host, QObject *parent = nullptr);
	~NovaController() override;

	static bool built();
	bool busy() const { return busy_; }
	bool cancellable() const { return cancellable_; }
	QString setupAddress() const { return setupAddress_; }
	bool waitingForCode() const { return pairLink_ != nullptr && !busy_; }
	QString message() const { return message_; }
	bool messageIsError() const { return messageIsError_; }
	QStringList pairedConsoles() const { return paired_; }
	QString sessionAddress() const { return sessionAddress_; }
	QString bridgeVersion() const { return bridgeVersion_; }
	QStringList grantedScopes() const { return grantedScopes_; }
	QVariantList capabilities() const { return capabilities_; }
	QVariantMap providerSupport() const { return providerSupport_; }
	QString spaceState() const { return functionState(false); }
	QString spaceNote() const { return functionNote(spaceState(), false); }
	QString noticeState() const { return functionState(true); }
	QString noticeNote() const { return functionNote(noticeState(), true); }
	QVariantList disks() const { return disks_; }
	bool readingDisks() const { return readingDisks_; }
	bool sendingNotice() const { return sendingNotice_; }
	QString noticeMessage() const { return noticeMessage_; }
	bool noticeMessageIsError() const { return noticeMessageIsError_; }
	bool agreed() const;
	bool autoUpdate() const;

	Q_INVOKABLE bool pairedWith(const QString &consoleId, const QString &address) const;
	// Asks for a 6-digit code: on the console's screen, or in the output of the
	// tool that loaded NOVA (the message says which).
	// `notices`: with the notices permission too, for a PC that may be paired
	// already. That pairing goes on until the new one is complete and stored,
	// and only then does setNotices() come on.
	Q_INVOKABLE void beginPairing(const QString &consoleId, const QString &address, int port, bool notices = false);
	Q_INVOKABLE void completePairing(const QString &code);
	// Of a pairing by code only: a running Connect NOVA goes on (cancelSetup()).
	Q_INVOKABLE void cancelPairing();
	// Drops this PC's pairing with that console (here only: the console
	// keeps the device until it is removed there).
	Q_INVOKABLE void forget(const QString &consoleId, const QString &address);
	// Logs in with the stored pairing and reads the manifest again.
	Q_INVOKABLE void refresh(const QString &consoleId, const QString &address, int port);
	// What the status check saw (port 0: no Bridge answered). Logs in once
	// per console and port when it is paired; refresh() asks again.
	Q_INVOKABLE void noticeBridge(const QString &consoleId, const QString &address, int port);

	// Reads the free space of that console's disks now and every 5 s, when the
	// login says it may, over one connection kept open until stopDisks() (or the
	// end of the session: forgotten, another console, no Bridge). While that
	// fails it logs in again after a pause that grows from 5 to 60 s.
	Q_INVOKABLE void watchDisks(const QString &consoleId, const QString &address, int port);
	Q_INVOKABLE void stopDisks();
	// What is due now; a timer calls it twice a second while it watches.
	void tickDisks();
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
	// a path or a file: URL). A release not agreed to yet is asked about
	// first (releaseAsked), and connectNova called again once it is; so too
	// when NOVA's settings are not the ones last saved (settingsAsked), with
	// `settings` "keep" or "saved" then.
	Q_INVOKABLE bool setupAvailable(bool ps5) const;
	Q_INVOKABLE void connectNova(const QString &consoleId, const QString &address, int ftpPort, bool lanConfirmed,
		const QString &elfFile = QString(), bool notices = false, const QString &settings = QString());
	// Stops Connect NOVA before it touches the console; later it goes on, and says how it went.
	Q_INVOKABLE void cancelSetup();
	// The user agrees to the release just asked about (its exact tag).
	Q_INVOKABLE void agreeToFetch(const QString &tag);
	Q_INVOKABLE void setAutoUpdate(bool on);
	// Whether the last good file for that console is on this PC, and, after
	// the console restarted, that file again and a login with the pairing.
	Q_INVOKABLE bool canReconnect(const QString &consoleId, const QString &address) const;
	Q_INVOKABLE void reconnectNova(const QString &consoleId, const QString &address, int ftpPort);
	// Deletes the console's devices.json, turns LAN access off, forgets here.
	Q_INVOKABLE void removeNova(const QString &consoleId, const QString &address, int ftpPort, bool confirmed,
		const QString &settings = QString());

signals:
	void changed();
	void disksChanged();
	// Every login that worked: refresh(), Connect NOVA, a new pairing.
	void loggedIn();
	void releaseAsked(const QString &tag, const QString &origin, const QString &licence);
	void settingsAsked();
	// Connect, Reconnect or Remove NOVA ended: how, in words. Not when it was stopped, nor for a question.
	void setupEnded(const QString &message, bool error);
	// Connect NOVA found one that runs and that this PC has to pair with: nothing was sent. beginPairing() on that
	// port asks for the code; called from here, it takes the place of the message.
	void runsAlready(int port, bool notices);

private:
#ifdef ORBISLINK_HAS_NOVA
	// Runs one Connect NOVA step off the GUI thread; `job` gets the stage
	// reporting and the pairing store filled in.
	void runSetup(const QString &consoleId, const QString &address,
		std::function<NovaSetupResult(NovaSetupDeps &)> job, const QString &success, bool login, bool notices = false);
	NovaSetupTarget setupTarget(const QString &consoleId, const QString &address) const;
	QString askedTag_;
	void sendNotice(const QString &consoleId, const QString &address, int port, NovaNotice notice);
	// After a pairing that asked for them: on, if the console granted them.
	void turnNoticesOn(const QString &consoleId, const QString &address);
	bool diskFresh(const QString &disk) const;
	void sayDiskFailure(const QString &disk, const std::string &why);
#endif
	const ConsoleEntry *consoleEntry(const QString &consoleId, const QString &address) const;
	void setDisks(const QVariantList &disks);
	void storeNotices(const QString &consoleId, const QString &address, bool on);
	QString functionState(bool notices) const;
	QString functionNote(const QString &state, bool notices) const;
	void say(const QString &text, bool error);
	void loadPaired();
	void clearSession();

	Host host_;
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
	bool busy_ = false;
	bool cancellable_ = false;
	QString setupAddress_;
	std::shared_ptr<std::atomic<bool>> setupCancel_; // set while Connect NOVA (or Reconnect, Remove) runs
	int generation_ = 0;
	std::shared_ptr<NovaLink> pairLink_;
#ifdef ORBISLINK_HAS_NOVA
	QString pairConsoleId_;
	QString pairAddress_;
	int pairPort_ = 0;
	bool pairNotices_ = false;
	int tries_ = 0; // wrong codes so far
	qint64 noticesHeldUntil_ = 0; // NOVA asked to wait (ms since the epoch)
#endif
	QString message_;
	bool messageIsError_ = false;
	QStringList paired_;
	std::vector<NovaDeviceCredential> pairings_; // without their secrets
	QString noticed_;
	QString sessionAddress_;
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
	bool readingDisks_ = false;
	int disksGeneration_ = 0;
	qint64 disksAskedAt_ = 0;
	qint64 disksPause_ = 0; // from one reading's start to the next one's
	int disksFailures_ = 0; // readings that failed in a row
	QSet<QString> disksFailing_; // what the log already said; "" for the whole reading
	bool sendingNotice_ = false;
	QString noticeMessage_;
	bool noticeMessageIsError_ = false;
	// Who answered the first login to each console (its id and address) since
	// the app started; a later login must match it (PROVIDER.md §6.5).
	QHash<QString, provider::NovaIdentity> identities_;
};

} // namespace orbislink
