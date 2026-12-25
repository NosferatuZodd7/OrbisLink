// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/library/console_leftovers.h"
#include "orbislink/qt/lifeline.h"

#include <QObject>
#include <QString>
#include <QVariantList>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

namespace orbislink {

class AppController;

// What OrbisLink left on the console in use (library/console_leftovers.h), for
// QML (`leftovers`, Settings › Storage): listed when asked, and deleted one by
// one, each confirmed. One action at a time, on a thread and an FTP connection
// of its own.
class LeftoversController : public QObject
{
	Q_OBJECT
	// [{ path, name, size, row (whose it is, its size and its date), question }]
	Q_PROPERTY(QVariantList items READ items NOTIFY changed)
	Q_PROPERTY(QString total READ total NOTIFY changed)
	Q_PROPERTY(bool scanned READ scanned NOTIFY changed)
	Q_PROPERTY(bool busy READ busy NOTIFY changed)
	// How the last action went, and whether it failed.
	Q_PROPERTY(QString message READ message NOTIFY changed)
	Q_PROPERTY(bool messageIsError READ messageIsError NOTIFY changed)

public:
	explicit LeftoversController(AppController *app, QObject *parent = nullptr);
	~LeftoversController() override;

	QVariantList items() const { return items_; }
	QString total() const;
	bool scanned() const { return scanned_; }
	bool busy() const { return busy_; }
	QString message() const { return message_; }
	bool messageIsError() const { return error_; }

	Q_INVOKABLE void refresh();
	// Refused without `confirmed`, and for a path that is not in the list.
	Q_INVOKABLE void remove(const QString &path, bool confirmed);
	// The store is putting an app in, or taking one out.
	void setStoreBusy(bool busy) { storeBusy_ = busy; }

signals:
	void changed();

private:
	using Job = std::function<QString(FtpClient &ftp, const library::LeftoverWork &work, bool *error)>;
	void run(Job job);
	void drop();

	AppController *app_;
	LifelinePtr lifeline_ = std::make_shared<Lifeline>(this);
	std::vector<library::ConsoleLeftover> found_;
	QVariantList items_;
	QString address_; // the console the list is of
	bool scanned_ = false;
	bool busy_ = false;
	QString message_;
	bool error_ = false;
	std::thread worker_;
	std::atomic<bool> storeBusy_ { false };
	// Another console in use: what runs still is of the one before.
	std::shared_ptr<std::atomic<bool>> stopping_ = std::make_shared<std::atomic<bool>>(false);
};

} // namespace orbislink
