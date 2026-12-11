# NOVA integration and the provider layer

OrbisLink talks to consoles running different homebrew environments
(GoldHEN, etaHEN, nexHEN, and later the NOVA Bridge). This page describes the
first increment of the provider layer: how the environment is told apart,
what is verified, and what is still to come.

The NOVA Bridge wire format is defined in nova-sdk's `docs/PROTOCOL.md`
(single source of truth); nothing of it is copied here beyond what the
detection reads.

## Provider model (`src/orbislink/providers/`)

| Type | What it is |
|---|---|
| `ProviderId` | `nova`, `goldhen`, `etahen`, `nexhen`, `generic` |
| `ProviderInfo` | id, display name, version (only when something said it), and *how* it was detected |
| `Capability` | id, status, port (when known), reason |
| `CapabilityStatus` | `available` (checked, it answered), `unavailable` (the environment has it, it did not answer or is not usable yet), `unsupported` (this environment does not offer it), `unchecked` (known to exist, but the status check does not knock on it) |
| `CapabilityManifest` | the list of capabilities |
| `CapabilityResult` | what `IHenProvider::require(id)` returns: `Ok` only when the manifest has it available; otherwise `Unsupported`, `Unavailable` or `Unchecked` with the reason. Never a success the environment did not show. |
| `IHenProvider` | `info()`, `capabilities()`, `require()` |
| `ProviderFacts` | the only input of detection: what the existing checks found |
| `detectProvider(facts)` | picks the adapter |

Capability ids in this increment: `ftp`, `rpi_install`, `etahen_dpi_install`,
`nexhen_install`, `klog`, `elf_loader`, `nova_bridge`, `nova_pairing`.

Adapters: GoldHEN, etaHEN, nexHEN, generic (unknown) and NOVA. The NOVA
adapter wraps the adapter of the environment it runs on: that environment's
services (FTP, installer, ports) stay as found, and the Bridge's own rows are
added on top.

## Detection

Detection reuses the existing checks (`ConsoleManager::checkNow()` every
10 s on its own thread, and the FTP folder listing that already tells
GoldHEN and etaHEN apart). The only new network traffic is the NOVA probe.

| Environment | Told apart by |
|---|---|
| NOVA Bridge | a TCP connection to port 7710, a WebSocket upgrade to `/nova/v1`, and a first frame that is the `hello` event (`"protocol":"nova.bridge"`, version `1.x`, `"type":"event"`, `"event":"hello"`). Read-only: nothing is sent after the upgrade except a close frame; no pairing, no login. Time-boxed to 1.5 s, run on the console manager's thread beside the other checks, at most once a minute (and again when the address changes). `Sec-WebSocket-Accept` is not verified (the core has no SHA-1); the hello's content is what identifies the Bridge. |
| nexHEN | its package server on the installer port: `GET /state` answers with its queue (`{"items":[…]}`), and a GET on any other route is refused with 405 (which is what `GET /api/is_exists` gets). Its other services (klogsrv 3232, ftpsrv 2121, websrv 8080) are shared with other payloads, so they are not used to tell it apart. |
| etaHEN | its FTP greeting, its `/data/etaHEN` folder over FTP, or its DPI v2 installer |
| GoldHEN | its FTP greeting or its `/data/GoldHEN` folder over FTP |
| Unknown | anything else; an `ftpsrv` greeting alone does not say which enabler runs it |

Ports in the manifest come from what the code already uses: klog 3232
(GoldHEN, klogsrv) or 9081 (etaHEN), payload loader 9090 (GoldHEN's
BinLoader) or 9021 (PS5 ELF loader). They are `unchecked`: the Logs and
Payloads pages connect to them when used. nexHEN's loader port is not
verified and is left unknown.

## Where it shows

- Settings → Consoles → *Status of the console in use*: an **Environment**
  line (GoldHEN / etaHEN / nexHEN / NOVA Bridge / Unknown, with the version
  when known), how it was told apart, the capabilities verified, the known
  ports not checked, and what is not available with the reason (the NOVA
  rows always show, with why). Exposed through
  `AppController::consoleStatusDetails()["environment"]`.
- `orbislink-cli services --host <ip> [--nova-port <n>]` prints the same
  environment and capability list.

## Pairing (optional build)

Pairing needs NOVA-SDK's client and is built only with
`-DORBISLINK_WITH_NOVA=ON` (off by default until the SDK has a release tag):
`-DNOVA_SDK_DIR=<checkout>` uses a local copy (CMake warns when it is not at
the pinned commit), otherwise CMake fetches it pinned to the full commit in
`NOVA_SDK_COMMIT`. NOVA-HEN pins the same commit: a client and a Bridge built
on different SDK commits may not accept each other's message signatures, so
the pin moves in NOVA-HEN first. Without it, `nova_pairing`
is `unavailable` ("This build of OrbisLink has no NOVA support") wherever a
Bridge answers; with it, `nova_pairing` is `available` only when a Bridge
said hello. Never a pairing that did not happen.

- `src/orbislink/nova/nova_link.*` (`orbislink_nova`): `pair.begin` on an
  anonymous connection kept open for `pair.complete` (the pairing lives on
  that connection), then login with the stored credential to read the hello,
  the granted scopes and the capability manifest (supported, available,
  granted, the scope needed). A wrong code (`UNAUTHENTICATED`) or
  `RATE_LIMITED` keeps the pairing; after three wrong codes the console
  cancels it, and an expired or unknown pairing is `NOT_FOUND`.
- `src/orbislink/nova/nova_credentials.*`: `nova-devices.json` in the data
  folder, beside `registered-consoles.json`, one entry per console: the
  console's Remote Play host-id (the console list's identity; the address
  when it has not answered discovery yet), the address it was last reached
  at (updated on each login), device id, secret, client name, granted scopes.
  Written through a temporary file created 0600 before any byte is written
  (POSIX; `writeFileReplacing(..., ownerOnly)`, also used for the Remote
  Play registrations), never in the diagnostics; the log masks
  `device_secret`, `session_key` and `pairing_code`, and nothing logs the
  secret or the code.
- `NovaController` (Qt): pairing, login and forgetting off the GUI thread;
  QML sees whether a console is paired and the manifest, never the secret.
- Settings → Consoles → *Status of the console in use*: a **NOVA** line
  (not paired / paired, the Bridge version, what is granted, usable, not
  granted with the scope it needs, and not usable) with **Pair with NOVA…**,
  **Check again** and **Forget the pairing**. The pairing dialog asks for the
  6-digit code the console shows; it says when the code is wrong, when the
  console asks to wait (`retry_after_ms`), and when the pairing expired.
  Forgetting only drops this PC's copy: the device is removed on the console.
- `orbislink-cli nova-pair --host <ip> [--nova-port <n>] [--nova-store <file>]`
  reads the code from standard input; `orbislink-cli nova-status` logs in and
  prints the manifest.

## nexHEN installs

`RpiClient` speaks nexHEN's own API when it finds it (see
`installer/rpi_client.h`): `POST /api/install {"target": <url>}` (200
`{"status":"success",…}` with no task id, or HTTP 400 with a text reason),
progress by polling `GET /state` and matching the item whose `target` is the
URL that was sent (`done`, `error` and its `msg`). The Remote Package
Installer's other calls (`is_exists`, task control) are answered with a
plain "nexHEN does not offer the Remote Package Installer API" instead of a
JSON parse error. Any other installer that answers with something that is
not JSON gets a plain message suggesting GoldHEN's or etaHEN's installer, or
FTP and installing on the console.

## What is verified, and how

| | |
|---|---|
| Unit tests | `tests/test_hen_provider.cpp` (detection and manifests from made-up facts, hello parsing, the probe against an in-process fake Bridge, the time box), `tests/test_rpi_protocol.cpp` (nexHEN API and the non-JSON message against a fake HTTP server) |
| Integration | `tests/integration/run_integration.py` with `tools/mock-console/mock_console.py --nexhen --nova-port 0`: the CLI names the NOVA Bridge, sees nexHEN's installer, and installs a package end to end through the fake nexHEN |
| Pairing (NOVA builds) | `tests/test_nova_credentials.cpp` (per console, host-id before address, 0600 from the start), `tests/test_nova_link.cpp` and `tests/test_nova_controller.cpp` against NOVA-SDK's mock Bridge (pairing, wrong code, three wrong codes, expiry, rate limit, login, address update, forgetting); `tests/integration/run_nova_bridge.py` pairs `orbislink-cli` with NOVA-HEN's `nova-bridge-host` on its simulated platform when `-DORBISLINK_NOVA_BRIDGE_HOST=<binary>` is given |
| CI | the `linux-nova` job checks out NOVA-SDK beside the repository at the pinned commit (`NOVA_SDK_REF`, checked against `NOVA_SDK_COMMIT`), builds with NOVA on and warnings as errors, and runs every test; the other jobs build without NOVA |
| Real hardware | **not tested**: no real PS4/PS5 with nexHEN or a NOVA Bridge was available. The nexHEN API was taken from its source code (read as a reference, not copied). |

## Pending (later increments)

- The operating system's secret store (Keychain, Credential Manager, Secret
  Service) for the device secret; today it is a 0600 file, like the Remote
  Play registrations.
- NOVA features beyond detection and pairing (system info, library, jobs,
  events).
- When the Bridge reports whether the current screen can be streamed over
  Remote Play (an `events.read` signal, not in the SDK yet), clear the
  "not streaming this screen" notice from that event instead of from the
  video's heuristic (`stream/display_block.h`).
- Using the provider layer to route installs and payloads (today it only
  describes; the existing code paths still decide).
- nexHEN's package server on a PS5's port 9090 is not looked for by itself,
  on purpose: the same port can be etaHEN's optional DPI v1, which shows a
  notification on the console for every connection. The installer port
  setting points at it ([PROVIDERS.md](PROVIDERS.md)).
