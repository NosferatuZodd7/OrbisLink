# nexHEN — reference study (task A3)

Source studied: `github.com/ItsJokerZz/nexHEN`, default branch at commit `0b15de9`
(release line v1.05), read on 2026-12-11 and again for the provider adapter
(still `0b15de9`). Only the public source and docs were read; nothing was
built or run, and nothing was tested on a console. What OrbisLink's nexHEN
adapter uses, beside the other payloads, is in [PROVIDERS.md](PROVIDERS.md).

nexHEN is **GPL-3.0-or-later** (`LICENSE`, `REUSE.toml`; some files are
GPL-3.0-or-later from etaHEN / LightningMods and John Törnblom, one BSD-2-Clause
patch). NOVA projects use it as an **architecture reference only**: no code is
copied. Talking to its documented network services from OrbisLink is
interoperability, not reuse.

## 1. What it is

One homebrew enabler for PS4 and PS5 built from one codebase, loaded after a
kernel exploit (it does not contain the exploit; "core HEN features rely on
kstuff"). Parts (`source/`):

| Part | Role |
|---|---|
| `bootstrapper` | the ELF/`payload.bin` you send; starts the daemon and the ShellUI part |
| `daemon` | background services: package server, payload/plugin loading, cheats, fan, FPS, clock, IPC server, etaHEN-compatible IPC |
| `shellui` | system UI integration (toolbox pages in Settings, home folders on PS5, library additions) |
| `common` | shared headers (`ipc.h`, `globals.h`), logging |
| `PS4/` | PS4-only bootstrap pieces |

Build: ps-payload-dev SDK (`github.com/ps-payload-dev/sdk`), one SDK for both
consoles, installed under `/opt/ps-payload-sdk/ps4` and `/ps5`; LLVM ≥ 15,
libc++ step needs Clang ≥ 21 (`docs/building.md`).

## 2. Network services (from `README.md` and `docs/configuration.md`)

| Service | Port | Default |
|---|---|---|
| ELF loader `elfldr` | 9021 | on |
| BIN loader `binsrv` (PS4) | 9090 | on |
| FTP `ftpsrv` | 2121 | on |
| Kernel log `klogsrv` | 3232 | on |
| Web server `websrv` | 8080 | off |
| Shell server `shsrv` | 2323 | off |
| Debug server `gdbsrv` | 2159 | off |
| Discord RPC `rpcsrv` (etaHEN protocol) | 8000 | off |
| Package server | PS4 12800, PS5 9090 | on |
| Daemon IPC (etaHEN-compatible) | 9028 | on |

## 3. Package server HTTP API (`source/daemon/source/pkg_server.cpp`)

- `GET /` → HTML upload page.
- (v1.10, `b27d091`, read on 2026-12-13 for the queue commands: the same routes and
  shapes; `pct` is 0–100 with one decimal, and an install by address or path has
  `sent` and `size` 0, so only `pct` moves. Refusals are JSON
  `{"status":"fail","error":…}`.)
- (v1.50: the same routes; each item also has `speed`, between `size` and `pct`.
  OrbisLink does not use it.)
- `/state` (any method) → JSON
  `{"deleteAfter":bool,"items":[{"id","label","target","state","sent","size","pct","msg"}]}`
  with `state` ∈ `waiting | paused | uploading | installing | done | error`.
- Every other route needs `POST`, otherwise **HTTP 405** `{"status":"fail","error":"This request must be a POST"}`.
  Unknown `POST` routes → **404** `text/plain` "not found".
- `POST /api/install` body JSON: the string after `"target"`, or failing that the
  first string after `"packages"`. The target must be an absolute `.pkg` path or an
  `http(s)` URL. 200 `{"status":"success","message":…,"already_queued":bool}`;
  400 `{"status":"fail","error":…}` on failure. **No task id** is returned; progress is read
  from `/state`.
- `POST /add`, `/upload`, `/clear`, `/remove?id=`, `/retry?id=`, `/pause?id=`,
  `/resume?id=`, `/cancel?id=`, `/toggle-delete`.
- A request with an `Origin` header other than `http://<Host>` is refused with
  **403** "Cross-origin request rejected" (`/` and `/state` are answered
  before that check). A client that sends no `Origin`, as OrbisLink, is not
  affected.
- The port is `NEXHEN_PKG_PORT` (`globals.h`): 12800 on the PS4, 9090 on the
  PS5, on every interface.

Consequence for OrbisLink (bug A5, fixed; a regression test sends every call
of every adapter and of the router to a server that refuses such GETs): the Remote Package Installer (RPI) flow
probes `GET /api/is_exists` (→ 405 here) and reads progress from RPI-only
endpoints (→ 404 "not found"); parsing that text as JSON gives
"invalid literal (position 0)". OrbisLink needs a dedicated nexHEN install path:
`POST /api/install {"target": url}`, then poll `GET /state` and match `target`.

## 4. Daemon IPC (`source/common/headers/ipc.h`)

TCP 9028 on every interface (`listen_on(INADDR_ANY, PORT…)` in
`ipc_server.cpp`), and 9030 on the console itself only. Commands: `ACTION`
(restart ShellUI/daemon, update, clock sync, prepare rest, cheats, launch
payload, payload order, remove from the package queue), `EXIT_APP`,
`INSTALL_PKG` (one string: "a package, folder of packages, or url"),
`SET_SETTING`, `SET_PAYLOAD`, `SET_PLUGIN`, `LIST` (payloads, plugins, pkgs,
queue, cheats, versions — `LIST_VERSIONS` is the installed games' versions,
not nexHEN's), plus etaHEN-compatible jail/unjail requests used by homebrew
apps. It is a privileged control channel reachable from the network with no
authentication. `INSTALL_PKG` would install too, but OrbisLink and NOVA
clients do **not** use this channel: installs go through the package server
(§3), which does only that. NOVA's Bridge deliberately exposes no equivalent of
the jail/unjail or shell commands.

## 4a. Version

`source/common/source/version.cpp`: `VERSION_NAME "v1.05"`, build 63 (PS4) and
30 (PS5). It is shown on the console (toolbox, welcome notification) and
written to the kernel log at boot (`[Boot] nexHEN PS4 v1.05 build 63
starting`, `[Daemon] v1.05 build 63 starting; IPC ports …`). Neither the
package server nor FTP's greeting reports it. Its own log files do
(`/data/nexHEN/logs/daemon.txt`, and the PS4's `bootstrapper.txt`, with the same
lines): the adapter reads the last such line there over FTP, read only, at most
once a minute, and only shows it; the shape of `/state` is what tells this API
apart (and what the test fixtures pin).

## 5. Files (`docs/configuration.md`)

Everything under `/data/nexHEN/`: `config.ini` (`[services]`, `[overlay]`, …),
`payloads.ini` (order, autoload), `plugins.ini` (`[DEFAULT]`, title-ID
sections, `?autoload`), `folders.json` (PS5), `payloads/`, `plugins/`, `pkgs/`,
`cheats/`. NOVA keeps its own data directory and never edits another HEN's
files.

## 6. What NOVA takes from it (ideas, not code)

- One codebase, two platform backends behind narrow interfaces; platform macros
  confined to a small set of files (`__ORBIS__` blocks in `globals.h`).
- Services individually switchable from one config file, off by default when
  risky (shell, debugger) — NOVA keeps that default.
- Compatibility with what clients already speak (etaHEN installer port on PS5,
  GoldHEN layout on PS4) is the main reason users can switch; NOVA's adapter
  model in OrbisLink plays the same role on the client side.
- A queue-based package installer with a state endpoint is simpler for clients
  than per-task ids; NOVA's job model (`jobs.*` + `job.*` events) covers it.

## 7. What NOVA does differently

- An authenticated, versioned Bridge (pairing, scopes, per-message MAC) instead
  of unauthenticated LAN control ports.
- No shell server, debugger or process-control in the public API.
- Capability manifest: features that a platform lacks are reported, not hidden.

## 8. Plan for OrbisLink (PS4 + PS5)

| Step | PS4 | PS5 | Status |
|---|---|---|---|
| Detect nexHEN (`/state` answers with a queue in its shape) | 12800 | 9090 (found by itself: see below) | done, fixtures and mock console only (`src/orbislink/providers/`) |
| Install over `/api/install` + `/state` progress | yes | yes (same API) | done, fixtures and mock console only (`nexhen_provider.cpp`) |
| klog on 3232, FTP on 2121, ELF loader on 9021 | reuse existing clients | same | existing code paths |
| Its own provider adapter: install, install from a path on the console, progress, kernel log — nothing else (no IPC 9028, shell, debugger or RPC) | yes | yes | done, fixtures and mock console only ([PROVIDERS.md](PROVIDERS.md)) |
| Its queue's commands per item (pause, resume, cancel, retry, remove, clear), followed by item id; its version from its log over FTP | yes | yes | done, fixtures and mock console only |
| Validation on a console | needed | needed (never tested on PS5) | pending hardware |

The PS5's 9090 is looked at by itself only on a PS5 where nexHEN alone is
named and nothing answers on the set installer port: the same port can be
etaHEN's optional DPI v1, a raw JSON socket that shows a notification on the
console for every connection it takes. Never on a PS4, nor on one
saved as a PS5 that gives itself away ([PROVIDERS.md](PROVIDERS.md)).
