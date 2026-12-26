// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/net/console_locator.h"

#include <string>
#include <vector>

namespace orbislink {

class AppController;
class LibraryController;
class StoreController;

namespace consolesselftest {

// Drives the app from outside, one command a line on stdin (--selftest-consoles): "use <address>", "send <file>" (FTP),
// "install <file>", "retry <title>", "move <address> <new one>", "forget <address>",
// "copy <address> <its size> <a file of the console in use> <folder here>" (to install on the one at that address), "go-on <title>"
// (a copy cut short), "pause" and "resume" (the queues), "theme <name>" and "room <connections>" (settings), "store" (read again) and "get <title ID>" (from a store), "quit". Prints what the queue
// and the console in use are each time they change, with how many commands were done. tests/integration/run_consoles.py.
void run(AppController &controller, LibraryController &library, StoreController &store);

// In place of Remote Play's discovery: which console answers where, from who-answers.json in the settings folder
// ({"<address>": "<host-id>"}), which the test writes.
std::string whoAnswers(const std::string &address);
std::vector<Sighting> everyoneWhoAnswers();

} // namespace consolesselftest
} // namespace orbislink
