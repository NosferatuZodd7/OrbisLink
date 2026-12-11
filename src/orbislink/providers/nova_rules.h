// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The NovaProvider rules of NOVA-SDK's docs/PROVIDER.md (§6.2, §6.4, §6.5),
// for this app's NOVA code until it delegates to the SDK's NovaProvider.
// Plain functions: tested without the SDK (tests/test_providers.cpp).

#include "orbislink/providers/provider_vocabulary.h"

#include <map>
#include <string>
#include <vector>

namespace orbislink::provider {

// §6.2: the ten from the manifest read at login (Bridge capability id → its
// "supported"). status ← system.status, events ← events: absent or not
// supported → Unsupported; supported, with a `tested` list that does not hold
// `bridgeVersion` → Untested; else Supported. "available" and "granted"
// change nothing; the other eight have no NOVA v1 method: Unsupported.
CapabilityMap novaSupport(const std::map<std::string, bool> &manifest, const std::string &bridgeVersion,
	const std::vector<std::string> &tested = {});

// §6.4: the kind of a NOVA error code (the wire's, or the SDK's own
// TRANSPORT_ERROR, CANCELLED, PROTOCOL_ERROR).
ErrorKind novaErrorKind(const std::string &code);

// §6.5: who answered a login. `infoProvider` and `protocolMajor` come from
// system.getInfo, and stay "" and 0 when this pairing may not call it.
struct NovaIdentity
{
	std::string helloProvider;
	std::string infoProvider;
	int protocolMajor = 0;
};
// "" when `now` is the provider `was` recorded (each value compared only when
// both are known); else what changed, in English, for the log and the panel.
std::string novaIdentityChange(const NovaIdentity &was, const NovaIdentity &now);
// The major of "1.0" (1); 0 when it is not a version.
int novaVersionMajor(const std::string &version);

} // namespace orbislink::provider
