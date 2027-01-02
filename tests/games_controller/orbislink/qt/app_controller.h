// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The app as the PS1/PS2 converter uses it, and nothing else: what would be sent
// or shown is written down. Found before the real one by test_games_controller.
#pragma once

#include "orbislink/ftp/ftp_client.h"
#include "orbislink/settings/settings_store.h"

#include <QCoreApplication>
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
	QVariantMap moved; // what the console did with each file, and with each send of one
	QStringList forgotten; // whose finished tasks were dropped: a file, or a send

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
		const QString send = QString::number(sent.size());
		moved[send] = QVariantMap { { "stage", "sending" }, { "waiting", true }, { "taskId", send }, { "send", send } };
		return send;
	}
	// How that send goes now: also what is said of its file, as the newest.
	void says(const QString &send, const char *stage)
	{
		const QVariantMap said { { "stage", stage }, { "taskId", send }, { "send", send } };
		moved[send] = moved[sent.at(send.toInt() - 1)] = said;
		emit transfersChanged();
		QCoreApplication::processEvents();
	}
	QVariantMap transfers() const { return moved; }
	QVariantMap transferOfTask(const QString &id) const { return moved.value(id).toMap(); }
	static QString transferKey(const QString &path) { return path; }
	void removeFinishedTasksOf(const QString &path) { forgotten << path; }
	void removeFinishedSend(const QString &send)
	{
		forgotten << send;
		const QString file = sent.value(send.toInt() - 1);
		moved.remove(send);
		if(moved.value(file).toMap().value("send") != send)
			return;
		moved.remove(file); // the newest of its others, if any, is what is said of it now
		for(int i = 0; i < sent.size(); ++i)
			if(const QString other = QString::number(i + 1); sent.at(i) == file && moved.contains(other))
				moved[file] = moved.value(other);
		emit transfersChanged();
	}
	void setStatusMessage(const QString &) {}

signals:
	void settingsChanged();
	void transfersChanged();
	void showPanel(const QString &which);
	void notify(const QString &title, const QString &message, bool error);
	void jobFinished(const QString &title, const QString &message, bool error);
};

} // namespace orbislink
