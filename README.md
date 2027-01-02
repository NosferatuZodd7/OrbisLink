<p align="center"><img src="docs/images/logo.png" alt="OrbisLink logo" width="160"></p>

# OrbisLink

I created this repo to make a jailbroken PS4/PS5 easier to use.
A desktop app (Windows and Linux) that brings together, in one window, **Remote Play** for a PS4 or PS5,
**installing .pkg files by drag and drop**, and an **FTP client** for the console.

> **Status:** stable **v1.4.4**, beta `v1.4.5-dev.N`. Remote Play works on real PS4 and PS5 consoles (discovery,
> registration, 1080p/60 video, sound, microphone, controller and keyboard). Installing pkg files and FTP need a
> jailbroken console that runs an installer and an FTP server: GoldHEN on a PS4; on a PS5 nexHEN, etaHEN, OnionHEN
> with its FTP plugin and Prospero Manager, or the ftpsrv and Prospero Manager payloads. Besides those: a games
> library, the PS1/PS2 converter, a homebrew store of several stores, a save vault and a payload manager; some of it
> is still to be confirmed on real consoles, as [Status](#status) says. The app is in English, with a Portuguese
> translation.

**NOVA ecosystem:** [OrbisLink](https://github.com/NosferatuZodd7/OrbisLink) (desktop app),
[OrbisLink TV](https://github.com/NosferatuZodd7/OrbisLinkTV) (Android TV app),
[NOVA Runtime](https://github.com/NosferatuZodd7/NOVA-HEN) (console services payload, repository `NOVA-HEN`) and
[NOVA-SDK](https://github.com/NosferatuZodd7/NOVA-SDK) (Bridge protocol and client SDK).
How they fit together: [docs/ECOSYSTEM.md](docs/ECOSYSTEM.md).

## Status

Two versions: the **stable** one (v1.4.4, on `main`) and the **beta** (testing builds from the `beta` branch,
`vX.Y.Z-dev.N`), where new work lands first. The app is made for the PS4 and the PS5 alike. To try the beta:
**Settings → Updates → Testing (branch builds)**, or a pre-release from the Releases page.

| Mark | Means |
|---|---|
| ✅ | Verified on a real console (or needs none) |
| 🧪 | Built and covered by automated tests; not yet confirmed on a real console |
| 🚧 | In development |
| — | Does not apply |

### Stable (v1.4.4)

| Feature | PS4 | PS5 |
|---|---|---|
| Remote Play: discovery, registration, 1080p/60 video, sound, controller, keyboard as a controller | ✅ | ✅ |
| Remote Play on a console that never answers discovery: registration opens all the same, and a registered console is connected to directly | ✅ | 🧪 |
| Such a console, once it has taken a direct connection, is remembered: its card and the top bar say *Connects directly* instead of "not responding", and its last firmware stays beside its name | 🧪 | 🧪 |
| The console's Remote Play PINs asked for where they are needed: the 8-digit one when registering, the 4-digit passcode while connecting (then kept for that console) | ✅ | 🧪 |
| A console the router gave another address is found again by its host-id or hardware address (never by a guess) and its address updated by itself, with a notice; connecting to one that does not answer looks for it first | 🧪 | 🧪 |
| Microphone | 🧪 | ✅ (in a voice party) |
| Waking the console from rest mode with one click | ✅ | ✅ |
| Remote Play: several PSN accounts, each with its own PIN, picked on the console's card; no crash when the console is showing a video app | 🧪 | 🧪 |
| Remote Play: Games, the store, the save vault and payloads open over the picture, with a slider for how see-through they are, so the game stays in sight | ✅ | ✅ |
| Remote Play: resolution and fps changed from the stream bar, the connection shown on it (download, upload, ping); one console streaming while another is the one FTP, installing and the pages use | 🧪 | 🧪 |
| Remote Play on two consoles at once: side by side, one over the other, or one small over the other; the controller, keyboard and sound go to the picture played | 🧪 | 🧪 |
| Adding a console: the search asks every network adapter and every address of a home network, and finds a console with Remote Play off by its FTP | ✅ | ✅ |
| The console's firmware and its jailbreak's version (when its FTP says it) beside its name in the top bar | ✅ | ✅ |
| FTP browser: browse, upload, download, rename, delete | ✅ (GoldHEN) | ✅ (etaHEN, ftpsrv) · 🧪 (nexHEN, OnionHEN's FTP plugin) |
| FTP browser: filter and sort (name, size, date), the keyboard (arrows, Enter, Delete, F2, Ctrl+A, Ctrl+F…), copy on the console (files and whole folders), permissions (`SITE CHMOD`), text files edited and saved in place; one connection kept between operations, `MLSD` listings when the server has them; a cancel stops only its own transfer; folders uploaded whole, each file's size checked | ✅ | ✅ |
| ftpsrv's own commands in advanced mode: make `/system` writable (`MTRW`), stop the server (`KILL`) | — | 🧪 |
| Nothing asks the console's FTP before it has answered: after switching consoles the pages wait for the new one; Save vault and Payloads say *no FTP* in the navigation when it does not answer, and what is on the PC (converting a PS2 disc, the store's downloads, saves kept here) stays usable | ✅ | 🧪 |
| FTP found by itself when the set port is silent (2121, 1337, 21, and 2120 on a PS5) | 🧪 | ✅ |
| Files tab: several files and folders picked at once, downloaded, moved or deleted together; folders deleted with everything inside; downloads in the queue that go on after the console breaks them; moving between drives (internal ↔ USB), copied through the PC; a drop goes into the folder that is open | ✅ | 🧪 |
| Sending any file (an ISO, a PS3 package for RPCS3) to the console's memory or a USB drive, as it is — only a PS4 package is ever installed | ✅ | 🧪 |
| Installing .pkg files by drag and drop | ✅ (Remote Package Installer) | 🧪 (nexHEN's package server, etaHEN's DPI v2, or Prospero Manager's API when neither answers) |
| When the installer or FTP is not running, a window says what to do on that console (PS4: open Remote Package Installer, GoldHEN's FTP; PS5: its jailbreak's own, or the Prospero Manager and ftpsrv payloads) | ✅ | ✅ |
| One queue for every job (installs, copies, conversions, the store), in three groups — under way, waiting, finished — with the round's percentage, jobs to go and time left, and a narrow rail with the jobs when the panel is closed; kept across restarts; a system notification when a long job ends; a failed job can be tried again | ✅ | 🧪 |
| Each package says whether it is fake (fpkg) or official, and the firmware it needs | ✅ | ✅ |
| A warning before an official package goes (it installs only with its licence), or a game needing a newer firmware than the PS4's | 🧪 | 🧪 official only (a PS5 runs PS4 games whatever their firmware) |
| PS1/PS2 discs made into PS4 packages (no console needed) | ✅ | ✅ |
| PS1/PS2 packages sent and installed; the package left on the PC deleted once the console has it (a setting keeps them) | ✅ | ✅ sent · 🧪 installed |
| **Games**: one library of every place games can be (the console's `OrbisLinkFPKG` folders, its USB drives and `data/pkg`, this PC's drives and folders), with covers, search and an *Only games* filter; the PS1/PS2 converter in its own tab | ✅ | ✅ |
| Games: pick several and convert, install or delete them together; choose the console's memory, a USB drive or the extended storage | ✅ | ✅ |
| Games: what the console has installed (with each game's name and version), copying a game to this PC, the console's free space | 🧪 | 🧪 |
| Games: uninstalling a game or its update | 🧪 | — |
| Packing a PS4 app folder from this PC into a .pkg and installing it | 🧪 | 🧪 |
| Organising a folder of packages on this PC: names from what they say, install order (game, update, add-ons), a folder per game, copies left alone | ✅ | ✅ |
| Games: **cheats** for an installed game (GoldHEN's cheat repository, and etaHEN's on a PS5) sent to the console's cheat folder or taken off it | 🧪 | 🧪 |
| Games: **game patches** (illusion0001's: 60 FPS, no motion blur, skipped intros…), each with a switch for GoldHEN's game_patch plugin | 🧪 | — |
| PS5 games as folders or images (`.ffpkg`, `.exfat`) put on the home screen through ShadowMountPlus | — | 🧪 |
| **Homebrew store**: the apps of several stores together — prosperostore.net's signed catalog (PS5 app folders), PKG-Zone's packages (PS4, and PS5 where the store says so) and any Homebrew Store you add; an app in more than one shows each store's tag, and installing it asks which to take it from; the most downloaded first, with **PS4** / **PS5** on each app and a filter for each console; install, update, remove; app archives (`.zip`) from this PC | 🧪 | 🧪 |
| **Save vault**: every save backed up to this PC, sent back when the console loses it, or taken to another console of the same PSN account (PS4 ↔ PS5); saves the PS4 copied to a USB drive (on the console or plugged into the PC) are found too; all of a game's saves, or all shown, picked in one click | ✅ | 🧪 |
| **Trophy vault**: a PS4 user's trophies read from the console (its own list, as Apollo Save Tool reads it), each game with its icon, progress and trophies; the trophy files copied to this PC — only read, nothing unlocked | 🧪 | — |
| **Payloads**: what the console keeps in its payload and plugin folders, each with what it does — add, rename, delete, start at boot, run now, edit the settings files; the community's PS5 payload list | ✅ | 🧪 |
| Several consoles, keyboard map, themes and colours, updates | ✅ | ✅ |
| New look: the app as panes of frosted glass over an out-of-focus room, in a dark, a glass and a light theme, chosen at the foot of the navigation or in Personalisation | ✅ | ✅ |
| A picture of your own behind the glass, blurred as you like, with its colours taken for the theme or the theme's own; slow water light moving behind the glass | ✅ | ✅ |
| Installing a package the console already has: says to delete it on the console first, instead of pointing at a Downloads entry that is not there | ✅ | 🧪 |
| Minimal top bar; hovering FTP or the installer shows a card with its state and what to do | ✅ | ✅ |
| **Games downloaded as archives** (`.zip`, `.7z`, `.rar` and their volumes: `.part1.rar`, `.7z.001`, `.r00`…) shown as one game, its title, icon and title ID read from inside; **Extract and install** extracts it, joins a package in parts and installs the game, then its update and add-ons; a password asked for in the app (never saved); 7-Zip comes with the app | ✅ | 🧪 |
| A package split into parts (`<name>_0.pkg`, `_1.pkg`…) shown as one and joined on this PC before it installs (a PS5 one through Packwright, with its `_sc` part); also `orbislink-cli join` | 🧪 | 🧪 |
| **Captures**: the console's screenshots and clips, each opened full size with a click (← → for the next), copied to this PC, deleted from the console | ✅ | 🧪 previews only |
| The games library's grids fill the width, also over Remote Play | ✅ | ✅ |

### New in the beta

In the testing builds (`v1.4.5-dev.N`, from the `beta` branch), not yet in a stable.

| Feature | PS4 | PS5 |
|---|---|---|
| A banner for OrbisLink TV under the console cards: its details, a QR code and the releases link; closed for good with its ✕ or in Settings › General › Tips | 🧪 | 🧪 |
| Settings › Storage: what stopped transfers and earlier copies of apps left on the console, whose it is and how much; deleted one by one, after asking | 🧪 | 🧪 |
| Orbit theme: an animated background drawn by code, Graphite and Indigo palettes, animation On, Reduced or Off; the new app mark in empty states and About | 🧪 | 🧪 |
| Console health and safety: nexHEN's services read from its `config.ini` (read only) with warnings, and a redacted report to share | 🧪 | 🧪 |
| nexHEN installs followed by item: pause, resume, cancel, retry, remove, its version and its refusals in words | 🧪 | — |
| **Console providers**: one interface for each service a console may run — the NOVA Runtime's Bridge, GoldHEN's Remote Package Installer, nexHEN, etaHEN's DPI v2, Prospero Manager; an install goes through the first one that answers and offers installing, else FTP and installing by hand; each provider's checked versions shown in the status panel and the credits | 🧪 | 🧪 |
| The provider chosen per console (Consoles → Edit → **Provider**, *Automatic* by default), switched without restarting; `orbislink-cli --provider` | 🧪 | 🧪 |
| Pairing with the [NOVA Runtime](https://github.com/NosferatuZodd7/NOVA-HEN)'s Bridge (a 6-digit code printed where the payload was loaded) for the console's status and live events; testing builds only, marked experimental | 🧪 | 🧪 |
| The *not streaming this screen* notice also ends when the console keeps streaming a still picture and the picture then changes | 🧪 | 🧪 |
| Sending a Remote Play registration to OrbisLink TV on the local network, after the code the TV shows matches; testing builds only, marked experimental | 🧪 | 🧪 |
| Console environment in *Health and safety*: etaHEN's and ShadowMountPlus's settings read into memory (read only), ShadowMountPlus's API asked for its version, and firmware advice from the app's own table of public chains; testing builds only | 🧪 | 🧪 |
| **ShadowMountPlus page**: its games, mount and unmount, moving a game between drives (followed through a reboot or a lost reply), uninstalling, uploads to the drives it offers, its settings read only; every removal and move asked first; testing builds only, marked experimental ([details](docs/SHADOWMOUNT.md)) | — | 🧪 |
| Images and game folders sent over FTP go up outside the folders ShadowMountPlus scans and are renamed into place once their sizes are right (they are not read back); nothing already there is written over; **Try again** goes on from what arrived; then ShadowMountPlus, when it answers, is asked to list them; firmware library overrides are never sent; all builds | — | 🧪 |
| ShadowMountPlus is never started on its own: **Start ShadowMountPlus again** is a button, and a download for it says where from first and needs a pinned SHA-256; all builds | — | 🧪 |
| Text from the console (FTP greeting, game names, drives, notifications) is always shown as plain text; replies from the console's services are capped in size; all builds | 🧪 | 🧪 |
| Removing an app from the store, uninstalling or moving a game ask first, with Cancel as the default | 🧪 | 🧪 |
| Payload library: Titan Core, kstuff-lite, kstuff-ng, kstuff-ng-p2k, nexHEN and etaHEN downloaded when used, only from their authors' own GitHub releases and only if the SHA-256 matches the one the release gives (its checksums file, else GitHub's SHA-256 of the file); each release's SHA-256 kept at its first download, and the same release with another file refused; origin, version and licence shown and agreed to first; **Update automatically** per tool, off by default; testing builds only ([details](docs/app-guide.md#tools-from-their-authors-testing-builds)) | — | 🧪 |
| The community payload list is never used for kstuff, Titan Core, etaHEN, firmware-library loaders, jailbreaks or the Linux and Windows loaders; all builds | — | 🧪 |

### In development

Nothing outside the beta at the moment: new work lands in the beta first.

Everything still missing, and why, is in [Limitations](#limitations).

## Features

Screenshots made by `scripts/screenshots.sh` against the bundled mock consoles,
with example data only: no real console, network or account is shown.

![Your consoles with the queue](docs/images/01-queue.png)

*Each console (PS4 or PS5) has its own card with its state. One click
connects: the app checks the console, wakes it if it is in rest mode, waits
until it is ready and connects — or opens the registration if this PC is not
registered on it yet. The queue on the right shows each job's speed and time
left.*

| Drag a package onto the window | Registering this PC |
|---|---|
| ![Drag and drop](docs/images/02-drop-overlay.png) | ![Register this PC](docs/images/07-register-console.png) |

*A package dropped on the window installs directly (the console downloads it
from this PC) or goes over FTP; a folder is searched for its packages.*

| Remote Play | Keyboard map |
|---|---|
| ![Remote Play](docs/images/06-remote-play.png) | ![Keyboard map](docs/images/12-keyboard-map.png) |

*720p or 1080p at 60 fps, with sound and the microphone. With no controller
connected, the keyboard acts as one: every key can be changed on the map, and
the change is saved. Remote Play needs no jailbreak; what needs the console's
FTP (the save vault, payloads, transfers) says so instead.*

### Games, store, save vault and payloads

| Games | Games library |
|---|---|
| ![Games](docs/images/13-games.png) | ![Games library](docs/images/14-library.png) |

*Every place games can be, on the console and on this PC. The PS1/PS2
converter makes a PS4 package from a disc in a folder of this PC.*

| Homebrew store | Save vault |
|---|---|
| ![Homebrew store](docs/images/17-store.png) | ![Save vault](docs/images/15-saves.png) |

| Payloads — PS4 (GoldHEN) | Payloads — PS5 |
|---|---|
| ![Payloads](docs/images/16-payloads.png) | ![Payloads on a PS5](docs/images/18-payloads-ps5.png) |

### Files and settings

| Console files (FTP) | File menu |
|---|---|
| ![FTP](docs/images/03-ftp-browser.png) | ![File menu](docs/images/05-file-menu.png) |

*In the FTP browser, every file and folder has its own menu: download to the
PC, copy the path, rename, move or copy on the console, edit a text file in
place, change permissions, delete on the console.*

| Settings | Log and diagnostics |
|---|---|
| ![Settings](docs/images/04-settings.png) | ![Log and diagnostics](docs/images/08-diagnostics.png) |

## Requirements

| Service | Port | How to turn it on |
|---|---|---|
| Remote Play | 987/UDP (PS4), 9302/UDP (PS5), 9295/TCP, 9296–9297/UDP | enable it in the console settings and register the PC |
| PS4 — GoldHEN FTP server | 2121 | comes with GoldHEN, on by default |
| PS4 — Remote Package Installer (flatz) | 12800 | install it and **keep the app open and in the foreground** while commands are sent |
| PS5 — nexHEN FTP server | 2121 | comes with nexHEN, on by default |
| PS5 — nexHEN package server | 9090 | comes with nexHEN; found by itself on a PS5 when the set port is silent |
| PS5 — OnionHEN's FTP plugin | 1337 | put its plugin `FTPS00001.elf` in `/data/OnionHEN/plugins`; packages go through Prospero Manager |
| PS5 — etaHEN FTP server | 1337 | on in etaHEN's toolbox, under Services (3.0 Beta has it off by default) |
| PS5 — ftpsrv payload FTP server | 2121 | load the payload (the app finds the port by itself); the official 0.23 stops at firmware 14.23 |
| PS5 — zftpd payload FTP server | 2120 | load the payload, 1.7.3 or newer on firmware 14.40 or newer (the app finds the port by itself) |
| PS5 — Titan Core (optional: starts PS5 fake packages on 12.00–13.60) | 8097 | load the Titan Core payload on the console (Payloads → Library offers it in the testing builds) |
| PS5 — etaHEN DPI v2 installer | 12800 | on in etaHEN's toolbox, under Services |
| PS5 — Prospero Manager (when there is no nexHEN or DPI v2) | 7070 | load the Prospero Manager payload |

The PS5 FTP port has its own setting, because it differs from the PS4's:
with a PS5 in use, the settings show and edit the PS5 port. When the set
port does not greet as FTP, the app also asks the usual ones and moves to the
one that answers. Installing on a PS5 (nexHEN, DPI v2 or Prospero Manager)
still has to be confirmed on a real PS5.

PS5 fake packages (`PPSA…`) install on a PS5 like PS4 ones, and the app
follows Titan Core preparing them when it runs. A PS5 game folder or image
on the PC, already decrypted, is made into one by the converter of
[ps5upload](https://github.com/phantomptr/ps5upload), which the first conversion
downloads from its author's GitHub, or by [Packwright](https://github.com/itsmemac/Packwright),
installed separately (neither is part of OrbisLink).

A game downloaded as an archive (`.zip`, `.7z`, `.rar`, or its volumes such
as `.part1.rar` and `.7z.001`) shows in the Games section as one game, read
from inside it, and **Extract and install** extracts it (joining a package
in parts), then installs it; a password is asked for in the app. Archives
are opened by [7-Zip](https://www.7-zip.org), which comes with the Windows
installer and the AppImage (nothing else to install); a build of your own
uses an installed one (`7z.exe`, or `7zz`/`7z` on the `PATH`).

## Download

The binaries are produced by GitHub Actions
([the "Release" workflow](.github/workflows/release.yml)):

* **Windows x64** — `OrbisLink-<version>-setup.exe` (installer).
* **Linux x86-64** — `OrbisLink-<version>-x86_64.AppImage` (graphical interface) and
  `orbislink-<version>-linux-x86_64.tar.gz` (command line).

There are two kinds of release:

* **Stable** — `vX.Y.Z`, published on purpose from `main`
  (**Actions → Release → Run workflow** on `main`, with the version). It is
  what the repository page shows as the latest release.
* **Test builds** — `vX.Y.Z-dev.N`, published automatically on **every push**
  to the `beta` branch, as pre-releases (or by hand, with **Run workflow** and
  an empty version). Only the three most recent are kept; of the stables, only the latest.

What is still being tried is only in the test builds: the options
`ORBISLINK_WITH_NOVA`, `ORBISLINK_WITH_TRANSFER`, `ORBISLINK_WITH_CONSOLE_ENV`,
`ORBISLINK_WITH_SHADOWMOUNT` and `ORBISLINK_WITH_PAYLOAD_FETCH`. The build
itself holds to that: CMake stops when any of them is on and the version it is
given (`ORBISLINK_VERSION_NAME`) is a stable release's tag, whatever the
workflow asks for. A release is told by its tag's `v`: `vX.Y.Z-dev.N` is a
test build and any other `v…` a stable one, which is how the workflow and
`scripts/build-*.sh` pass it (`ORBISLINK_VERSION`, with or without the `v`). A
version with no `v` (none given, so `project()`'s, or CI's
`0.0.0-ci-<commit>`) is a local build, never a release: it may turn them on.

There are two branches: `main` is the official one, and stable releases come
from it; `beta` is where changes land first, and they move to `main` once
tested.

FFmpeg, which the Windows builds carry, is one fixed version, checked against
its SHA-256 (`scripts/fetch-ffmpeg.sh`). It is moved to a newer one before each
stable release, and when FFmpeg publishes a security fix.

The app updates itself from here: in **Settings → Updates**, the **Stable**
channel only sees final releases; the **Testing (branch builds)** channel
also sees every test build, and installs it in one click (with the SHA-256
checked before the installer runs).

The Windows installer puts the program in `C:\Program Files\OrbisLink`,
creates Start Menu shortcuts, registers the uninstaller and — if you leave
the option on — **creates the firewall rule** that lets the console download
pkg files from the PC (without it, installs stay at 0 bytes).

## Usage

### Registering Remote Play

On a **PS4**: Settings → Remote Play Connection Settings → Add Device.
On a **PS5**: Settings → System → Remote Play → Link Device, signed in with
the account you will use.

The console shows an 8-digit PIN. Clicking the console's box in OrbisLink
opens the registration, which asks for the PIN and the PSN **Account ID** —
a 64-bit number, not the user name. The field accepts it in decimal,
hexadecimal or base64 and shows the three forms side by side. If the console
rejects it, the app says why (for example, "the console did not recognise
the Account ID").

> **The byte order matters.** Remote Play expects the 8 bytes of the Account
> ID from the least to the most significant. Converting the decimal number
> from PlayStation's site into hexadecimal and then base64 with a generic
> converter produces the reverse order. Paste the decimal number straight
> into the field and the app converts it correctly; or use the "The bytes
> are in the opposite order" switch. Each console keeps its own Account ID.

### Managing consoles

Settings → **Consoles** lists every console saved on this PC. From there you
can switch to one, rename it or change its IP, remove it, add a new one, and
forget this PC's Remote Play registration on it (the next connection then asks
for a new PIN). Registrations left behind by consoles no longer in the list
appear at the end, so they can be forgotten too.

Each console card has two buttons: **Remote Play** (the stream, with FTP and
the installer alongside) and **FTP** (only the file browser, as an alternative
to FileZilla — no jailbreak needed for Remote Play, no Remote Play needed for
FTP). A click elsewhere on the card starts the console's preferred one, chosen
when adding it or in Consoles → Edit → Start with. The FTP button only appears
when the console answers on FTP (a jailbreak: GoldHEN on the PS4; nexHEN, etaHEN
or OnionHEN on the PS5); without it the card has Remote Play alone, and the
preferred start stays on Remote Play. A console with a jailbreak is drawn in
gold, with a badge saying which one it runs (GoldHEN, etaHEN, nexHEN, OnionHEN,
or HEN when it is not known which) — the app tells from what answers and from
the folder each one keeps in `/data`.

Consoles → Edit → **Provider** chooses what installs go through on that
console: **Automatic** (the default) uses the first console provider that
answers and offers it (NOVA Bridge, GoldHEN's Remote Package Installer,
nexHEN, etaHEN's DPI v2, Prospero Manager) and falls back to FTP and
installing by hand; a fixed one is the only one used. The choice is kept per
console and applies at once. `orbislink-cli` takes the same with
`--provider <id>` (and `--ps5` for a PS5). See [docs/PROVIDERS.md](docs/PROVIDERS.md).

Settings → **Account IDs (PSID)** keeps the PSN Account IDs saved on this PC,
each under a username so they are easy to tell apart. They can be added,
edited and removed there, and each console picks the one it registers with
(Consoles → Edit → Account ID). The registration dialog can also fill the
field from a saved one.

### PS1 and PS2 games

**Games → PS1/PS2 converter** finds the PS1 and PS2 disc images in a folder
of the PC and shows them as cards. For each game, or several selected:

- **Convert and install** turns the disc into a PS4 package (a PS2 or PS1
  Classic), sends it to the console over FTP and installs it (Remote Package
  Installer open on the console for that last step).
- **Convert only** leaves the package in an output folder the app remembers —
  for consoles without a jailbreak, or to install later.
- **Send disc file** copies the disc image itself over FTP.

Each game's card follows it on the way, with a loader of its own per step:
amber with a spinning disc while converting, blue with a rising arrow while
sending, green with a breathing box while installing — and a ✓ when it is
done.

Nothing else has to be provided. PS2 discs are converted exactly the way
[easy-ps2-fpkg](https://github.com/spiral009/easy-ps2-fpkg) does it: the first
conversion downloads the emulator files once (about 109 MB, from the
[PS Classics fPKG Builder](https://github.com/SvenGDK/PS-Classics-fPKG-Builder)
release) and keeps them; the package gets the "Jak v2" emulator, its config
with the game's serial, its param.sfo with the game's IDs and name (from the
emulator's title list), the settings known for that game, and its official
cover when there is one. Each game's dialog can change them: the picture's
quality and shape, a real 16:9 view, the patches PCSX2's collection has for
that disc (50 or 60 frames a second, 480p, no blur; experimental), the emulator,
the controller. PS1
discs use the PS1 emulator from the same download, as PS Classics fPKG
Builder does, with their music: a game with one file per track is joined as it
is packed. The discs of one game go into one package.

The rest of **Games** is a library of every place games can be, on the
console and on this PC; a disc found there converts the same way.

## Safety and privacy

For the user's own consoles, for homebrew and copies of games the user
legally owns. **The app does not host or include any games. Its homebrew
stores are run by third parties: it shows what they list and does not review
that content.** It does not run a jailbreak: the console must already be
running GoldHEN (PS4) or a jailbreak such as nexHEN, etaHEN or OnionHEN
(PS5). The homebrew store comes with two homebrew stores — prosperostore.net's
signed catalog and PKG-Zone, the store the PS4's Homebrew Store reads; a store
the user adds is the user's own choice. The Payloads page starts or installs a
payload only when the user asks.

## Building

Dependencies: CMake ≥ 3.16, a C++17 compiler (GCC, Clang or MSVC) and
libcurl.

```bash
# Debian/Ubuntu
sudo apt install cmake build-essential libcurl4-openssl-dev

cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
ctest --test-dir build --output-on-failure
```

On Windows, with vcpkg:

```powershell
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
cmake --build build --config RelWithDebInfo
```

### Building the packages

```bash
./scripts/build-linux.sh      # builds, runs the tests and makes the .tar.gz

sudo apt install mingw-w64 nsis
./scripts/build-windows.sh    # standalone .exe + installer
```

`build-windows.sh` builds from Linux with mingw-w64: it builds a static
libcurl (TLS through Windows' Schannel, no OpenSSL) and links everything
statically.

### Trying it without a console

`tools/mock-console/` has a fake console: an anonymous FTP server and the
installer API on 12800, which really downloads the pkg files from the local
HTTP server with `Range` requests, just like the console does.

```bash
# terminal 1
python3 tools/mock-console/mock_console.py --ftp-port 2121 --api-port 12800

# terminal 2
python3 tools/mock-console/make_test_pkg.py /tmp/game.pkg --padding 4000000
./build/orbislink-cli inspect /tmp/game.pkg
./build/orbislink-cli services --host 127.0.0.1
./build/orbislink-cli install --host 127.0.0.1 --bind 127.0.0.1 /tmp/game.pkg
./build/orbislink-cli ftp-ls --host 127.0.0.1 /data/pkg
./build/orbislink-cli join /path/to/Name_0.pkg       # a package split into parts
```

The same run happens automatically in `ctest -R integration_mock_console`.

### With a real console

```bash
./build/orbislink-cli services --host 192.0.2.42
./build/orbislink-cli install  --host 192.0.2.42 "/path/Game.pkg" "/path/Patch.pkg"
./build/orbislink-cli ftp-put  --host 192.0.2.42 "/path/Game.pkg" /data/pkg/Game.pkg
```

The local HTTP server binds by default to the interface whose subnet contains
the console's IP and only accepts requests from that IP. The first time on
Windows, the firewall asks for permission — it must be granted, or the
console cannot download from the PC.

`orbislink-cli --help` lists every command.

## Limitations

The full list, checked against the code, is in
[`docs/status.md`](docs/status.md). In short:

**Remote Play over PSN.** Local network only. Connecting from outside needs
Sony's *holepunch* infrastructure, which chiaki-ng supports but which needs
an account and an authentication path this project does not have yet.

**Installing on a PS5.** Remote Package Installer's API is not on the PS5,
so the app speaks nexHEN's package server, etaHEN's DPI v2 and Prospero
Manager's package API; they were checked against their source and the mock
console, and still have to be confirmed on a real PS5.

**PS5 game packages.** No open tool builds PS5 fake packages yet, so PS5
games and apps go on the home screen through ShadowMountPlus instead
of being installed.

**Real blur behind the glass.** The visual language is built from stacked
translucent layers. Real blur needs `QtQuick.Effects` (Qt 6.5+), and the
screenshots are built with 6.4.

**Code signing.** The installer is not signed, so Windows shows the
SmartScreen warning on the first run. A code-signing certificate costs a few
hundred euros a year, which is not justified for a project that is not sold.

### Manual test checklist on real consoles

- [x] Remote Play discovery and registration (PS4 and PS5)
- [x] Remote Play registration and connection on a PS4 that does not answer discovery
- [x] Microphone in a PS5 party
- [x] PS2 disc converted, sent and installed on a PS4 (Remote Package Installer)
- [x] PS2 game with settings of its own: the menus of Digimon Rumble Arena 2 on a PS4
- [ ] PS2 game with a script or a 16:9 patch, and one on the "Rogue v1" emulator
- [ ] PS2 game with a 60 FPS patch on each emulator, and a patched game that loads several programs
- [ ] Any PS1 game converted now: each has `--ps1-title-id` in its config
- [ ] PS1 game with a LibCrypt key, one at 60 Hz, and one with a Lua script
- [ ] PS1 game on several discs with a different LibCrypt key on each: past the protection on disc 2, with disc 1's save
- [ ] PS1 game with CD music, and one whose controller setting was changed
- [ ] PS1 or PS2 game on several discs: changing the disc
- [x] FTP on a jailbroken PS5: browse, upload, move folders
- [ ] Waking a PS5 from rest mode with one click
- [ ] Stable stream during a 10 GB+ FTP upload
- [ ] Direct install of a pkg > 4 GB
- [ ] Game + patch + DLC dropped together (order gd → gp → ac)
- [ ] Network drop halfway and resume
- [ ] Windows firewall blocking → correct message
- [ ] FTP upload resume with `REST`/`APPE` (to be confirmed, see `docs/validation.md` §9)
- [ ] Install on a PS5 through DPI v2 or Prospero Manager
- [ ] Moving files between the console's drives
- [ ] Save vault: back up and send back, PS4 and PS5
- [ ] Payloads page on a PS4 and a PS5
- [ ] Homebrew store app installed and on the home screen of a PS5
- [ ] A PKG-Zone package installed from the store on a PS4 and a PS5

## Troubleshooting

**Drag and drop does nothing and the cursor shows the "forbidden" sign.**
The app is running as administrator. Windows does not let you drag files
from Explorer — which runs without elevated privileges — onto a window that
has them, and it blocks the messages without telling anyone. Close it and
open it from the normal shortcut; OrbisLink does not need privileges for
anything.

**Remote Play connects but there is no sound.** Export the diagnostics
(Ctrl+L → "Save report"). The *Remote Play — sound path* section shows the
nine stages between the decoder and the sound card, with their counters, and
says at which one the flow drops to zero.

**I chose 1080p and the picture did not change.** Only the PS4 Pro and the
PS5 do 1080p over Remote Play. On a regular PS4 the console itself lowers the
request to 720p — the app says so when it happens, and the stream bar shows
the real picture size and the measured fps.

**The console rejects the registration.** The app says the console's reason.
"Did not recognise the Account ID" usually means the wrong account, or the
bytes in the wrong order (see [Registering Remote Play](#registering-remote-play)).

**The window does not open at all.** See `IF THE WINDOW DOES NOT OPEN` in the
`README.txt` that comes with the installer: on machines without graphics
acceleration, the next start switches to software rendering by itself.

In every case, the diagnostics (Ctrl+L) say what happened. They do not
include the Account ID or the registration keys — only their lengths.

## Layout

```
src/orbislink/
  common/     tolerant JSON, rotating log, utilities
  net/        sockets, HTTP client (libcurl), local interface choice
  pkg/        PkgInspector, PARAM.SFO parser
  http/       LocalHttpServer (Range/206, tokens, IP restriction)
  installer/  IInstallerBackend, error code descriptions
  providers/  console providers (one adapter per payload) and their router
  ftp/        FtpClient (libcurl)
  queue/      InstallQueue with persistence
  settings/   SettingsStore
  console/    ConsoleManager (service checks)
  stream/     Remote Play on top of chiaki-ng: discovery, registration, session
  qt/         the Qt Quick interface's controllers
qml/                  the interface
tools/cli/            orbislink-cli
tools/mock-console/   fake console + test pkg generator
tests/                unit and integration tests
docs/                 specification, validation, errors, architecture, status
packaging/windows/    installer script (NSIS) and the README that goes inside
scripts/              build, screenshot and check scripts
cmake/                cross-compilation toolchain for mingw-w64
translations/         Portuguese translation (the source language is English)
```

## Documentation

- [`docs/specification.md`](docs/specification.md): the specification, with
  the **[VALIDATE]** points resolved.
- [`docs/validation.md`](docs/validation.md): what was confirmed, where, and
  how it differs from the original specification.
- [`docs/error_codes.md`](docs/error_codes.md): console error codes and the
  ones still without a source.
- [`docs/architecture.md`](docs/architecture.md): modules, threads and flows.
- [`docs/status.md`](docs/status.md): what is done and what is missing,
  item by item.
- [`docs/PROVIDERS.md`](docs/PROVIDERS.md): the console providers, what each
  one offers, the versions checked, and the order *Automatic* tries them in.
- [`docs/NOVA_INTEGRATION.md`](docs/NOVA_INTEGRATION.md): pairing with the
  NOVA Runtime's Bridge.
- [`docs/ECOSYSTEM.md`](docs/ECOSYSTEM.md): how OrbisLink, OrbisLinkTV,
  NOVA-SDK and the NOVA Runtime fit together.

## License

**AGPL-3.0-or-later** (see [`LICENSE`](LICENSE)).

    Copyright (C) 2026 the OrbisLink authors

Remote Play comes from chiaki-ng, which is AGPL-3.0, and that licence is
contagious: if the app is distributed, the source code has to be too. That
is why this repository exists.

The copyright notices of chiaki-ng and the other libraries stay where they
are — they belong to other people and the licence requires keeping them.

The interface is set in [Figtree](https://github.com/erikdkennedy/figtree), by Erik
Kennedy, and its technical values in
[JetBrains Mono](https://github.com/JetBrains/JetBrainsMono), both under the SIL
Open Font License 1.1 (see [`third-party/figtree`](third-party/figtree) and
[`third-party/jetbrains-mono`](third-party/jetbrains-mono)). The Tactical, Ember and Bloom themes
also use Barlow Condensed, Share Tech Mono, Shippori Mincho B1 and EB Garamond, under the
same licence ([`third-party/theme-fonts`](third-party/theme-fonts)), and
its icons come from [Lucide](https://lucide.dev/), under the ISC licence (see
[`third-party/lucide`](third-party/lucide); `scripts/generate-icons.py` turns them into
`qml/orbislink/Icons.js`).

The Windows installer and the AppImage carry the official
[7-Zip](https://www.7-zip.org) command-line program, by Igor Pavlov, run as a
program of its own to open archives: GNU LGPL, with the unRAR restriction
(its code may not be used to make a RAR compressor) and BSD parts; its
`License.txt` goes with it (`gui\7-Zip\License.txt`,
`usr/share/doc/orbislink/LICENSE-7-Zip.txt`). `scripts/fetch-7zip.sh` fetches
a fixed release and checks its SHA-256.

The PS1/PS2 converter builds its packages with a C++ port of the fake PKG
builder of [LibOrbisPkg](https://github.com/maxton/LibOrbisPkg), by maxton,
under the GNU LGPL 3 (see [`third-party/liborbispkg`](third-party/liborbispkg)).
PS2 packages are made as [easy-ps2-fpkg](https://github.com/spiral009/easy-ps2-fpkg)
(MIT) makes them, PS1 packages as
[PS Classics fPKG Builder](https://github.com/SvenGDK/PS-Classics-fPKG-Builder)
does; covers come from [xlenore/ps2-covers](https://github.com/xlenore/ps2-covers)
and [xlenore/psx-covers](https://github.com/xlenore/psx-covers). The settings
some PS2 games need are those of [PS2-Configs](https://github.com/Exodius/PS2-Configs)
(Unlicense).
No Sony emulator, firmware or game is part of OrbisLink: like easy-ps2-fpkg,
it downloads the emulator files at run time from PS Classics fPKG Builder's
release.

Saves: the PARAMS patches of a decrypted save's `param.sfo` (user id,
OpenPSID HMAC, title copy) and the keyset to oldest PS4 firmware table are
ported from [Apollo Save Tool](https://github.com/bucanero/apollo-ps4), by
bucanero, under the GPL-3.0. Re-signing and “Prepare for use” have a
jailbroken PS5 run [GarlicTransfer](https://github.com/earthonion/GarlicTransfer)'s
local save helper (`garlic-local-worker.elf`), by earthonion, under the
GPL-3.0: it is not bundled, but downloaded on demand from a pinned commit and
checked by SHA-256 before use. Both are detailed in
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

Sources consulted to implement the protocols:
[chiaki-ng](https://github.com/streetpea/chiaki-ng),
[Remote Package Installer](https://github.com/flatz/ps4_remote_pkg_installer),
[GoldHEN](https://github.com/GoldHEN/GoldHEN),
[etaHEN](https://github.com/etaHEN/etaHEN),
[nexHEN](https://github.com/ItsJokerZz/nexHEN),
[OnionHEN](https://github.com/aydencharles/onionHEN) and the
[OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain).
Telling official packages from fake ones, the firmware a package
needs and organising a folder of packages follow
[PS4 PKG Tool](https://github.com/pearlxcore/PS4PKGTool), by pearlxcore
(GPL-3.0), rewritten in C++.
The cheats come from the
[GoldHEN Cheat Repository](https://github.com/GoldHEN/GoldHEN_Cheat_Repository)
and [etaHEN's PS5 cheats](https://github.com/etaHEN/PS5_Cheats), its game
patches from [illusion0001's PS4-PS5-Game-Patch](https://github.com/illusion0001/PS4-PS5-Game-Patch),
all downloaded at run time (none is part of OrbisLink).
The homebrew store reads [prosperostore.net's catalog](https://prosperostore.net/)
by its documented API, and Homebrew Store databases (PKG-Zone's and the
like) as LightningMods' [PS4 Homebrew Store](https://github.com/LightningMods/PS4-Store)
reads them; the GoldHEN plugins' descriptions follow the
[GoldHEN Plugins Repository](https://github.com/GoldHEN/GoldHEN_Plugins_Repository).
No app of any store is part of OrbisLink: they are their authors' work,
downloaded when the user installs them.

## Trademarks

"PlayStation", "PS4", "PS5", "DualShock", "DualSense" and "Remote Play" are trademarks of Sony Interactive
Entertainment. This project is not affiliated with or endorsed by Sony.
