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
	bool refused = false; // nothing listens on that port
	bool taken = false;   // something does: with no hello, whether it is NOVA cannot be told
	std::string bridgeVersion; // payload.bridge_version
	// payload.bridge_release, the build that runs ("0.1.0-dev.3", "0.1.0-local"); "" when it is absent or has another form.
	std::string bridgeRelease;
	bool replaceable = false;  // payload.replaceable: a newer release started there takes its place by itself
	std::string provider;      // payload.provider, when it is a string
	std::string version;       // the envelope's protocol version ("1.0")
	std::string detail;        // what happened, for the log and the status panel
	uint16_t port = kNovaBridgePort; // where it was asked
};

// True when `json` is the Bridge's `hello` event: protocol "nova.bridge",
// a 1.x version, type "event", event "hello". Fills `out` with what it says.
bool parseNovaHello(const std::string &json, NovaHello *out);

// Which NOVA runs, in words to show: its release, else its version.
std::string novaRunningName(const NovaHello &hello);

// What a Bridge's bridge_release says (nova-sdk's docs/PROTOCOL.md, §4.3).
enum class NovaReleaseKind
{
	Absent,  // not sent, or not one: with bridge_version 0.1.0, NOVA v0.1.0-dev.2 or earlier
	Local,   // "X.Y.Z-local": a build that is not a release
	Release, // "X.Y.Z" or "X.Y.Z-dev.N"
};
enum class NovaReleaseOrder { Older, Same, Newer, Unknown };
struct NovaReleaseCheck
{
	NovaReleaseKind kind = NovaReleaseKind::Absent;
	NovaReleaseOrder order = NovaReleaseOrder::Unknown; // known only between two releases
};

// The NOVA that runs (its hello's bridgeRelease) against a release's tag ("v0.1.0-dev.3"). To show to the user only: the
// Bridge can say anything there, so permissions, compatibility and security never depend on it (the
// nova_release_only_informs test).
NovaReleaseCheck checkNovaRelease(const std::string &bridgeRelease, const std::string &tag);

// Connects to `host:port`, asks for the WebSocket upgrade to /nova/v1 and
// reads the first frame, which must be the `hello` event. Everything,
// connection included, within `timeoutMs`. Blocks: call it off the GUI thread.
NovaHello probeNovaBridge(const std::string &host, uint16_t port = kNovaBridgePort, int timeoutMs = 1500);

} // namespace orbislink
