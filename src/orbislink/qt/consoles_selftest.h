// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

namespace orbislink {

class AppController;

namespace consolesselftest {

// Drives the app from outside, one command a line on stdin (--selftest-consoles): "use <address>", "send <file>" (FTP),
// "install <file>", "retry <title>", "move <address> <new one>", "forget <address>", "quit". Prints what the queue
// and the console in use are each time they change, with how many commands were done. tests/integration/run_consoles.py.
void run(AppController &controller);

} // namespace consolesselftest
} // namespace orbislink
