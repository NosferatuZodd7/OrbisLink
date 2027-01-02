// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/common/json.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/http/web_remote_server.h"
#include "orbislink/library/phone_library.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

#include <atomic>
#include <functional>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace orbislink {

class AppController;
class GamesController;
class LibraryController;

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
	// The address as a QR code: a PNG, one pixel for each module, with its light
	// border. The pairing code is not in it: a browser keeps the address it opened
	// in its history even when the page takes the code off. Empty while no phone
	// can open the address: this PC on no network, or the address its own only.
	Q_PROPERTY(QString urlCode READ urlCode NOTIFY changed)
	Q_PROPERTY(QString pairingCode READ pairingCode NOTIFY changed)
	Q_PROPERTY(int deviceCount READ deviceCount NOTIFY devicesChanged)
	Q_PROPERTY(QString incomingDirectory READ incomingDirectory NOTIFY changed)
	Q_PROPERTY(int maxUploadGiB READ maxUploadGiB NOTIFY changed)
	// Whether paired phones see and install, or only look at the queue's state.
	Q_PROPERTY(bool libraryAllowed READ libraryAllowed WRITE setLibraryAllowed NOTIFY changed)
	// The folders of this PC the phones see, chosen one by one.
	Q_PROPERTY(QStringList sharedFolders READ sharedFolders NOTIFY changed)
	Q_PROPERTY(QString error READ error NOTIFY changed)

public:
	WebRemoteController(AppController *app, GamesController *games, LibraryController *library, QObject *parent = nullptr);
	~WebRemoteController() override;

	bool enabled() const;
	bool running() const { return server_.running(); }
	// A phone is sending a file to this PC.
	bool receiving() const { return server_.reservedUploadBytes() > 0; }
	QString url() const;
	QString urlCode() const;
	QString pairingCode() const;
	int deviceCount() const { return deviceCount_; }
	QString incomingDirectory() const;
	int maxUploadGiB() const;
	bool libraryAllowed() const;
	QStringList sharedFolders() const;
	QString error() const { return error_; }

	Q_INVOKABLE void setEnabled(bool on);
	Q_INVOKABLE void rotateCode();
	// Every paired phone has to pair again.
	Q_INVOKABLE void disconnectDevices();
	Q_INVOKABLE void setIncomingDirectory(const QString &path);
	// Where the picture of a thing without one is found, by its platform and title ID: asked on
	// the thread that reads the folders. `file` stays empty when there is none; false when it
	// could not be looked for now. Without `cancel`, only what this PC has already.
	using CoverFinder = std::function<bool(const std::string &platform, const std::string &titleId,
		const std::atomic<bool> *cancel, std::string *file)>;
	void setCoverFinder(CoverFinder finder);
	Q_INVOKABLE void setMaxUploadGiB(int gib);
	void setLibraryAllowed(bool on);
	Q_INVOKABLE void openIncomingFolder() const;
	Q_INVOKABLE void addSharedFolder(const QString &path);
	// Out of the list only: nothing in it is touched.
	Q_INVOKABLE void removeSharedFolder(const QString &path);

	// The window's library goes by the same record of the console in use as the
	// phones: what it has, what is on its way there and what may go, so that what
	// was asked for in one place is not sent again from the other.
	// While it `looks` the console is read for it too, also with the phone page off.
	void setWindowLooks(bool looks);
	// The window reads what is installed for its own list too: whole, or null. Read
	// here only when that one was not, and after something was installed.
	void consoleRead(const std::string &address, std::shared_ptr<const std::vector<library::InstalledTitle>> titles,
		int64_t freeBytes);
	std::vector<library::GameParts> gamesOf(const std::vector<library::NamedPackage> &packages);
	std::string refusalOf(const library::InstallPackage &package); // refusalCode(), and "nogame"
	std::string whyNotAgain(const QString &taskId); // a job of the queue, tried again: "" when it may
	void readAgain(); // what the console has, as soon as it can be, whoever looks
	library::PhoneLibrary::Taken take(const std::vector<library::InstallPackage> &packages);
	int64_t room() const { return shared_->library.room(); }
	bool knowsConsole(); // what the one in use has was read

signals:
	void changed();
	void devicesChanged();
	void recordChanged(); // what gamesOf(), refusalOf() or room() say

private:
	void restart();
	void refreshSnapshot();
	void turn(); // twice a second while a phone may ask or the window looks
	void followSettings();
	std::string consoleId() const; // the one in use, as the phones are told
	bool stillOn(const std::string &console) const;
	std::string chooseBindAddress() const; // empty with no network
	void followAddress();
	std::string addressSettings() const;
	Json snapshot() const;
	// What the phones see of the library, told how things are now; then the
	// disk and the console are read again when something may have changed.
	void refreshLibrary(const QVariantList &rows);
	// The jobs as the page shows them: by game, with its name and its picture.
	void describe(const QVariantMap &row, Json *task) const;
	void work();
	void stopReading(); // the console's FTP is given back at once
	bool phoneLooks() const; // or did until a moment ago
	void findCovers(bool online); // of what has none; something else to be read goes first

	AppController *app_;
	GamesController *games_;
	LibraryController *library_;
	// Shared: a file may still be read from the disk after this object is gone.
	struct Shared
	{
		using Afresh = std::shared_ptr<std::atomic<bool>>;
		explicit Shared(library::SharedFolders::DiscReader (*reader)(const Afresh &)) : folders(reader(afresh)) {}
		const Afresh afresh = std::make_shared<std::atomic<bool>>(false); // set as a scan begins
		library::SharedFolders folders;
		library::PhoneLibrary library { folders };
		std::atomic<bool> ftpAvailable { false };
		std::atomic<bool> installsCopies { false }; // the queue installs what it sends over FTP
	};
	std::shared_ptr<Shared> shared_;
	// One thread for both readings, each only when asked for.
	std::thread worker_;
	std::mutex workMutex_;
	std::condition_variable workWake_;
	bool ending_ = false;
	bool scan_ = false;
	bool read_ = false;
	bool covers_ = false; // those that are not on this PC
	bool session_ = false; // no covers are brought during one
	CoverFinder coverFinder_;
	std::string readConsole_; // which one, and how to reach it
	FtpClient::Config readFrom_;
	FtpClient *readClient_ = nullptr; // the one reading now
	std::atomic<bool> cancelScan_ { false }, cancelRead_ { false }, stopCovers_ { false };
	std::atomic<int64_t> askedAtMs_ { 0 }; // when a phone last asked for the state
	// On the interface thread.
	QElapsedTimer scanAge_, readAge_; // since each was last asked for
	std::map<QString, library::InstallPackage> asked_; // the files of AppController::aboutToUpload() that install
	std::vector<std::string> sharedFolders_; // the ones last looked in
	std::string console_;
	bool consoleOn_ = false;
	bool looking_ = false; // a phone
	bool windowLooks_ = false;
	std::pair<uint64_t, int64_t> told_ { 0, -1 }; // of the last recordChanged()
	bool reading_ = false;
	bool scanSoon_ = false; // the folders are others, or a phone has come back
	bool readSoon_ = false; // something may have changed on the console
	bool readNow_ = false;  // asked for: also with nobody looking
	qint64 readWaitMs_ = 0; // before it is read again for that
	std::string idSalt_;
	WebRemoteServer server_;
	QTimer snapshotTimer_, addressTimer_;
	QString error_;
	int deviceCount_ = 0;
	std::string boundFor_; // the bind address the server was started on
	std::string boundBy_; // the settings it was chosen by
	QElapsedTimer out_; // since its network went, with another adapter left
	std::string address_; // the one it would be started on now

	mutable std::mutex snapshotMutex_;
	Json snapshot_;
	std::set<std::string> installs_; // the jobs of the queue that install something
	std::set<std::string> ofOthers_; // those of a console other than the one in use
};

} // namespace orbislink
