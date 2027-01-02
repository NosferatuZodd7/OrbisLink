// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/providers/nova_rules.h"
#include "orbislink/qt/lifeline.h"

#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>
#include <string>

class QTimer;

namespace orbislink {

class NovaLink;

// What NOVA's page does to the console itself: its own queue of installs, and turning it off or restarting it (PROTOCOL.md
// §10.11 and §10.12). Whether this PC is paired, and what a login gives it, is NovaController's. Without NOVA it does nothing.
class NovaConsoleController : public QObject
{
	Q_OBJECT
	// While watchInstalls() reads them, in the console's order: {id, title, size, state: "waiting", "installing", "installed",
	// "handed", "failed" or "cancelled", percent (-1: not known), by: the device that asked, why: it failed}.
	Q_PROPERTY(QVariantList installs READ installs NOTIFY installsChanged)
	Q_PROPERTY(bool installsPaused READ installsPaused NOTIFY installsChanged)
	// The list is what the console said less than 15 s ago.
	Q_PROPERTY(bool installsKnown READ installsKnown NOTIFY installsChanged)
	// An action of queueAction() is on its way; and why the last one did not go.
	Q_PROPERTY(bool installsBusy READ installsBusy NOTIFY installsChanged)
	Q_PROPERTY(QString installsNote READ installsNote NOTIFY installsChanged)
	// The console that was last asked to turn off or restart, and how it goes, by what the network shows of it.
	Q_PROPERTY(QString powerAddress READ powerAddress NOTIFY powerChanged)
	Q_PROPERTY(bool powerBusy READ powerBusy NOTIFY powerChanged)
	Q_PROPERTY(QString powerMessage READ powerMessage NOTIFY powerChanged)
	Q_PROPERTY(bool powerFailed READ powerFailed NOTIFY powerChanged)

public:
	struct Host
	{
		// Who NOVA was there at the first login (NovaController::identityOf).
		std::function<provider::NovaIdentity(const QString &consoleId, const QString &address)> identity;
		// Ends this app's own Remote Play with that console. May be unset.
		std::function<void(const QString &address)> endStreams;
		// Who sends or deletes something there now, in words, and nothing is done; `installing`: the title of what the console
		// installs by itself. May be unset.
		std::function<QString(const QString &address, QString *installing)> atWork;
		// Asked on another thread: "ready", "standby", or "" when it does not say; and whether anything takes a connection there.
		std::function<QString(const std::string &address)> state;
		std::function<bool(const std::string &address, int port)> answers;
		// In ms; tests use others.
		int installsEveryMs = 5000, lookEveryMs = 3000, offWithinMs = 60000, backWithinMs = 180000;
	};
	explicit NovaConsoleController(Host host, QObject *parent = nullptr);
	~NovaConsoleController() override;

	QVariantList installs() const { return installs_; }
	bool installsPaused() const { return paused_; }
	bool installsKnown() const { return known_; }
	bool installsBusy() const { return !actions_.isEmpty() || acting_; }
	QString installsNote() const { return installsNote_; }
	QString powerAddress() const { return powerAddress_; }
	bool powerBusy() const { return powerBusy_; }
	QString powerMessage() const { return powerMessage_; }
	bool powerFailed() const { return powerFailed_; }

	// Reads the console's queue over one connection, kept until stopInstalls(); its page is on the screen.
	Q_INVOKABLE void watchInstalls(const QString &consoleId, const QString &address, int port);
	Q_INVOKABLE void stopInstalls();
	// "cancel" (of `id`), "pause", "resume" or "clear": for every device that uses the queue.
	Q_INVOKABLE void queueAction(const QString &action, const QString &id = QString());
	// {blocked: why it is not to be done now, or ""; installing: the title of what the console installs, or ""}
	Q_INVOKABLE QVariantMap beforePower(const QString &address) const;
	// Once its user said yes. Ends this app's Remote Play there first, and refuses what beforePower() says is blocked.
	Q_INVOKABLE void power(const QString &consoleId, const QString &address, int port, bool restart);

signals:
	void installsChanged();
	void powerChanged();

private:
	void tickInstalls();
	void sayPower(const QString &message, bool failed, bool busy);

	Host host_;
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
	QTimer *installsTimer_;
	QString installsId_, installsAddress_;
	int installsPort_ = 0;
	std::shared_ptr<NovaLink> installsLink_;
	int installsGeneration_ = 0;
	bool reading_ = false, acting_ = false, paused_ = false, known_ = false;
	int missed_ = 0;
	QList<QPair<QString, QString>> actions_; // waiting for the reading under way
	QVariantList installs_;
	QString installsNote_;
	QString powerAddress_, powerMessage_;
	bool powerBusy_ = false, powerFailed_ = false;
};

} // namespace orbislink
