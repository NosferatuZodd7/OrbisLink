// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/net/http_client.h"
#include "orbislink/nova/nova_credentials.h"
#include "orbislink/providers/nova_rules.h"
#include "orbislink/qt/lifeline.h"
#include "orbislink/settings/settings_store.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace orbislink {

class NovaLink;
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
	};
	explicit NovaController(Host host, QObject *parent = nullptr);
	~NovaController() override;

	static bool built();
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
	bool agreed() const;
	bool autoUpdate() const;

	Q_INVOKABLE bool pairedWith(const QString &consoleId, const QString &address) const;
	// Asks for a 6-digit code (the NOVA Runtime prints it in its output).
	Q_INVOKABLE void beginPairing(const QString &consoleId, const QString &address, int port);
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

	// Connect NOVA (nova/nova_setup.h, experimental): sends a NOVA ELF through
	// the jailbreak's ELF loader and pairs through its output. Available in
	// NOVA builds; the ELF is NOVA-HEN's newest release for that console's
	// type (as the console list knows it), or a file the user picks (elfFile:
	// a path or a file: URL). A release not agreed to yet is asked about
	// first (releaseAsked), and connectNova called again once it is.
	Q_INVOKABLE bool setupAvailable(bool ps5) const;
	Q_INVOKABLE void connectNova(const QString &consoleId, const QString &address, int ftpPort, bool lanConfirmed,
		const QString &elfFile = QString());
	// Stops Connect NOVA before it touches the console; later it goes on, and says how it went.
	Q_INVOKABLE void cancelSetup();
	// The user agrees to the release just asked about (its exact tag).
	Q_INVOKABLE void agreeToFetch(const QString &tag);
	Q_INVOKABLE void setAutoUpdate(bool on);
	// Whether the last good file for that console is on this PC, and, after
	// the console restarted, that file again and a login with the pairing.
	Q_INVOKABLE bool canReconnect(const QString &consoleId, const QString &address) const;
	Q_INVOKABLE void reconnectNova(const QString &consoleId, const QString &address);
	// Deletes the console's devices.json, turns LAN access off, forgets here.
	Q_INVOKABLE void removeNova(const QString &consoleId, const QString &address, int ftpPort, bool confirmed);

signals:
	void changed();
	void releaseAsked(const QString &tag, const QString &origin, const QString &licence);

private:
#ifdef ORBISLINK_HAS_NOVA
	// Runs one Connect NOVA step off the GUI thread; `job` gets the stage
	// reporting and the pairing store filled in.
	void runSetup(const QString &consoleId, const QString &address,
		std::function<NovaSetupResult(NovaSetupDeps &)> job, const QString &success, bool login);
	NovaSetupTarget setupTarget(const QString &consoleId, const QString &address) const;
	QString askedTag_;
#endif
	void say(const QString &text, bool error);
	void loadPaired();
	void clearSession();

	Host host_;
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
	bool busy_ = false;
	bool cancellable_ = false;
	std::shared_ptr<std::atomic<bool>> setupCancel_; // set while Connect NOVA (or Reconnect, Remove) runs
	int generation_ = 0;
	std::shared_ptr<NovaLink> pairLink_;
#ifdef ORBISLINK_HAS_NOVA
	QString pairConsoleId_;
	QString pairAddress_;
	int pairPort_ = 0;
	int tries_ = 0; // wrong codes so far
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
	// Who answered the first login to each console (its id and address) since
	// the app started; a later login must match it (PROVIDER.md §6.5).
	QHash<QString, provider::NovaIdentity> identities_;
};

} // namespace orbislink
