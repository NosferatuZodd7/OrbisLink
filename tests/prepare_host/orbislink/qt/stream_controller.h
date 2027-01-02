// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Remote Play as test_prepare_host.cpp plays it, in place of the app's own.

#include <QString>
#include <QVariantList>

#include <string>

namespace orbislink {

class StreamController
{
public:
	QString at, state = QStringLiteral("unknown");
	std::string pin, account;
	bool typedByHand = true;
	int cancelled = 0;

	QString address() const { return at; }
	QString consoleState() const { return state; }
	bool registered() const { return false; }
	bool registering() const { return false; }
	bool holdsConsole() const { return false; }
	QVariantList registrations() const { return {}; }
	void registerConsole(std::string typedPin, std::string accountId, bool typed)
	{
		pin = std::move(typedPin);
		account = std::move(accountId);
		typedByHand = typed;
	}
	void cancelRegistration() { ++cancelled; }
};

} // namespace orbislink
