// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/common/util.h"
#include "orbislink/nova/nova_link.h"
#include "orbislink/qt/prepare_controller.h"

#include <vector>

namespace orbislink {

// shortcut: what NOVA-SDK, chiaki and the system's sockets copied while they worked is theirs to free, not wiped here; until
// they wipe it themselves.
struct PrepareController::Secrets
{
	std::vector<NovaRemotePlayUser> users;
	NovaRegistrationPin pin;
	~Secrets() { wipe(); }
	void wipe()
	{
		for(NovaRemotePlayUser &user : users)
			wipeText(&user.accountId);
		wipeText(&pin.pin);
	}
};

} // namespace orbislink
