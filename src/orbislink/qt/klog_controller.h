// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/net/klog_client.h"
#include "orbislink/qt/lifeline.h"

#include <QAbstractListModel>
#include <QObject>
#include <QString>
#include <QUrl>

#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace orbislink {

class AppController;

// The lines of the console's kernel log as the log window shows them: all
// the lines kept, or only those holding the search text. Reads straight from
// the controller's KlogBuffer; the controller tells it what changed.
class KlogModel : public QAbstractListModel
{
	Q_OBJECT

public:
	enum Roles {
		TextRole = Qt::UserRole + 1,
		// The line holds the search text (to tint it).
		MatchRole,
		// The line is part of the selection (to copy it).
		SelectedRole,
	};

	explicit KlogModel(KlogBuffer *buffer, QObject *parent = nullptr);

	int rowCount(const QModelIndex &parent = QModelIndex()) const override;
	QVariant data(const QModelIndex &index, int role) const override;
	QHash<int, QByteArray> roleNames() const override;

	// Adds lines to the buffer, dropping the oldest beyond its limit, with
	// the right row signals.
	void append(std::vector<std::string> &&lines);
	void clear();
	// What to look for, and whether only the lines holding it are shown.
	void setSearch(const QString &search, bool filterOnly);
	bool matches(const std::string &line) const;
	int matchCount() const { return matchCount_; }
	QString lineAt(int row) const;

	// Selects the line at `row`, or extends the selection to it.
	void select(int row, bool extend);
	void selectNone();
	bool hasSelection() const { return selection_; }
	// The selected lines on screen, one per line of text.
	QString selectedText() const;

	// The row after (or before) `row` whose line holds the search text,
	// going round; -1 when none does.
	int nextMatch(int row, bool forward) const;

private:
	uint64_t seqAt(int row) const;
	const std::string &textOf(uint64_t seq) const;
	void rebuild();

	KlogBuffer *buffer_;
	QString search_;
	bool filterOnly_ = false;
	// With the filter on: the lines shown, by sequence number.
	std::deque<uint64_t> visible_;
	int matchCount_ = 0;
	bool selection_ = false;
	uint64_t anchor_ = 0;
	uint64_t cursor_ = 0;
};

// The console's kernel log, live, for QML (`klog`): a connection to the
// klog server of the console in use (klogsrv, GoldHEN or nexHEN on 3232,
// etaHEN on 9081), kept on a thread of its own and tried again with growing waits
// while it is wanted. It stops by itself when another console is chosen.
// The lines go to a buffer of at most 20 000; paused, they wait aside
// (bounded the same way) and the view stays still.
class KlogController : public QObject
{
	Q_OBJECT
	Q_PROPERTY(orbislink::KlogModel *lines READ lines CONSTANT)
	// "idle", "connecting", "connected" or "waiting" (to try again).
	Q_PROPERTY(QString state READ state NOTIFY stateChanged)
	// What is going on, in a sentence; and what to do about it, if anything.
	Q_PROPERTY(QString status READ status NOTIFY stateChanged)
	Q_PROPERTY(QString hint READ hint NOTIFY stateChanged)
	// The user wants it connected (and it reconnects by itself).
	Q_PROPERTY(bool active READ active NOTIFY stateChanged)
	Q_PROPERTY(int port READ port WRITE setPort NOTIFY portChanged)
	Q_PROPERTY(int defaultPort READ defaultPort CONSTANT)
	Q_PROPERTY(int etaHenPort READ etaHenPort CONSTANT)
	// The console the log comes from (the one connected, else the one in use).
	Q_PROPERTY(QString address READ address NOTIFY stateChanged)
	// It is a PS5 with a firmware the klogsrv payload does not start on.
	Q_PROPERTY(bool klogsrvTooOld READ klogsrvTooOld NOTIFY stateChanged)
	Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY pausedChanged)
	// Lines received while paused, not shown yet.
	Q_PROPERTY(int waitingLines READ waitingLines NOTIFY countsChanged)
	Q_PROPERTY(int lineCount READ lineCount NOTIFY countsChanged)
	// Lines dropped to stay within the limit, since the last Clear.
	Q_PROPERTY(qint64 droppedLines READ droppedLines NOTIFY countsChanged)
	Q_PROPERTY(int maxLines READ maxLines CONSTANT)
	Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY searchChanged)
	Q_PROPERTY(bool filterOnly READ filterOnly WRITE setFilterOnly NOTIFY searchChanged)
	Q_PROPERTY(int matchCount READ matchCount NOTIFY countsChanged)
	Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)

public:
	explicit KlogController(AppController *app, QObject *parent = nullptr);
	~KlogController() override;

	KlogModel *lines() { return &model_; }
	QString state() const { return state_; }
	QString status() const { return status_; }
	QString hint() const { return hint_; }
	bool active() const { return active_; }
	int port() const { return port_; }
	void setPort(int port);
	int defaultPort() const { return kKlogDefaultPort; }
	int etaHenPort() const { return kKlogEtaHenPort; }
	QString address() const;
	bool klogsrvTooOld() const;
	bool paused() const { return paused_; }
	void setPaused(bool paused);
	int waitingLines() const { return static_cast<int>(held_.size()); }
	int lineCount() const { return static_cast<int>(buffer_.size()); }
	qint64 droppedLines() const { return static_cast<qint64>(buffer_.dropped() + heldDropped_); }
	int maxLines() const { return static_cast<int>(buffer_.maxLines()); }
	QString search() const { return search_; }
	void setSearch(const QString &search);
	bool filterOnly() const { return filterOnly_; }
	void setFilterOnly(bool only);
	int matchCount() const { return model_.matchCount(); }
	bool hasSelection() const { return model_.hasSelection(); }

	// Connects to the console in use (and keeps trying while it fails).
	Q_INVOKABLE void start();
	Q_INVOKABLE void stop();
	// Empties the view and the lines waiting.
	Q_INVOKABLE void clear();
	Q_INVOKABLE void select(int row, bool extend);
	Q_INVOKABLE void selectNone();
	Q_INVOKABLE int nextMatch(int row, bool forward) const;
	Q_INVOKABLE void copySelection() const;
	// Every line kept (the ones waiting while paused too), whatever the filter.
	Q_INVOKABLE void copyAll() const;
	// Writes every line kept to a text file. Empty on success, else what
	// went wrong.
	Q_INVOKABLE QString exportTo(const QUrl &file) const;
	// Where an export goes unless the user says otherwise: a dated file in Documents.
	Q_INVOKABLE QUrl suggestedFile() const;
	// A file URL as a path to show.
	Q_INVOKABLE QString localPath(const QUrl &file) const;

signals:
	void stateChanged();
	void portChanged();
	void pausedChanged();
	void countsChanged();
	void searchChanged();
	void selectionChanged();
	// New lines are on screen (to follow the tail).
	void appended();

private:
	void onState(unsigned generation, KlogClient::State state, KlogClient::Reason reason, int retryInMs,
		const QString &detail);
	void drain(unsigned generation);
	void show(std::vector<std::string> &&lines);
	void halt(const QString &why);
	QString allText() const;

	AppController *app_;
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
	KlogBuffer buffer_;
	KlogModel model_;
	std::unique_ptr<KlogClient> client_;
	// Each start() gets a new number: what an earlier connection still had
	// on its way is dropped.
	unsigned generation_ = 0;
	// Lines from the client's thread, picked up on this one (drain()). Tagged
	// with the generation, so a pickup posted for a connection replaced since
	// takes nothing and the new one's lines get a pickup of their own.
	KlogInbox incoming_;
	// Lines received while paused (at most the buffer's limit).
	std::deque<std::string> held_;
	uint64_t heldDropped_ = 0;

	QString state_ = QStringLiteral("idle");
	QString status_;
	QString hint_;
	bool active_ = false;
	int port_ = kKlogDefaultPort;
	QString connectedAddress_;
	bool paused_ = false;
	QString search_;
	bool filterOnly_ = false;
};

} // namespace orbislink
