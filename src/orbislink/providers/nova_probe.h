// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

namespace orbislink {

// The NOVA Bridge's default port and WebSocket path (nova-sdk's
// docs/PROTOCOL.md, §1).
constexpr uint16_t kNovaBridgePort = 7710;
constexpr const char *kNovaBridgePath = "/nova/v1";

// What a NOVA Bridge said when it was asked, read-only: nothing is sent
// after the WebSocket upgrade (no pairing, no login).
struct NovaHello
{
	bool found = false;
	std::string bridgeVersion; // payload.bridge_version
	std::string provider;      // payload.provider, when it is a string
	std::string version;       // the envelope's protocol version ("1.0")
	std::string detail;        // what happened, for the log and the status panel
	uint16_t port = kNovaBridgePort; // where it was asked
};

// True when `json` is the Bridge's `hello` event: protocol "nova.bridge",
// a 1.x version, type "event", event "hello". Fills `out` with what it says.
bool parseNovaHello(const std::string &json, NovaHello *out);

// Connects to `host:port`, asks for the WebSocket upgrade to /nova/v1 and
// reads the first frame, which must be the `hello` event. Everything,
// connection included, within `timeoutMs`. Blocks: call it off the GUI thread.
NovaHello probeNovaBridge(const std::string &host, uint16_t port = kNovaBridgePort, int timeoutMs = 1500);

} // namespace orbislink
