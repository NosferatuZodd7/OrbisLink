// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/qt/lifeline.h"
#include "orbislink/shadowmount/smp_client.h"

#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace orbislink {

class AppController;

// ShadowMountPlus's page (`shadowMount`, ORBISLINK_WITH_SHADOWMOUNT): its
// games, the drives it offers and its settings, asked from its API on the
// console in use only (smp::Client). Mount, unmount, uninstall and move are
// offered only where its API version, its capabilities and its own per-game
// flags allow them; mount, uninstall and move also need `confirmed` from the
// window's question. A move is kept in the settings from before it is asked
// until it ends, one per console, and followed by its job id, so a reboot,
// an app restart, a lost reply or a switch to another console is explained
// afterwards. Nothing is ever retried or cancelled on its own.
class ShadowMountController : public QObject
{
	Q_OBJECT
	// The console in use is a PS5 (its page has nothing to say otherwise).
	Q_PROPERTY(bool ps5 READ ps5 NOTIFY stateChanged)
	// "" (not asked yet), "not-ps5", "checking", "found", "off" (its API
	// turned off), "local-only" (its API listens on the console only),
	// "silent", "not-found", "no-ftp", "unknown", "other-api", "not-api",
	// "refused".
	Q_PROPERTY(QString state READ state NOTIFY stateChanged)
	// What the state means, in a sentence (plain text).
	Q_PROPERTY(QString stateText READ stateText NOTIFY stateChanged)
	Q_PROPERTY(QString consoleName READ consoleName NOTIFY stateChanged)
	// Its version as it reports it (shown, never compared), and the port.
	Q_PROPERTY(QString version READ version NOTIFY stateChanged)
	Q_PROPERTY(int port READ port NOTIFY stateChanged)
	// [{ titleId, name, version, platform, sourceType, path, drive
	//    ("internal", "usb", "ext", ""), mounted, installedPkg, shares
	//    ([names of the other titles on the same image]), mountWhy,
	//    unmountWhy, moveWhy, uninstallWhy ("" when offered) }]
	Q_PROPERTY(QVariantList games READ games NOTIFY listsChanged)
	// The local drives it offers: [{ path, filesystem, available (bytes, -1
	// unknown), readOnly, drive }]. SMB shares are never listed.
	Q_PROPERTY(QVariantList destinations READ destinations NOTIFY listsChanged)
	// { read, apiEnabled, lanAccess, autoRemove, autoRemoveDelay, scanPaths }
	Q_PROPERTY(QVariantMap settings READ settings NOTIFY listsChanged)
	// A request on its way: the actions wait.
	Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
	// The last action's outcome.
	Q_PROPERTY(QString message READ message NOTIFY messageChanged)
	Q_PROPERTY(bool messageError READ messageError NOTIFY messageChanged)
	// The job it runs now, ours or not: { ours, titleId, name, operation,
	// state, stateText, from, to, percent, processed, total, cancellable,
	// stalled (no answer three times), quiet (answers, no progress for a
	// minute) }; {} when none.
	Q_PROPERTY(QVariantMap job READ job NOTIFY jobChanged)
	// How a move this app followed ended, until dismissed ("" when none).
	Q_PROPERTY(QString outcome READ outcome NOTIFY jobChanged)
	Q_PROPERTY(bool outcomeError READ outcomeError NOTIFY jobChanged)
	// A mount was confirmed this session, after its corruption warning.
	Q_PROPERTY(bool mountWarned READ mountWarned NOTIFY messageChanged)
	// Pieces of images left in staging by uploads stopped for good, as last
	// looked for: [{ path, size }]; `leftoversLooked` once looked.
	Q_PROPERTY(QVariantList leftovers READ leftovers NOTIFY leftoversChanged)
	Q_PROPERTY(bool leftoversLooked READ leftoversLooked NOTIFY leftoversChanged)

public:
	explicit ShadowMountController(AppController *app, QObject *parent = nullptr);
	~ShadowMountController() override;

	static bool built() { return true; }

	bool ps5() const;
	QString state() const { return state_; }
	QString stateText() const { return stateText_; }
	QString consoleName() const;
	QString version() const { return version_; }
	int port() const { return port_; }
	QVariantList games() const { return gamesList_; }
	QVariantList destinations() const;
	QVariantMap settings() const;
	bool busy() const { return busy_; }
	QString message() const { return message_; }
	bool messageError() const { return messageError_; }
	QVariantMap job() const;
	QString outcome() const { return outcome_; }
	bool outcomeError() const { return outcomeError_; }
	bool mountWarned() const { return mountWarned_; }

	// Asks it again: its version, then its games, drives, settings and job.
	Q_INVOKABLE void refresh();
	// Asks it to look for games again, retrying what it gave up on.
	Q_INVOKABLE void scan();
	// Does nothing unless `confirmed`: the window warns first.
	Q_INVOKABLE void mount(const QString &titleId, bool confirmed);
	Q_INVOKABLE void unmount(const QString &titleId);
	// Both do nothing unless `confirmed`: the window asks first.
	Q_INVOKABLE void uninstall(const QString &titleId, bool confirmed);
	Q_INVOKABLE void move(const QString &titleId, const QString &destination, bool confirmed);
	// Cancels the move this app follows, while it still can be.
	Q_INVOKABLE void cancelMove();
	Q_INVOKABLE void dismissOutcome();
	// What sending these files or folders of this PC to `destination` would
	// meet: { problem ("" when none), internal (the console's own drive) }.
	Q_INVOKABLE QVariantMap uploadCheck(const QVariantList &urls, const QString &destination) const;
	// Queues them over FTP into `destination` (the transfers panel shows
	// them). The internal drive also needs `internalConfirmed`.
	Q_INVOKABLE void upload(const QVariantList &urls, const QString &destination, bool internalConfirmed);
	// Looks for them on its drives over FTP; deletes those found, only when
	// `confirmed` (the window asks first), and looks again.
	Q_INVOKABLE void findLeftovers();
	Q_INVOKABLE void removeLeftovers(bool confirmed);
	QVariantList leftovers() const { return leftovers_; }
	bool leftoversLooked() const { return leftoversLooked_; }

	// --selftest-shadowmount: this address and port, taken for a PS5's,
	// without FTP. Its moves are kept under that address.
	void useForSelftest(const QString &address, uint16_t port);
	// And an FTP server on 127.0.0.1 at `port`, for the leftovers.
	void useFtpForSelftest(uint16_t port) { selftestFtpPort_ = port; }

signals:
	void stateChanged();
	void listsChanged();
	void busyChanged();
	void messageChanged();
	void jobChanged();
	void leftoversChanged();

private:
	struct Snapshot
	{
		smp::Probe probe;
		bool listed = false;
		std::vector<smp::Game> games;
		std::vector<smp::Destination> destinations;
		bool settingsRead = false;
		smp::Settings settings;
		bool jobKnown = false;
		smp::Job job;
	};

	std::string address() const;
	smp::Client client() const;
	void setState(const QString &state, const QString &text);
	void setMessage(const QString &text, bool error);
	void setBusy(bool busy);
	void apply(const Snapshot &snapshot);
	void publish();
	const smp::Game *findGame(const QString &titleId) const;
	bool jobRunning() const;
	void setMounted(const QString &titleId, bool mounting);
	// Sends one action on a worker; `done` gets its result on this thread.
	void send(const std::string &route, const std::string &body, std::function<void(const smp::Result &)> done);
	QString describe(const smp::Result &result) const;
	// The console in use changed: what was shown belonged to the other one.
	void consoleChanged();

	// B9: the move being followed, by its job id.
	bool following() const;
	// Asked for, with no answer seen yet (job id 0).
	bool requested() const;
	void loadSavedMove();
	// Into the settings, under `address` (default: its own console's).
	void saveMove(const std::string &address = std::string());
	static std::map<std::string, std::string> record(const smp::SavedMove &move, int port);
	void tick();
	// Where ShadowMountPlus lists the title now (`read`: its list answered).
	struct Listed
	{
		bool read = false;
		std::string path;
	};
	void moveChecked(const smp::MoveCheck &check, const smp::SavedMove &saved, const Listed &listed, int generation);
	QString lostText(const smp::SavedMove &saved, const Listed &listed) const;
	void endMove(const QString &outcome, bool error);

	AppController *app_;
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
	// Cut when the console changes or the window closes: requests stop.
	std::shared_ptr<std::atomic<bool>> cancel_ = std::make_shared<std::atomic<bool>>(false);
	int generation_ = 0;
	std::string lastAddress_;

	QString state_;
	QString stateText_;
	QString version_;
	int port_ = smp::kDefaultPort;
	smp::Version smpVersion_;
	std::vector<smp::Game> games_;
	std::vector<smp::Destination> destinations_;
	bool settingsRead_ = false;
	smp::Settings smpSettings_;
	QVariantList gamesList_;
	bool busy_ = false;
	QString message_;
	bool messageError_ = false;
	bool mountWarned_ = false;
	QVariantList leftovers_;
	bool leftoversLooked_ = false;
	// Lists, or deletes `remove` first: on a worker, over a connection of its own.
	void leftoverWork(const QStringList &remove);

	bool jobKnown_ = false;
	smp::Job job_;
	smp::SavedMove saved_;
	smp::Follow follow_;
	bool checking_ = false;
	QTimer timer_;
	QString outcome_;
	bool outcomeError_ = false;

	QString selftestAddress_;
	uint16_t selftestPort_ = 0;
	uint16_t selftestFtpPort_ = 0;
};

} // namespace orbislink
