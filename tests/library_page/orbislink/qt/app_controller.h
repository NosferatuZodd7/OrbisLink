// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The app as the library and its copies to this PC use it, and nothing else. Found before the real one by
// test_library_controller.
#pragma once

#include "orbislink/ftp/ftp_client.h"
#include "orbislink/library/activity_keeper.h"
#include "orbislink/settings/settings_store.h"

#include <QObject>
#include <QStringList>
#include <QVariantMap>

#include <functional>
#include <map>
#include <memory>
#include <string>

namespace orbislink {

namespace provider {
class ProviderRouter;
}

class AppController : public QObject
{
	Q_OBJECT
public:
	Settings saved;
	// How each console is reached, by its address as the app keeps it; its name in the list is "id-" and that.
	std::map<std::string, FtpClient::Config> consoles_;
	QStringList ended; // "title: message" of each jobFinished

	const Settings &settings() const { return saved; }
	std::string consoleInUse() const { return "id-" + saved.consoleAddress; }
	std::string consoleAt(const std::string &address) const { return "id-" + address; }
	std::string addressOf(const std::string &console) const { return console.substr(3); }
	FtpClient::Config ftpClientConfigFor(const std::string &address) const { return consoles_.at(address); }
	FtpClient::Config ftpCopyConfigFor(const std::string &address) const { return consoles_.at(address); }
	bool canUseFtp() const { return true; }
	QVariantMap transfers() const { return {}; }
	QVariantList consoles() const { return {}; }
	QString defaultDownloadDirectory() const { return {}; }
	bool queueBusy() const { return false; }
	std::shared_ptr<library::ActivityKeeper> activityAt(const std::string &) const { return nullptr; }
	static QString otherIsAtIt(const library::ActivityJob &) { return {}; }
	void installOn(const std::string &, const QStringList &) {}
	static bool windowOpen() { return false; }
	void addPaths(const QStringList &, int) {}
	void selectConsole(const QString &) {}
	void installFromConsole(const QString &) {}
	bool installsFromConsole() const { return false; }
	std::shared_ptr<provider::ProviderRouter> installerRouter() const { return nullptr; }
	void noteShadowMountAnswer(const std::string &, bool) {}

signals:
	void settingsChanged();
	void transfersChanged();
	void showPanel(const QString &which);
	void notify(const QString &title, const QString &message, bool error);
	void jobFinished(const QString &title, const QString &message, bool error);
	void consoleJobEnded(const QString &address, bool installed);
};

} // namespace orbislink
