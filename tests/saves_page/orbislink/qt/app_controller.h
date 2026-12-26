// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The window's controller as the save vault uses it, and nothing else. Found
// before the real one by test_saves_controller.
#pragma once

#include "orbislink/ftp/ftp_client.h"
#include "orbislink/settings/settings_store.h"

#include <QObject>
#include <QString>

#include <functional>
#include <string>

namespace orbislink {

class AppController : public QObject
{
	Q_OBJECT
public:
	Settings saved;
	uint16_t port = 0;

	const Settings &settings() const { return saved; }
	void updateSettings(const std::function<void(Settings &)> &change)
	{
		change(saved);
		emit settingsChanged();
	}
	bool ftpAnswers(const std::string &) const { return true; }
	FtpClient::Config ftpClientConfigFor(const std::string &) const
	{
		FtpClient::Config config;
		config.host = "127.0.0.1";
		config.port = port;
		config.maxRetries = 1;
		return config;
	}
	bool streamingOn(const QString &) const { return false; }
	bool queueBusy() const { return false; }
	bool queuePaused() const { return false; }
	static bool windowOpen() { return false; }

signals:
	void settingsChanged();
	void statusChanged();
	void ftpReachableChanged();
};

} // namespace orbislink
