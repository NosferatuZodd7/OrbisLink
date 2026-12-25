// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/common/json.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/http/web_remote_server.h"
#include "orbislink/library/phone_library.h"

#include <QElapsedTimer>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace orbislink {

class AppController;
class GamesController;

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
	// The folders of this PC the phones see, chosen one by one.
	Q_PROPERTY(QStringList sharedFolders READ sharedFolders NOTIFY changed)
	Q_PROPERTY(QString error READ error NOTIFY changed)

public:
	WebRemoteController(AppController *app, GamesController *games, QObject *parent = nullptr);
	~WebRemoteController() override;

	bool enabled() const;
	bool running() const { return server_.running(); }
	QString url() const;
	QString pairingCode() const;
	int deviceCount() const { return deviceCount_; }
	QString incomingDirectory() const;
	int maxUploadGiB() const;
	QStringList sharedFolders() const;
	QString error() const { return error_; }

	Q_INVOKABLE void setEnabled(bool on);
	Q_INVOKABLE void rotateCode();
	// Every paired phone has to pair again.
	Q_INVOKABLE void disconnectDevices();
	Q_INVOKABLE void setIncomingDirectory(const QString &path);
	Q_INVOKABLE void setMaxUploadGiB(int gib);
	Q_INVOKABLE void openIncomingFolder() const;
	Q_INVOKABLE void addSharedFolder(const QString &path);
	// Out of the list only: nothing in it is touched.
	Q_INVOKABLE void removeSharedFolder(const QString &path);

signals:
	void changed();
	void devicesChanged();

private:
	void restart();
	void refreshSnapshot();
	std::string chooseBindAddress() const;
	Json snapshot() const;
	// What the phones see of the library, told how things are now; then the
	// disk and the console are read again when something may have changed.
	void refreshLibrary(const QVariantList &rows);
	// The jobs as the page shows them: by game, with its name and its picture.
	void describe(const QVariantMap &row, Json *task) const;
	void work();

	AppController *app_;
	GamesController *games_;
	// Shared: a cover may still be read from the disk after this object is gone.
	struct Shared
	{
		explicit Shared(library::SharedFolders::DiscReader discs) : folders(std::move(discs)) {}
		library::SharedFolders folders;
		library::PhoneLibrary library { folders };
	};
	std::shared_ptr<Shared> shared_;
	// One thread for both readings, each only when asked for.
	std::thread worker_;
	std::mutex workMutex_;
	std::condition_variable workWake_;
	bool ending_ = false;
	bool scan_ = false;
	bool read_ = false;
	std::string readConsole_; // which one, and how to reach it
	FtpClient::Config readFrom_;
	std::atomic<bool> cancelWork_ { false };
	// On the interface thread: when each was last asked for, and what for.
	QElapsedTimer scanAge_, readAge_;
	std::vector<std::string> sharedFolders_;
	std::string console_;
	int devicesSeen_ = 0;
	bool reading_ = false;
	QSet<QString> readAfter_; // the installs that had ended when the console was last read
	std::string idSalt_;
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
