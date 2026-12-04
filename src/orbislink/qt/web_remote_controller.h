// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/common/json.h"
#include "orbislink/http/web_remote_server.h"

#include <QObject>
#include <QString>
#include <QTimer>

#include <atomic>
#include <memory>
#include <mutex>

namespace orbislink {

class AppController;

// The phone page in the app: turns WebRemoteServer on and off from the
// settings, shows its address and pairing code, and connects it to the queue.
//
// It only uses what AppController offers to QML (the services' states, the
// queue's rows, addPaths, cancelTask, pause/resume): a phone can do what the
// queue panel does and nothing of the settings, payloads or console files.
//
// The server's threads never touch Qt objects: they read a snapshot this
// object refreshes on the UI thread, and what they ask for is posted to it.
class WebRemoteController : public QObject
{
	Q_OBJECT
	Q_PROPERTY(bool enabled READ enabled NOTIFY changed)
	Q_PROPERTY(bool running READ running NOTIFY changed)
	Q_PROPERTY(QString url READ url NOTIFY changed)
	Q_PROPERTY(QString pairingCode READ pairingCode NOTIFY changed)
	Q_PROPERTY(int deviceCount READ deviceCount NOTIFY devicesChanged)
	Q_PROPERTY(QString incomingDirectory READ incomingDirectory NOTIFY changed)
	Q_PROPERTY(int maxUploadGiB READ maxUploadGiB NOTIFY changed)
	Q_PROPERTY(QString error READ error NOTIFY changed)

public:
	explicit WebRemoteController(AppController *app, QObject *parent = nullptr);
	~WebRemoteController() override;

	bool enabled() const;
	bool running() const { return server_.running(); }
	QString url() const;
	QString pairingCode() const;
	int deviceCount() const { return deviceCount_; }
	QString incomingDirectory() const;
	int maxUploadGiB() const;
	QString error() const { return error_; }

	Q_INVOKABLE void setEnabled(bool on);
	Q_INVOKABLE void rotateCode();
	// Every paired phone has to pair again.
	Q_INVOKABLE void disconnectDevices();
	Q_INVOKABLE void setIncomingDirectory(const QString &path);
	Q_INVOKABLE void setMaxUploadGiB(int gib);
	Q_INVOKABLE void openIncomingFolder() const;

signals:
	void changed();
	void devicesChanged();

private:
	void restart();
	void refreshSnapshot();
	std::string chooseBindAddress() const;
	Json snapshot() const;

	AppController *app_;
	WebRemoteServer server_;
	QTimer snapshotTimer_;
	QString error_;
	int deviceCount_ = 0;
	std::string boundFor_; // the bind address the server was started on

	mutable std::mutex snapshotMutex_;
	Json snapshot_;
	std::atomic<bool> ftpAvailable_ { false };
};

} // namespace orbislink
