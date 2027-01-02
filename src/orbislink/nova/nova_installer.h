// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/installer/installer_backend.h"
#include "orbislink/nova/nova_credentials.h"
#include "orbislink/nova/nova_link.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace orbislink {

// The queue of installs that NOVA keeps on a console (PROTOCOL.md §10.12), as the app's own queue uses an installer. It takes
// only packages that are on the console already, in one of two folders, and goes on with them with no app connected.
// provider::setNovaInstaller() gives it to the providers. `credential` is asked before each connection. Thread-safe.
// shortcut: one install at a time, each asked for once the one before ended, so "after" is not used: an update never goes
// ahead of its game, but with the app closed only the one under way goes on.
std::shared_ptr<IInstallerBackend> makeNovaInstaller(const std::string &host, uint16_t port,
	std::function<NovaDeviceCredential()> credential, const provider::NovaIdentity &known);

// Why an entry of that queue failed, in words (English, marked for translation).
std::string novaInstallProblem(const NovaInstall &install);

} // namespace orbislink
