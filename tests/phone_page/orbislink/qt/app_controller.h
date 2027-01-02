// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The window's controllers as the phone page uses them, and nothing else: what
// it asks of them is written down instead of done. Found before the real ones
// by test_phone_page_controller.
#pragma once

#include "orbislink/ftp/ftp_client.h"
#include "orbislink/settings/settings_store.h"

#include <QObject>
#include <QStringList>
#include <QVariantList>

#include <functional>
#include <string>

namespace orbislink {

class QueueModel : public QObject
{
	Q_OBJECT
public:
	QVariantList list;
	QVariantList rows() const { return list; }
signals:
	void countChanged();
};

class AppController : public QObject
{
	Q_OBJECT
public:
	Settings saved;
	QueueModel tasks;
	QStringList did;
	bool playing = false, away = false;
	QStringList ofAnotherConsole; // jobs
	QStringList asksAbout; // files

	const Settings &settings() const { return saved; }
	void updateSettings(const std::function<void(Settings &)> &change)
	{
		change(saved);
		emit settingsChanged();
	}
	std::string activeConsoleType() const { return "ps4"; }
	bool consoleAway() const { return away; }
	bool canUseFtp() const { return true; }
	bool streaming() const { return playing; }
	FtpClient::Config ftpClientConfigFor(const std::string &) const
	{
		FtpClient::Config config;
		config.host = "127.0.0.1";
		config.port = 9; // nobody there
		config.maxRetries = 1;
		return config;
	}
	void addPaths(const QStringList &paths, int mode, const QString &directory = QString())
	{
		for(const QString &path : paths)
			did << (mode == 0 ? "install " : "copy ") + path.section('/', -1) + directory;
	}
	bool isOfAnotherConsole(const QString &taskId) const { return ofAnotherConsole.contains(taskId); }
	QStringList aboutToUpload() const { return asksAbout; }
	bool queuePaused() const { return false; }
	void pauseQueue() { did << "pause"; }
	void resumeQueue() { did << "resume"; }
	void clearFinishedTasks() { did << "clear"; }
	void cancelTask(const QString &id) { did << "cancel " + id; }
	void retryTask(const QString &id) { did << "retry " + id; }
	void openLocalFolder(const QString &) {}
	QueueModel *queue() { return &tasks; }
	QString consoleName() const { return "Test"; }
	QString consoleAddress() const { return QString::fromStdString(saved.consoleAddress); }
	QString remotePlayState() const { return QString(); }
	QString remotePlayHint() const { return QString(); }
	QString ftpState() const { return QString(); }
	QString ftpHint() const { return QString(); }
	QString installerState() const { return QString(); }
	QString installerHint() const { return QString(); }
	QString statusMessage() const { return QString(); }
	QString pauseReason() const { return QString(); }
	bool waitingForInstaller() const { return false; }

signals:
	void settingsChanged();
	void jobFinished(const QString &title, const QString &detail, bool failed);
	void consoleJobEnded(const QString &address, bool installed);
};

} // namespace orbislink
