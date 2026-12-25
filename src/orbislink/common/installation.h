// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <string>

namespace orbislink {

// 8 random hex characters for this installation of OrbisLink. What the app puts
// on a console under a temporary name carries them, so that two apps at work on
// one console never write, delete or finish each other's files. They say nothing
// of the person or the computer.
std::string installationId();

// Keeps them in <directory>/installation-id from now on, and takes those already
// there. Without it (the command line) each run has its own.
void keepInstallationId(const std::string &directory);

// Where the app keeps them: local data, which no roaming profile copies to
// another computer, and not the settings, which people do copy.
std::string installationDirectory();

bool isInstallationId(const std::string &text);

} // namespace orbislink
