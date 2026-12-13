# NOVA integration and the provider layer

OrbisLink talks to consoles running different homebrew environments
(GoldHEN, etaHEN, nexHEN, Prospero Manager, the NOVA Bridge) through console
providers: one adapter per payload behind one interface, NOVA being one of
them. [PROVIDERS.md](PROVIDERS.md) describes the providers, the router that
picks one for each action, and the payload facts each adapter relies on.
This page is about NOVA: how the Bridge is told apart, pairing, and what is
verified.

The NOVA Bridge wire format is defined in nova-sdk's `docs/PROTOCOL.md`
(single source of truth), and the provider interface in its
`docs/PROVIDER.md`; nothing of either is copied here beyond what the
detection reads.

## Provider model (`src/orbislink/providers/`)

The vocabulary is NOVA-SDK's: ten capabilities (`install`, `uninstall`,
`installQueue`, `status`, `events`, `restMode`, `klog`, `saves`, `files`,
`notify`), support `supported` / `unsupported` / `untested`, and six error
kinds (`notSupported`, `versionUntested`, `unreachable`, `authRequired`,
`providerChanged`, `failed`). OrbisLink mirrors the SDK's `ConsoleProvider`
in a local interface (`console_provider.h`) until the SDK's v1 freeze, when
the SDK's header replaces it and the NOVA adapter delegates to the SDK's
`NovaProvider`. Each status check runs every provider's detection side by
side (`ConsoleManager::checkNow()`, every 10 s on its own thread); installs,
uninstalls and the queue go through `ProviderRouter`, Automatic or the one
provider chosen for the console (Settings → Consoles → Edit → Provider).

The NOVA adapter (`nova_provider.cpp`) reads only the Bridge's hello: NOVA v1
maps `status` (`system.status`) and `events`, and nothing else (no package
install). Whether those two are supported is the Bridge's manifest, read at
login (PROVIDER.md §6.2, `nova_rules.h`); until this PC logs in, they are not
known.

## Detection

Detection reuses the existing checks (`ConsoleManager::checkNow()` every
10 s on its own thread, and the FTP folder listing that already tells
GoldHEN and etaHEN apart). The only new network traffic is the NOVA probe.

| Environment | Told apart by |
|---|---|
| NOVA Bridge | a TCP connection to port 7710, a WebSocket upgrade to `/nova/v1`, and a first frame that is the `hello` event (`"protocol":"nova.bridge"`, version `1.x`, `"type":"event"`, `"event":"hello"`). Read-only: nothing is sent after the upgrade except a close frame; no pairing, no login. Time-boxed to 1.5 s, run on the console manager's thread beside the other checks, at most once a minute (and again when the address changes). `Sec-WebSocket-Accept` is not verified (the core has no SHA-1); the hello's content is what identifies the Bridge. |

The other providers are told apart by their own adapters
([PROVIDERS.md](PROVIDERS.md)); an `ftpsrv` greeting alone does not say which
enabler runs it, and then only Generic (FTP and install by hand) is there.

## Where it shows

- Settings → Consoles → *Status of the console in use*: a **Provider** line
  for each provider found (with its version when it says it, how it was told
  apart, what it offers and on which port, what is not answering and why,
  and what its version was not checked for), and the **Installer** line names
  the provider installs go through now. Exposed through
  `AppController::consoleStatusDetails()["providers"]` and `["installVia"]`.
- `orbislink-cli services --host <ip> [--nova-port <n>]` prints the same.

## Pairing (optional build)

Pairing needs NOVA-SDK's client and is built only with
`-DORBISLINK_WITH_NOVA=ON` (off by default until the SDK has a release tag):
`-DNOVA_SDK_DIR=<checkout>` uses a local copy (CMake warns when it is not at
the pinned commit), otherwise CMake fetches it pinned to the full commit in
`NOVA_SDK_COMMIT`. NOVA-HEN pins the same commit: a client and a Bridge built
on different SDK commits may not accept each other's message signatures, so
the pin moves in NOVA-HEN first. Without it, the panel says "this build
cannot pair" wherever a Bridge answers; with it, pairing is offered only when
a Bridge said hello. Never a pairing that did not happen.

- `src/orbislink/nova/nova_link.*` (`orbislink_nova`): `pair.begin` on an
  anonymous connection kept open for `pair.complete` (the pairing lives on
  that connection), then login with the stored credential to read the hello,
  the granted scopes and the capability manifest (supported, available,
  granted, the scope needed). A wrong code (`UNAUTHENTICATED`) or
  `RATE_LIMITED` keeps the pairing; after three wrong codes the NOVA
  Runtime cancels it, and an expired or unknown pairing is `NOT_FOUND`.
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
  6-digit code the NOVA Runtime prints: with NOVA Runtime v1 it goes only to
  the payload's output (the loader's terminal on the PC that sent the ELF),
  never to the TV screen. It says when the code is wrong, when the
  console asks to wait (`retry_after_ms`), and when the pairing expired.
  Forgetting only drops this PC's copy: the device is removed on the console.
- `orbislink-cli nova-pair --host <ip> [--nova-port <n>] [--nova-store <file>]`
  reads the code from standard input; `orbislink-cli nova-status` logs in and
  prints the manifest.

### Connect NOVA (NOVA builds: the testing builds, experimental)

**Connect NOVA…** in the status panel puts the NOVA Runtime on a console that
already has a jailbreak and pairs this PC with it in one go
(`src/orbislink/nova/nova_setup.*`, `NovaController::connectNova`,
`NovaConnectDialog.qml`). The maintainer's rules it follows:

- On in the testing builds (beta, `-dev.N`), marked *Experimental* on the
  button and in the dialog; off by default and in the stable releases
  (`-DORBISLINK_WITH_NOVA`, as the registration transfer).
- A downloaded ELF comes only from NOVA-HEN's GitHub Releases, at the URL and
  SHA-256 pinned in `pinnedNovaElf()`; a download whose hash does not match
  is never sent. NOVA-HEN has published no release yet, so those constants
  are empty and disabled, and the dialog asks instead for a NOVA ELF picked
  on this PC: it must start with the ELF magic (at most 64 MiB), is sent as
  it is (there is no checksum to check it against; the dialog says so) and
  its SHA-256 goes to the log. Once a release is pinned, the file picker
  goes away and the download path is used.
- Rule L3 (PROTOCOL.md §4.4): NOVA pairs only through the loader's output. The
  ELF goes to the jailbreak's ELF loader (nexHEN's `elfldr`, port 9021),
  which hands the payload's stdout back on the same connection; the app reads
  `NOVA pairing code for 'OrbisLink': <code>` there, completes the pairing
  and closes that connection. If a Bridge already answers that this PC is not
  paired with, it was started some other way: the app says to restart the
  console and connect NOVA from the app.
- LAN access (`bridge.lan_enabled`) is merged into `/data/nova/config.json`
  over the jailbreak's FTP server: the old file is copied to
  `config.json.orbislink-backup` first, the merge keeps every other key, the
  result is validated before the upload (it reads back, schema 2, only that
  key changed), and a file that is not a schema-2 JSON object is left alone.
  This happens only after the user accepts that the traffic is not encrypted
  (home network only).
- **Reconnect NOVA** (paired, no Bridge answering, e.g. after a restart) sends
  the pinned ELF again and logs in with the saved pairing; no new code. With
  no release pinned it opens the dialog for the file, and Connect NOVA with
  the saved pairing does the same (no new code). A
  refusal is shown, never answered with a new pairing by itself (L2).
- **Remove NOVA and forget devices…** asks first, then deletes
  `/data/nova/devices.json`, turns LAN access off (merged, with a backup) and
  forgets the pairing here; the console is restarted afterwards.
- Errors in plain words: jailbreak not active (no FTP answer), port closed or
  console not answering (a refused connect and, on Windows, the timeout it
  turns into after about 2 s, are the same message), wrong loader (the file
  was taken but no Bridge came up), old ELF (the Bridge is older than the
  pinned release), no pairing code, checksum mismatch, a picked file that is
  missing or not an ELF.

Tested in `tests/test_nova_setup.cpp` against NOVA-SDK's mock Bridge behind a
fake ELF loader, with the console's files in memory (a picked file included);
the FTP and download code paths and the screens are build verified only. Nothing of it has run on
a console.

After every login, the hello's `provider`, and `system.getInfo`'s
`provider.id` and protocol major when the pairing may call it, must be those
of the first login to that console since the app started (PROVIDER.md §6.5):
otherwise the session is dropped as *provider changed*, and the next check
logs in and records it anew. A NOVA error code keeps its kind
(PROVIDER.md §6.4).

## What is verified, and how

| | |
|---|---|
| Unit tests | `tests/test_nova_probe.cpp` (hello parsing, the probe against an in-process fake Bridge, the time box, the NOVA adapter's report), `tests/test_providers.cpp` (every adapter against its payload's recorded interface, the router, and the NOVA rules of PROVIDER.md §6.2, §6.4 and §6.5) |
| Integration | `tests/integration/run_integration.py` with `tools/mock-console/mock_console.py --nexhen --nova-port 0`: the CLI lists the NOVA Bridge and nexHEN, routes the install to nexHEN's package server, and installs a package end to end through it |
| Connect NOVA (NOVA builds) | `tests/test_nova_setup.cpp`: the checked ELF to a fake loader, pairing from the loader's output, LAN merge with backup, hash mismatch never sent, closed port, wrong loader, a Bridge started elsewhere, old ELF, reconnect without a new code, removal with confirmation, a picked ELF sent without a download, a picked non-ELF never sent; `tests/test_nova_controller.cpp`: asks for a file while no release is pinned; `gui_connect_nova`: offered exactly in NOVA builds |
| Pairing (NOVA builds) | `tests/test_nova_credentials.cpp` (per console, host-id before address, 0600 from the start), `tests/test_nova_link.cpp` and `tests/test_nova_controller.cpp` against NOVA-SDK's mock Bridge (pairing, wrong code, three wrong codes, expiry, rate limit, login, address update, forgetting); `tests/integration/run_nova_bridge.py` pairs `orbislink-cli` with NOVA-HEN's `nova-bridge-host` on its simulated platform when `-DORBISLINK_NOVA_BRIDGE_HOST=<binary>` is given |
| CI | the `linux-nova` job checks out NOVA-SDK beside the repository at the pinned commit (`NOVA_SDK_REF`, checked against `NOVA_SDK_COMMIT`), builds with NOVA on and warnings as errors, and runs every test; the other jobs build without NOVA |
| Real hardware | **not tested**: no real PS4/PS5 with nexHEN or a NOVA Bridge was available. The nexHEN API was taken from its source code (read as a reference, not copied). |

## Not a NOVA matter: "not streaming this screen"

Whether the screen on the console can be streamed over Remote Play is not
something NOVA reports, and it will not be: the NOVA Runtime's feasibility
study rates such a signal C on the PS4 and the PS5, because the system
software has no public way to ask it. The notice that the console is not
streaming its screen (a video app) is ended from the video itself
(`stream/display_block.h`: the picture goes quiet, or the console streams a
still block screen, and then a different picture comes at full rate). That is
the permanent answer, not a stand-in for a NOVA event.

## Pending (later increments)

- The operating system's secret store (Keychain, Credential Manager, Secret
  Service) for the device secret; today it is a 0600 file, like the Remote
  Play registrations.
- NOVA features beyond detection and pairing (system info, library, jobs,
  events).
- Replacing the local interface with NOVA-SDK's header, and the NOVA adapter
  with the SDK's `NovaProvider`, at the SDK's v1 freeze.
- nexHEN's package server on a PS5's port 9090 is not looked for by itself,
  on purpose: the same port can be etaHEN's optional DPI v1, which shows a
  notification on the console for every connection. The installer port
  setting points at it ([PROVIDERS.md](PROVIDERS.md)).
