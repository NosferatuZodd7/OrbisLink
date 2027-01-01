// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <chiaki/log.h>

#include <cstdint>
#include <string>

namespace orbislink {

// Forwards chiaki-lib's log to the OrbisLink log, so there is a single
// file to read when something goes wrong.
ChiakiLog *chiakiLog();

// Turns chiaki's debug messages on or off (there are many).
void setChiakiVerbose(bool verbose);

// How the console took a registration or a session request that failed.
struct ConsoleReply
{
	// Something at its address is on: it took the connection, or refused the search.
	bool reached = false;
	bool answered = false;
	// Why it refused ("RP-Application-Reason", e.g. 0x80108b02), or 0 if it gave none.
	uint32_t reason = 0;
	// The reason as a text's end: " (0x80108B12)", or nothing.
	std::string code() const;
};

// chiaki only writes it to the log, so that is where it is taken from: what was
// logged on this thread since the last call. Each session and each registration
// asks, and says that it ended, on a thread of its own (session.c, regist.c), so
// called from their callbacks this is never another one's.
ConsoleReply takeConsoleReply();

// chiaki writes to its connections without MSG_NOSIGNAL: on Linux, a console
// that drops one would end the whole app. Called before chiaki connects.
void surviveDroppedConnections();

} // namespace orbislink
