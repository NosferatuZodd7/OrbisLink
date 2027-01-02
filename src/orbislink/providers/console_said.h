// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the console at an address gave away of being a PS4 or a PS5, and from it the one rule for port 9090: nexHEN installs
// there on a PS5, and on a PS4 a payload loader runs whatever bytes come. Every request to that port asks here first
// (ProviderTarget::askedPort, ConsoleManager::checkNow). From any thread.

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace orbislink::provider {

struct ConsoleSaid
{
	std::string kind;  // "ps4", "ps5", or "" while nothing says it
	bool sure = false; // from what answers there now; otherwise from GoldHEN's folder, which may be a copy
	std::string hostId; // the one that came with Remote Play's answer, if any
};

// Remote Play's own answer, and the host-id in it.
void consoleAnswered(const std::string &host, bool ps5, const std::string &hostId = {});
// Its FTP was looked at: its greeting, "" for none. GoldHEN runs on a PS4 only.
void consoleGreeted(const std::string &host, const std::string &greeting);
// The jailbreaks' folders read in its /data.
void consoleHasFolders(const std::string &host, const std::vector<std::string> &folders);
// The enablers its NOVA sees running there now (NOVA-SDK's PROTOCOL.md 10.9), by the names the app shows; none when it does not
// say. Told again for as long as NOVA is asked: a word older than `goodForMs` is forgotten.
void consoleRuns(const std::string &host, const std::vector<std::string> &enablers, int64_t goodForMs = 90000);
std::vector<std::string> enablersThatRun(const std::string &host);
// The consoles saved as a PS5 from their own answer to Remote Play, by host: all of them, in place of the ones told before.
// There GoldHEN's folder alone says nothing, and no first look at its FTP is waited for.
void consolesSavedAsPs5(const std::set<std::string> &hosts);
// Another console is meant at that address from now on.
void forgetConsoleSaid(const std::string &host);

// What is known by now; asks nothing.
ConsoleSaid consoleSaid(const std::string &host);

// How Remote Play is asked: "ps4", "ps5" or "" for no answer, in a bounded time. None in a build without it.
void setAskConsoleKind(std::function<std::string(const std::string &host)> ask);

// Whether 9090 may be asked on a console saved as a PS5: not where GoldHEN was seen or the console says it is a PS4, nor
// before its FTP was looked at (but see consolesSavedAsPs5). With no word from the console, what the person said stands.
// Waits for Remote Play's answer when the last one is old: two seconds at most, and a console that never answers is asked
// once a minute.
bool takesPs5Port(const std::string &host);

} // namespace orbislink::provider
