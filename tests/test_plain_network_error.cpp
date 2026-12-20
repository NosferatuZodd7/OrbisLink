// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The common network failures, as libcurl and the stores word them, said as
// what to check (translate_message.h); anything else gets the general line.

#include "orbislink/qt/translate_message.h"
#include "test_support.h"

using namespace orbislink;

ORBISLINK_TEST(plain_network_error_words)
{
	const QString general = QStringLiteral("Check this PC's internet connection, then try again.");
	CHECK(plainNetworkError(QStringLiteral("Couldn't resolve host name")).contains(QStringLiteral("name could not be found")));
	CHECK(plainNetworkError(QStringLiteral("homebrew.page: Timeout was reached")).contains(QStringLiteral("too long")));
	CHECK(plainNetworkError(QStringLiteral("SSL connect error")).contains(QStringLiteral("date and time")));
	CHECK(plainNetworkError(QStringLiteral("Failure when receiving data from the peer")).contains(QStringLiteral("cut")));
	CHECK(plainNetworkError(QStringLiteral("it answered HTTP 503")).contains(QStringLiteral("answered with an error")));
	CHECK(plainNetworkError(QStringLiteral("Couldn't connect to server")) == general);
	CHECK(plainNetworkError(QString()) == general);
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	return orbislink_test::runAll();
}
