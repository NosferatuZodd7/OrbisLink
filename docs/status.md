# App status

What is done and what is missing, checked against the code — not against
anyone's memory. When something changes, it changes here too.

Last review: v1.1.0.

## Legend

- ✅ done and tested (automatically, against the mock console, or both)
- 🟡 done but still to be confirmed on a real console
- ⬜ to do
- ➖ decided not to do, with the reason next to it

---

## 1. Installing .pkg files

| | |
|---|---|
| ✅ | Reading the pkg header and PARAM.SFO (title, content ID, category, version, size) |
| ✅ | Files above 4 GB (everything is 64-bit) |
| ✅ | Rejecting files that are not PS4 pkg files, with the reason |
| ✅ | Local HTTP server with `Range`/206 requests — the console downloads in pieces |
| ✅ | URLs with an unguessable token and restricted to the console's IP |
| ✅ | Automatic choice of the local IP on the console's subnet |
| ✅ | Port in use → picks another |
| ✅ | Remote Package Installer API (install, progress, already installed, pause, resume, cancel) |
| ✅ | Malformed installer replies (unquoted hexadecimal numbers, `exists` as text) |
| ✅ | Sequential queue with automatic game → patch → DLC order |
| ✅ | Stall detection (20 s without bytes) and pause when the service goes down |
| ✅ | Persistent queue: closing the app halfway does not lose the list |
| ✅ | Skipping titles already installed (optional) |
| ✅ | Dragging files and folders onto the window (looks for .pkg files inside) |
| ✅ | Choosing between installing and uploading over FTP when dropping |
| 🟡 | A 10 GB+ install on a real console |
| ✅ | Installing automatically after the FTP upload (on a PS4 the file stays on the console and is installed from the PC, because the installer only downloads over HTTP; on a PS5 it is installed by its path there) |
| ✅ | Deleting the uploaded copy from the console after installing |
| 🟡 | Installing on a PS5 through etaHEN's DPI v2: its own protocol (a form with `url`, a path on the console or an http:// address; a text reply), told apart from Remote Package Installer's JSON API by asking; checked against etaHEN's source and the fake console, not yet on a real PS5 |
| 🟡 | A package split into parts (`<name>_0.pkg`, `_1.pkg`…, as large downloads come) shown as one card and joined into one package on this PC — checked against its header's size first (none missing, cut short or named twice), written as `.part` and renamed only once complete and read back, nothing written over, cancellable — then installed like a converted one; also `orbislink-cli join`. A PS5 package in parts (with its `_sc` container part last) is recognised the same way and joined by Packwright (`packwright merge`, which checks its digests). Byte-for-byte checked (SHA-256) on synthetic PS4 packages up to 5 GiB and a PS5 package made by Packwright 1.4.0, not yet with a real split download on a console |
| 🟡 | A game downloaded as an archive (`.zip`, `.7z`, `.rar` and their volumes: `.partN.rar`, `.7z.001`, `.r00`) shown as one card with the package's title, icon and title ID read from the first volume by 7-Zip (the official command-line program, carried by the Windows installer and the AppImage and run as a program of its own); extracted into the output folder (a package in parts inside it joined), then the game, its update and add-ons installed in order; a password asked for in OrbisLink's own dialog and given to 7-Zip through its standard input, kept in memory for the job only; a missing volume, a wrong password, a damaged archive and a 7-Zip without RAR told apart; cancellable. Checked (SHA-256 on the console) with RAR5, 7z and ZIP volumes made by RAR 7 and 7-Zip 23.01, with and without passwords (names protected too, a folder inside with the game and its update), on a fake console, also from the AppImage with the 7-Zip it carries; not yet on Windows nor on a real console |
| ✅ | PS5 fake packages (`\x7FFIH`, and backports `\x7FLIH`): their name, title ID, version and the firmware they need read from the `param.json` inside, official (encrypted) ones told apart and turned away; installed on a PS5 the ways a PS4 package is, never on a PS4 (refused for *Install directly*, only copied over FTP) |
| 🟡 | After a PS5 package is installed, Titan Core (port 8097, firmware 12.00–13.60) asked to look for it and followed until it is ready (or why it is not); without it, what starts a PS5 fake package on that firmware. Checked against Titan Core's source and the fake console, not yet on a real PS5 |
| 🟡 | A PS5 game folder or image of this PC made into a PS5 fake package by ps5upload's converter (downloaded by the first conversion) or Packwright (installed separately), then sent and installed; checked with stand-ins for both command lines and, for ps5upload's 14.0.25 on Linux and Windows, with the program itself on a made-up game folder; not yet with Packwright itself, nor on a real PS5 |
| ✅ | ps5upload's converter downloaded by the first conversion that needs it, once for all those waiting: one version, its SHA-256 written in the source and checked again before each run, https only, gone on from where it was cut, nothing else ever run; tested against a local server, and once from GitHub on Linux and on Windows |
| 🟡 | A PS5 game folder made by the converter into one `.ffpkg` image (or an image of this PC as it is) copied to `/data/homebrew` and ShadowMountPlus asked to look (its API, else started again), what it did said on the card; checked with the stand-ins, ps5upload's 14.0.25 itself on Linux and a fake ShadowMountPlus API, not yet mounted on a real PS5 |
| ✅ | A `.ffpkg` image made by the converter checked before it goes: it must start with the UFS2 file system its name says (an `.exfat` image its boot sector), else it is deleted and the job fails with the reason; tested |
| ✅ | Updates and add-ons in this PC's places that an installed title lacks (a newer version than installed, add-ons it does not have; the same package by size is not offered): on the card, in the details, a filter, and installed in one click |
| ✅ | A game installed on a console copied to another (a PS4 game to any, a PS5 game to a PS5): copied to this PC with its update and add-ons, and the packages queued on that console, with the one in use left as it was |
| 🟡 | Installing on a PS5 through Prospero Manager (port 7070) when there is no DPI v2: its package API (`/api/pkg/install` with a path or an address, `/api/pkg/status` until *queued*), checked against its source and the fake console, not yet on a real PS5 |
| 🟡 | Installing through nexHEN's package server (PS4 12800, PS5 9090): told apart by its queue at `GET /state` (its other routes refuse a GET with 405; only `GET /` and `GET /state` are ever sent, checked by the tests), the install asked with `POST /api/install {"target"}`, found in `/state` by that target once and followed by its item id (its percentage for an install by address or path; done, error and its message; a state it adds later shown as it says it); its refusals' JSON `error` shown in words; its version read from its own log over FTP (read only, once while it goes on answering), and its folder in /data marking it as there. Checked against nexHEN's source v1.05, v1.10 and v1.50 (read as a reference) and the fake console (`--nexhen`), build-verified only, not yet on a real console |
| 🟡 | nexHEN's own queue in the installs panel (on a PS5, without what a card of this app tells): pause, resume, cancel, try again and remove per item, and clear the finished ones (`POST /pause` … `?id=`, `/clear`), read every 2 s while the panel shows; tested against fixtures and the fake console, build-verified only, not on a real console |
| ✅ | An installer that answers but is not the payload's API (a 404/405 page, plain text, another shape): a plain message ("does not offer the Remote Package Installer API", "is not nexHEN's package server") and the next provider is tried, never the JSON parser's own words ("invalid literal (position 0)"); tested against fixtures |
| ✅ | Error 0x80990015 (a task left by an earlier try): the task is removed and the install asked again |
| ✅ | Official (store) packages told apart from fake ones (the header's type field at 0x04, as PS4 PKG Tool does), and a warning before one goes: it installs only with its licence |
| ✅ | The firmware a package needs (PUBTOOLINFO's sdk_ver, else SYSTEM_VER), shown on the queue card and in the library's details, with a warning when a game or update needs more than the PS4 in use runs (its firmware from Remote Play discovery) |
| 🟡 | PS2 games on CD kept as a raw `.bin`/`.cue` (2352 bytes a sector) packed with the ISO inside them, the image the PS2 emulator reads (the raw image made it crash, CE-34878-0); the package is byte for byte the one made from that ISO, not yet run on a real PS4 |
| 🟡 | PS1/PS2 converter: settings kept per game, music tracks of a CD, several discs in one package and covers by serial; tested on made-up discs, the packages not yet run on a real console |
| 🟡 | PS2 patches in converted games (16:9, frame rate, NTSC, 480p, blur, black bars): PCSX2's file for the disc, fetched and translated into the emulator's Lua; the translation of the whole collection gave the same memory as PCSX2's rules on a simulated memory (5,819 patches, no difference), not yet run on a real console |
| 🟡 | PS1 games: the LibCrypt key from a `.sbi`, a `.sub` or the image (a different one on each disc: changed by a script as the disc changes), 60 Hz for a European game, without the logos, a Lua script of the user's; tested on made-up files, not yet run on a real console |
| ✅ | Organising the packages of a folder of this PC: renamed from a pattern of placeholders, numbered in install order, a folder per game, copies of the same package left alone; shown before anything changes |
| 🟡 | Cheats for an installed game, from GoldHEN's cheat repository (and etaHEN's PS5 one on a PS5): the files for the version installed with their cheats' names, sent to the cheat folder of the console's jailbreak (GoldHEN's, etaHEN's and its list, nexHEN's or OnionHEN's) and taken off again; checked against the real repositories, etaHEN's source and the fake consoles, not yet on a real console |
| 🟡 | Game patches on a PS4 (illusion0001's archive): each patch for the version installed with its switch, the file GoldHEN's game_patch plugin reads and the switch named by the same hash it works out (checked against the plugin's own code); not yet on a real PS4 |
| 🟡 | Several consoles: a game goes to each one chosen, with only what each lacks, two sent to at a time; the console in use can be changed meanwhile |
| 🟡 | The same console used by more than one app (OrbisLink TV, another PC): each sees what the others do there, and waits for the same game |
| 🟡 | Sending while Remote Play streams: at half of the best speed seen, 5 MB/s until one is known |

## 2. FTP

| | |
|---|---|
| ✅ | Connection to the GoldHEN server (2121, anonymous, passive) |
| 🟡 | Connection to etaHEN's FTP server on a PS5 (1337, its own port setting) |
| ✅ | FTP on another port: 1337, 2121 and 21 (and 2120 on a PS5) are asked, and the one that greets as FTP is kept |
| ✅ | List, browse, create folder (one already there is fine), delete, rename |
| ✅ | Move between disks (`/data` ↔ USB), where the console cannot rename: copied through the PC, checked, then the original deleted |
| ✅ | Dropping on *Send over FTP* copies to the folder the Files tab has open; any file goes as it is — a disc image, a payload, a package for another console (a PS3 one for RPCS3, told apart by its header) — and only a PS4 package (or a PS5 one on a PS5) is ever installed |
| ✅ | Upload files with progress and cancellation |
| ✅ | Download files to the PC (menu, double click, or a chosen folder) |
| ✅ | Drag from the window to the desktop (downloads to a local cache first) |
| ✅ | Protected areas read-only, unless "advanced mode" is on |
| 🟡 | Files copied at the same time, chosen for each console (1 by default, up to 10): to this PC and between its disks; what is sent from this PC goes one at a time. Tested against the fake console; still to be tried on a real one |
| ✅ | Automatic reconnection with exponential back-off |
| ✅ | Menu per file and per folder |
| 🟡 | Resuming an interrupted upload (`REST`/`APPE` implemented; GoldHEN's server still has to be confirmed to accept it) |
| ✅ | Downloads (files and whole folders) as cards in the queue; one the console breaks (its 426) goes on from where it stopped (`REST`), while each try gets further; tested against the fake console |
| ✅ | Several files and folders picked at once (click, Ctrl+click, Shift+click) and downloaded, moved or deleted together; a folder deleted with everything inside it, what is inside first |
| ✅ | A file being uploaded listed with its percentage as soon as its upload starts; the folder's totals under the list, and its disk's free space when the server says it (`AVBL`: GoldHEN's and etaHEN's do not, so only the totals show) |
| ✅ | Cancelling one transfer no longer stops another running at the same time (the queue and the file list share one client) |
| ✅ | A folder sent over FTP goes whole, with its tree and every file; each upload's size is checked on the console at the end, and sent again when it differs |
| ✅ | An empty folder and one that could not be opened are told apart, with **Try again**; dates shown in one form; links to folders open as folders |
| ✅ | The transfers panel opens only once the console's FTP or installer has answered (or something is queued) — never on an empty list that closes again while they are being checked |
| ✅ | The connection is kept between operations (one login for many listings and transfers; dropped after 20 s of quiet, and when the console changes) |
| ✅ | `MLSD` listings when the server's `FEAT` offers it (exact sizes, dates and kinds), `LIST` otherwise or when `MLSD` fails; tested against the fake console both ways |
| ✅ | Filter by name and order by name, size or date (folders first) |
| ✅ | The keyboard on the list: arrows, Enter, Backspace, Space, Ctrl+A, Delete, F2, Ctrl+C, Ctrl+F, F5, Esc |
| ✅ | Copy on the console (files and whole folders, through this PC, size checked, never into itself; a copy in the same folder named *name copy*) |
| 🟡 | A PS5's programs copied through this PC as they are on its disk, not decrypted by its FTP server (`SELF`), and straight to the copy between two of its drives; checked against test servers, not tried on a real console |
| ✅ | Permissions (`SITE CHMOD`) for one item or several, and through everything inside folders |
| 🟡 | Text files (up to 1 MB) edited and saved back in place; checked against the fake console |
| 🟡 | ftpsrv's `MTRW` and `KILL` (advanced mode), after asking; checked against the fake console, still to be seen on a PS5 with ftpsrv |
| ✅ | Nothing asks the console's FTP before it has answered the check: after a console switch the services count as being checked (no page tries the new console with the old one's state), a late answer about the console before is ignored, and the file list is read the moment FTP answers; Save vault and Payloads say *no FTP* in the navigation |
| 🟡 | Save vault: saves a PS4 copied to a USB drive (`PS4/SAVEDATA`), on the console's drives (`/mnt/usbN`) or on a drive plugged into this PC, shown and backed up into the vault folder (the drive is only read); checked with the fake console and in the tests |
| 🟡 | Save vault: each save's listing data and icon (its entries in `savedata_meta`) backed up with it and put back with it, so the console it goes to lists it by its name and icon instead of *Unknown*; tested against the fake console (a backup made before this has none: backing the save up again brings them) |
| 🟡 | Save vault: a PS5 game's own saves (`/user/home/<user>/savedata_prospero/<TITLE>/sdimg_<dir>`, one encrypted image with its key inside) read, backed up into `PS5/SAVEDATA/<PSID>/<TITLE>` (kept apart from PS4 games' saves of the same names) and put back only over the same save already on the console, the game closed, checked by size; layout from GarlicTransfer's and garlic-worker's source, tested against a fake console, not yet on a real PS5 ([docs/saves/PS5_SAVE_FORMATS.md](saves/PS5_SAVE_FORMATS.md)) |
| ⬜ | Save vault: a PS5 game's save put on a console (or user) that does not have it: refused, since it also needs its row in `savedata_prospero`'s list of saves and adding one is not known to work |
| 🟡 | Saves: PS4 or PS5 told apart from the files alone (the image's PFS version, where the sealed key is, `param.sfo`'s `FORMAT` and `ACCOUNT_ID` format; the title id and folder only as weak signs, never the game's name), *confirmed* only when two strong signs agree, *ambiguous* when any disagree, damage reported, every sign listed; the sealed key's keyset and the oldest PS4 firmware it needs read from its clear header. Tested on synthetic files, not yet on real saves |
| 🟡 | Saves: decrypted save folders (as Apollo, HTOS or GarlicTransfer export them) inspected, duplicated safely, and their copy's `param.sfo` given a new owner (`ACCOUNT_ID`, and Apollo's `PARAMS` user id / OpenPSID HMAC / title id copy) with every other byte checked unchanged; always "metadata only": the result still has to be encrypted by a console. Unit-tested; a result encrypted by a console not yet tried in a game ([docs/saves/RESIGNING_PIPELINE.md](saves/RESIGNING_PIPELINE.md)) |
| 🟡 | Saves: re-sign with a jailbroken PS5 (optional): a PS4 game's save from the vault re-signed for another PSN account by GarlicTransfer's helper (`garlic-local-worker.elf`, GPL-3.0, not shipped: downloaded on request from a pinned commit and kept only with its exact SHA-256, sent to the PS5's ELF loader on 9021, or not sent when the PS5's firmware is known and newer than those the helper knows (14.22), protocol `garlic-local-v1` on 9023), kept as a new save under the new PSID with its listing data; tested against a fake helper, not yet with the real one on a real PS5 |
| 🟡 | Saves: "Prepare for use…" of a decrypted save: a copy re-signed for the account chosen is encrypted by a jailbroken PS5 (GarlicTransfer's helper, its `encrypt` job, the whole folder sent; the result checked as a PS4 image + 96-byte key or a PS5 image), kept in the vault as that account's latest backup with `encrypted_by` noted (shown in Details), and optionally sent to a console as *Send to* does; simple steps on screen, details in the log. Tested against a fake helper, a folder console and a stand-in helper in the app, not yet with the real helper on a real PS5 ([docs/saves/RESIGNING_PIPELINE.md](saves/RESIGNING_PIPELINE.md#3-prepare-for-use-a-decrypted-save-encrypted-by-a-jailbroken-ps5)) |
| ⬜ | Saves: re-signing a PS5 game's save (refused for now: the helper job used is for PS4 games' saves) |
| ➖ | Saves: re-signing (or decrypting, or encrypting) an encrypted save on the PC alone: decided not to, and not possible honestly. The sealed key that wraps a save's key opens only with keys inside the console (`savedatamasterkey`/`savedatamasterhashkey`), never published; every working tool does it on a console. OrbisLink uses no leaked or undocumented key ([docs/saves/OFFLINE_CAPABILITIES.md](saves/OFFLINE_CAPABILITIES.md)) |
| 🟡 | Trophy vault (PS4): a user's trophies read over FTP from the console's own list (`trophy_local.db`, SQLite), each game with its icon, progress and trophies by grade, hidden ones kept hidden; each game's trophy files copied to this PC; another user picked; nothing written on the console. Checked with a fake console holding a list in the layout Apollo Save Tool reads; not yet on a real PS4 |

## 3. Remote Play

| | |
|---|---|
| ✅ | `chiaki-lib` building without changing a line of the submodule |
| ✅ | Console discovery (987/UDP on the PS4, 9302/UDP on the PS5): state, name, version, running game |
| ✅ | A console that changed address is followed: found by its host-id or MAC (Remote Play's search, this PC's neighbour table — Windows and Linux), its address updated with a notice; one-click connect looks for it first. Confirmed on a real network |
| 🟡 | A registered console that never answers the search but took a direct connection is remembered as such: its card, the 🎮 indicator and the hint say *Connects directly* instead of "not responding" while its FTP answers (the sign it is on); its last firmware is kept and shown. Checked with the fake console; the learning itself needs the real PS4 |
| ✅ | A console turned off into rest mode, whose FTP port stays open without a server, is no longer taken for FTP: a silent port counts only 30 s after FTP last answered (or while this app's own transfer keeps it busy); checked with a silent port standing in for the console |
| 🟡 | A console that does not answer discovery: registration opens all the same (as the kind of console saved) and a registered one is connected to directly; the host-id from registration finds it again. Checked in the code paths, not yet on the PS4 that never answers |
| 🟡 | The network search: every interface's broadcast address, three rounds, every address of a small private network one by one, and the ports of a jailbroken console (2121, 1337, 12800) for one with Remote Play off; checked against the fake console and in the tests, not yet on the network that missed a real PS4 |
| ✅ | Several consoles: each in its own box on the stage, with its state; "Add console" scans the network or takes an IP |
| ✅ | One click connects: checks the console, wakes it if in rest mode, waits until it is ready and connects — or opens the registration |
| 🟡 | Waking a console from rest mode (still to be confirmed on a real console) |
| ✅ | PC registration (8-digit PIN + PSN Account ID), with the console's reason when it refuses |
| ✅ | The Account ID is accepted in hexadecimal, decimal or base64, and the app converts it. The three forms are shown under the field, with a switch to reverse the byte order. Each console keeps its own |
| ✅ | Saving and forgetting registered consoles |
| ✅ | Session with video (graphics card when possible, processor otherwise) |
| ✅ | Sound (Opus → PCM → sound card), with format conversion when the card does not accept the console's 48 kHz |
| ✅ | Keyboard as a controller, with chiaki-ng's default map; every key can be changed on the map and is saved |
| ✅ | Physical controller through SDL (DualShock, DualSense and others) |
| ✅ | Account sign-in PIN, when the console asks for it |
| 🟡 | Rest mode from the stream bar (chiaki-ng's goto-bed request), with a confirmation; the flow is checked in the demo session, not yet on a real console |
| 🟡 | chiaki-ng v1.10.1 (f30da0a): the lib builds unchanged and every test passes; not yet streamed on hardware with this version |
| ✅ | Session end reasons in words, instead of a code |
| ✅ | On Linux, a console that hangs up in the middle no longer closes the app: tested with a session against a console standing in. Registering a console has the same protection, without a test of its own |
| ✅ | Discovery, registration, video and sound confirmed on a real PS4 and a real PS5 (1080p at 60 fps) |
| ✅ | Step-by-step log of each attempt (discovery → registration → prepare → connect → first frame), with timings and the exact reason for each failure |
| ✅ | Hardware decoding (d3d11va on Windows, vaapi on Linux, videotoolbox on macOS) with automatic fallback to software |
| ✅ | Microphone: 48 kHz stereo capture, encoded to Opus by chiaki and sent. Off by default and visible while capturing. Confirmed in a voice party on a real PS5 |
| 🟡 | Controller rumble (through SDL) |
| 🟡 | DualSense adaptive triggers on a PS5: chiaki's trigger effects sent as the DualSense report through SDL (2.0.16+), USB and Bluetooth; only the picture played drives them, off when the session ends or the focus moves; a setting. The report is unit-tested; still to be felt on a real DualSense |
| 🟡 | A PS5's haptics felt as rumble (the controller's own audio haptics over USB are for later); a setting. The conversion is unit-tested; still to be felt on a real DualSense |
| ✅ | Controller profiles: named sets of the controller's buttons (and, if chosen, the keyboard's keys): save as, rename, delete, switch, defaults; kept in the settings |
| 🟡 | Screenshots (F12) as PNG at the stream's full size, and recordings (F10) of the stream as it arrives into MKV (H.264 and Opus, no re-encoding), per picture, with a red indicator and the time; stops cleanly under 1 GB free or on a write error. Tested with a small H.264 clip; still to be recorded from a real console |
| ✅ | Touchpad through the mouse |
| ✅ | Full screen (F11, Esc to leave) |
| 🟡 | A session whose connection is lost starts again by itself (8 s with neither picture nor sound, then tries for up to a minute; never wakes a console that went to rest mode, nor insists with one that refuses this PC's registration or version). Checked with made up consoles (`tests/test_stream_return.cpp`); not yet with a real one |
| 🟡 | Two Remote Play sessions at once, on two registered consoles: side by side, one over the other or one small over the other (kept); the picture played takes the controller, keyboard, microphone and sound; a click plays the other; when one ends the other fills the stage. Checked with the demo sessions (`--demo-stream`); not yet with two real consoles, nor known whether one PSN account may stream from two consoles at once |
| 🟡 | Remote Play on one console while another is the console in use (FTP, installer, pages): the session keeps its console, the others can be chosen from the top bar, a page's console button or Settings → Consoles over the picture; the session's console is locked until it ends. The stream bar changes resolution and fps (the session starts again) and shows the connection (this PC's interface towards the console, the picture's share, the ping). Checked with the demo session (`--demo-stream`) and the fake console; not yet with two real consoles |
| 🟡 | Games, store, save vault and payloads as a page over the picture while a session is on screen, with an opacity slider (70–100 %, kept) and the keyboard the page's while it is open; checked with the demo stage, not yet over a real session |
| ✅ | Choosing resolution, fps and bitrate in the settings |
| 🟡 | "The console is not streaming this screen" (a video app): shown on chiaki's word, and gone again when chiaki says so or when the picture comes back, because chiaki-ng does not always report the end. The app learns the block screen from the video (it goes quiet, or a still picture keeps coming at full rate) and ends the notice after two seconds in a row of 10+ fps with a different picture; the state logic and the picture grid are unit-tested, not yet seen on a real PS4/PS5. This is the permanent answer: no NOVA signal will report it (no public way to ask the system, [NOVA_INTEGRATION.md](NOVA_INTEGRATION.md#not-a-nova-matter-not-streaming-this-screen)) |
| 🟡 | Sending a registration to OrbisLinkTV (orbislink-transfer/1, the PC side, NOVA-SDK `docs/REGISTRATION_TRANSFER.md`), only in builds with `-DORBISLINK_WITH_TRANSFER=ON`: on in the testing builds (beta, `-dev.N`), off by default and in the stable releases. Marked experimental in the menu and the dialog, with a notice the first time the dialog opens. From the console chip's menu, *Send the registration to a TV…* picks a registration made with an Account ID, a TV heard on UDP 7720 (listed by its address) or a typed address, the 6-digit code the TV shows, then shows the code to confirm on the TV and its answer; the passcode only when ticked (off each time); the dialog warns first that the TV shares this PC's registration. P-256, HKDF and AES-GCM through OpenSSL; this PC's name is in Settings → Remote Play. Every PC section of the NOVA-SDK vectors passes byte for byte, and whole sessions run over TCP against a test double of the TV; not yet tried with a real OrbisLinkTV |
| ➖ | Remote Play over PSN: decided not to. It needs the official Remote Play app's OAuth client ID and secret (Sony's, which OrbisLink does not ship), a PSN login kept by the app, a libcurl with WebSockets and chiaki-ng's hole punching (some 6,300 lines), and could not be tried here |

## 4. Interface

| | |
|---|---|
| 🟡 | Console providers (docs/PROVIDERS.md): one adapter per payload (NOVA, GoldHEN's Remote Package Installer, nexHEN, etaHEN's DPI v2, Prospero Manager, Generic) behind one interface with NOVA-SDK's vocabulary (ten capabilities, supported/unsupported/untested, six error kinds); detected side by side at each status check; installs, uninstalls and the queue routed to the best provider for each action (Automatic), falling back to the next, with a readable reason when none can (and FTP and install by hand); Prospero Manager only at the versions checked (another version: that action Untested and off; NOVA-SDK's "try anyway" is not offered). The status panel lists each provider found, what it offers and on which port, the versions checked, and which one installs. Tested against recorded, anonymized payload interfaces (`tests/fixtures/providers`) and the fake console, not on a real console |
| 🟡 | The console provider chosen per console (Settings → Consoles → Edit → Provider): Automatic by default, or one provider only; kept with the console and applied at once, without restarting (an install under way keeps its provider); `orbislink-cli --provider <id>` (and `--ps5`). The versions each provider was checked at are shown in the edit form, the status panel and About → Credits. Unit-tested, run in the integration test against the fake console and tried in the app on a virtual display; not on a real console |
| 🟡 | NOVA pairing, in builds with `-DORBISLINK_WITH_NOVA=ON` (off by default and in the stables, on in the testing builds): the 6-digit code NOVA shows on the console's screen, or prints in the output of the tool that loaded it while that tool listens, typed in a dialog from NOVA's page, the pairing kept per console (its host-id, else its address) in an owner-only file, the Bridge's grants and capability manifest after login, and after every login the same provider as at the first (else dropped as provider changed); `orbislink-cli nova-pair` / `nova-status`. See [NOVA_INTEGRATION.md](NOVA_INTEGRATION.md#pairing-optional-build). Tested against NOVA-SDK's mock Bridge and NOVA-HEN's host Bridge (simulated platform); through Connect NOVA, on one PS4 (nexHEN 1.10 build 75); not on a PS5 |
| 🟡 | Send NOVA-HEN, in builds with `-DORBISLINK_WITH_NOVA=ON`: on in the testing builds (beta, `-dev.N`), off by default and in the stable releases, marked as a test version on the page and experimental in the dialog. From NOVA's page (its state also in the sidebar, the toolbar and a line in Settings) or *Prepare the console*, with one question per console (origin, licence, unencrypted traffic) and then each press the yes: NOVA-HEN's newest test version for the console's type, downloaded from its GitHub releases once the console's ELF loader answers and checked against its manifest and GitHub's digest (`nova_release.cpp`; the hash kept per version, the last good file kept for *Reconnect*), or a NOVA ELF the user picks on this PC (ELF magic checked, sent as it is, its SHA-256 logged), sent to the jailbreak's ELF loader (port 9021), the pairing code read from that loader's connection (a NOVA that already runs is used, never sent again, with its version said, nothing is sent when it cannot be told whether one runs, and the app goes on to pair this PC by the code on the console's screen: mock Bridge only), LAN access merged into `/data/nova/config.json` over FTP with a backup (the file is now replaced whole: that way of writing it is not tried on a console yet); *Reconnect* after a restart, without internet, and *Remove NOVA…* (deletes `devices.json`, LAN off, with confirmation); plain errors for an inactive jailbreak, a closed port, a wrong loader, an old ELF. Tested against NOVA-SDK's mock Bridge behind a fake ELF loader, in-memory console files and a made-up GitHub (`tests/test_nova_setup.cpp`); NOVA-HEN's `v0.1.0-dev.1` downloaded from GitHub and accepted by hand on a PC. Tried on one PS4 with nexHEN 1.10 build 75: connecting, pairing, restarting and reconnecting (OrbisLink v1.4.5-dev.172, NOVA v0.1.0-dev.1), updating to v0.1.0-dev.2 and pairing again with `NOTIFY_CONSOLE` (OrbisLink v1.4.5-dev.173); not on a PS5 |
| 🟡 | NOVA's free space and notices on the TV, in builds with `-DORBISLINK_WITH_NOVA=ON`: the internal, external and USB disks on NOVA's page, read every 5 s over one logged-in connection while it is on the screen, no number older than 15 s; and a fixed sentence on the console's screen when a transfer or an install ends, off until turned on. The notices, a USB drive and the internal disk's number passed on one PS4 (nexHEN 1.10 build 75, OrbisLink v1.4.5-dev.173, NOVA v0.1.0-dev.2), which then read once a minute; not tried there: "Install finished.", the number after a file is deleted, and the reading every 5 s; nothing on a PS5. See [NOVA_INTEGRATION.md](NOVA_INTEGRATION.md#ten-step-test-ps4-with-nexhen-110) |
| ✅ | Single window: stream in the middle, queue and FTP in the side panel |
| 🟡 | The frosted glass look: Graphite (dark), Ambient (glass) and Daylight (light) appearances — frosted panes over a soft, warm, out-of-focus room, champagne for what is chosen, a cool accent for what is active; Figtree throughout, technical values in JetBrains Mono; the window as floating panes (navigation with the orb as the way home, toolbar with the console selector, the page, the transfers) and every page, card and dialog redrawn in it; the new orb as the app icon. Checked with the fake consoles in both appearances; not yet on Windows at other DPI scales |
| ✅ | About OrbisLink (Settings, under Update check): emblem, version, channel, licence, the creator's NosferatuZodd7 wordmark and Claude, and the work it stands on, with the console providers it talks to and the versions checked |
| ✅ | Buttons, fields and tabs in the app's style instead of Qt's grey |
| ✅ | Service indicators (Remote Play, FTP, installer) with the reason when they are down; on a PS5 without a jailbreak they are grey and say what is needed |
| ✅ | Automatic check of the IP address while typing |
| ✅ | Drag-and-drop overlay with the two choices |
| ✅ | App, installer and shortcut icons |
| ✅ | Notices inside the window |
| ✅ | No operation fails silently: a click that cannot go ahead says why |
| ✅ | Three themes (dark, glass, light), switched in the settings without restarting; a fourth, Orbit, is listed below |
| ✅ | Dialogs are nearly opaque and dim what is behind them |
| ✅ | A button is never narrower than its text |
| ✅ | Frosted glass language: stacked translucent surfaces, light edge, soft shadows, 28px corners, floating bar and panels, physics-based motion |
| 🟡 | Real blur of what is behind (needs QtQuick.Effects, Qt 6.5+; built here with 6.4, so the effect is layered) |
| ✅ | The title bar asks Windows for its own translucent material (acrylic in the "glass" theme, mica in the others) and, where there is none, the theme colour or the dark bar. The diagnostics say which one was used |
| 🟡 | Whole window translucent with the system material behind the content — means painting the window transparent, which can come out black with software rendering |
| ✅ | A picture of one's own behind the glass (a blurred copy kept in the data folder, blur 0–100%), with the colours taken from it or the theme's own |
| ✅ | Water light: two sheets of a caustic pattern drifting slowly behind the glass; rests during Remote Play and with the window in the background |
| 🟡 | Orbit theme (Graphite and Indigo palettes): an animated scene of our own behind dark glass, drawn by code (Canvas, about 90 polygons a frame, at most 960×540 scaled up), the same frames as the TV's video; Background animation On / Reduced (15 fps) / Off, still while Remote Play streams and while the window is minimised or hidden; text at least 4.5:1 over the scene's brightest pixel. Its buttons, panes and text use placeholder colours derived from the palette until the final ones are chosen. Checked in the build only (unit tests and offscreen captures on Linux with Qt 6.4, without the soft filter, which needs Qt 6.5+); not yet on a real PC or with the filter on Windows. Measured offscreen on the build machine's processor (software rendering, painted on the interface thread): about 20 frames a second at 1280×720 and 1920×1080, so 30 is not reached there |
| 🟡 | A banner about OrbisLink TV under the console cards (only with a console saved, never during a session), with its details, the releases page as a button and a QR code; off for good with × or "Don't show again", back from Settings → General → Tips. No network requests. Checked in the build only (GUI self-tests offscreen and screenshots on Linux); not yet on a real PC |
| ✅ | "Prepare the console": opens on the first start and from the console's card; lists the consoles on the network and what each thing of the one in use is ready for, with at most one button per line. Checked with made-up consoles only |
| 🟡 | Registering for Remote Play through NOVA with no PIN typed (PS5, builds with NOVA): tested against NOVA-SDK's mock Bridge only, never on a console; it needs NOVA v0.1.0-dev.4 or later |
| ✅ | System notifications when a long job ends with the window in the background: Windows (`Shell_NotifyIconW`), Linux (org.freedesktop.Notifications over D-Bus), macOS (osascript); elsewhere the window flashes |
| ✅ | Live log window (Ctrl+L), with a filter and Remote Play detail |
| 🟡 | The console's kernel log (klog) live in the log window: klogsrv and GoldHEN's klog (port 3232) or etaHEN's (9081), with search, only matching lines, pause, copy, export to .txt and reconnecting; the last 20 000 lines kept. Tested against a local server and the fake console, not yet a real one |
| ✅ | Status of the console in use (Settings → Consoles): what its services already said — Remote Play, firmware, running title, FTP server, jailbreak, free space where the server says it — each "not known" with its reason; read-only |
| 🟡 | Phone page: a web page on its own port (8800), off by default and only for the local network, paired with a code, its address also as a QR code (read back by the tests, not yet with a real phone's camera); the queue live, cancel, pause and retry, and files or folders from the phone installed or sent over FTP. No settings, payloads or deleting on it. Tested end to end with a browser at a phone's size against the fake console; in Portuguese or English, as the phone (the refusals a person can meet too; the PC's other messages, such as how to turn an installer on, come in the PC's language); its picture made of lights stops with the page in the background, stands still with reduced motion and gets coarser by itself on a phone that cannot keep up (all three are checked in a browser in the CI: `scripts/check-phone-page.py`), and was seen on a real phone only as a demo with example data, not with the app. Four looks, chosen on the page and kept on the phone (Glass, Tactical, Ember, Bloom), the last two with a scene drawn with letters; checked only in Chromium on Linux. An upload the PC refuses is taken and dropped for up to 256 MB or 10 seconds, so that the browser gets to read the reason; tried with bodies of 1, 5 and 200 MB on Linux and with the Windows build under Wine, and in Chromium on Linux up to 2 GB. Past those bounds the connection is cut, and a browser on Windows may then show a network error instead of the reason. The refusals were not tried on a real phone. |
| ✅ | The settings open at once: the glowing "STABLE" lettering, drawn with Canvas shadows on the processor, held the window for seconds and is plain text now |
| ✅ | Exporting diagnostics to a file, with versions, network, the console's kind and firmware, settings (without secrets), the last Remote Play attempt, Titan Core's last answer about an install and which converters for PS5 games there are, and the end of the log (which has each Titan Core step, the converter's command and, when it fails, its last lines) |
| 🟡 | Health and safety, in the status panel, only when asked (*Check its settings*): nexHEN's `/data/nexHEN/config.ini` read over FTP, read only (never backed up or changed), the activator and its version, each service in `[services]` on or off (its default when the key is missing), and a warning for `websrv`, `shsrv`, `gdbsrv` and `rpcsrv` when on (no authentication was found in any of them); the package server and the daemon's IPC (9028) listed as always on. Unit-tested parser, run in the integration test (`orbislink-cli safety` against the fake console); the panel is build verified only, not on a real console |
| ✅ | A report to share, written only when asked (*Save a report to share*, in the status panel and the log window): the diagnostics with IPv4 and IPv6 addresses (not loopback or masks), MAC addresses, e-mail addresses, account and console ids, the user's folder in paths and the names this app knows (consoles, accounts, the computer's user and name) replaced, on top of the secrets the log already masks. Unit-tested (`tests/test_activator_safety.cpp`) |
| ✅ | English (source language and default) and Portuguese, chosen in the settings; the log and the diagnostics are always in English |
| ✅ | The transfers in full screen: F9 (or the button on Remote Play's bar) shows their column over the picture, a click leaves full screen and opens the panel; F9 is never a console button |
| ✅ | One queue for every job, in three groups (under way, lit and on top; waiting, with a breathing badge; finished, at the end, with one **Clear finished** for all), totals for the round (percentage, jobs to go, time left from its pace) and a compact rail with the jobs when the panel is closed while they run; the tabs only while there is a card |
| ✅ | A converted package deleted from the output folder once the console has it (a setting keeps them) |
| 🟡 | Which jailbreak runs, and which installer, from what answers (nexHEN's package server, etaHEN's DPI v2, the Remote Package Installer, the FTP greeting or etaHEN's FTP port); a folder in `/data` only when none names it and it is the only one, else "HEN" with the reason; the same rule and cases as the TV app ([PROVIDERS.md](PROVIDERS.md#which-jailbreak-runs)). Tested with fixtures and the fake console; the correction is not yet tried on a real console |
| 🟡 | The console chip's firmware (Remote Play discovery) and the jailbreak's version when its FTP greeting gives it; checked with the fake console — GoldHEN's own greeting still to be seen, and etaHEN's does not give it |
| ✅ | Save vault: **Select all** selects everything shown (then **Select none**), and each game a button for its saves |
| 🟡 | Save vault: which backup of a save goes back to the console, chosen by its date in *Send to*, the latest unless another is picked; what the console had is kept first and no backup is deleted. Tested against a folder and a fake FTP server standing in for the console, not yet on a real one |
| ✅ | Saves backed up by themselves when the console's FTP answers (a setting, off by default): what is new or changed, at most every six hours a console, never sent anywhere |
| 🟡 | Captures: the console's screenshots and clips from `/user/av_contents`, small pictures made on this PC, copied to this PC by game or deleted from the console after asking; the PS4's place is from community documentation. On a PS5 the originals are encrypted (`.dat` + `.meta` under `photo/NPXS40087/NPXS40087/<bucket>`), so what is listed are the console's own previews under `thumbnails/` (`.jpg.jpeg`), (then the users' `screenshot` folders if there are none), dated by their name, with no game, and nothing is deleted (a preview deleted would leave its original). That layout is from a third-party tool's source (PS5-Upload-Suite), not yet seen on a real PS5 |
| ✅ | Library: packages in the console's places deleted together, after one question |
| ✅ | Payloads and plugins say what they do: the payload library's words, else what is known of the common ones (GoldHEN's plugins, PS4 and PS5 payloads), else the kind of file and its loader |
| 🟡 | Before a payload goes to a PS5 whose firmware is known, the list of firmwares the ps5-payload-sdk puts in it is read, and a payload that stops before that firmware is asked about first; the save helper is checked the same way. After it, a payload with a known port is asked whether it opened it. The reading was tried on some 90 released payloads; the rest against a fake console, not tried on a real console |
| 🟡 | Before a payload that is an account activator by its file's name (AIO-Activator, np-fake-signin, OffAct) goes to a PS5, or is set to start by itself on one, what it changes is said and asked about; the name is all that is looked at, so one under another name goes with no question. What the app knows of them has no link. Checked against a fake console only |
| ✅ | OnionHEN and ps5debug-NG described, with a link to each one's own page (never a download); HyperHEN described in a line, with no link; Relapse and Byepervisor named only, as jailbreaks, with no link or instructions |
| 🟡 | Titan Core in the PS5 payload library in the testing builds only (`ORBISLINK_WITH_PAYLOAD_FETCH`; the stable builds do not offer it, and it is never taken from the community list), and kstuff-lite, kstuff-ng (two files), kstuff-ng-p2k, nexHEN and etaHEN likewise, each from its own latest release and checked against the SHA-256 the release gives (its checksums file, else GitHub's SHA-256 of the file), kept per release at the first download (the same release with another file is refused); none of these releases' assets yet seen through GitHub's API (Titan Core's file names checked against its README only, etaHEN's `.bin` and tag against the community list's address for it) |
| 🟡 | Homebrew store with several stores at once: prosperostore.net's catalog (homebrew.page until it moved), PKG-Zone (its `store.db`, read through its MD5) and any Homebrew Store added; an app in more than one shows each store's tag and asks which to take it from; a store's packages downloaded (resumed, checked against their MD5) and installed through the queue on a PS4 or a PS5. Always in order of downloads (PKG-Zone's counts, asked one app at a time, one every three seconds, kept a week; the catalog's come with its list), with **PS4** / **PS5** tags on each card and filters for each console. Checked against PKG-Zone's real database and counts and a fake store with the fake console, not yet on a real console |
| 🟡 | A store's package newer than the installed one is offered as an update. The installed version is the higher of `APP_VER` and `VERSION` in the console's copy of the param.sfo (homebrew does not always raise `APP_VER`). The installed one is removed first, since the console does not install a package over itself; when the installer cannot remove it (nexHEN's package server only installs), the update stops and says to delete it on the console. Unit-tested; the conflict was reported from a real PS4 with nexHEN, the fix is not yet checked on one |

## 5. Packaging and CI

| | |
|---|---|
| ✅ | Windows installer (NSIS) with components, firewall rule and shortcuts |
| — | Portable zip for Windows: no longer made (its root held only the command line, and run from inside the zip the window found none of its DLLs); the installer is the Windows download |
| ✅ | .tar.gz for Linux |
| ✅ | mingw cross-compilation for the command line |
| ✅ | Check that the package carries every DLL (Qt, curl, MSVC runtime, FFmpeg, SDL2) |
| ✅ | Detection of missing graphics acceleration, with automatic compatibility mode |
| ✅ | Diagnostics script (`diagnostics.bat`) that collects the logs and the Windows event log |
| 🟡 | AppImage for Linux: the graphical interface with its Qt, its QML modules (and the one Qt's file dialogs need) and Remote Play's libraries (`scripts/build-appimage.sh`, a job of its own in release.yml that does not hold a release back); built and run here, Remote Play in it not yet tried with a console, nor the job on GitHub |
| ➖ | Code signing: decided not to. A certificate costs €200–400/year and this is not sold — the SmartScreen warning can be clicked through |
| ✅ | Update check: reads the GitHub releases, compares by semver, downloads, verifies the SHA-256 and runs the installer |
| ✅ | Stable or testing channel (pre-releases), and the repository is a setting — the project can move without recompiling |
| ✅ | Every push to the `beta` branch publishes a `vX.Y.Z-dev.N` test build, which the testing channel receives; the five most recent are kept |
| ✅ | The Windows dependencies (vcpkg) are cached per vcpkg version, and only after a complete install |
| ✅ | On every push, a look for names `<windows.h>` turns into macros (`scripts/check-win32-names.py`): the Windows build itself only runs on pull requests and by hand |

## 6. Tests

47 automated suites (as registered in this build's `ctest -N`), all running in CI:

| | |
|---|---|
| ✅ | Tolerant JSON, PARAM.SFO, pkg header |
| ✅ | Local HTTP server (including `Range` and IP restriction) |
| ✅ | Install queue (order, stall, pause, persistence) |
| ✅ | FTP listing |
| ✅ | Remote installer protocol against a fake server |
| ✅ | Settings (including consoles, keyboard map and per-console Account ID) |
| ✅ | Keyboard map (defaults, remapping, swapping on conflict) |
| ✅ | Updates: SHA-256 against the NIST vectors, semver ordering, reading the GitHub reply and choosing the channel |
| ✅ | Service checks |
| ✅ | Remote Play discovery against a fake PS4, including the silent periodic check |
| ✅ | Remote Play credentials (including a PS5 saved without the PS5 flag) |
| ✅ | End-to-end integration against the mock console (install, FTP, download back, upload-and-install) |
| ✅ | Saves: the vault against a folder standing in for the console (PS4 and PS5 games' saves, USB drives, listing data, re-signed copies), the console's list of saves, platform detection, sealed keys, PARAM.SFO editing and Apollo's `PARAMS` patches, decrypted folders, stored ZIP and the PS5 helper's protocol against a fake helper — all on synthetic bytes, no real save ([docs/saves/TESTING.md](saves/TESTING.md)) |
| ✅ | Homebrew environment (GoldHEN, etaHEN, nexHEN, NOVA Bridge, unknown) and its capability list from made-up check results; the NOVA Bridge's hello read over a WebSocket from a fake Bridge, in the unit test and the integration test (`mock_console.py --nova-port`) |
| ✅ | Interface: the window opens and draws (smoke test) |
| ✅ | Interface: drag and drop follows the cursor and accepts the file |
| ✅ | Cheats and game patches: the repositories' lists (and the oddly named files in them), the cheat files of each format, a patch XML, etaHEN's lists and GoldHEN's patch switch hash (against values from game_patch's own code) |
| ✅ | Homebrew stores: a store's addresses, its MD5 answer, versions as the stores write them, which console an app is for, how many times an app was downloaded (the store's answer), and reading a `store.db` laid out as PKG-Zone's |
| ✅ | orbislink-transfer/1, the PC side: every PC section of NOVA-SDK's `transfer-v1.json` (names, announcements, codes, payload names and rules, address hints, the five sessions byte for byte, the PC's negative cases) and whole sessions over TCP on loopback against a test double of the TV (saved, declined, wrong code, cancel, timeouts, a busy TV, the TV aborting) |
| 🟡 | Remote Play session with synthetic video, no console (`tests/test_stream_video.cpp`, Linux): a moving pattern encoded by the test in H.264 and H.265, and an Opus tone beside it, handed to the callbacks the app registers with chiaki; decoded on the processor, with every picture's size, colours and order checked up to the window's own frames; a lost frame, broken samples, a change of size, another codec, stopping in the middle and starting again. Not covered: the network, the handshake, the decryption and the joining of packets (chiaki's), decoding on the graphics card, Windows, and what a console's encoder really sends (the app asks it only for H.264 today) |

---

## What it takes to call it ready

In order of importance:

1. **What still needs a real console** (marked 🟡): rumble, waking from
   rest mode, and FTP/installing on a PS5 with etaHEN. It is the step no CI
   machine can take.
2. **A stand-in for the console's side of a Remote Play session.** The test
   with synthetic video starts where chiaki hands over a whole frame. The part
   before it (handshake, encryption, packets, loss and its repair) and the
   decoder of the graphics card still only show with a console in front of you.
3. **AppImage — only if Linux matters.** Today the Linux package only has
   the command line. Still to decide whether it is worth it.
