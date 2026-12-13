// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/nova/nova_credentials.h"
#include "orbislink/providers/nova_rules.h"
#include "orbislink/qt/lifeline.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>
#include <vector>

namespace orbislink {

class NovaLink;
struct NovaSetupDeps;
struct NovaSetupResult;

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

public:
	explicit NovaController(QObject *parent = nullptr);
	~NovaController() override;

	static bool built();
	bool busy() const { return busy_; }
	bool waitingForCode() const { return pairLink_ != nullptr && !busy_; }
	QString message() const { return message_; }
	bool messageIsError() const { return messageIsError_; }
	QStringList pairedConsoles() const { return paired_; }
	QString sessionAddress() const { return sessionAddress_; }
	QString bridgeVersion() const { return bridgeVersion_; }
	QStringList grantedScopes() const { return grantedScopes_; }
	QVariantList capabilities() const { return capabilities_; }
	QVariantMap providerSupport() const { return providerSupport_; }

	Q_INVOKABLE bool pairedWith(const QString &consoleId, const QString &address) const;
	// Asks for a 6-digit code (the NOVA Runtime prints it in its output).
	Q_INVOKABLE void beginPairing(const QString &consoleId, const QString &address, int port);
	Q_INVOKABLE void completePairing(const QString &code);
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
	// NOVA builds; the ELF is NOVA-HEN's release pinned in this build, or,
	// while none is (releasePinned() false), a file the user picks (elfFile:
	// a path or a file: URL).
	Q_INVOKABLE bool setupAvailable(bool ps5) const;
	Q_INVOKABLE bool releasePinned(bool ps5) const;
	Q_INVOKABLE void connectNova(const QString &consoleId, const QString &address, bool ps5, int ftpPort,
		bool lanConfirmed, const QString &elfFile = QString());
	// After the console restarted: the pinned ELF again, and a login with the
	// pairing. Without a pinned release, Connect NOVA with the file does it.
	Q_INVOKABLE void reconnectNova(const QString &consoleId, const QString &address, bool ps5);
	// Deletes the console's devices.json, turns LAN access off, forgets here.
	Q_INVOKABLE void removeNova(const QString &consoleId, const QString &address, int ftpPort, bool confirmed);

signals:
	void changed();

private:
#ifdef ORBISLINK_HAS_NOVA
	// Runs one Connect NOVA step off the GUI thread; `job` gets the stage
	// reporting and the pairing store filled in.
	void runSetup(const QString &consoleId, const QString &address,
		std::function<NovaSetupResult(NovaSetupDeps &)> job, const QString &success, bool login);
#endif
	void say(const QString &text, bool error);
	void loadPaired();
	void clearSession();

	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
	bool busy_ = false;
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
