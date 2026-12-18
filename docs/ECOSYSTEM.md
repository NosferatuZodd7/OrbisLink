# NOVA / OrbisLink ecosystem — shared context for agents and contributors

Last updated: 2026-12-11. This file is copied (not linked) into each repository
of the ecosystem; the copy in NOVA-SDK (`docs/ECOSYSTEM.md`) is the reference.
Append to the history and task list instead of rewriting them.

The maintainer writes in Portuguese and expects replies in European Portuguese.
Code, comments, commit messages and docs are in English.

## 0. Rules

- No commit, push, merge, release or tag without the maintainer's explicit
  authorization. On OrbisLink, every push to `beta` publishes a testing
  prerelease; pushing is publishing.
- Few, meaningful commits; never rewrite published history.
- Anonymity: no real names or handles other than `NosferatuZodd7`, no personal
  e-mails, local paths, console identifiers (MAC, PSID, account IDs, serials,
  LAN IPs), tokens, chat/session links, or user screenshots/diagnostics. Grep
  the staged diff against the maintainer's private list (kept outside the
  repositories) before every commit.
- No exploit development, DRM/licence bypass, piracy help or leaked keys.
  Console-only secrets stay on the console.
- Honesty: state what was tested (unit, mock, host, real PS4, real PS5, real TV)
  and what was not.
- Do not modify `third-party/chiaki-ng`; only move the submodule pointer.

## 1. Map

| Project | Role | Licence |
|---|---|---|
| OrbisLink | Desktop app (Qt 6/QML, C++17): FTP, installer, Remote Play (chiaki-ng), save vault, trophies, payloads, klog, phone remote. Branch `beta` = development. | AGPL-3.0-or-later |
| OrbisLinkTV | Android TV Remote Play client (Kotlin, Compose for TV, chiaki-ng via JNI), DS4/DualSense. | AGPL-3.0-or-later (+ OpenSSL exception) |
| NOVA-HEN | Console-side runtime + NOVA Bridge server; PS4 and PS5 backends kept separate. | proposed GPL-3.0-or-later (to confirm) |
| NOVA-SDK | Protocol (`nova::protocol`), C++ client, C ABI, mock Bridge. | Apache-2.0 |
| NOVA Bridge | Versioned JSON-over-WebSocket control plane, contract in NOVA-SDK `docs/PROTOCOL.md`. | — |
| chiaki-ng | Remote Play engine (submodule). | AGPL-3.0 |
| nexHEN | Third-party PS4/PS5 HEN; reference only, see OrbisLink `docs/NEXHEN_STUDY.md`. | GPL-3.0-or-later |

Dependency direction: OrbisLink and OrbisLinkTV are clients; NOVA-HEN is the
console side; NOVA-SDK holds the shared contract. OrbisLink talks to each HEN
through provider adapters (GoldHEN, etaHEN, nexHEN, generic, NOVA), so it never
depends on one payload. Remote Play never depends on the NOVA Bridge.

Branding: each project has its logo under `docs/assets/logo.png` (OrbisLink:
`docs/images/logo.png` and the app icon; OrbisLinkTV: the launcher icon, banner
and About). NOVA and SDK keep their "aurora" gradient discs with their names
(2026-12-13). OrbisLink and OrbisLinkTV share one galaxy orb (azure for
OrbisLink, pink with a "TV" pill for OrbisLinkTV), generated from code in
OrbisLink's `branding/logo/`, the single source of both: its README says which
native render goes where.

## 2. History

- 2026-12-06 — OrbisLinkTV Sprints 0–2 (audit, Gradle/Compose skeleton,
  chiaki-ng native build, discovery, registration, wake-up, encrypted
  credentials, console list).
- dev.146–dev.148 — OrbisLink: klog viewer, DualSense triggers/profiles, Remote
  Play captures, phone page, PS5 saves in the vault, helper re-sign.
- 2026-12-11 — NOVA programme started: Bridge protocol v1.0 draft, NOVA-SDK and
  NOVA-HEN first implementation, OrbisLink provider layer and nexHEN installer
  path, OrbisLinkTV controller/session/stream work, new logos. Details in each
  repository's changelog and `docs/` reports.

## 3. Open tasks (see each repository for detail)

- OrbisLink, 2026-12-11: A1 store update removes the old package first, A2
  overlay clears when frames resume, A3 nexHEN study and install path, A4 disc
  images dropped to install are converted, A5 non-JSON installer replies
  explained, A6 credits show versions and links, A7 chiaki-ng v1.10.1, A8
  creator wordmark, rest-mode button in the stream bar. Still open: A9 (PS5
  `savedata_prospero` logs); hardware checks of rest mode and v1.10.1.
- NOVA: pairing UI in OrbisLink, TLS/ECDH pairing (protocol v1.1), console
  builds of NOVA-HEN (toolchain), hardware validation on PS4 and PS5.
- OrbisLinkTV: hardware validation of streaming and controllers on the
  reference TV, optional NOVA metadata.

## 4. How to start

1. Read this file, then the repository's README and `docs/`.
2. `git status`, `git log --oneline -10`, run the repository's build and tests.
3. Contracts that span repositories go into NOVA-SDK docs first.
4. Small steps, tests with each change, mock before hardware.
5. Ask before committing; run the privacy grep first.
