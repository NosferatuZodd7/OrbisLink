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

## Which NOVA runs

`bridge_version` is `0.1.0` in every NOVA of that version, so the hello also has the optional `bridge_release`
(nova-sdk's PROTOCOL.md §4.3), read into `NovaHello::bridgeRelease`: a release (`X.Y.Z` or `X.Y.Z-dev.N`) or a local
build (`X.Y.Z-local`). Any other value, or one over 32 characters, counts as absent. It is the console's word and only
informs: permissions, compatibility and security never depend on it (`tests/nova_release_only_informs.cmake`), and the
check after loading still compares `bridge_version` with the manifest's `version`.

`checkNovaRelease(bridgeRelease, tag)` compares it with a release's tag; `newestNovaRelease()` finds that tag, with the
same checks as Send NOVA-HEN and without downloading the ELF (`NovaController::checkNewest()`, as NOVA's page
opens, once an hour at most; with "check for updates" off in Settings, only on *Check again*). What NOVA's page may say:

| `kind` | `order` | The page |
|---|---|---|
| `Release` | `Older` | that release, and that there is an update: sent over it when its hello has `replaceable`, else after the console restarts |
| `Release` | `Same`, `Newer`, `Unknown` | that release; no update |
| `Local` | `Unknown` | a local build: never out of date, never official |
| `Absent` | `Unknown` | with `bridge_version` 0.1.0, "dev.2 or earlier" (v0.1.0-dev.1 and dev.2 do not send it), else an unknown release; it offers to install the newest after the console restarts, and does not say that there is an update |

`novaPanelView()` (`src/orbislink/nova/nova_panel.h`) puts that together with what the app already knows (a Bridge
answers, this PC is paired, it is logged in, something runs, the last try failed, the file kept here) into the panel's
state (not connected, no answer, working, connected or failed) and its one button. With no NOVA running on a
paired console, the file kept here can also be sent again (*Reconnect*). An update is the same press as sending NOVA, and needs the console's restart only when the one that runs cannot make room. `NovaController::panel()` gives it to QML, and
`chooseFunctions()` is behind the page's two switches: on, it is written on the console and waits until a login sees
NOVA running with it (one chosen while none answered is written after that login); off is this PC's own, since the TV app
may use the same NOVA. Notices that this PC's pairing has no
permission for wait too, and the button then pairs again with it.

## Where it shows

- **NOVA's page** (`NovaView.qml`, NOVA builds only), the sidebar's entry, the toolbar's indicator and one line in
  Settings → Consoles. All four read `NovaState.qml`, which puts together the status check and `NovaController`: nothing
  more is asked of the console for them, and the page has no timer of its own. On the page: the cable and the one button (`NovaLink.qml`),
  the three steps of a restart (`NovaSteps.qml`), the free space (`NovaSpace.qml`), the two switches, the permissions,
  NOVA's log (`diagnostics.logs`, read as it is opened) and the end of the pairing.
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
cannot pair" in the console's status wherever a Bridge answers; with it, pairing is offered only when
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
- NOVA's page: **Pair**, **Check again** and **Forget this PC**, and under
  **Details** what is granted, usable, not granted with the scope it needs, and
  not usable. The pairing dialog asks for the
  6-digit code, which is on the console's screen, or in the output of the tool
  that loaded NOVA while that tool still listens. NOVA-HEN v0.1.0-dev.2 and
  before give it through that output, and may also show it for a moment on
  the TV. The dialog says when the code is wrong, when the console asks to wait
  (`retry_after_ms`), and when the pairing expired.
  Forgetting only drops this PC's copy: the device is removed on the console.
- `orbislink-cli nova-pair --host <ip> [--nova-port <n>] [--nova-store <file>]`
  reads the code from standard input; `orbislink-cli nova-status` logs in and
  prints the manifest.

### Send NOVA-HEN (NOVA builds: the testing builds, experimental)

**Send NOVA-HEN**, on NOVA's page and in **Prepare the console**, puts the NOVA Runtime on a console that
already has a jailbreak and pairs this PC with it in one go
(`src/orbislink/nova/nova_setup.*`, `NovaController::connectNova`,
`NovaConnectDialog.qml`). The maintainer's rules it follows:

- One question per console, in one window (`ConsoleEntry::novaAgreed`,
  `nova_agreed` in the settings): where NOVA comes from, its licence, and that
  its traffic is not encrypted (home network only). Its **Send** is the yes. From
  then on each press of the button is the yes, for newer versions too, and
  nothing goes without one. It is asked again for another console at that
  address and after **Remove NOVA…**; a picked file's window does not count.
- On in the testing builds (beta, `-dev.N`), marked *Experimental* on the
  page and in the dialog; off by default and in the stable releases
  (`-DORBISLINK_WITH_NOVA`, as the registration transfer).
- The ELF is NOVA-HEN's newest test version (`src/orbislink/nova/nova_release.*`,
  with the rules and functions of the tools taken from their authors' releases,
  `payloads/payload_catalog.*`):
  - Found in GitHub's list of `NosferatuZodd7/NOVA-HEN`'s releases: the highest
    version among the pre-releases tagged `v<version>-dev.<N>` that have
    `nova-hen-manifest.json` and the ELF for the console's own type
    (`nova-hen-ps4.elf` or `nova-hen-ps5.elf`). Drafts, other tags and other
    releases are left out. A console whose type is not known gets nothing.
  - The manifest (schema 1) must be that release's (`name`, `tag`, `version`)
    and give this console that very file, its size and its SHA-256. Unknown keys
    are ignored; an unknown schema is refused.
  - `nova_sdk.protocol` must have the major of the app's own NOVA-SDK
    (`nova::protocol::kProtocolMajor`; minors only add, PROTOCOL.md §9).
    Otherwise the ELF is not downloaded and the person reads which side to
    update.
  - Only addresses under `https://github.com/NosferatuZodd7/NOVA-HEN/releases/download/<tag>/`
    are asked for, redirects never leave HTTPS, and the list (4 MiB), the
    manifest (64 KiB) and the ELF (its manifest's size, at most 64 MiB) have a
    limit.
  - The ELF must have the manifest's size and SHA-256, agree with GitHub's
    digest of the file when it gives one, and start with the ELF magic. That
    SHA-256 is kept per console type and tag (`payload_pins`) at the first
    checked download; that tag with another one is refused for good.
  - Nothing is downloaded while no ELF loader takes a connection on the console
    (port 9021): the app says that the jailbreak is off.
  - A failed check sends nothing and no other file in its place.
- The last checked file of each console type stays in the data folder's `nova/`:
  `nova-hen-<type>-<sha256>.elf`, and `nova-hen-<type>.json` with its tag,
  version, protocol, size and SHA-256. The note is replaced last, in one step,
  so a crash leaves the old file or the new one. Size and hash are checked again
  before each use, and the hash against the one pinned for that tag; one that
  fails is forgotten. Send NOVA-HEN uses it only when
  GitHub cannot be reached at all, and says which version it is.
- **Choose a file from this PC…** sends a NOVA ELF the user picks instead: it
  must start with the ELF magic (at most 64 MiB), is sent as it is (there is no
  checksum to check it against; the dialog says so) and its SHA-256 goes to the
  log. It is not kept.
- **Cancel**, or closing the dialog, stops it while it checks and downloads:
  nothing on the console was touched. Once it turns LAN access on it goes on to
  its end, and the dialog says so (its button is then **Close**): stopping there
  would leave LAN access on, or a NOVA that no one is paired with. **Remove
  NOVA…** is never stopped halfway either.
- Rule L3 (PROTOCOL.md §4.4): the ELF goes to the jailbreak's ELF loader
  (nexHEN's `elfldr`, port 9021), which hands the payload's stdout back on the
  same connection; the app reads `NOVA pairing code for 'OrbisLink': <code>`
  there, completes the pairing and closes that connection.
- One NOVA for every app: the app looks whether a Bridge answers before it
  downloads anything, before it changes `config.json` and again right before it
  sends. One that does is used, whoever loaded it (this PC, another, or
  OrbisLink TV), and no second one is sent; the app says its version. A port
  that refuses the connection means that none runs. When it takes it and does
  not answer as NOVA, the app asks once more, and then it cannot be told:
  nothing is sent, and **Check again** (`lookForNova()`) only looks. When it
  neither takes nor refuses it, twice, and the loader answers, none runs: that
  console drops what comes to closed ports, and the system takes the connections
  of a NOVA that runs even when it is busy. With no loader answering either, the
  app says that the jailbreak is off. Two
  apps that send within the same seconds, before either NOVA answers, are not
  seen by each other: NOVA-HEN v0.1.0-dev.3 and newer refuse the second copy
  themselves, and an older one finds the port in use. Either says so through the
  loader, and the app then uses the one that runs, or says that it is there and
  does not answer. A PC that is not paired with the one that runs goes on to
  **Pair** by itself, and asks once: NOVA shows a 6-digit code on the console's
  screen, with the app's name, and it is typed in the dialog (PROTOCOL.md §10.7,
  from NOVA-HEN v0.1.0-dev.3 on). An older NOVA cannot
  (`CAPABILITY_UNAVAILABLE`), or first answers that the code is in the output of
  the tool that loaded it, when it has not noticed yet that this tool is gone.
  NOVA v0.1.0-dev.3 can give that second answer once too, so the dialog says to
  ask once more first, and to restart the console and send NOVA-HEN from the app
  if no code comes. The console shows at most 3 codes a minute to one address
  and lets one app pair at a time; the dialog says how long to wait. **Build
  verified and tested against NOVA-SDK's mock Bridge only**: not tried on a
  console.
- Replacing the one that runs (`connectNova()`; PROTOCOL.md §4.3, NOVA-HEN's
  ARCHITECTURE.md). Only when the user sends NOVA, its `bridge_release` is older
  than the release to send (`checkNovaRelease()`) and its hello has `replaceable`
  as `true`. The release to send is asked for before the download
  (`newestNovaRelease()`, or the kept file's when GitHub cannot be reached), and
  only when one that announces a release runs; it is compared again after the
  download and right before the ELF leaves. NOVA itself decides: the newer copy asks the
  older one to leave, and refuses to start when it does not.
  - The same, a newer, a local or an unknown release is used as it is. An older
    one without `replaceable` (v0.1.0-dev.4 and before): `RestartFirst`, nothing
    sent. A picked file says no release: `FileUnknown`, nothing sent.
  - With Remote Play on with that console (`Host::inUse`, looked at each time, the
    last one right before sending): `InUse`, and the app asks.
  - The old one still answers for a second or more, so its hello is "not yet";
    what counts is the release sent, or a newer one. Then the login with the same pairing; a PC
    that is not paired reads the new one's code from the loader.
  - It is waited for 30 s, not 20: NOVA-HEN gives up after 17 s at most. Its words
    "NOVA is already running" with the old one still answering: `NotReplaced`, and
    the app goes on using it. With nobody answering to the end: `AnotherRuns`, the
    console has to restart.
  - What fails before anything took its place (`NovaSetupResult::stays`) leaves
    the app logged in as it was.
  **Host tests only**, and once by hand with NOVA-HEN's host program; not tried on
  a console.
- LAN access (`bridge.lan_enabled`) is merged into `/data/nova/config.json`
  over the jailbreak's FTP server: the old file is copied to
  `config.json.orbislink-backup` first, the merge keeps every other key, the
  result is validated before the upload (it reads back, schema 2, only what
  was asked changed), and a file that is not a schema-2 JSON object is left alone.
  This happens only after the yes above.
- Nothing takes the place of a file there before it was read back whole: the
  upload goes to `config.json.orbislink-<installation>-new` (8 random characters
  this copy of the app keeps), is downloaded and compared, and
  only then renamed over `config.json`, which is never open for writing. The
  backup is written the same way, before it, and only from a whole file, so at
  every moment one of the two is whole on the console. **Not tried on a console
  yet**: the builds tried on the PS4 below still wrote `config.json` in place.
- The backup is one, shared by every app. NOVA writes its defaults over a file
  it cannot read, so before a change the values are compared with it, but for
  the nine the apps set (`bridge.lan_enabled`, `features.disk_space`,
  `features.notify`, `features.screen_approval`, `features.remote_play`,
  `features.enablers`, `features.temperatures`, `features.power`,
  `features.installs`): when another one differs or is missing, nothing is
  written and the app asks whether to keep the settings there now or bring the
  saved ones back. A missing file is made from the `-old` another run left
  beside it, else from the backup, never from defaults.
- A change is said to be done only when it is still there 5 seconds later. If
  another app, or NOVA, wrote its own over it, it is made again on top of what
  is there, 3 times at most; then the app says that it did not stay.
- `config.json` is read again just before that rename and just after it: what
  another app wrote meanwhile is merged into, not undone. FTP has no lock, so a
  write in the instant between the two is still lost.
- A server that refuses to rename over a file (none is known on these consoles)
  gets the old one moved aside first. If that stops halfway and NOVA is started
  before the next change, its own defaults become the file, and then the backup.
- It counts as missing only when the console refuses to send it and does not list
  it either. Missing or empty, it is made again from the backup, if there is one:
  a change that stopped halfway leaves it so. One that is not JSON, or not of
  schema 2, is left alone.
- `features.disk_space` and `features.notify`, off on the console by default,
  are turned on the same way (`setNovaFunctions()`), or in the same write as the
  LAN access when they are chosen before connecting. NOVA reads them only as it
  starts: with one running they work after the console restarts and NOVA is
  sent again. This app never turns them off there, as another app may use
  them, and never writes `features.files`.
- `features.screen_approval` and `features.remote_play` are turned on the same way,
  only from **Prepare the console** (`NovaController::allowRegister()` after its
  question, or in Send NOVA-HEN's own write when its window was opened there for a PS5).
- `features.enablers` (which jailbreak runs, read-only) is turned on by every
  **Send NOVA-HEN**, in the write of the LAN access, as the app itself goes by it. On
  a console set up before this, it comes with the next **Send NOVA-HEN**; no other
  press writes it, and an older NOVA takes no notice of it.
- `features.temperatures` (the console's own sensors, read-only) goes with
  `features.disk_space`: written with it, and by **Connect NOVA** where the free
  space was on already. The readings come with the disks', on their connection
  (`NovaLink::readSensors()`, `NovaController::sensors`): only numbers a sensor
  gave, none older than 15 s, and no word on what is too hot. Needs a NOVA that
  has them (PROTOCOL.md §10.10). **Not tried on a console yet.**
- NOVA's ELF takes the payloads' turn (`PayloadsController::hold()`): none is
  sent while another is on its way.
- **Reconnect** (paired, the yes said for that console, no Bridge answering,
  e.g. after a restart) sends the kept file again and logs in with the saved
  pairing: no new code, no internet. It is beside the button, which sends the
  newest one and logs in with the saved pairing likewise. **Another version…**
  opens the window instead. A refusal is shown, never answered with a new
  pairing by itself (L2). It changes nothing on the console but the functions
  chosen and still waiting: when its LAN access was turned off meanwhile
  (*Remove NOVA* on another device does), it writes and sends nothing, and
  **Send NOVA-HEN** turns it on again.
- **Remove NOVA…** asks first, then deletes
  `/data/nova/devices.json`, turns LAN access off (merged, with a backup) and
  forgets the pairing here; the console is restarted afterwards.
- Errors in plain words: jailbreak not active (no FTP answer), no loader
  answering (a refused connect and, on Windows, the timeout it
  turns into after about 2 s, are the same message), sent but never answered
  (with the console's system version when the app knows it), another console at
  that address by now, old ELF (the Bridge is older than the
  release sent), no pairing code, a picked file that is missing or not an ELF;
  and for the release: console type not known, no internet, GitHub's rate
  limit, none published yet, download failed, release and manifest that do not
  agree, checksum or size mismatch, a release whose file changed, OrbisLink or
  NOVA-HEN too old, no good file kept.

Tested in `tests/test_nova_setup.cpp` against NOVA-SDK's mock Bridge behind a
fake ELF loader, with the console's files in memory and NOVA-HEN's releases
from a made-up GitHub (`tests/nova_github.h`). The FTP code (`novaFtpFiles()`)
runs there too, against a fake server on this machine
(`tests/fake_ftp_server.h`): reading, writing, renaming, a full disk and a
connection lost halfway. Both files of NOVA-HEN's `v0.1.0-dev.1` were
downloaded from GitHub and accepted by this code on a PC
(`ORBISLINK_LIVE_NOVA=1 test_nova_setup`; a normal run does not go out to the
internet). On a console it has run on one PS4 only: the two tests below,
with builds from before `config.json` was replaced whole.

### The console's own screen (NOVA builds)

The page's first tab, *Console* (`NovaConsole.qml`), for a PC that is logged in.

- **Readings**: `NovaController::sensors`, one reading each 5 s while the tab is
  seen, kept by the page for its chart (72 at most) and gone with it. Only what a
  sensor gave has a line: `fan.duty` is the power given to the fan, not its speed,
  and `memory.*` is the running game's. NOVA cannot say which game runs, so the page
  does not.
- **Turning off and restarting** (PROTOCOL.md §10.11) and **the console's queue of
  installs** (§10.12): `NovaConsoleController`. Both are off until asked for
  (`features.power`, `features.installs`, with `features.screen_approval`), and then
  given to this PC alone by a code on the console's screen (`MANAGE_POWER`,
  `MANAGE_INSTALLS`). Each press asks first, with Cancel under the keys. Nothing is
  asked of NOVA while this app, a phone or a TV is at work on that console; with the
  console installing by itself the question says so. This app's own Remote Play ends
  first. *Turned off* is what the network shows: no answer for a while, its rest mode,
  or NOVA's refusal. An answer of NOVA's that was lost is said to be unknown and is
  not asked for twice.
- **NOVA's toolbox** (`sendNovaToolbox()`): after NOVA logs in on a PS5, unless
  unticked for that console. NOVA is asked which enablers run before the download and
  again right before it is sent: with nexHEN, etaHEN or OnionHEN there it is not
  sent, and where NOVA cannot tell, the user is asked. It is checked like NOVA
  itself (the release's manifest, size and SHA-256), and *started* is what NOVA
  says of it, not that it was sent.

Checked with NOVA-SDK's mock Bridge only (`tests/test_nova_console.cpp`,
`tests/test_nova_controller.cpp`, `tests/test_nova_setup.cpp`, `tests/test_nova_link.cpp`).
**Not tried on a console yet.**

### Registering for Remote Play with no PIN typed (PS5)

`PrepareController` warns first and asks nothing until **Register** is pressed.
Then, with one `NovaLink` kept open to the end: `remoteplay.users` (their account
ids cross the network too), the choice when there are several, the PIN, chiaki's
own registration, `endRegistration`. NOVA has it from v0.1.0-dev.4 on. It needs `features.remote_play` on, and a
pairing with `PAIR_REMOTE_PLAY`, which NOVA gives only for a code typed from the
TV (`features.screen_approval`): a PC paired through the loader pairs once more,
keeping the permissions it has. A request is never repeated without a press.
Every outcome of `novaRemotePlayOutcome()` has its words and a next step
(`PrepareController::explain()`). Closing the window, changing console or quitting
closes the connection, which ends the PIN.

Only tried against the mock Bridge. On a PS5 it is still to be seen: that the
console accepts the PIN for the user chosen, the notice on the TV, each refusal,
and that NOVA takes the two settings after its restart.

### Five-minute test: PS4 with nexHEN 1.10

Have the testing build open, the PS4 on with nexHEN 1.10 running, both on the
home network. The five minutes count from there.

1. **Connect.** The PS4 in use, page *NOVA*: *Send NOVA-HEN*, then *Send* in the window.
   Expected: the steps go by, the window closes and the app says "NOVA is connected".
2. **Paired.** No code is typed. The page says *Connected*, with NOVA's version. The code may also show for a moment on the console's
   screen.
3. **State.** *Details* lists what is granted and usable; `system.status`
   and `system.health` are among the usable ones. *Check again* keeps it there.
4. **Restart.** Restart the PS4 (not rest mode) and run nexHEN again. The app says
   *No answer*, and the button is *Send NOVA-HEN*.
5. **Send it again.** *Send NOVA-HEN*. Expected: "NOVA is connected", with no
   question and no code.
6. **Without internet** (optional). Unplug the router's internet, not the network,
   restart the PS4, run nexHEN, *Send NOVA-HEN*: the same as 5, with the version kept on this PC.

Passed: 1 to 5 as written, and FTP, installs and Remote Play still work. Write
down the PS4's firmware, nexHEN's version and build, OrbisLink's version, and
the first message that differs. Stop if the console freezes or restarts by
itself. If it fails, *Log and diagnostics* (Ctrl+L) has the detail; the
lines start with "Connect NOVA". It counts for that console and firmware only.

Passed on one PS4 with nexHEN 1.10 build 75, OrbisLink v1.4.5-dev.172 and NOVA
v0.1.0-dev.1: connecting, pairing, restarting the console and reconnecting. With
NOVA connected, a PS2 game was converted, installed and played, and Remote Play
had picture and sound. FTP answered; browsing folders was not confirmed.

### Which jailbreak runs (NOVA builds)

`system.getEnablers` (protocol draft 1.2, §10.9; not seen on a console yet). The
connection each login opens stays open for it while that console is on the page, and
`NovaController::tickEnablers()` asks every 30 s: a login of its own each time would
make NOVA write to the console's disk. What runs goes to `provider::consoleRuns()`,
where whoever asks which jailbreak it is finds it
([PROVIDERS.md](PROVIDERS.md#which-jailbreak-runs)): the pages, the store, the
payloads page and the question before nexHEN is sent over another. With a NOVA that
lacks the function, or has it off, nothing is asked and the rule is the one without NOVA.

### Free space and notices on the console's screen (NOVA builds)

Two functions of a NOVA with protocol draft 1.2 (`storage.getSpace` and
`console.notify`), both off on the console until its `config.json` turns them
on, each with its switch on NOVA's page.
Nothing is asked before the login has read the manifest, which tells three cases
apart, each with its own sentence and with no request sent:

| The manifest | What the app says |
|---|---|
| has no `storage.space` / `console.notify` | this NOVA does not have it; a newer one is needed |
| has it with `supported: false` | it is turned off on the console, with the key to set |
| has it with `granted: false` | this PC was paired without the permission |

- **Free space**: `NovaLink::readDisks()` asks for the internal disk, the
  external one and the eight USB places, all at once, off the interface thread:
  as the page opens, after each login (*Check again*) and every 5 s while it is
  on the screen (not while it or the window is hidden or minimised). An absent
  disk is *not available* (an empty USB place has no line), one that failed
  *could not be read*.
  - **One login.** A login makes NOVA write `devices.json` to the console's disk,
    so the readings share one connection (`NovaController::watchDisks()`), closed
    when the page or the window is hidden, the console in use changes, the
    pairing is forgotten or removed, and as the app closes. Lost, or its session
    over (NOVA ends one after an hour), the next reading logs in again; while
    that fails the pause goes 5, 10, 20, 40, 60 s (60 s at once when NOVA
    refuses, or longer when it asks to). One reading at a time, whatever a drive
    or the console takes to answer.
  - **No old number.** A number stays at most 15 s after it was read: one failed
    reading changes nothing on the screen, and after that the disk says that it
    could not be read. A disk that says it is absent changes at once. The log has
    a failure once as it starts and once as it ends.
  - **In place.** The readings have a signal of their own (`disksChanged`), sent
    only when something changed, and each disk's line is the same object all
    along. The first reading shows blocks as high as the lines.
  - The status row *Free space* in Settings points to the page while NOVA is read
    and FTP does not say it.
  - `f_bavail` is what NOVA answers with, and it counts what is in `/data`. The
    PS4's own storage screen does not, so a PS4's page says so in a note (not on
    a PS5, where it was not tried).
- **Notices**: a switch per console (`nova_notices` in the console's entry), off
  by default. On, the app sends one when a transfer or an install it made itself
  ends well (files queued together count as one transfer), and with *Send a test
  notice*. Off, it does not even log in. The text is one of three fixed
  sentences in the interface's language (`novaNoticeText()`): `sendNotice()`
  takes an enum, never a text, and `tests/nova_notice_text.cmake` fails when
  anything else in the sources calls it. NOVA puts `NOVA (OrbisLink): ` in front.
  "Sent" is all the app says: NOVA does not know whether it was seen. When NOVA
  asks to wait (`RATE_LIMITED`), the button says so and the automatic ones stay
  silent until then.
- **The permission** (`NOTIFY_CONSOLE`) is not in the default set, and
  `requested_scopes` replaces that set, so the app asks for the SDK's
  `default_scopes(Desktop)` and this one, and only when the switch is turned on:
  the dialog explains it first. The stored pairing is replaced only by the
  complete new one; given up, closed, a wrong code or a lost connection leave it
  working and the switch off.
- With a NOVA that runs, the new pairing is made by the code on the console's
  screen (NOVA v0.1.0-dev.3 on). An older NOVA prints a code only on the
  connection that loaded it, which Send NOVA-HEN closes: there, pairing again
  means restarting the console, running the jailbreak, and connecting NOVA from
  the page, which then loads it
  and pairs with the permission in one go. The old device stays in
  the console's list until it is removed there.

#### Ten-step test: PS4 with nexHEN 1.10

It needs NOVA v0.1.0-dev.2 or newer, which the app downloads, and the testing
build of the app. Both on the home network; a USB drive and a small package at
hand.

1. Restart the PS4 and run nexHEN 1.10. Do not load NOVA yet.
2. In *Files*, download `/data/nova/config.json` and set these keys, leaving the
   others as they are. If there is no such file, make one with just this:
   `{"schema_version": 2, "features": {"disk_space": true, "notify": true}}`.
   Upload it to the same folder, replacing the old one.
3. Page *NOVA*: *Send NOVA-HEN*, and *Send* if the window asks. Expected: "NOVA is connected", and lines *Internal disk* and *External
   disk* on the page.
4. Send a large file (some GB) to `/data` in *Files*. Expected: the internal
   disk's number goes down by its size while the page is open (the app counts 1 GB
   as 1024 MB). The PS4's Settings → Storage does not count the files in `/data`:
   it may show more free space, and the same before and after. *not available* on
   *External disk* is right when there is none.
5. Plug in the USB drive: a *USB drive* line within a few seconds. Unplug it: the
   line goes away.
6. Turn on the notices switch, restart the PS4 and run nexHEN again. When the page
   says that NOVA does not answer, press its button, read why it pairs again, and
   connect with the same version. Expected: "NOVA is connected", and the switch stays on.
7. *Send a test notice*. Expected on the TV: `NOVA (OrbisLink): Test notice.`
8. Send a small file in *Files*, wait for it, then install the small package.
   Expected on the TV: `… Transfer finished.` and `… Install finished.`, with no
   file, game, account or console name.
9. Turn the switch off and send another file. Expected: nothing on the TV.
10. Set both keys to `false`, restart the PS4, run nexHEN, *Reconnect*.
    Expected: the page says that both are turned off on the console.

Stop at once if the console freezes, restarts by itself or shows an error, and do
not go on to the next step if one of 2, 3 or 6 fails. Write down the step, the
firmware, nexHEN's version and what the page said; *Log and diagnostics*
(Ctrl+L) has the lines that start with "NOVA Bridge". It counts for that console
and firmware only.

Passed on one PS4 with nexHEN 1.10 build 75, OrbisLink v1.4.5-dev.173 and NOVA
v0.1.0-dev.2. It counts for that console and those versions only; the PS5 has not
been tried.

- Updating from v0.1.0-dev.1 to v0.1.0-dev.2, and pairing again with
  `NOTIFY_CONSOLE`.
- Notices: the test one seen in the menu and during a game; "Transfer finished."
  at the end of an upload; nothing with the switch off.
- A 64 GB USB drive appears with 58.6 GB in total and goes away when it is taken
  out. No external disk: *not available*.
- Internal disk: 78.9 GB free, and 74.5 GB after a 4.4 GB file was sent to
  `/data`. The PS4's own storage screen said 255.5 of 390.4 GB before and after,
  so it does not count `/data`; the calculation with `f_bavail` stays.
- Not seen yet: "Install finished.", and the number after the file is deleted.

That version read the disks once a minute, with a login each time. Reading every
5 s over one connection has not been tried on a console yet.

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
| Send NOVA-HEN (NOVA builds) | `tests/test_nova_setup.cpp`: the checked ELF to a fake loader, pairing from the loader's output, LAN merge with backup, no loader (nothing downloaded), sent and never answered, a Bridge started elsewhere, what cannot be told to be NOVA, a second copy that says one runs, another console at the address, old ELF, removal with confirmation, a picked ELF sent without a download, a picked non-ELF never sent; the release: newest chosen, PS4 and PS5 never swapped, size, hash and digest, addresses, HTTPS redirects and limits, a changed release, the yes, manifest and protocol, no internet, the kept file checked again and replaced whole, reconnect offline without a new code, cancelled before the console is touched; `tests/test_nova_controller.cpp`: one yes per console, the pin, the words of each outcome, and Cancel; `tests/test_nova_dialog.cpp`: one window the first time, none after, *Check again*; `gui_connect_nova`: offered exactly in NOVA builds; `gui_connect_nova_compiled_out`: the others hold no address of NOVA-HEN's releases |
| Pairing (NOVA builds) | `tests/test_nova_credentials.cpp` (per console, host-id before address, 0600 from the start), `tests/test_nova_link.cpp` and `tests/test_nova_controller.cpp` against NOVA-SDK's mock Bridge (pairing, wrong code, three wrong codes, expiry, rate limit, login, address update, forgetting); `tests/integration/run_nova_bridge.py` pairs `orbislink-cli` with NOVA-HEN's `nova-bridge-host` on its simulated platform when `-DORBISLINK_NOVA_BRIDGE_HOST=<binary>` is given |
| Free space and notices (NOVA builds) | `tests/test_nova_link.cpp`, `tests/test_nova_controller.cpp`, `tests/test_nova_setup.cpp` against NOVA-SDK's mock Bridge (each disk's state, the three cases, nothing sent while off, the fixed sentences, the rate limit, many readings with one login, the connection closed with the page, the growing pause, the 15 s, every way of giving up the new pairing; a console that sends pings without end is one that does not answer, for these, the login and the pairing, and the app closes), `tests/test_nova_dialog.cpp` (the page and its dialogs: the button for each state, nothing asked on a timer, the cable at rest, the same lines from one reading to the next, the blocks of the first one, the PS4's note), `tests/test_nova_gui.cpp` (the whole window: a file sent leaves no name in the notice, the page connected to a mock Bridge), `gui_layout_nova_*` (every state of the page), `gui_nova_page` (no entry, indicator or page without NOVA), `tests/nova_notice_text.cmake`; `gui_connect_nova_compiled_out`: the other builds hold neither function's wire name nor the controller's texts (the QML, inert there, is in every build). Tried on one PS4 (the ten-step test); not on a PS5 |
| CI | the `linux-nova` job checks out NOVA-SDK beside the repository at the pinned commit (`NOVA_SDK_REF`, checked against `NOVA_SDK_COMMIT`), builds with NOVA on and warnings as errors, and runs every test; the other jobs build without NOVA |
| Real hardware | NOVA on one PS4 with nexHEN 1.10 build 75: the five-minute and the ten-step tests above, for the versions they name. **Not tested** on a PS5. The nexHEN API was taken from its source code (read as a reference, not copied). |

## Not a NOVA matter: "not streaming this screen"

Whether the screen on the console can be streamed over Remote Play is not
something NOVA reports, and it will not be: the NOVA Runtime's feasibility
study rates such a signal C on the PS4 and the PS5, because the system
software has no public way to ask it. The notice that the console is not
streaming its screen (a video app) is ended from the video itself
(`stream/display_block.h`: the picture goes quiet, or the console streams a
still block screen, and then a different picture comes at full rate). That is
the permanent answer, not a stand-in for a NOVA event.

## Known limitations

- A request's time limit is a total, whatever comes in meanwhile, but it does
  not cover looking up a console given by name instead of by address: that is
  the operating system's, and takes as long as it takes.

## Pending (later increments)

- The operating system's secret store (Keychain, Credential Manager, Secret
  Service) for the device secret; today it is a 0600 file, like the Remote
  Play registrations.
- NOVA features beyond detection and pairing (system info, library, jobs,
  events).
- Replacing the local interface with NOVA-SDK's header, and the NOVA adapter
  with the SDK's `NovaProvider`, at the SDK's v1 freeze.
- nexHEN's package server on a PS5's port 9090 is looked for by itself only
  where nexHEN alone is named and the set installer port is silent: the same
  port can be etaHEN's optional DPI v1, which shows a notification on the
  console for every connection ([PROVIDERS.md](PROVIDERS.md)).
