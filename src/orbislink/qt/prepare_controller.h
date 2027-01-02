// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/console/prepare_lines.h"
#include "orbislink/providers/nova_rules.h"
#include "orbislink/qt/lifeline.h"

#include <QObject>
#include <QString>
#include <QVariantList>

#include <functional>
#include <memory>
#include <utility>

namespace orbislink {

class NovaLink;
struct NovaLinkResult;

// The screen "Prepare the console": its six lines (console/prepare_lines.h) in words, always of the console in use, and the
// registration of this PC for Remote Play through NOVA, with no PIN typed (NovaLink, PROTOCOL.md §10.8). Reading the lines
// asks nothing of the console; everything else starts by a press.
class PrepareController : public QObject
{
	Q_OBJECT
	// {id, title, state: "ready", "needs", "optional", "unseen" or "checking", stateText, text, action, actionText}; on the
	// console's, byPerson: somebody said whether it is a PS4 or a PS5, and it can be changed.
	Q_PROPERTY(QVariantList lines READ lines NOTIFY changed)
	// The registration: "" (none), "warn" (nothing was asked yet), "asking" (who is signed in), "confirm" (which of several
	// `users`), "registering", "done" or "failed". `message` says it, and `next` is what its button does: "again", "allow",
	// "pair" or "".
	Q_PROPERTY(QString step READ step NOTIFY stepChanged)
	Q_PROPERTY(QString message READ message NOTIFY stepChanged)
	Q_PROPERTY(QString next READ next NOTIFY stepChanged)
	// {name, usable, none (it has no account), front}: who is signed in on the console; `user` is the one chosen.
	Q_PROPERTY(QVariantList users READ users NOTIFY stepChanged)
	Q_PROPERTY(int user READ user NOTIFY stepChanged)

public:
	// The console in use, for the words and the calls.
	struct Console
	{
		QString id, address, name, firmware;
		QString jailbreakVersion, installVia, novaVersion, novaMessage;
		int installPort = 0, ftpPort = 0, novaPort = 0;
	};
	// What it needs of the app, on the GUI thread (prepare_host.h).
	struct Host
	{
		std::function<PrepareFacts()> facts;
		std::function<Console()> console;
		std::function<QString(bool installer)> ways; // what to turn on there, in words
		std::function<provider::NovaIdentity()> identity;
		// Remote Play's own registration, which answers registrationEnded() once. False when it could not begin.
		std::function<bool(const std::string &pin, const std::string &accountId)> registerConsole;
		std::function<void()> cancelRegistering;
	};
	struct Secrets; // the account ids and the PIN, wiped when the last holder lets them go (prepare_secrets.h)
	explicit PrepareController(Host host, QObject *parent = nullptr);
	~PrepareController() override;

	QVariantList lines() const { return lines_; }
	QString step() const { return step_; }
	QString message() const { return message_; }
	QString next() const { return next_; }
	QVariantList users() const;
	int user() const { return user_; }

	// The usual port of that console's installer, for the button of its line.
	Q_INVOKABLE int installerPort() const { return usualInstallerPort(host_.facts()); }

#ifdef ORBISLINK_HAS_NOVA
	// Why it went no further, in words, and the `next` that goes with it.
	static std::pair<QString, QString> explain(const NovaLinkResult &result);
#endif

	// Waits in "warn" for registerNow(), which asks NOVA who is signed in: their account ids cross the network too. One user is
	// registered at once; with several it waits again, in "confirm".
	Q_INVOKABLE void startRegistering();
	Q_INVOKABLE void chooseUser(int index);
	Q_INVOKABLE void registerNow();
	// In any way: the window closed, another console chosen. Ends the PIN and forgets it.
	Q_INVOKABLE void giveUp();

public slots:
	// What the lines are made of changed. Another console in use ends the registration under way.
	void refresh();
	// `message`: why not, as Remote Play says it for a PIN that nobody typed.
	void registrationEnded(bool ok, const QString &message);

signals:
	void changed();
	void stepChanged();

private:
	QVariantMap words(const PrepareLine &line, const Console &console) const;
	void setStep(const QString &step, const QString &message = QString(), const QString &next = QString());
	void askUsers();
	void letGo();

	Host host_;
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
	QVariantList lines_;
	QString step_, message_, next_;
	QString address_; // whose registration it is
	int user_ = -1;
	int generation_ = 0;
	int abandoned_ = 0; // registrations given up whose end Remote Play has still to say
	std::shared_ptr<NovaLink> link_;
	std::shared_ptr<Secrets> secrets_;
};

} // namespace orbislink
