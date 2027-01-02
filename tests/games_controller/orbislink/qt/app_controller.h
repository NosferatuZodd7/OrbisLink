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
	QStringList forgotten; // whose finished tasks were dropped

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
	QString refuses; // what the queue says of a file it does not take
	QString sendTo(const QString &path, const QString &, bool, const std::string &, QString *why = nullptr)
	{
		if(why)
			*why = refuses;
		if(!refuses.isEmpty())
			return {};
		sent << path;
		return QString::number(sent.size());
	}
	QVariantMap transfers() const { return moved; }
	QVariantMap transferOfTask(const QString &id) const { return moved.value(id).toMap(); }
	static QString transferKey(const QString &path) { return path; }
	void removeFinishedTasksOf(const QString &path) { forgotten << path; }
	void setStatusMessage(const QString &) {}

signals:
	void settingsChanged();
	void transfersChanged();
	void showPanel(const QString &which);
	void notify(const QString &title, const QString &message, bool error);
	void jobFinished(const QString &title, const QString &message, bool error);
};

} // namespace orbislink
