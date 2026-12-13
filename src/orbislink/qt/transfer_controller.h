// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// "Send the registration to a TV" (orbislink-transfer/1, the PC side): the
// registrations it may send, the TVs heard on the network, and one session
// at a time, for TransferDialog.qml.
//
// The registration's keys stay in C++: QML sees names, addresses and the
// codes the user compares. Nothing from a session is logged (spec 9).

#include "orbislink/qt/lifeline.h"
#include "orbislink/transfer/transfer_client.h"
#include "orbislink/transfer/transfer_payload.h"

#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>

#include <memory>
#include <vector>

namespace orbislink {

class AppController;

class TransferController : public QObject
{
	Q_OBJECT
	// What the dialog shows: "idle", "connecting", "code" (type the SAS),
	// "confirming" (the confirmation code), "cancelling" or "done".
	Q_PROPERTY(QString state READ state NOTIFY changed)
	// "Send <console> (<account>) to the TV at <address>: type the code…"
	Q_PROPERTY(QString prompt READ prompt NOTIFY changed)
	// A rejected code, or the outcome once "done".
	Q_PROPERTY(QString message READ message NOTIFY changed)
	// The outcome is "saved" (true) or anything else.
	Q_PROPERTY(bool saved READ saved NOTIFY changed)
	// After the SAS matched only: the TV's verified name and the code to type on it.
	Q_PROPERTY(QString confirmText READ confirmText NOTIFY changed)
	Q_PROPERTY(QString confirmationCode READ confirmationCode NOTIFY changed)
	// [{ console, account, passcode (bool) }]: registrations with an account.
	Q_PROPERTY(QVariantList registrations READ registrations NOTIFY registrationsChanged)
	// [{ address, port, name }]: the TVs heard in the last 3 s.
	Q_PROPERTY(QVariantList tvs READ tvs NOTIFY tvsChanged)
	// The experimental notice was read once (kept in the settings).
	Q_PROPERTY(bool noticeSeen READ noticeSeen NOTIFY changed)

public:
	explicit TransferController(AppController *app, QObject *parent = nullptr);
	~TransferController() override;

	QString state() const { return state_; }
	QString prompt() const { return prompt_; }
	QString message() const { return message_; }
	bool saved() const { return saved_; }
	QString confirmText() const { return confirmText_; }
	QString confirmationCode() const { return conf_; }
	QVariantList registrations() const;
	QVariantList tvs() const { return tvs_; }
	bool noticeSeen() const;

	// The dialog opened: reads the registrations and listens for TVs.
	Q_INVOKABLE void open();
	// The dialog closed: cancels a session and stops listening.
	Q_INVOKABLE void close();
	// Starts a session with registration `index` to the TV at `address`
	// (as typed: IP and optional port). False, with `message`, when the
	// address cannot be used.
	Q_INVOKABLE bool send(int index, const QString &address, bool includePasscode);
	Q_INVOKABLE void submitCode(const QString &code);
	Q_INVOKABLE void cancel();
	// The notice was read: not shown again.
	Q_INVOKABLE void acknowledgeNotice();
	// Spec 7 for this PC's name (Settings).
	Q_INVOKABLE bool pcNameOk(const QString &name) const;

signals:
	void changed();
	void registrationsChanged();
	void tvsChanged();

private:
	void setState(const QString &state);
	void finish(const transfer::TransferClient::Result &result);
	void wipeRegistrations();
	QString consoleLabel(const transfer::StoredRegistration &registration) const;
	QString accountLabel(const transfer::StoredRegistration &registration) const;

	AppController *app_;
	LifelinePtr lifeline_;
	std::vector<transfer::StoredRegistration> registrations_;
	transfer::AnnouncementListener listener_;
	std::unique_ptr<transfer::TransferClient> client_;
	QTimer tvTimer_;
	QVariantList tvs_;
	unsigned session_ = 0; // events of an older session are dropped
	QString state_ = QStringLiteral("idle");
	QString prompt_, message_, confirmText_, conf_;
	bool saved_ = false;
};

} // namespace orbislink
