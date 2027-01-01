// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The app as the PS1/PS2 converter uses it, and nothing else: what would be sent
// or shown is written down. Found before the real one by test_games_controller.
#pragma once

#include "orbislink/ftp/ftp_client.h"
#include "orbislink/settings/settings_store.h"

#include <QObject>
#include <QStringList>
#include <QVariantMap>

#include <functional>
#include <string>

namespace orbislink {

class AppController : public QObject
{
	Q_OBJECT
public:
	Settings saved;
	QStringList sent;
	FtpClient::Config ftp;
	QVariantMap moved; // what the console did with each file

	const Settings &settings() const { return saved; }
	void updateSettings(const std::function<void(Settings &)> &change)
	{
		change(saved);
		emit settingsChanged();
	}
	std::string consoleInUse() const { return "console"; }
	bool mayGoOnHere(const std::string &, const QString &) const { return true; }
	FtpClient::Config ftpClientConfigFor(const std::string &) const { return ftp; }
	void addPaths(const QStringList &paths, int) { sent << paths; }
	void sendTo(const QString &path, const QString &, bool, const std::string &) { sent << path; }
	QVariantMap transfers() const { return moved; }
	static QString transferKey(const QString &path) { return path; }
	void removeFinishedTasksOf(const QString &) {}
	void setStatusMessage(const QString &) {}

signals:
	void settingsChanged();
	void transfersChanged();
	void showPanel(const QString &which);
	void notify(const QString &title, const QString &message, bool error);
	void jobFinished(const QString &title, const QString &message, bool error);
};

} // namespace orbislink
