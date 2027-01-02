# Console providers

OrbisLink talks to a console's homebrew payloads through **providers**: one
adapter per payload, behind one interface. NOVA is one of them, independent
of the others. The user picks the provider per console; the default,
Automatic, picks the best one for each action. The interface follows NOVA-SDK's
`ConsoleProvider` shape. Only the adapter for a payload knows that payload's
ports, endpoints and reply formats.

This page starts as the read-first study the adapters are built on: what each
payload exposes, what OrbisLink uses of it, and what it deliberately leaves
alone. Every entry was read in the payload's public source at the commit
given. Nothing was copied, and nothing here was run on a console.
Talking to a payload's documented network service is interoperability. No
payload code is reused.

## Vocabulary

The words and rules are NOVA-SDK's (`docs/PROVIDER.md` there is canonical).
OrbisLink mirrors them in a local interface until the SDK's v1 freeze, when
the SDK's header replaces it:

- Capabilities: `install`, `uninstall`, `installQueue`, `status`, `events`,
  `restMode`, `klog`, `saves`, `files`, `notify`.
- Support of each: `supported`, `unsupported`, `untested` (the payload's
  version is not one checked).
- Errors: `notSupported`, `versionUntested`, `unreachable`, `authRequired`,
  `providerChanged`, `failed` (with the payload's own words).

What each payload offers, as read in its source (— : not offered, or
deliberately not used):

| Provider | install | uninstall | installQueue | status | events | restMode | klog | saves | files | notify |
|---|---|---|---|---|---|---|---|---|---|---|
| NOVA | PS5 with its toolbox: path, one at a time | — | the app's own screen for it | ✓ | ✓ | — | — | — | — | — |
| nexHEN | ✓ URL or path | — | ✓ progress, pause, resume, cancel, retry, remove, clear | — | — | — | ✓ 3232 | — | ✓ FTP 2121 | — |
| GoldHEN · Remote Package Installer | ✓ URL | ✓ | ✓ progress, pause, resume, stop | — | — | — | ✓ 3232 | — | ✓ FTP 2121 | — |
| etaHEN | ✓ URL or path | — | — | — | — | — | ✓ 9081 | — | ✓ FTP 1337 | — |
| Prospero Manager | ✓ URL or path | — | — | — | — | — | — | — | — | — |
| Generic | by hand (FTP) | — | — | — | — | — | ✓ the Logs page's port | — | ✓ FTP | — |

Rest mode stays with Remote Play, and the save vault works over `files`; neither
goes through a payload. The fallback for an action is NOVA, then any provider
that offers it (the one that offers most of it first), then Generic: send the
package over FTP and install it on the console.

## In OrbisLink

The code is in `src/orbislink/providers/`:

- `provider_vocabulary.h` and `console_provider.h`: the vocabulary, the
  interface, and each provider's report (whether it is there, its version,
  how it was told apart, and the support of each of the ten capabilities
  with the port and why not). A report reads the payload's own ports once,
  in parallel with the others: it is `detect()`, `version()` and
  `capabilities()` of PROVIDER.md §1 in one pass. Each provider that
  installs also has an installer (the install queue's interface, which
  keeps the Remote Package Installer's pause, resume and stop).
- One adapter per payload: `nova_provider.cpp`, `goldhen_rpi_provider.cpp`,
  `nexhen_provider.cpp`, `etahen_provider.cpp`, `prospero_provider.cpp`,
  `generic_provider.cpp`. Only the adapter knows its payload's ports, routes
  and formats.
- `provider_router.*`: what the queue, the Library and the Store talk to.
  **Automatic** (the default) takes, for each action, the first provider in
  the order NOVA, GoldHEN · Remote Package Installer, nexHEN, etaHEN, Prospero
  Manager, Generic that offers it; a fixed provider is that one only.
  Progress and task commands go to the provider that started the install.
  The choice is kept per console (Settings → Consoles → Edit → Provider;
  Automatic by default) and applies at once, without restarting; an install
  under way keeps its provider. `orbislink-cli services|install --provider
  <id>` does the same from the command line (`--ps5` for a PS5); an unknown
  id is refused. `listConsoleProviders()` gives each provider's id, name and
  checked versions to the settings, the status panel and the credits.
- `nova_rules.h`: PROVIDER.md §6.2 (the tri-state from the login manifest),
  §6.4 (NOVA error code → error kind) and §6.5 (who answered a login).

Rules, as PROVIDER.md has them:

- Support describes the provider, not the moment: an installer that does not
  answer now is still `supported` (shown as not answering, and the queue
  waits for it). `untested` is only for a version not in the checked list;
  only that action is off.
- Before an action, in this order: nothing there or not answering →
  `unreachable`; `unsupported` → `notSupported`; `untested` →
  `versionUntested`. None of these asks the console. Then the request.
- A reply that is not the payload's (a 404 or 405 page, plain text where its
  JSON was, a queue in another shape) is `providerChanged`: a readable
  sentence, never a parser's words, and Automatic tries the next provider.
  A refusal by the console (`failed`, with its code described) is not
  handed to another provider.
- NOVA: status and events are what the Bridge's manifest says at login
  (until this PC logs in they are not known); after every login the hello's
  `provider`, `system.getInfo`'s `provider.id` and the protocol major must be
  those of the first login to that console since the app started, otherwise
  the session is dropped as *provider changed* and detected anew.

Tests: `tests/test_providers.cpp` runs each adapter against its payload's
recorded interface in `tests/fixtures/providers/` (routes, request and reply
shapes, status codes; made-up values, documentation addresses), plus the
router and the NOVA rules; `tests/test_nova_probe.cpp` the Bridge's hello;
the integration test drives `orbislink-cli` against the fake console as
GoldHEN and as nexHEN. Nothing here was run on a real PS4 or PS5.

## Which jailbreak runs

What answers decides, never the folders in `/data`, which outlive a restart
and a change of jailbreak. The rule is the TV app's too, and both apps' tests
hold the same table of cases (`tests/fixtures/providers/jailbreak_cases.tsv`,
byte for byte). In order:

| # | What is asked | What it proves |
|---|---|---|
| 1 | `GET /state` on the installer port (PS4 12800, PS5 9090; here the port is the user's setting), answered with nexHEN's queue | nexHEN runs; its package server is the installer |
| 2 | PS5 only: the page on 12800. etaHEN's DPI v2, or the one titled "OnionHEN Package Installer" (the plugin [onionHEN-dpiv2-plugin](https://github.com/OnionBuddies/onionHEN-dpiv2-plugin)) | etaHEN runs, and DPI v2 is the installer; or OnionHEN runs, and no installer answers: its plugin takes files sent in pieces, not addresses |
| 3 | PS4 only: `POST /api/is_exists` `{"title_id":"CUSA00000"}` on the installer port, answered in the Remote Package Installer's form (a reading, in spite of the POST) | the Remote Package Installer is the installer. The jailbreak is GoldHEN only with GoldHEN's greeting, or with its folder and no other jailbreak's; otherwise it is not known which: other jailbreaks run that app too, nexHEN among them |
| 4 | An FTP greeting that names GoldHEN or etaHEN (`ftpsrv` names none: several run it); on a PS5, an FTP server that greets on 1337, unless `/data` has OnionHEN's folder | the jailbreak's name (1337: etaHEN); no installer answers |
| 5 | The console's NOVA, in the builds with it and while this PC is logged in: `system.getEnablers`, every 30 s (NOVA-SDK's PROTOCOL.md §10.9) | what it sees running is the jailbreak, over 4 and 6. Over 1 and 2 it is not: then both run |
| 6 | None of these: the folders in `/data` (`GoldHEN`, `etaHEN`, `nexHEN`, `OnionHEN`) | nothing about what runs now. One folder gives its name, said to be by its folder only; several, or none: not known which |

- nexHEN's queue comes first because only its daemon serves it; a greeting is a
  text any FTP server can send.
- What NOVA does not see takes no name away, and NOVA never chooses the installer:
  that is the one that answers. Its word is forgotten after 90 s without another,
  and at once when NOVA stops answering (it ends with a restart) or when another
  console is in use. GoldHEN and HyperHEN have no process it
  knows, so it never tells of them. **Not seen on a console yet.**
- Two at once: both are named in the tooltips and the status panel, with a
  warning that they can get in each other's way. The name shown is the one that
  answered by its own API; with none, **HEN**.
- An answer in another form, cut, too big or too late counts as no answer. The
  probes only read, with short timeouts, off the interface's thread.
- OnionHEN's FTP plugin (`FTPS00001.elf`) listens on 1337, as etaHEN's FTP does,
  and its greeting names nobody. So, when its package installer's page does not
  answer, a PS5 on 1337 has its `/data` listed too:
  OnionHEN's folder alone gives **OnionHEN**, by its folder; with another
  jailbreak's folder beside it, it is not known which; without it, or with
  `/data` not listed, it stays etaHEN. On a PS4 its
  folder beside GoldHEN's says nothing: OnionHEN runs only on a PS5.
- While it is not known whether a console is a PS4 or a PS5, its jailbreak says
  it: etaHEN and OnionHEN run on a PS5, GoldHEN on a PS4. A nexHEN known only by
  its folder does not: it runs on both.
- A PS4 is never asked on 9090, where a payload loader may listen, nor is any
  console whose FTP greets as GoldHEN or etaHEN, whatever it was saved as, by any
  of the app's questions: with the
  setting at 9090 (a nexHEN on a PS5) it is asked on 12800, and so is etaHEN's
  DPI v2, which is never on 9090. Nor is one saved as a PS5 that is a PS4: where
  GoldHEN's FTP greets, where Remote Play answers as a PS4 (waited for, two
  seconds at most), or with GoldHEN's folder in `/data` and no answer of its own
  as a PS5, now or when it was saved (`src/orbislink/providers/console_said.*`).
  Where the console says nothing, what the person said stands. A PS5 is not asked `is_exists`, so a PS5
  payload with that API is not used.
- Not known which is shown as **HEN**, with the reason in the tooltips and the
  status panel. The version shown is the shown jailbreak's.
- A jailbreak known only by its folder, or by its folder and the Remote Package
  Installer, offers neither `klog` nor `files`. FTP itself, and the Logs page's
  port, stay with Generic.
- When no installer answers, the store is still shown and says how to turn one
  on: the known jailbreak's way, or each one's. The same for FTP
  (`AppController::ftpWays()`).

One function decides (`tellJailbreak`, `console_manager.cpp`), from what
`findJailbreak` (`console_provider.cpp`) asked once; the providers' reports, the
pages, the store and the payloads page all use its answer. For the console in
use that is every status check (10 s), so another jailbreak after a restart
changes the name, the installer and the rest with it; an install also checks
that its installer still answers as itself before it is sent. The other
consoles are asked when their FTP comes back, then at most once a minute; when
the FTP port is open but sends no greeting, only their installers can say it,
and the old name is dropped 90 s after the last answer.
`/data` is listed at most once a minute, and only when nothing names the
jailbreak, or only port 1337 does.

What follows the jailbreak, in every page. There is nothing to set, but for nexHEN on
a PS5 with another jailbreak's folder in `/data`: the console panel then says which port:

| | GoldHEN | nexHEN | etaHEN | OnionHEN | Not known which |
|---|---|---|---|---|---|
| Installs | the Remote Package Installer, 12800 | its package server, 12800 on a PS4 and 9090 on a PS5 | DPI v2, 12800 | its plugin takes packages from a browser only, and the app says where | whichever installer answers |
| Cheats go to | `/data/GoldHEN/cheats/<format>` | PS5 `/data/nexHEN/cheats`, PS4 GoldHEN's | `/data/etaHEN/cheats/<format>` and its list; 3.0's `/data/etaHEN/cheats` | `/data/OnionHEN/cheats` | GoldHEN's on a PS4; on a PS5 etaHEN's, or OnionHEN's when its folder is there and etaHEN's is not |
| Its settings, read for the safety notes | no | `/data/nexHEN/config.ini` | `/data/etaHEN/config.ini` and `config-multifw-experimental.ini`, in the testing builds | no | no |
| How to turn on an installer or FTP | its way | its way | its way | its way | every way the kind of console has |

On any PS5 whose own installer does not answer, Prospero Manager installs when it runs.
The payload folders go by the name too: the running one's first, another's only when it
has files, marked as left over. The FTP port does not: the app asks each port FTP
servers use and takes the one that greets.

With OnionHEN's page on 12800, nexHEN's server on 9090 is asked only when that is the
set port: OnionHEN's plugin has its own API there.

From the network alone it cannot be proved that no jailbreak runs, nor whether
kstuff is loaded: then nothing is said of either.

Tested with fixtures and the fake console (`tests/test_providers.cpp`,
`tests/integration/run_jailbreak.py`), not on a real console.

## Supported versions

"Checked" means the replies OrbisLink relies on were read in that version's
source and recorded as test fixtures. A payload is told apart by the shape of
its replies, and the shape is what the fixtures pin: another version whose
replies keep it is used, with a note that it was not checked (Prospero Manager
says its version; the others do not). For NOVA, only the actions that depend on
an unchecked version are marked **Untested** and switched off; the rest of the
provider keeps working.

NOVA-SDK's `allowUntested` ("try anyway") is not offered: OrbisLink never
sends an action marked Untested, and there is no setting or option to make
it. The way on is a payload at a checked version, another provider (Settings
→ Consoles → Edit → Provider), or FTP and installing by hand.

| Provider | Payload | Versions checked | How the version is known |
|---|---|---|---|
| NOVA | NOVA Bridge (NOVA-HEN) | protocol 1.x, NOVA-SDK `688a9f8` | the Bridge's `hello` event (`bridge` and `protocol`) |
| nexHEN | nexHEN's package server | v1.05 (PS4 build 63, PS5 build 30), commit `0b15de9`; v1.10 (PS4 build 75, PS5 build 80), commit `b27d091`; v1.50; v2.00, commit `1c6a374` | not over the network: the version line of its own log (`/data/nexHEN/logs/daemon.txt`, then `bootstrapper.txt`), read over FTP once while its package server goes on answering, and shown only; the API is told apart by the shape of `/state` |
| GoldHEN · Remote Package Installer | flatz's Remote Package Installer, with GoldHEN on a PS4 | commit `f128341` (the last, 2019); GoldHEN 2.3 (README) | the installer reports none: the replies' shape; GoldHEN's own, from its FTP greeting when it names itself |
| etaHEN | etaHEN's DPI v2 | etaHEN 2.5B, commit `dafa13b`; 3.0 Beta, commit `eed3b244` | not reported over the network: DPI v2's page (`etaHEN DPIv2`) |
| Prospero Manager | Prospero Manager's package API | 1.1, 1.2, 1.2.1 (tags `v1.1`, `v1.2`, commit `231363b`) | `GET /api/status` → `"version"`; the install relies on the shape of `/api/pkg/status`. Asked only where no other installer answers, or when chosen |
| Generic | any FTP server, and the console's own installer by hand | — | — |

## NOVA Bridge

Source: NOVA-SDK `docs/PROTOCOL.md` (the single source of truth), pinned at
`688a9f8`. See [NOVA_INTEGRATION.md](NOVA_INTEGRATION.md) for detection and
pairing.

- Port 7710, WebSocket path `/nova/v1`; a read-only `hello` probe tells it
  apart. Pairing and login only in builds with `ORBISLINK_WITH_NOVA`.
- **Installs** (draft 1.2, PROTOCOL.md §10.12): on a PS5 where NOVA's toolbox
  runs and this PC was given `MANAGE_INSTALLS`, the queue NOVA keeps on the
  console is one of the installers (`nova/nova_installer.*`), for packages that
  are already on it: `/data/pkg/` or where this app sends them. The package goes
  over FTP first and then into that queue, one at a time, so that an update never
  goes ahead of its game; with the app closed the one under way still finishes.
  Beside another enabler the toolbox does not run, and installs go through that
  enabler's own. **Not tried on a console yet.**
- Capabilities in protocol v1: `status` (from `system.status`) and `events`
  (from `events.*`). The rest is unsupported: `uninstall`, `restMode`, `klog`
  (`diagnostics.getLogs` is the Bridge's own redacted log, not the kernel
  log), `saves`, `files` and `notify` (`notifications.*` is the Runtime's own
  inbox, not an on-screen notification). NOVA comes first in the fallback
  order for any action it offers.
- The adapter delegates to NOVA-SDK (its client today, its `NovaProvider`
  once published) and never carries a protocol or crypto implementation of
  its own. Its tri-state comes from the manifest read at login (PROVIDER.md
  §6.2); *provider changed* means the hello's `provider`, `system.getInfo`'s
  `provider.id` or the protocol major differs from the first login's (§6.5).

## nexHEN (PS4 and PS5)

Source: `github.com/ItsJokerZz/nexHEN`, commits `0b15de9` (v1.05) and `b27d091` (v1.10), v1.50, and `1c6a374` (v2.00), GPL-3.0, read as a
reference for its protocol only (no code taken).
Files: `source/daemon/source/pkg_server.cpp`, `source/common/headers/ipc.h`,
`source/daemon/source/ipc_server.cpp`, `source/common/headers/globals.h`,
`docs/configuration.md`. The full study is in [NEXHEN_STUDY.md](NEXHEN_STUDY.md).

Used:

| What | Where | Request → reply |
|---|---|---|
| Install | package server, PS4 12800, PS5 9090 | `POST /api/install` `{"target":"<http(s) URL or absolute .pkg path>"}` → 200 `{"status":"success","message":…,"already_queued":bool}`, or 400 `{"status":"fail","error":…}` (the `error` is shown) |
| Progress | same | `GET /state` → `{"deleteAfter":bool,"items":[{"id","label","target","state","sent","size","pct","msg"}]}`, `state` ∈ `waiting paused uploading installing done error` (another state is shown as it comes); the install's reply has no id, so its item is found by `target` once and followed by its `id` from then on. An install by address or path counts no bytes (`sent` and `size` stay 0): its `pct` (0–100) is used. Only `id` and `state` are required in an item |
| Queue commands | same | `POST /pause`, `/resume`, `/cancel`, `/retry`, `/remove` with `?id=<id>`, and `POST /clear` (the finished items) → 200 with the queue as `/state`; an unknown id is ignored, so the answer is what tells. The installs panel lists nexHEN's queue (on a PS5, without what a card of this app tells) with these commands; the queue's cancel and stop use `/cancel` and `/remove` |
| Kernel log | klogsrv, 3232 | a plain text stream (read only) |

Uninstalling goes by who answers, not by the jailbreak's name: where the Remote
Package Installer's `is_exists` answers in its form on the same port (asked at
each check, read only, and again right before each uninstall), it uninstalls,
and nexHEN's queue still takes the installs. Where it does not, nothing is sent
and the app says to open the Remote Package Installer.

Refusals the adapter words for the user:

- any other route with GET → 405 `{"status":"fail","error":"This request must be a POST"}` (OrbisLink sends
  only `GET /` and `GET /state`; `tests/test_providers.cpp` and the integration test check that nothing else is sent as a GET);
- an unknown POST route → 404 `not found`;
- a request whose `Origin` header is not `http://<Host>` → 403. OrbisLink sends no `Origin`.

On a PS5 its port is found by itself, in one case only: nothing answers on the
set installer port, and nexHEN's is the only jailbreak's folder in `/data`
(FTP's greeting never names nexHEN). Then 9090 is asked, and kept for that
console when nexHEN's queue is there. On a PS5 9090 can also be etaHEN's
optional DPI v1, a raw JSON socket that shows a notification on the console for
every connection. So:

- with etaHEN's folder there too it is not asked (the console panel says which
  port to set);
- once 9090 is the set port, found or typed, it is not asked while etaHEN is
  what runs (12800 and FTP tell; an FTP on 1337 with a greeting that names
  nobody does not), and the port stays for when nexHEN is back;
- what answers there without being nexHEN is not asked again until FTP comes
  back; what takes the connection and says nothing is asked again a minute
  later, or at the next check if nexHEN has answered there since FTP came back.

A PS4, or a console not known to be a PS5, is never asked on 9090: a payload
loader listens there. Nor is a PS5's address where another console of the list,
or one that is not that PS5, says that it is (`WhoAnswers`). A console that does
not say who it is (Remote Play off) is taken for the one saved.

Not used:

- The daemon IPC: TCP 9028 on every interface (9030 local), unauthenticated.
  Its `INSTALL_PKG` takes a package, a folder of packages or a URL, and
  installs too. Beside it are `ACTION`, `EXIT_APP`, `SET_SETTING`,
  `SET_PAYLOAD`, `SET_PLUGIN`, `LIST` (`LIST_VERSIONS` lists the games'
  versions, not nexHEN's) and the jail/unjail requests homebrew apps use. It
  is a privileged control channel, so OrbisLink does not use it.
- The package server's other routes: `/add` (a plain-text target), `/upload?name=` (the package as the body),
  `/toggle-delete`.
- The shell (2323), debugger (2159), Discord RPC (8000) and web server
  (8080). The first three are off by default.

Version: `v1.05`, `v1.10` or `v1.50` with a build number, shown on the console and written to the kernel log and its
own log files at boot (`[Boot] nexHEN PS4 v1.10 build 75 starting`, `[Daemon] v1.10 build 75 starting; …`). The
package server does not report it; OrbisLink reads the last such line in `/data/nexHEN/logs/` over FTP, read
only, and shows nothing when there is none.

Found without its port: when nothing answers and `/data/nexHEN` is the only jailbreak folder there, nexHEN is
marked as there by its folder only ([Which jailbreak runs](#which-jailbreak-runs)); the panel says to set the
installer port to 12800 (PS4) or 9090 (PS5).

## GoldHEN and flatz's Remote Package Installer (PS4)

Sources: `github.com/flatz/ps4_remote_pkg_installer`, commit `f128341`
(`server.c`, `main.c`, `README`). GoldHEN is closed source. Its
`github.com/GoldHEN/GoldHEN` README and changelog at `3bb36e7` (v2.3) list
its services. The Remote Package Installer is a separate app, open in the
foreground on the console. The full endpoint table is in
[validation.md](validation.md) §4.

Used:

| What | Where | Request → reply |
|---|---|---|
| Install | 12800 | `POST /api/install` `{"type":"direct","packages":[urls]}` or `{"type":"ref_pkg_url","url":…}` → `{"status":"success","task_id":N,"title":…}` |
| Installed check | same | `POST /api/is_exists` `{"title_id"}` → `{"status":"success","exists":"true"\|"false"[,"size":0x…]}` |
| Progress | same | `POST /api/get_task_progress` `{"task_id"}` → twelve counters (`bits`, `error`, `length`, `transferred`, `length_total`, `transferred_total`, `num_index`, `num_total`, `rest_sec`, `rest_sec_total`, `preparing_percent`, `local_copy_percent`) |
| Task control | same | `POST /api/find_task`, `start_task`, `stop_task`, `pause_task`, `resume_task`, `unregister_task` |
| Uninstall | same | `POST /api/uninstall_game`, `uninstall_patch` (`title_id`), `uninstall_ac`, `uninstall_theme` (`content_id`) |
| Kernel log | GoldHEN, 3232 | a plain text stream |
| Payload loader | GoldHEN BinLoader, 9090 | the payload's bytes |

Notes:

- Numbers come in hexadecimal without quotes, and `exists` is a string.
  The replies are therefore not strict JSON; OrbisLink's parser is tolerant.
- Failures: `{"status":"fail","error_code":0x…}` (a console error code) or
  `{"status":"fail","error":"…"}`. A method or route it does not serve gets
  HTTP 400 `{"status":"fail","error":"Unsupported method"}`.
- Not used: `GET /static/`. `reregister_task_patch` is disabled in its source.

## etaHEN (PS5)

Source: `github.com/etaHEN/etaHEN`, commit `dafa13b` (etaHEN 2.5B).
Files: `Source Code/util/source/DirectPKGInstaller.cpp`, `klog.c`,
`ftp.c`, `shellui/include/defs.h`, `README.md`. Only the installer, kernel log
and loader parts were read.

Read again at commit `eed3b244` (3.0 Beta, 1 January 2027; not tried on a
console): what the table below says is the same. What changed:

- `config.ini` has sections, and `[meta]` `schema_version` tells it from 2.5B's.
  FTP is `[ftp]` `autoload` and `port` (1337); the kernel log, DPI v1 and DPI v2
  are `klog_autoload`, `package_installer_autoload` and
  `package_installer_v2_autoload` in `[services]`. All are off by default. In the
  toolbox they are under *Services*, as in 2.5B.
- Cheats are files right in `/data/etaHEN/cheats/`, with no list
  (`cheat_repository.cpp`). 2.5B reads `json/`, `shn/` and `mc4/` there, and the
  lists beside them.
- The command IPC (9028) answers only the console itself, and only with
  `legacy_cmd_server=true` in `[app_jailbreak]`. 9048 always listens, on the whole
  network: one fixed message shuts etaHEN down (`daemon/source/msg.cpp`).

Used:

| What | Where | Request → reply |
|---|---|---|
| Install (a URL, or a path on the console) | DPI v2, 12800 (`DPI_v2=1`) | `POST /` form `url=<url or path>` → 200 text `SUCCESS: Direct install console Task started for URL: …` or `FAILED: Install failed with error <name>, code <n> (0x<hex>) for URL: …` |
| Told apart | same | `GET /` → its page, titled `etaHEN DPIv2` |
| Kernel log | 9081 | a plain text stream, no banner |
| Payload loader | 9021 | ELF |

DPI v2 has no progress endpoint and no task id, so an install is followed by
what the console downloads from this PC.

Version: `2.5` (`etaHEN_VERSION`), shown on the console only. Neither DPI v2,
klog nor its FTP server says it; the FTP server greets as
`FTP server 1.0A for PS5 by LM` or as ftpsrv.

Not used:

- DPI v1 (9090, a raw JSON socket) and `POST /cleartmp`.
- DPI v2's `GET` of `/data/…`, `/user/…`, `/system/…` and `/mnt/…`: it
  serves the console's files without authentication.
- Discord RPC (8000), the daemon's jailbreak IPC, and PS5Debug.

## Prospero Manager (PS5)

Source: `github.com/notmaj0r/ProsperoMgr`, commit `231363b` (1.2.1), compared
with tags `v1.1` and `v1.2`, GPL-3.0. Files:
`source/backend/src/api_routes.cpp`, `source/backend/include/config.hpp`,
`source/backend/include/http_server.hpp`. Port 7070 (`kHttpPort`).

Used:

| What | Request → reply |
|---|---|
| Name and version | `GET /api/status` → `{"name":"Prospero Manager","version":"1.2.1",…}` (also `author`, `http_port`, `ftp_port`, `elfldr_port`, `uptime_seconds`, `instance_id`, `privileged`) |
| Install (a URL, or a path on the console) | `POST /api/pkg/install` `{"url"}` or `{"path"}` → 200 `{"ok":true,"started":true}`; 400 `{"error":"missing 'path' or 'url'"}`; 409 `{"error":"a PKG install is already in progress"}` |
| Progress until the console has it queued | `GET /api/pkg/status` → `{"phase","loaded","total","speed_bps","content_id","title","error","has_staged_file"}`, `phase` ∈ `idle downloading installing queued error` |

These three routes and their fields are the same in 1.1, 1.2 and 1.2.1.

Not used: everything else it serves, including files, processes, payloads,
accounts, the fan and saves. That includes `GET /api/pkg/installed`, which
could answer the installed check later.

## Generic

Always there. It stands for what any jailbroken console with an FTP server
offers:

- send a package over FTP (to `/data/pkg` by default) and install it on the
  console by hand;
- the kernel log on the port set in the Logs page;
- a payload loader chosen by the file's kind.

It is the last step of every fallback.
