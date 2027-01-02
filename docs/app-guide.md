# OrbisLink — how the app is put together

A map of every screen, every button and what it is expected to do. It is
written for people (testers, translators, contributors) and kept up to date
with the code, so a change can be checked against it: if a button here does
something else in the app, one of the two is wrong.

## What the app does

Its jobs, around one PlayStation at a time — the **console in use**:

1. **Remote Play** — the console's picture, sound and controls on the PC.
2. **Files** — packages (`.pkg`) and any other file to the console, over FTP
   or by direct install, and files back from it.
3. **PS1/PS2 games** — disc images on the PC turned into PS4 packages, then
   (optionally) sent and installed.
4. **Save vault** — every save on the console read and backed up on the PC,
   kept as the PS4 keeps saves on a USB drive, and sent to any console of
   the same PSN account (PS4 or PS5).
5. **Homebrew store** — the apps of several stores at once (prosperostore.net's
   PS5 catalog, PKG-Zone, and any Homebrew Store the user adds), looked at
   and installed on a jailbroken PS4 or PS5 in one click.

## Words used in the app

| Word | Meaning |
|---|---|
| Console in use | The one console every action goes to. Changing it is done from the toolbar's console selector, its card on the consoles page or Settings → Console in use. |
| Saved consoles | Every console added; one of them is in use. |
| Jailbreak | GoldHEN, etaHEN, nexHEN or OnionHEN running on the console, or **HEN** when it is not known which. Looked for when its FTP server answers; shown in **gold**. What answers now decides (nexHEN's, etaHEN's or OnionHEN's installer, the name in the FTP greeting); a folder in `/data` counts only when none of them answers and it is the only one. The Remote Package Installer alone does not say which: other jailbreaks run it too ([PROVIDERS.md](PROVIDERS.md#which-jailbreak-runs)). On a PS5 with firmware 14.00–14.42 the jailbreaks are public but experimental; run it again after every restart. |
| FTP | The console's FTP server (jailbreak only). Needed to send files, browse, and to send converted games. |
| Installer | What installs packages on the console: Remote Package Installer (RPI) open on a PS4, nexHEN's package server, or on a PS5 etaHEN's DPI v2 or Prospero Manager. Needed to install. |
| Queue | Everything being sent or installed, one at a time, in order. |
| Classics files | The PS1/PS2 emulator files a converted game needs; downloaded once by the app. |

## The look

Panes of frosted glass float over a soft, out-of-focus room
of warm light. Three appearances share the same shapes — **Dark** (Graphite:
smoked glass over a dim, warm room), **Glass** (Ambient: clearer glass, more
of the room through it) and **Light** (Daylight: white frosted glass over warm
stone). Champagne marks what is chosen, a restrained cool blue what is active
or technical (focus, progress), and green, amber and red are kept for states.
Everything is set in Figtree — titles in the same family, heavier — and what
is copied or compared — addresses, ports, sizes, versions — in JetBrains
Mono. Glass comes in three weights: the window's panes, the toolbars and
menus floating over them, and the barely-there cards inside a pane. There is
no live blur: the room behind is painted already out of focus, so the glass
costs the graphics card nothing.

### Orbit

A fourth appearance, **Orbit**, puts the same dark glass over an animated
scene of our own instead of the room: an invisible orb known only by its
light, with satellites leaving trails of light around it that now and then
link to each other, and a crown of crystal rods in a pinwheel swept by a wave
of light. Every 16 seconds the satellites gather into a tilted ring, turn as
one and scatter back; twice a cycle their trails shrink and they flare. It
comes in two palettes, **Graphite** and **Indigo**, and is the same scene,
frame for frame, as the OrbisLink TV's video (both come from the same code,
with the same seeded random numbers).

- **Drawn by code** (`qml/orbislink/Orbit.mjs`, a Canvas in
  `OrbitBackground.qml`): about 90 polygons a frame, recoloured by the
  palette, painted by the processor on its own thread at no more than
  960×540 pixels and scaled to the window, so its cost does not grow with the
  screen. A soft filter (a low blur laid back over the scene, `OrbitSoft.qml`)
  needs QtQuick.Effects, which is Qt 6.5 or later and a graphics card: the
  Windows builds have it; the Linux builds with Qt 6.4, and software
  rendering, show the scene without it (with Qt 6.4 the log notes once that
  QtQuick.Effects is not installed).
- **Background animation** (Settings → Personalisation, under Orbit): **On**
  (30 frames a second), **Reduced** (15) or **Off** (one still frame). It
  also stands still, on the frame it was showing, while Remote Play streams
  and while the window is minimised or hidden. The app has no power-saving
  or reduced-motion setting of its own and Qt does not report the system's,
  so neither is followed yet. *NOVA*'s page follows this one: its numbers and
  its cable move only with **On**, and never while the window is in the background.
- **Contrast**: the window's pane is a veil of the palette's darkest colour
  at 0.82, so text keeps at least 4.5:1 even over the brightest pixel the
  scene ever draws (the satellites' white cores): text 7.35:1 (Graphite) and
  8.08:1 (Indigo), secondary text 4.71:1 and 5.49:1, accent and champagne at least 4.83:1,
  measured over the
  prototype's frames through the glass layers. The scene shows whole in the
  window's margins and between the panes, and dimmed behind them.
- **Colours**: the buttons, panes and text take colours derived from the
  palette (text from its `dot`, secondary text between `wire` and `dot`,
  accent from `rodEdge`, champagne from `highlight`, the veil from
  `bgOuter`). They are placeholders until the final ones are chosen; each
  palette's fields are set in one place, `Theme.applyBase()` in
  `qml/orbislink/Theme.qml`, and the scene's own colours in `PALETTES` in
  `Orbit.mjs` (`bgInner`, `bgOuter`, `rod`, `rodEdge`, `highlight`, `dot`,
  `glow`, `crystal`, `star`, `wire`).
- Nothing in it comes from a console maker: its geometry, motion, timing and
  colours are the app's own. The code is AGPL-3.0-or-later like the rest.

### Tactical

**Tactical** is a control room on black: amber lines and square corners, names
in condensed capitals, a caution band over a dialog that warns, a field of hexagons
behind the panes, and beside each page's name what it is in Japanese (a
drawing: the page keeps its name, and a screen reader hears only that).
Its starting point is the instrument-panel look of old science-fiction
animation; the drawing, the code and the pictures are the app's own
(`scripts/make-room.py`), and it holds no names, logos or emblems of anyone.

### Ember

**Ember** is warm charcoal by a bonfire: a sword standing in the embers, with
flames that climb it and sparks that rise and go out, all drawn with letters.
The bonfire burns on the consoles page, in a column of its own beside the
cards, and on empty pages; a small window leaves the cards the whole page.

- **Drawn by code, letter by letter** (`src/orbislink/ascii`): plain C++ that
  fills a grid of letters with their colour and their light for a given
  second. The same second always gives the same picture. `AsciiItem`
  (`src/orbislink/qt/ascii_item.h`) turns it into a picture on a thread of its
  own, so a slow computer gets fewer frames and never a slow window: 60 a
  second, then 30, 20, and then larger letters, by itself.
- **When it rests**: during Remote Play, with the window hidden, minimised or
  behind another, on any page that does not show it, and under Motion Reduced
  or Off, where the picture stays still.
- **Settings → Appearance → Scene**: shown or not, sparks, glow, speed, and
  a lighter drawing for a slow computer.
- **Another scene** is one class with two functions and one line in the table
  of `ascii_scene.cpp`; the tests run over every scene in that table.

### Bloom

**Bloom** is Ember's shapes and type in rose, by a flower: loose letters fly
in and gather into a bud on its stem, the bud opens, the rose turns slowly,
and its letters drift away again. It rests, and is set,
as the bonfire is.

What the three share with the TV app is in
[`design/THEMES.md`](design/THEMES.md).

## The window

```
┌ navigation ─┐ ┌ toolbar: [console ⌄] 🎮 FTP 📦 ✦           ⟳  🗎  ▣ ┐
│ (orb) Orbis │ └──────────────────────────────────────────────────────┘
│             │ ┌ the page ─────────────────────────┐ ┌ transfers ─────┐
│ Consoles    │ │ EYEBROW                           │ │ TRANSFERS      │
│ Games       │ │ Title                   [actions] │ │ Console in use │
│ Store …     │ │ ───────────────────────────────── │ │ (Queue|Files)  │
│ Transfers   │ │                                   │ │                │
│ Log         │ │                                   │ │                │
│ ☾ ◐ ☀ ✨    │ │ status line            Local HTTP │ │                │
│ ⚙ Settings  │ └───────────────────────────────────┘ └────────────────┘
└─────────────┘
```

Every part of the window is its own pane: the navigation on the left, the
toolbar across the top, the page in the middle and the transfers on the
right, with a little air between them. Every page starts the same way: a
small champagne eyebrow, its title, one line of what is true right now, and
its own actions on the right.

## Navigation

The pane on the left, from the top:

| Item | What it shows | Click |
|---|---|---|
| The orb (emblem) | OrbisLink; a soft halo breathes behind it and it lifts under the mouse. | The consoles page — during a session, closes the page over the picture. |
| **Consoles** (▶ **Remote Play** while a session runs, with a green dot) | The home page: every console, and the picture during a session. | Opens it; during a session, closes the page shown over the picture. |
| **Games** · **Homebrew store** · **Save vault** · **Payloads** | The pages; the open one sits on a pill of brighter glass. The store only in builds with it. **Save vault** and **Payloads** carry a small *no FTP* when the console in use has been checked and its FTP does not answer (no jailbreak, or its FTP off); folded, a grey dot. | Opens the page — over the picture while Remote Play plays (the same item again closes it). |
| **NOVA** (only in the testing builds) | The state of NOVA on the console in use, in a word and a sign: *connected* (✓), *no answer* (!), *working…* (⋯), *off* (–), *error* (×). Folded, the sign at the icon's corner. | Opens [its page](#connecting-nova). |
| **Transfers** | How many cards the queue has. | Shows / hides the transfers (F9). They open once the console's FTP or remote installer has answered — never while they are still being checked — or while something is in the queue. |
| **Log and diagnostics** | | Log, copy, save a diagnostics file (Ctrl+L), or a report to share with addresses, MAC addresses, ids and names taken out. A second tab, **Console log (klog)**, shows the console's kernel log as it is written, from the klogsrv payload, GoldHEN's or nexHEN's klog server (port 3232) or etaHEN's (9081, with Klog turned on in its settings; on a PS5 known to have firmware 14.00 or newer, the page names nexHEN's only, since klogsrv 0.9 stops at 13.60): search, only matching lines, pause (lines keep coming in behind it), clear, copy, export to .txt; it reconnects by itself while it is meant to be connected. |
| ☾ ◐ ☀ 🌐 ✨ | Only one is lit. | Dark, glass, light or Orbit (the palette in use, Graphite the first time): the plain appearance (custom colours step aside, kept for ✨). ✨ Custom: the saved look chosen in Settings → Personalisation (or the colours set aside); with none yet, opens that page. |
| ⚙ **Settings** | | Settings (Ctrl+,). |
| ‹ | | Folds the navigation to its icons (› opens it again). |

In a window narrower than about 1140 pixels the navigation folds on its own
to its icons, each with its name on hover; nothing is lost. The ‹ / › button
decides instead until the app closes.

## Toolbar

Across the top of the page:

| Item | What it shows | Click |
|---|---|---|
| **Console** selector | The console every action goes to: its kind (PS4, PS5) in a ring, its name, its address and firmware (as Remote Play's discovery reports it, "9.00"; the last one reported is kept with the console, so it shows while the console does not answer the search) and its jailbreak in champagne with its version when its FTP greeting gives one ("GoldHEN 2.4b18"); **HEN** when it is not known which. The tooltip says why, or that only its folder says it. | A list of the saved consoles — one click makes another the console in use, also during a Remote Play session (the session's console is marked *Remote Play* and keeps streaming) — with **Check the services now**, **Show the consoles** (the cards; during a session, Settings → Consoles over the picture) and **Send the registration to a TV…** (below). |
| 🎮 · **FTP** · 📦 | Remote Play, FTP and the installer, each with a dot at the corner: green available, amber checking (it breathes), red not answering, grey not applicable. Hover: a small card with the name, the state in its colour and, when something is off, what to do. | — |
| ✦ | NOVA, with the same sign as in the navigation (only in the testing builds). | Opens NOVA's page. |
| ⟳ | | Checks the services now. |
| 🗎 | | Log and diagnostics (Ctrl+L). |
| ▣ | How many cards the queue has. | Shows / hides the transfers (F9). |

| Console | Its ring | |
|---|---|---|
| Answers on FTP (jailbreak) | Champagne, breathing; the jailbreak's tag beside the name. Sending and installing work. | |
| Answers only for Remote Play | The cool accent, breathing. Remote Play works; sending and installing do not. | |
| Does not answer | Faded, "not connected" ("looking…" while checking). | |
| None saved | "No console yet" — a click opens the consoles page. | |

When FTP is silent on its port, 1337, 2121 and 21 (and 2120, zftpd's, on a PS5) are
asked once a minute; if one greets as FTP the app keeps that port and says so
in the status line.

A port that takes the connection but does not greet counts as FTP only for
30 seconds after FTP last answered (a server busy for a moment, or busy with
this app's own transfer): a console turned off into rest mode keeps the port
open with nothing behind it, so after that FTP is *not answering* — the
transfers close, the pages say *no FTP*, and **Connects directly** goes back
to *Not responding* until FTP answers again.

Remote Play is not needed for anything but the picture: converting, sending
and installing only need the console's FTP (and the installer to install).

Nothing is asked of a console's FTP before it has answered the check. Just
after switching consoles everything counts as *checking* — what the services
said was about the console before — so the Files tab, the save vault, the
payloads, the store, the cheats and the console's library wait for the new
console's answer instead of trying it; a page whose console's FTP does not
answer says so and shows what this PC holds. The Files tab lists the folder
the moment FTP answers.

## Consoles page (home)

Over the cards, the page's head: **Your consoles** and one line of what is
true right now — how many consoles are saved, the one in use,
its jailbreak (and its version when its FTP says it) and its firmware (once
Remote Play discovery said it); on the right, while there is something in the
queue, how many jobs and how fast. Nothing in it is guessed.

One card per saved console, plus **Add console**, in a grid that reflows
with the window. The console in use has a champagne edge; one with a
jailbreak is warmed in bronze.

| On a card | Does |
|---|---|
| Card body (console in use) | Remote Play: connects with one click (wakes it from rest mode if needed). |
| Card body (another console) | Makes it the console in use and connects. |
| **Remote Play** | Same as the body. While connecting: **Cancel** (only this button cancels, and only after a moment, so a double click never cancels). |
| **FTP** | Makes it the console in use and opens the Files tab, without Remote Play. |
| 🔗 | Registers this PC for Remote Play (the console shows an 8-digit PIN). |
| ✕ | Removes the console from the list (asks first). |
| Gold badge | The console has a jailbreak (FTP answers): its name, or **HEN** when it is not known which; the tooltip says why, and warns when two run at once. |
| 👤 Account ⌄ (console in use) | The account (PSID) Remote Play goes in with on this console. A click lists the saved accounts — the one in use ticked, the ones this PC is not registered with on this console marked — and **Manage accounts…** (Settings → Account IDs). The choice is kept for this console. |

The state at the card's foot: **Ready**, **In rest mode**, **Checking…**,
**Not registered for Remote Play**, **Not responding** — or **Connects
directly**, for a console that never answers the network search (some PS4s
do not) but has taken a direct connection from this PC: it is remembered
the first time a session gets in that way, and from then on its card, the
🎮 indicator and the line under the cards say so instead of "not
responding". When the tags under the name take two lines (a narrow window,
a longer jailbreak name, a longer translation), the cards grow to fit them.

One click, one request: after a click the card takes no other until the
console has answered (Remote Play connected or failed, FTP found or not).

**Which account.** Connecting uses the account shown on the card. Only
when the console has none of the saved accounts yet, and two or more are
saved, connecting first asks which one; with one, that one is used. Each account has its own registration on each
console and its own Remote Play PIN — a session never uses another
account's. An account not registered on the console yet goes to
registration first, with the 8-digit PIN filled in when the account has
one saved. When the console asks for the passcode while connecting, the
console's own 4-digit PIN is sent once — or, when the console has none, the
one saved for the account; if there is neither, or the console refuses it,
the PIN is asked for, and the one typed is kept as that console's from then
on. There is no PIN to set when editing a console: each one is asked for
where it is needed.

**A console that does not answer discovery.** Some PS4s never answer the
Remote Play search and still register and stream. When the console does not
answer, connecting does not stop there: an unregistered console opens
registration all the same (registration has its own search, which the
console answers while it shows the PIN), registering it as the kind of
console saved; a registered one is connected to directly, and the session
says itself if the console is not there. The registration keeps the
console's host-id, so it is found again without discovery.

**A console that changed address.** Routers hand addresses out again (after
a power cut, a while away), so a console saved at .20 may come back at .45.
Each saved console keeps what identifies it on the network: the host-id
Remote Play reports and the hardware address (MAC) this PC saw it answer from
— learned the first time it answers as itself, by Remote Play or FTP. About a
minute after the app starts and then every minute (never while a session
streams), the app knocks at each saved address and reads this PC's
neighbour table: a console still there is left alone. One that is not — or
whose address now answers with another machine's hardware address — is
looked for on the network (Remote Play's search, then the neighbour table);
found at exactly one other address, its address is changed by itself, with a
notice, and everything follows (FTP, the installer, the PC's HTTP server).
Nothing moves on a guess: not by name, not when it shows up in two places,
not onto an address another saved console uses. A console that is simply off
is looked for again after 2, then 5, 12 … up to 30 minutes, so the network is
not searched every minute. **Connect** on a console that does not answer
looks for it first ("Looking for it on the network…") and connects at its new
address; **Check the services now** looks for the console in use straight
away.

**OrbisLink TV** (a short banner under the cards, once at least one console
is saved; never on the empty page or during a session): the same author's
app for Android TV, its logo and its name. A click opens its details: what it
does, how to install it (the APK from its releases page), **Open releases
page** (the system browser) and the same address as a QR code, with a
screenshot of it. **×**, or **Don't show again** in the details, turns it off
for good; **Settings → General → Tips** turns it back on. It is static: no
network requests and nothing counted.

**Add console**: name, IP and type; it is probed straight away. Its
**On the network** list searches as it opens (and with **Search again**): the
Remote Play search goes to every network interface's own broadcast address,
three times over three seconds, and on a small private network (a /23 or
smaller, as a home's is) to every address of it one by one — a single
broadcast to 255.255.255.255 can leave through the wrong adapter (a VPN, a
virtual machine's) and some routers do not pass broadcasts between Wi-Fi and
cable. At the same time it looks for the ports a jailbroken console opens
(2121 GoldHEN's, nexHEN's or ftpsrv's FTP, 1337 etaHEN's or OnionHEN's
plugin, 12800 Remote Package Installer or etaHEN's DPI v2), so one with Remote
Play turned off shows up too, marked *its FTP server answered*: **PS4** when
only the installer's port answers, **PS5** when only 1337 does, **FTP** when it
cannot tell (both, or 2121 alone).

### Prepare the console

Opens by itself on the first start, and afterwards from the **⋯** of the card of
the console in use, from the empty Consoles page and from the foot of Settings.
With no console in use (or after **Change…**) it lists the ones that answer on
the network and the saved ones: **Use this one** is the only press. Then one
line for each thing, with what was found, its state (*Ready*, *Needs you*, *Not
needed*, *Could not see*) and at most one button:

| Line | Says | Button |
|---|---|---|
| The console | PS4 or PS5, its firmware and address; resting or not answering | **Change…** |
| Jailbreak | Which one answers. None: it is started on the console, and the line changes by itself once it runs | — |
| Installing packages | Through what, and on which port; or how to turn an installer on | **Use port N**, when the port set here is not the usual one for that console (9090 on a PS5 with nexHEN, or that may be running it; 12800 otherwise). **PS4 or PS5…**, for a console that did not say which (found by its FTP only): port 9090 is only ever asked on a PS5. The answer can be changed at the foot of the screen; what the console itself says wins over it |
| Files (FTP) | The port; or where that jailbreak turns FTP on | — |
| NOVA (builds with NOVA) | What it adds; never needed | What NOVA's page offers next |
| Remote Play | Registered, or *Not needed*: installing goes without it | **Register…**, **Allow…**, **Pair…** or **Use the PIN…** |

Opening it changes and sends nothing: the lines show what the app's usual checks
already said, and follow them. Choosing a console, or closing it, ends the first
start. Once packages can go, it says so and what comes next.

**Register…** (a PS5 with NOVA v0.1.0-dev.4 or later connected) needs no PIN
typed. It first says that for up to 2 minutes the PIN and the account ids of who
is signed in on the console go over the home network without encryption. Only
then, with **Register**, is the console asked who is signed in (with several, you
choose; the one in front on the TV is proposed) and for a PIN, which goes
straight to the registration. Neither is shown or logged, and the app writes over
its own copies as soon as it ends; the libraries it goes through may leave others
in the app's memory until it is closed. An account that registered is kept, as
with a PIN by hand. Closing the window or changing console gives the PIN up. NOVA
has to allow it: **Allow…** changes two lines of its settings after asking (it
then has to start again), and the first time this PC pairs once more, with a
6-digit code from the TV. **Register with a PIN…**, with the PIN from the
console's settings, is always there, and is the only way on a PS4.

## Remote Play session

The picture fills the stage. Moving the mouse shows the toolbar:

| Button | Does |
|---|---|
| *Console name* | Only while another console is the one in use: the console the picture comes from. |
| ▭ 720p · 60 | The picture asked of the console: a click picks another resolution (1080p on a PS5 or a PS4 Pro — a PS4 sends 720p at most —, 720p, 540p, 360p) or 30/60 fps, and the session starts again with it a moment later — the console only takes them when connecting. Meanwhile the picture stays black with *Starting again at…*, full screen and a page open over it stay; **End the session** then stops it from starting again. Chosen while connecting, it applies once the session is in. Kept for next time, as in the settings. |
| Pulse | Hovering shows the connection: what this PC's network interface towards the console receives and sends (KB/s or MB/s; the whole interface, so other traffic counts too), the picture's own share as measured, and the ping — how long the console takes to answer, asked every three seconds. Green up to 20 ms, amber up to 60, red above. |
| 🎮 | Keyboard map: which key presses which button. The touchpad key (T) puts a finger on the left half of the touchpad and then clicks — Select in PS2 games. A controller's own touchpad is passed on as it is (left half Select, right half Start). Keyboard and controller can be used together. Live: a key held on the keyboard, or a button held on the controller, lights up its key and its part of the controller drawing. **Change keys** to rebind: click a key and press the new one; with a controller connected, click a button on the controller drawing and press the controller button that should do it (L2/R2 are triggers and stay). Two keys, or two buttons, swap. **Reset** goes back to the defaults of both. On top, **Profile**: named sets of the controller's buttons (and, if *Keyboard keys too* is ticked, the keys): **Save as…** keeps the ones in use as a new profile, then **Rename…**, **Defaults** and **Delete**; while a profile is picked, changes to the buttons are kept in it. |
| Speaker | Mutes / unmutes the console's sound. |
| ▭ 16:9 / 4:3 / Fill | The picture's shape, one click to the next: as the console sends it (16:9), 4:3 with bars at the sides (PS1/PS2 games come stretched), or stretched to the window. Kept for next time. |
| Microphone | Sends / stops the PC microphone. |
| Transfers | The transfers panel (F9). In full screen, the transfers' column over the picture instead, on the right: the batch's ring and each job under way with its progress; a click on it leaves full screen and opens the panel. F9 cannot be given to a console button. |
| 📷 | A screenshot of the picture (F12): a PNG at the stream's full size, in the captures folder (Settings → Remote Play; *Pictures/OrbisLink* when empty). Right-click opens the folder. |
| ● Record | Records the stream (F10) into an MKV file in the same folder, exactly as it arrives (H.264 picture and Opus sound, nothing re-encoded): its quality is the resolution and bitrate asked for. Red with the time while recording; the dot blinks while it waits for the console's next full picture to start the file. Stops by itself when the session ends, when less than 1 GB is left on the disk or when the file cannot be written, the file finished either way. With two sessions, F10 and F12 act on the picture played. |
| Full screen | Full screen on / off (F11; Esc leaves the session). |
| ☾ | Puts the console in rest mode, after a confirmation: the session ends and the console enters rest mode, as from its own power menu. Wake it again from its card. On a PS5 the question also says to close the game first: with a game from a fake package open or suspended, the console may crash when it wakes and lose the jailbreak. On a PS5 known to have firmware 14.00 or newer it says too that some users report a PS5 that turned itself off in rest mode and then needed a storage repair or a factory reset, which erases everything: turning it off completely is safer. |
| **End the session** | Disconnects. |

**When the connection is lost.** After 8 seconds with neither picture nor
sound, the session starts again by itself: *The connection was lost. Going
back to the game…*, with **Cancel**. It tries for up to a minute, since the
console takes a moment to close the session that was lost. Full screen stays;
a recording ends there and is kept, and the microphone comes back off. A
console that went to rest mode is not woken, and one that is showing something
it does not stream (YouTube, a film) is not a lost connection. A console that
says it no longer accepts this PC's registration, or its Remote Play version, is
not asked again. **Esc** cancels
too (in full screen, the first one leaves full screen); a controller does not.
With one session, choosing another console meanwhile also ends it. When the
minute is over, when the connection is lost more than 5 times in 10 minutes, or
when this PC was asleep in between, the consoles come back with the reason at
the foot. With two sessions, the one that comes back does not take the controls
nor the sound from the other.

**Pages over the picture.** While a session is on screen, the navigation's
Games, Homebrew store, Save vault and Payloads buttons open their page over
the picture instead of in place of it, so the game stays in sight: a panel
sized for the room there is, with a bar on top holding the page's name, an
opacity slider (70 % to 100 %, kept for next time) and ✕. The slider sets how
much of the game shows through the panel; the writing on it stays a step
clearer, and the bar is always clearer still, so it can be found even with
the panel faint. The same button again, ✕ or Esc (once nothing inside the
page took it — the library's Esc first goes up a folder) closes it. While a
page is open the keyboard is the page's, not the console's; it goes back to
the console when the page closes. Full screen (F11) closes the page. Without
a session the pages open in the main area, as always.

**Small windows.** Down to the smallest window (900 × 480) the transfers open
beside the page, never over it: the page gives up the room and lays itself
out again, on one column where it is narrow. They start open in a window
1440 px wide or more, closed in a smaller one; opened there, they fold the
navigation to its icons (its arrow unfolds it); under 1140 px they are a little
narrower too, and unfolding the navigation closes them. A page with a lot at its top (the games, the store,
the save vault, payloads) scrolls as a whole there. A page's buttons move
under its title, on as many lines as they need, instead of cutting it short;
in a low window the FTP's pinned folders are behind the pin button beside the
path; the theme buttons at the foot of the
navigation make way for the pages in a short window (they are also in
Settings → Personalisation); empty pages drop their picture first; and the
stream bar leaves out its readout before its buttons.

**Two sessions at once.** With a session on, **+** on the stream bar starts
Remote Play on a second console registered on this PC (a PS4 and a PS5, or two
of the same kind); while it connects or wakes the console, its picture says so,
with **Cancel**. The two pictures share the stage **side by side**, **one over
the other**, or **one small over the other** in a corner — the layout button on
the bar, kept for next time. One picture is *played*: it has a blue ring and
*played* on its name, and it alone gets the controller, the keyboard, the
microphone and the sound (the other's sound goes quiet; turn it back on from
the bar once it is the one played). A click on a picture, or **Play the other
one** in the layout menu, plays the other. The bar acts on the picture played:
its resolution and fps, its connection, its sound and microphone, **End the
session** (Esc on a picture ends that one). When one ends, the other takes the
whole stage. Each console needs this PC registered on it first, from its card;
whether a PSN account may stream from two consoles at once is up to the
consoles.

**Another console while one streams.** A session keeps its own console: during
it, another saved console can be made the console in use — from the selector in
the top bar (the session's console is marked *Remote Play*), from the console
button on a page (Games, Save vault, Trophy vault, Payloads, Homebrew store, the
transfers panel) or from **Show the consoles**, which during a session opens
Settings → Consoles over the picture. FTP, the installer and every page move to
that console; the picture stays where it is, and the stream bar then names the
console it comes from. So one console can stream (a PS5, say) while files go to
another (a PS4). The session's console cannot be edited, forgotten or removed
until the session ends; once it ends, Remote Play follows the console in use
again. Nothing has to end first: each transfer, conversion or download goes on
with the console it was asked for, and its card names that console.

Video apps (YouTube, Netflix…) and other protected screens are not sent over
Remote Play. While the console shows one, the picture stays dark with a
notice saying so; the session carries on, and the picture comes back once
the console goes back to a game or the home screen (PS button).

### Connecting NOVA

**NOVA**, in the navigation, is about the console in use, in two tabs. **Console**
comes first once NOVA is connected, and **Connection** until then.

**Console** (new, not tried on a console yet) shows how it is now: the temperatures
since you opened the page, the fan, the processor and the running game's memory, for
how long it has been on, and its free space. The numbers change every 5 seconds, and
what the console does not say has no line. **Restart** and **Turn off** ask first and
say what is lost: what a game has not saved, and the jailbreak and NOVA, to be run
again. They wait for this app, a phone or a TV that is sending something to that
console. The first time, **Allow…** writes the permission in NOVA's settings; it works
after the console restarts, and a code on the TV gives it to this PC alone.

On a PS5, **Installs** is the console's own queue: each package with who asked for it,
**Pause**, **Go on**, **Clear finished** and the cross that takes one off it. It needs
**NOVA's toolbox**, which the app sends after NOVA (there is a box for it in the window
that sends NOVA) and never beside another HEN: with nexHEN, etaHEN or OnionHEN running,
installs go through that one, as always.

**Connection** has the rest. A cable between the
console and this PC says how things are: whole while NOVA answers, cut when it
does not, dashes while it was never connected; the words say the same. The page
has one main button, for what comes next: **Send NOVA-HEN**, **Pair** or **Check
again**. Settings → Consoles has a line with the state and a button that opens
the page.

**Send NOVA-HEN**, also in *Prepare the console*, puts the NOVA Runtime on a
console whose jailbreak is running and pairs this PC with it, with no code to
type. The first time for each console one window says where NOVA comes from
(`github.com/NosferatuZodd7/NOVA-HEN`'s releases), its licence, and that its
traffic is not encrypted, so for the home network only; its **Send** is the yes.
From then on the button sends at once, newer versions too, and nothing goes
without a press. The app first looks at the console: with the jailbreak off it
says so and downloads nothing; with a NOVA already running it sends none, unless
there is a newer version (*To update NOVA*, below), says which version that is
and goes on to the pairing; and when it cannot tell, it
says so and the button is **Check again**. If that goes on, restart the console
and run the jailbreak. Otherwise it downloads the newest test version for the
console's type (PS4 or PS5, never the other's), sends it only if its size and
SHA-256 are the ones its release gives, turns on NOVA's LAN access over FTP
(keeping a backup of its settings), lets NOVA tell the apps which jailbreak runs, and sends it to the jailbreak's ELF loader
(port 9021). **Cancel** stops it until something on the console changes. If NOVA
does not answer after that, the app says so, with the console's system version
when it knows it, and what to try. Like sending a registration to a TV, it is
only in the testing builds (`-DORBISLINK_WITH_NOVA=ON`), not in the stable
releases, and its page is marked *Test version*. It has been tried on one PS4;
not on a PS5.

The last checked file for each console type stays on this PC. After the console
restarts, **Send NOVA-HEN** sends the newest one and logs in with the saved
pairing; when GitHub cannot be reached it sends the kept one, and says which
version that is. **Reconnect**, beside it once you said yes for that console,
sends the kept one without asking GitHub, and **Another version…** opens the
window for a file of yours.

**NOVA already running**, sent by another PC or by OrbisLink TV: the same version
is not sent again. **Send NOVA-HEN** goes straight to the pairing, as **Pair** does:
type the 6-digit code that appears on the console's screen (NOVA v0.1.0-dev.3 or
newer; with an older one, restart the console and send NOVA-HEN from this app). The apps then use the same NOVA at
the same time, and forgetting one leaves the others paired.

**To update NOVA**, press **Send NOVA-HEN** when the page says that there is a
newer version (*Prepare the console* has the same button): the new one takes the
place of the one that runs, with no restart and no new pairing. That takes a few
seconds, 30 at most, and the other apps connected to NOVA connect again by
themselves. With Remote Play on with that console the app asks first. NOVA
v0.1.0-dev.4 and older cannot make room for a newer one: this once, restart the
console, run the jailbreak again, then press **Send NOVA-HEN**; the page shows
these three steps, and the button is off until NOVA stops answering. Nothing is
replaced without your press. An older version, the same one, a build that is not
a release and a file of yours never replace the one that runs. When the one that
runs does not make room, the app says so and goes on using it; when none answers
afterwards, restart the console. Not tried on a console yet. Which version is
the newest is asked as the page opens, once an hour at most; with looking for
updates off in Settings, only **Check again** asks. A NOVA that does not say
exactly which one it is shows as *dev.2 or earlier*.

**Choose a file from this PC…** sends a NOVA ELF of yours instead (one you
built or trust: there is no checksum the app knows, so it is sent as it is; a
file that is not an ELF is refused).

#### Free space and notices on the TV

Two switches on the page, for each console. What you choose before connecting goes
with NOVA; with a NOVA that already runs, the page says that the console has to
restart and shows the three steps until NOVA runs with it.

**Show the free space of the disks** shows the console's internal disk, the
external one and the USB drives plugged in. It is read as the page opens, with
**Check again**, and every 5 seconds while it is on the screen; the numbers change
in place, and a USB drive's line comes and goes with the drive. A number is never
older than 15 seconds: after that a disk that cannot be read says so.

On a PS4, a note stands beside the internal disk's number:

- The PS4's storage screen does not count the files in /data, so it may show more
  free space.
- In Portuguese: O ecrã de armazenamento da PS4 não conta os ficheiros em /data,
  por isso pode mostrar mais espaço livre.

**Tell me on the console's screen…** shows a short notice on the TV when a
transfer or an install made by this app ends. It is off until you turn it on,
for each console. The notice is always one of the same sentences, with no name
of a game, a file, an account or a console, but whoever sees the TV, a recording
or a broadcast sees it. **Send a test notice** tries it; the app knows that it
was sent, not that it was seen.

The notices need a permission of their own. A PC paired without it pairs again: the
page's button is then **Pair**, the app explains it before, and the pairing you have
goes on working if you change your mind. A NOVA that is already running shows the new
code on the console's screen (NOVA v0.1.0-dev.3 or newer). An older one cannot:
restart the console, run the jailbreak, then press **Send NOVA-HEN**.

Under them, the page says in plain words what NOVA lets this PC do, with the
technical names under **Details**; shows NOVA's own log when you open it; and, apart
from the rest, ends the pairing: **Forget this PC** drops only this PC's, and
**Remove NOVA…** asks first and disconnects every device paired with that NOVA, the
TV too. It works over FTP, with no NOVA answering.

Both are off in NOVA itself until its settings file turns them on, and an older
NOVA has neither; the page says which it is. Both have been tried on one PS4
(nexHEN 1.10 build 75, OrbisLink v1.4.5-dev.173, NOVA v0.1.0-dev.2); not on a PS5.
"Install finished." and the free space after a file is deleted have not been seen
there yet.

### Sending a registration to a TV

**Send the registration to a TV…** (the console selector's list) hands a
Remote Play registration made on this PC to OrbisLinkTV on the same network,
so the TV streams without registering with a PIN of its own
(orbislink-transfer/1, NOVA-SDK `docs/REGISTRATION_TRANSFER.md`). It is
experimental (marked so in the menu and the dialog) and only in builds
configured with `-DORBISLINK_WITH_TRANSFER=ON`: the testing builds
(`vX.Y.Z-dev.N`, the Testing channel) have it; the stable releases and a
build from source with the defaults do not, until it has been tried with a
real OrbisLinkTV. It only sends, from this PC to a TV.

The first time the dialog opens it says what is sent (the chosen console
and account's registration, encrypted for the TV that shows the code), that
it goes only over the local network and only after the TV's code matches,
and that it can be cancelled; **Continue** hides that for good (kept in the
settings). No code is remembered.

The TV shares this PC's registration: the console sees both as the same
device, and removing that device on the console cuts off this PC and the TV
alike. The dialog says so before anything is sent.

1. Choose the console and account: only registrations made with an Account
   ID are offered. **Include the passcode** is off each time the dialog
   opens, and greyed out when no 4-digit passcode is saved for the console
   or its account.
2. Choose a TV: those announcing on the network are listed by their address
   and port, with the name they announce under it (unverified); a TV that
   is not listed is reached by typing the address it shows (`192.0.2.20`, or
   with a port, `192.0.2.20:7722`).
3. Type the 6-digit code the TV shows. Until it matches, the TV is named by
   its address only; after three wrong codes the sending is cancelled.
4. Type the 4-digit code shown here on the TV, and confirm there. The dialog
   says whether the TV saved it, declined it, or gave no valid answer (then
   look on the TV).

This PC's name, as the TV shows it, is in Settings → Remote Play (*This PC's
name*, no digits). Nothing about a sending goes to the log but that it
happened and how it ended.

## Transfers

### Queue tab

The pane on the right. The tabs (Queue, Files) only show while there is a card:
with none, the transfers are the Files tab alone. Hidden while jobs run,
they leave a narrow column with each job's progress; a click brings them back.

Every job is a card — whatever it is: a send or install, a conversion, a copy
to this PC, a store install, a library job — in three groups, each named on
its first card: **Under way** on top (lit, a little apart from the rest),
**Waiting** (their icon's badge breathes in grey: in line, not stuck), and
**Finished** at the end, with **Clear finished**, which clears every
finished card of every kind. A card moves between them without the list
jumping.

Each file being sent or installed is a card: title, size, state, bar,
speed and time left. A package's card also says the firmware it needs
(*FW 9.00*), and, in amber, what to know before it goes:

- **An official store package** (Sony-signed, not a fake package): it
  installs only with its licence — a jailbroken console takes fake packages
  (fpkg). Told apart by the package header's type field, as PS4 PKG Tool does.
- **A firmware above the PS4's**: a game or its update made for a newer
  firmware than the one the console in use runs (as Remote Play discovery
  reports it) installs but does not start; look for a version backported to
  that firmware. A PS5 runs PS4 games whatever their firmware, so it is
  never said there.

Each warning also shows as a notice when the package is queued, or as soon
as the console's firmware is known.

**On other devices.** With more than one app on the same console (OrbisLink TV,
another PC), each keeps what it is doing there in a small file of its own on the
console, `/data/orbislink/activity/<installation>.json`, made with its first job
there. The console in use, and any with work of this app's, is looked at over
FTP every 30 seconds, every 5 once somebody else has such a file there; any
other, only before something begins on it. So:

- the others' jobs show below this app's, only to be seen: each is stopped where
  it was begun. One with no news for a while says so, and then holds nobody;
- a game that another device is sending, installing or taking off **waits**, and
  its card says who is at it; the rest of the queue goes on. **Install anyway**
  sends it all the same. One that the other device installed meanwhile is not
  sent again by itself, and its update and DLC go on; when what was installed
  has another size, or that device sent it and could not see whether it was
  installed, the card says to install anyway if the game is not there.
  What was held so stays held after the app is closed and opened again. A plain
  copy to the console's disk is not held by an install;
- the Store, an uninstall or a deletion asked for meanwhile is refused, with who
  is at it;
- nothing is held when the console's FTP does not answer, nor because of an app
  that does not keep such a file (an older version). A file that cannot be read,
  or of a later version, is said as "not all is known".

The file has titles, title IDs, sizes, progress and where a game goes on the
console: never the name or address of a device, nor an account. Of a file that
belongs to no game it says only its name; a name or a path with an account's
number in it, such as the saves' folders, is left out. It is read and written
over a connection that is closed right after: some FTP servers take only one at
a time, and the files come first.

**On several consoles.** A game's details have **Install on several consoles**
(**Install on another console** once all of it is on the one in use). It lists
every console of the list: what each would get (only what it lacks), its free
space when it says so, and, apart, those that cannot take it now, with why. None
comes ticked, and the console in use stays the same. What each has is read again
before anything goes to it, and each is a job of its own: one that fails, or is
cancelled, leaves the others alone. Two consoles are sent to at a time; a third
waits its turn, and its card says so.

While a Remote Play session is open here, everything that is sent to consoles
together (uploads, and packages served to an installer) goes at half of the best
speed seen since the app opened, or 5 MB/s until one is known: the picture keeps
the other half of the network. It ends with the session.

| On a card | Does |
|---|---|
| ↑ ↓ | Moves a waiting task up or down; greyed out when it cannot go that way (never past the task under way), hidden when it cannot move at all. |
| ⟲ | Tries a failed or cancelled task again. |
| ✕ | Cancels a running task; removes a finished one. While the same package is on its way to other consoles too, it asks: only on this one, or on all of them. |

Footer: how far the jobs of this round have got (a percentage of all of them,
done ones too, so it never goes back when one more is added), *n jobs to go*,
*about … left* (from the pace of the round, steadied) and a bar; then the
total speed, what is left of how much, and **Pause / Resume** for the whole
queue. Each has a fixed place: the button stays on the right whatever the
figures say. The speed and what is left count every job under way, not only
the queue's: a conversion's own step, a copy to this PC, a store install.

An install that follows an upload (*install after sending*) goes on at once,
before the next upload waiting.

**Closing the panel while jobs run** leaves a narrow rail on the right: a
ring with the round's percentage, and the picture of each job under way or
waiting, with its stage as a badge (its name and state in a tooltip). A click
opens the panel again. With nothing running, closing it closes it.

Every card that can go again has the same ⟲ — a send or install, a conversion
that failed or was cancelled, a copy to this PC — and the same ✕.

Closing the app keeps what was not finished: the queue, and the conversions
and copies to this PC under way or waiting. They come back the next time as
cards *Stopped when the app closed*, with ⟲ to go on — a copy from where it
was (what was copied is kept), a conversion from the start. One whose package
was already made goes on with that package, also when its disc or archive is
not there any more. They do not start
on their own: the console may be off. Logging out or shutting down the
computer (SIGTERM on Linux and macOS) closes the app the same way, and asks
nothing.

While something runs that stops without this PC — a copy, a conversion, an
archive being unpacked, a package the console is downloading from here, a file a
phone is sending — closing the window asks first, and says what it is; the
question goes away when the work ends. A package the console has left alone for
half an hour (paused there, say) does not count any more. With nothing like that running it
closes at once; an install the console does from its own disk goes on without
OrbisLink, so it is not asked about. An update of OrbisLink waits for the same
work. For as long as it runs, the PC does not go
to sleep by itself either (on Windows, and on Linux desktops that take the
request; the screen may turn off).

When a long job comes to its end — an install or upload, a conversion, a copy
to this PC, a store install, a download — with the window in the background,
a system notification says so: Windows's notification area, the desktop's
notifications on Linux (D-Bus), macOS's own. In front, the window's notice is
enough.

Every upload and install is followed here, never in the Files tab: sending
opens this tab, and the file list keeps showing the console's folders (a file
still arriving is listed with "arriving…").

When the console's installer stops answering, the queue pauses, says how to
turn one on for the jailbreak that runs (or for each, when it is not known
which), and checks every few seconds: it goes on by itself when the installer
is back (**Try now** forces it). In a low window the lines are behind **How to
turn it on**.

While the console goes on taking a package, the installer's silence alone does
not stop it (Remote Package Installer put aside on a PS4 says nothing). When it
takes nothing for a minute the card says so, as it may be paused in the
console's downloads; after ten the queue goes on with the next, and the package
can still be taken for as long as OrbisLink is open.

When the console's FTP stops answering (it went to rest mode, or was turned
off), what is being sent waits too, instead of failing one after the other,
and goes on from there by itself once FTP answers. The installs
do not wait for it, except one that comes after a package to be installed once
sent. An upload that gets no further the three times FTP comes back ends as
failed.

A converted PS1/PS2 game shows as **one** card with a bar for each step
asked for — Convert (or Pack), Send, Install; only Convert for *Convert
only* — instead of separate queue cards (see *Games*), with the speed and
the time left of the step under way while it moves bytes (from the console,
the emulator files, the image, the upload, the install). It turns green
once it is done: the package made, sent, or installed; once the console has
the package (installed, or sent when it was not to be installed) it is
deleted from the output folder, and the card says so, also when OrbisLink was
closed half way and opened again — unless Settings →
Games keeps them (*Keep the packages the converter makes*), or another card
still has a use for the same file (one that failed on another console, say).
Only the converter's own packages, in its output folder, are ever deleted;
closing it takes its finished queue tasks along. A game converted again, with
other settings, before the first package is on the console makes a second one,
`… (2).pkg`: each card installs its own. One that failed or was cancelled shows
at which step; one for a console that is not the one in use says which. A package sent and then
installed is one card too (the install's). The tab's number counts cards.

Installs and removals from the **Homebrew store** have their cards here too:
the app's icon, the console, the stage, the bar, the percentage, the speed,
how much of how much and the time left; ✕ cancels one under way or removes a
finished one. A store's package is *Downloading*, then *In the queue*: its
install is the queue's own card.

Whatever is installed, from wherever, is followed here: a package already on
the console (*Install* in the console library, *Install on the console* in the
Files tab) is a queue card *Install on the console*, its bar following the
installer's task, or else how much of the package the console has copied
into `/user/app/<TITLE ID>` (`/user/patch/` for an update); a disc converted
from the library is a conversion card; what the library's other buttons set
going — putting an app on the home screen, running a payload — has a card
under *Console library*, with a moving bar while it runs and what came of it
after.

A game copied from the console to this PC (**Copy to this PC**) has its card
there too: its icon, the step (*Copying the game (1 of 3)*, the update, an
add-on), the bar, the percentage, the speed, how much of how much and the time
left; ✕ stops it (what was copied is kept, and copying it again goes on from
there). Done, it says *On this PC* in green, with 📂 to open its folder.
Copies go one file at a time until **Files at the same time** (at the foot of
this tab unless the window is low, and always in **Settings → Console in use**)
says more, from 1 to 10. The
number is of the console in use and works at once: when it goes up more files
start; when it goes down the ones under way end and no other starts. The files
of a folder, several files picked together and several games of one console all
count, and so do the copies between two disks of the console; copies from two
consoles go side by side, each with its own number. With more than one on its
way, the card says how far each is, and a file that fails is said, with the
reason, while the others go on; one at a time, the first that fails ends the
copy, as always. Either way ⟲ copies only what is missing. What this PC
**sends** to the console still goes one at a time, and so do installs. Many
small files gain the most; one big file gets no faster, and some consoles' FTP
servers fail with many. When a console refuses one more, the app goes on with as
many as it took and says so once (*The console took only 3 at a time*); a page
that finds all its places taken by the copies says that fewer files leave room.
Checked against test servers only: not tried on a real console.

On Windows and macOS, where names that differ only in case are one file, the
second of two such files of a folder is copied as *name (2)*.

On a PS5 whose installer is etaHEN's **DPI v2** (it only starts installs and
reports nothing back), a direct install is followed by what the PC has served:
the card is done once the console has taken the whole package, and the
console finishes the install on its own (its notifications show it).

**PS5 packages.** A PS5 fake package (`.pkg` starting `\x7FFIH`, a `PPSA`
title ID; a backport `\x7FLIH` too) is read like a PS4 one — its name, title
ID, version and the firmware it needs come from the `param.json` inside — and
installs on a PS5 the same ways (*Install directly*, *Send and install*,
*Install on the console*). A PS4 is never asked to install one: *Install
directly* turns it away, and sent over FTP it is only a copy. An official
store package (encrypted) is turned away saying a jailbroken PS5 installs
fake packages only. A package that needs a newer firmware than the PS5's
says it installs but does not start (look for a backport).

Once a PS5 package is installed, its card says what makes it start: the app
asks the console's **Titan Core** payload (port 8097, firmware 12.00–13.60)
to look for it, then follows it — *looking for it*, *checking it*,
*preparing it to start (building its cache)*, *ready — it starts from the
home screen*, or why it could not (another copy already there; moved to the
M.2 after it was prepared). With no Titan Core answering, the card says what
starts a PS5 fake package on that firmware: up to 11.60, kstuff (kstuff-lite,
kstuff-ng, or the one the jailbreak loads); from 12.00 to 13.60, kstuff-ng 1.00
or newer, or Titan Core, not both (on 13.60 and below it also says that some users
report that kstuff-ng 1.06 crashes their console, and that 1.05 does not); from 14.00 to 14.42 it
is experimental and needs a kstuff made for 14.x, loaded again after every
restart (in the official kstuff-ng 1.06 the file `kstuff-14xx.elf`, not
`kstuff.elf`; nexHEN 2.00 and newer load the right one, the one inside 1.50 stops at 13.60), and bought PS5 games may
still refuse to start (CE-100096-6) with some versions of it. From 12.00 on, the card also
says to wait for kstuff's *FPKG patch installed successfully* before anything
else. Above 14.42 the app knows of no method (checked December 2026).
A package made here from a game folder (below) shows the same on its conversion
card.

On a PS5 with no installer on port 12800 the app looks for the **Prospero
Manager** payload (port 7070): when it answers, the installer indicator is
green and packages go through its package API — a package already on the
console by its path (*Send and install*, *Convert and install*, *Install on
the console*), one on this PC by its address (*Install directly*). The card
is done once Prospero Manager says the console has queued the install; a
refusal comes back with the console's code.

When the console's installer does not answer, an install is not lost: it
waits in the queue — the bar at the top says what to do — and
goes on by itself once the installer answers. When something answers on its port
and refuses, the app, its log and the diagnostics say *not accepted*, with the
code (*HTTP 403*), and not that nothing answers. As the queue starts waiting, a
window says it in steps, for the console in use and the jailbreak it runs
(each one's way when it is not known which):

- **PS4**: open **Remote Package Installer** on the console and keep it in
  the foreground while installs are sent (in the background it does not
  answer); with nexHEN, its package server on.
- **PS5**: **in Payloads, press Run on Prospero Manager**, or turn on etaHEN's
  DPI v2 or nexHEN's package server (port 9090, which the app finds by itself on a
  console known to be a PS5, when nothing answers on the set port). OnionHEN has no
  installer this app can use: send the package to `/data/pkg` and install it from
  its Toolbox. The window has **Open Payloads**, and tells how to have it every
  time: Prospero Manager's switch in Payloads (its page's autoload list, when
  Payload Manager keeps it), which nexHEN does not use (its own package server
  starts with it).
- **PS5 that installs through nexHEN, with nexHEN off**: instead of that window,
  **the app asks whether to send nexHEN now**. With *Send nexHEN* it goes to the
  console's ELF loader (port 9021) and the install goes on by itself once it
  answers; with *Not now* the install stays in the queue, and its *Try now* asks
  again. Nothing is ever sent without that answer, which is for that one time. It
  sends the copy on the console when its FTP answers (in the payload folders), else
  the one last sent from this PC, else, in test builds, the one of its author's
  release, whose version and licence the question says. The console is looked at
  first: with no ELF loader the window above says so (run the jailbreak again), and
  with anything answering that may be another enabler's (its FTP, its package installer, an FTP port that is open and does
  not greet) nothing is offered, nor in the half minute after an enabler was sent. One that
  answers nowhere, or nexHEN with only its package server off, cannot be told, and
  the question says so: if nexHEN, etaHEN, OnionHEN or HyperHEN is already loaded, choose
  *Not now*. Asked about a console
  at a time, with its name; never on a PS4. On 14.00–14.42 the question says that
  nexHEN 1.50 and older need `kstuff-14xx.elf` too (2.00 has its own): the app does not
  send it by itself.
  Right before it goes the console is asked once more: with an enabler running by then,
  the app says which one instead of sending nexHEN. Where another console answers at that
  address by then, none of its ports is asked, and the app says that.

Using FTP while it does not answer (the Files tab, a drop on *Send over
FTP*) opens the same kind of window. The jailbreak has to be loaded again after
the console restarts, with its FTP server on: GoldHEN's and nexHEN's are by
default; etaHEN's is turned on in its toolbox, under *Services*; OnionHEN's is a
plugin, `FTPS00001.elf` (port 1337). On a PS5 the ftpsrv payload works too (with
the payload loader, or **Send from this PC…** in Payloads); on one known to have
firmware 14.40 or newer, zftpd (1.7.3 or newer, port 2120) or drakmor's ftpsrv
(1.16.1-ng or newer) instead, since the official ftpsrv 0.23 stops at 14.23. The window, the
pages and the FTP indicator say the way of the jailbreak found, or each one's
when it is not known which. OrbisLink does nothing on the console by itself
here: it only says what to do.

A task the console still keeps from an earlier try (error 0x80990015,
*TASK_DUPLICATED*) is removed and the install asked for again, when the
installer can find it (Remote Package Installer's API); otherwise the card
says to delete it from the console's Downloads list.

### Files (FTP) tab

The console's files. Needs FTP.

| Action | Does |
|---|---|
| Path field, ↑, ⟳ | Where you are; one level up; list again (F5). A folder the console does not have (the PS4's `/data/pkg/` on a PS5) opens the nearest one up that it has, and the status line says so. |
| ▤ (advanced mode only, next to ⟳) | Commands of ftpsrv, the PS5's FTP payload, each after asking: **Make /system writable** (its `MTRW`: `/system` and `/system_ex` writable until the console restarts) and **Stop the FTP server** (its `KILL`). The console's answer is shown as it comes; a server that does not have the command (GoldHEN's, etaHEN's) says so and nothing changes. |
| Pinned folders (tags) | Click: opens it. ✕: removes it from the top. **Pin this folder** pins the one that is open (also *Pin to the top* in a folder's menu). A PS4 and a PS5 each keep their own, in the settings: a PS4's start as `/data/`, `/data/pkg/`, `/data/GoldHEN/`, `/user/app/`, `/mnt/usb0/`; a PS5's as `/data/`, `/data/etaHEN/`, `/data/homebrew/`, `/mnt/usb0/`, `/mnt/ext0/`. |
| Filter this folder · ⇅ | Above the list. The filter keeps the names that hold what is typed (any case), the line under the list says *3 of 12 shown*, and ✕ or Esc clears it; it is cleared when another folder opens. ⇅ orders by **Name**, **Size** or **Date** — the same one again turns the order round (size and date start with the biggest and newest) — and folders always come first. The order stays from folder to folder. |
| One click on a folder | Opens it. A symbolic link that leads to a folder opens as one (the console is asked where it leads). |
| Under each name | When it last changed, as the console's clock has it: `2026-11-17 22:13`. |
| An empty folder | Says *This folder is empty*. One that could not be opened (a drive not plugged in, the connection lost) says so, with the console's answer and **Try again** — the two are never the same message. |
| One click on a file, or ⋮, or right click | The file's menu. |
| ○ at the left of a row (or Ctrl+click; Shift+click from the last one picked) | Picks it; while some are picked, a click on a row picks it too, and a bar at the bottom (in place of the new-folder row) says how many, with ☑ all / none, **Download to the desktop**, **Move to…**, **Copy to…**, **Delete on the console**, ⋮ (**Download to…**, **Permissions…**) and ✕. |
| The keyboard (on the list) | ↑ ↓ move along the rows (a ring shows which), Enter opens a folder or a file's menu, Backspace goes up, Space picks the row, Ctrl+A picks them all, Delete deletes (what is picked, or the row), F2 renames, Ctrl+C copies the path, Ctrl+F goes to the filter (↓ comes back to the list), F5 lists again, Esc lets go of the picks and then of the filter. |
| 🗑 | Deletes on the console, after asking: a folder with everything inside it (what is inside first, then the folder). A link to another folder goes as a link: what it leads to (games on a USB drive, say) stays. At a mounted folder (ShadowMountPlus's, a USB drive's), or when the console does not say what a folder is, it stops and says so, and nothing in that folder is touched; the message begins with whether anything else in the folder being deleted was already gone. It also stops at a folder with something in it when its path has the words *not empty* or *not a directory*, which are the console's own answers: rename that folder first. When the console's answer may be about another path (that of a folder reached through a link), or is in no form the app knows, it stops too, *for safety*: open the folder by its real path and delete it there. The log keeps the form of that answer, with no path, name or number, to add it to the ones the app knows. The row says *deleting…* until it is gone. |
| The line under the list | How many folders and files the folder has and their size; the free space of its disk when the console's FTP says it (GoldHEN's and etaHEN's do not). |
| A file arriving | Listed as soon as its upload starts, with its percentage (*waiting* while it is in line). |
| Drag a row onto a folder row | Moves it there. |
| Drag a file out of the window | Copies it to where it is dropped (a file over 64 MB is fetched first with *Get it ready to drag*). |
| New folder + **Create** | Makes a folder here. |

Row menu: Open · Pin to the top / Remove from the top (folders) · **Install on the console** (a `.pkg` on a
PS5: installed from where it is, as Prospero Manager's *already on the PS5* does;
one whose header says that it is bigger than the file is not all there, and is refused) · Use as the upload folder · Download to the desktop ·
Download to… (files and whole folders: each one a card in the Queue tab; a
transfer the console breaks — its 426 — goes on from where it stopped) · Get
it ready to drag · Show the local
copy · Copy the path · Rename… · **Move to…** (a folder tree of the console:
quick access on the left, folders that open on the right, **New folder**,
then **Move here**) · **Copy to…** (the same tree, then **Copy here**) ·
**Edit as text…** (text files up to 1 MB) · **Permissions…** · Delete on the
console. A move is a rename on the
console; between two disks (`/data` and a USB drive, say) the console cannot
rename, so it is copied through this PC — each file brought here, sent to its
new place and its size checked (as many at the same time as **Files at the same
time** says, see the Queue tab), with the bar and **Cancel** at the foot of the
tab — and only once all of it is there is the original deleted. Nothing is overwritten: a name
already taken there is said so.

**On a PS5**, going from one drive to another (`/data` or `/user`, each
`/mnt/usb`*N* and each `/mnt/ext`*N*) is copied at once, without asking for the
rename: one source says that a rename between two drives may crash the console.
ftpsrv, the FTP server of most PS5 jailbreaks, may send programs (`eboot.bin`,
`.prx`) decrypted, and a copy like that is not the same file. So whatever is
copied out of a PS5 — Move to…, Copy to…, the downloads of this tab and the
copies of installed games — first tells the server to send files as they are
(its `SELF` command) and reads its answer; when it takes the command and does not
say that this is off, nothing is copied, the original stays, and the app says
why. A server without that command is used as before. This tab may list such a
program with its decrypted size; the copy has the size it has on the console,
and never replaces another file of that name on this PC. The server of the newest nexHEN has one switch
for everyone: it stays off for other FTP programs too, until the console
restarts or one of them sends `SELF ON`. Checked against test servers only: not
tried on a real console.

**Copy to…** goes the same way through this PC (an FTP server has no copy
command), with the same bar, **Cancel** and size check, and never deletes the
original; a folder is copied with everything inside it, but never into
itself. A copy into the folder it is already in is named *name copy.ext*
(*name copy 2.ext*, …). The PC needs room for the largest file being copied; with several at the same
time, another starts only when there is room for it too.

**Edit as text…** opens `.txt`, `.ini`, `.cfg`, `.conf`, `.json`, `.xml`,
`.yml`, `.toml`, `.log`, `.lua`, `.js`, `.md`, `.sh`, `.csv` and the like
(up to 1 MB; one with NUL bytes, or that is not UTF-8, is refused rather than
spoiled). It is shown as plain text, never as a page, and a file with
Windows line ends keeps them. **Save on the console** sends it back in place
and checks its size; with changes not saved, Esc or a click outside does not
close it — **Cancel** does.

**Permissions…** shows the current ones (`-rw-r--r--`) and takes three digits
(755, 777, 644 with one click), for one item or every one picked; for folders,
**Also everything inside the folders** goes through them too, but not through
links: what they lead to keeps its permissions. That is certain only for a link
to a folder with something in it: ftpsrv lists a link to a file, or to an empty
folder, as an ordinary file or folder, and the app does not ask about those, so
what such a link leads to may get the new permissions too. A mounted folder in
there with something in it, or one the console does not say what it is (or
whose path has the words *not empty* or *not a directory*, or that it answers
about by another path), stops it before anything is changed. Moving a folder to
another drive stops at the same ones, before copying. It is sent as
`SITE CHMOD`: a server that does not take it changes nothing, and the app says
so with the console's answer.

The FTP connection is kept open between operations (one login for a whole
folder's worth of work, dropped after 20 s of quiet), and when the console's
server offers `MLSD` (its `FEAT` says so) folders are listed with it: exact
sizes, dates and kinds, whatever the server's language. A server whose `MLSD`
fails is listed with `LIST` from then on.

## Dropping files on the window

Dragging files or folders over the window shows two zones:

| Zone | Does | Needs |
|---|---|---|
| **Send over FTP** | Copies them to the folder the Files tab is in (the zone names it). A **folder** dropped goes whole, with its tree and every file in it (a homebrew app's folder, a save, a dump): the console gets the same folders, the missing ones made as the files arrive, names made safe part by part as a single file's are. Every upload is checked at the end: a copy on the console whose size is not the file's is sent again. Any other file dropped (a disc image for the USB drive, a payload, a PS3 package for RPCS3) is copied as it is and never installed — a `.pkg` that is not a PS4 or PS5 one too, even with *Install after upload* on; its card says *Copied to the console (not a PS4 package, so not installed)*. A PS5 package sent to a PS4 is a copy too (*a PS4 does not install it*). | FTP |
| **Install directly** | The console downloads them from this PC and installs. Only PS4 packages, and PS5 packages on a PS5: anything else is turned away saying what it is (*A PS3 package, not a PS4 one*, *A PSP or PS Vita package…*, *A PS5 package: only a PS5 installs it…*) and that **Send over FTP** copies it as it is. | Installer |

On a PS5, a package sent with *install after sending* (and a converted game's
**Send and install**) is installed from where it was put, by its path on the
console — nothing is sent twice. nexHEN's queue is followed to the end, and the
card says *Installed* once the console does. If the console's installer
does not take a path, or refuses it before it begins, the package is installed
from this PC instead (a PS5 that refuses a path of its own disk is not asked for
another until the app restarts, and a package only there to be installed and then
deleted is not copied to it first); one that began and then failed is not begun again.
Before that the app looks at the size of the copy on the console: when it is
not the package's, or cannot be read, that copy is not installed either, but the
package from this PC. If this PC no longer has it, the install fails and says so:
send it again.

Sometimes the console goes on by itself: nexHEN stops following an install
that takes long, and etaHEN never says how one ends. The card then says *The
console is installing it: follow it in its notifications.*, never *Installed*,
and the copy it installs from stays there, as the console may still be reading
it. Delete it once the game is on the home screen (it is listed in Settings →
Storage, as given to the console to install). A converted package then leaves
the output folder, as the console has that copy; one the console took from this
PC instead stays there until you delete it.

✕ stops the install on the console; when the console cannot be told, the card
says that it goes on. Closing OrbisLink does not stop it: opened again, it
follows the same install when nexHEN still lists it. When it does not (the
console was restarted, say), the install may have ended, so it is not asked for
again by itself: see on the console, and press *Try again* if it is not there.

On a PS5, *nexHEN's queue* in the panel lists what others gave it: what this app
gave it has its own card. One of this app's shows there too while it is paused,
as that is where it goes on, and when its card stopped following it (cancelled
while nexHEN did not answer, say): there you see how it goes, and can stop it.

If a file with the same name is already on the console: **Replace**,
**Keep both** (new name) or **Skip**.

## Games page

Three tabs, kept apart, as converting is a choice and not a step:

- **All games** (it opens on this one): the library, every place games can
  be — on the console and on this PC — shown as their covers.
- **PS1/PS2 converter** (optional): PS1/PS2 discs on this PC made into PS4
  packages. Only in builds with the converter.
- **Captures**: the console's screenshots and video clips (below).

| Item | Does |
|---|---|
| ‹ | Back to the consoles. |
| Folder chip, ⟳ (converter) | Changes the games folder; looks again. |

### All games (the library)

The library shows every place games can be the way the console shows its
own library and folders: covers on square tiles, the one picked framed in
the accent colour and slightly larger, a folder as a tile of the covers of
the first games in it. It keeps the app's look (its colours, its cards, its
buttons); only the way things are laid out comes from the console.

**Home** has the places, in sections:

| Section | Places | Shows up |
|---|---|---|
| Favourites | Any place marked with ★. | When one is marked. |
| Console | **Console library** (every `OrbisLinkFPKG` folder: `/data/OrbisLinkFPKG`, `/mnt/usb0`–`usb7`, `/mnt/ext0`–`ext1`), **Installed on the console** (see below), each **Console USB** / extended storage drive the console has, **data/pkg** (the console's upload folder; its path can be changed), and console folders added by hand. | With a console set; open when its FTP answers. |
| USB drives | Each drive plugged into this PC (Windows: a removable drive; Linux: under `/media` or `/run/media`; macOS: under `/Volumes`). | By itself, as it is plugged in or taken out (checked every few seconds while the tab is open). |
| This PC | **Desktop**, **Downloads**, **Documents** (put there the first time; they can be taken off), and whole drives added from the list (`C:\`, `/`). | — |
| Your folders | Folders added by hand. | — |

Each place's tile shows the covers of the first games in it — taken from its
folders when it has none at the top — and, when it holds folders, a folder
tile among them; under it, its name and how many things it holds. A place
that is not there now (a drive taken out, the console's FTP down) is faded
and says *Not available*.

**Inside a place** the same cards: folders first (each with a few covers of
what is in it, a folder tile when it has folders inside, and how many things
it holds), then the games and files, in sections — *Games and apps*,
*Updates and add-ons*, *Payloads*, *Other files* — when sorted by type. A
game card has its cover filling the tile, with rounded corners (the
details show it whole), its name, its platform and version, what kind of
file it is in the corner (PKG, ISO, CUE, APP…) and a green glow around it
when the console in use has it installed. Only what the app can do something with is shown:
packages, PS1/PS2 discs (a `.cue` and its track as one), PS5 images, app
folders, payloads, archives and folders; pictures, documents and the rest
are left out.

**Only games | Everything**, on the left above the cards (on by default:
*Only games*): only games, apps, their updates and add-ons, and the folders
that lead to one — a game up to three folders down, or an app folder — are
shown; payloads, archives and folders with no game in them are left out.
A folder found to lead to a game is remembered with the rest of what was
read; one with none is looked through again each time it is shown, since a
game put further down leaves the folder itself as it was. *Everything* shows all that the place holds, as
before. A folder with things but no game says so, with **Show everything**.

**Select**, beside it, picks several games at once: a round mark shows on
each game that can be picked, a click picks it (or un-picks it), Shift+click
picks every one from the last picked to it, Space picks the one framed and
Ctrl+A every one shown, and a bar
along the bottom says how many and what can be done to all of them —
**Convert and install** (discs are converted and app folders packed first,
one after the other, then each is sent and installed; just **Install** when
they are all packages), **Only convert**, **Copy to this PC** (games installed
on the console), **Delete (n)** (packages in the console's places: one
question naming them, then deleted together; what was installed from them
stays installed); **Pick all** picks every one shown. **Done** or Esc ends it,
and so does opening another folder. A game that cannot be done the way chosen
is left as it is, and a note says how many.

**Installed on the console** lists what the console has installed, as its
home screen does: each game or app under `/user/app`, with its name and
version — the update's, when one is installed — from the system's own copy of
its `param.sfo` (`param.json` on a PS5) in `/system_data/priv/appmeta/<TITLE ID>`
(`external/` for the extended storage, `/user/appmeta` when neither has it),
its icon from `/user/appmeta`, and what it has — the game's package, its update (`/user/patch`), its
add-ons (`/user/addcont`). **Copy to this PC** (on its details, or for
several picked with **Select**) asks first: with the update and the add-ons
or not, the folder they go to (**Change…**; *Documents/OrbisLink/From the
console* until one is chosen), how much it is and how much room that drive
has. Each game gets a folder of its own (`Demo-Game [CUSA00001]`), its files
named after it (`Demo-Game_CUSA00001.pkg`, `…_patch_01.02.pkg`,
`…_EXTRAPACK0000001.pkg`). The packages are copied as the console has them:
a fake package (a converted game, or one made with a packager) installs again
on any console with a homebrew enabler; a game from the PlayStation Store or
a disc stays tied to its licence, and only a dump made on the console plays
elsewhere. A title with no package on the console (one ShadowMountPlus puts
on the home screen from its own folder) is listed but cannot be copied from
here.

**Copy to <console>** (under **…**, one entry for each other console in the
list: a PS4 game to any console, as a PS5 runs PS4 games; a PS5 game to
another PS5) copies the game, its update and its add-ons to this PC as above,
then queues them on that console: game first, then update, then add-ons. The
console in use stays the one it was, and what runs there goes on. If that
console is no longer in the list, or OrbisLink is closed before then, nothing
is installed and the copy stays on this PC (the notice says where). A copy
cut short and carried on later, or tried again, still reads the console it
started from and still goes on to the other one. The same licence rule
applies.

**A package split into parts.** Large downloads can come as one package cut
into pieces: `<name>_0.pkg`, `<name>_1.pkg`, `<name>_2.pkg`… The first one
holds the header; the rest are the same file, continued. In a place of this
PC they show as one card, the first part's, with a **N parts** tag (the
others are not shown apart); its size is the whole package's, as its header
says. Installing the first part alone would fail on the console, so its
actions are **Join the parts and install** and **Only join the parts**:

1. Checked first, before anything is written: the parts with its exact name
   and a number (the extension in any case), numbered from 0 with none
   missing and none named twice (`_1` and `_01`), adding up to exactly the
   size the header says (`package_size`, 0x430), the header read across the
   parts as the one file they make.
2. Joined into the output folder as `<name>.pkg` (`<name> (2).pkg` when that
   name is taken: nothing is written over), with its progress on the
   Transfers card (*Join*, then *Send* and *Install*). It is written as
   `<name>.pkg.part` and renamed only once complete, its size checked
   against the header and its header read again; a failure, a full disk or
   **Cancel** removes the partial file. Free space is checked first.
3. The parts stay as they are; the joined package then goes the way a
   converted one does (sent and installed, deleted from the output folder
   once the console has it unless the setting keeps them).

A PS5 package in parts (its first part starts with a PS5 header, and a
download often ends with a `<name>_sc.pkg` part, its metadata container,
joined last) is found the same way, its details read across the parts, and
checked here that no part is missing and that the numbered parts end where
its header says the container starts. It is joined by Packwright
(`packwright merge`, when it is installed; ps5upload's converter does not
join parts), which also checks the container's and the image's digests; what
it wrote is read back here (its size and content ID). Without Packwright the
card says where to get it. A `_sc` part beside a PS4 package is not guessed
at: the card says so.

When the parts cannot be joined (one missing, cut short, too many or named
twice), the tag shows a warning and the card says why, with no install.
The command line does the same: `orbislink-cli join <name>_0.pkg [--output
<file>]`. A joined package is the same bytes as the parts in order: it is
as good as the package that was cut, and installing it still needs a
console that takes that package.

**A game in an archive.** Downloads also come packed: one `.zip`, `.7z` or
`.rar`, or its volumes (`<name>.part1.rar`, `<name>.part2.rar`…;
`<name>.7z.001`, `<name>.7z.002`…; `<name>.rar`, `<name>.r00`, `<name>.r01`…).
In a place of this PC (Downloads, say) they show as one card, the first
volume's, with an **N volumes** tag (the other volumes are not shown apart)
and the size of them all. OrbisLink does not open archives itself: it runs
**7-Zip**, which comes with OrbisLink (in the Windows installer and the
AppImage): nothing else to install. A build of your own uses an installed
7-Zip (`C:\Program Files\7-Zip\7z.exe`, or `7zz`/`7z` on the `PATH`); the
diagnostics say which one is used. Only 7-Zip's command-line program is
ever run (`7z.exe`, `7zz` or `7za`, checked by what it says when run alone),
never another archiver.

- **The card.** 7-Zip lists the archive and reads only the first megabytes
  of the package in it: its title, icon, title ID and version show on the
  card as a package's do, even when only the first volume has downloaded.
  In a package in parts inside the archive, its first part is read. An
  archive whose names are protected too shows its own name and a
  **Password** tag; one whose contents only are protected is read by name.
  A volume missing between the first and the last one found (still
  downloading) shows **Volume missing**, says which, and offers nothing yet.
- **Extract and install** / **Only extract.** 7-Zip extracts it into a folder
  of its own inside the output folder (free space checked first); what it
  held is then handled as it would be on its own: a package in parts is
  joined (by Packwright for a PS5 one), and every package is moved into the
  output folder. With **Extract and install**, the game is sent and
  installed first, then its update and add-ons (the order they install
  in), each deleted from the output folder once the console has it. The
  Transfers card shows *Extract*, then *Send* and *Install*; **Cancel**
  stops 7-Zip and removes what it had written. The archive itself stays as
  it is. An archive with no package in it is extracted into a folder named
  after it in the output folder, and the card says where.
  The speed and the time left are worked out each time 7-Zip says one more
  percent, so for a very large archive they can stay the same for half a
  minute. When an archive of 10 GB or more and the output folder are on the same
  hard disk, the card says that choosing another disk is faster (a hard disk
  reads or writes, not both at once); a disk that does not say what it is
  shows nothing. At the end, or when you stop it, the log says the size,
  the seconds, the average speed, and whether both were on one disk and of which kind.
- **A password.** It is asked for in OrbisLink's own dialog — before
  extracting, for an archive known to need one, or from the Transfers card
  (the lock button) when 7-Zip says the password is missing or wrong. It is
  given to 7-Zip through its standard input (never on its command line,
  where other programs could read it), is kept in memory for that job only,
  and is not saved or written to the log.
- **What 7-Zip says** is shown in words: a volume missing (named), a wrong
  password, a damaged or incomplete archive, no room on the disk, or a 7-Zip
  that cannot extract RAR (some Linux packages of it, when it is not the
  one that comes with OrbisLink).
- **A protected archive's name** often carries the game's title ID
  (`…_CUSA12345_…`): it is taken as the game's, for its picture (when the app
  has one) and whether it is installed.

**New on this PC.** Once the installed titles are read, the packages in this
PC's places (each place and three levels of folders under it) are read too:
an update newer than the version installed, and add-ons the console does not
have, show on the title's card (**Update on PC** / **Add-on on PC**, in place
of *Installed*), in its details (**New on this PC**: *update 01.05 · 1
add-on*) and as **Install from this PC**, which queues them together (also
for several picked with **Select**). An update of the same size as the one the
console has is that one, and is not offered; an add-on goes by its label.
The places in the search are read (one's own first, whole drives last), each
package once while it stays the same. **Filter → Updates and add-ons
on this PC** shows only those titles.

On a PS4, its details also have **Uninstall…** (under **…**): the add-ons, the
update and the game go from the console through Remote Package Installer
(its saves stay), and **Uninstall the update…** puts the game back at the
version it was installed with. Both ask first, have their card in the Queue
tab, and the list is read again after; a card that failed (Remote Package
Installer not open, say) has ↻ to try again once it is — as does a game put on
the home screen. With nexHEN it works while
the Remote Package Installer's API answers too; if not, the card says to open it.
A PS5's installer (etaHEN's DPI) has
no such call: there, the console's own menu uninstalls. How much room the
console's drives have left is not shown: its FTP does not say.

**Cheats and patches** (on an installed game's details; **Cheats** on a PS5)
shows what the cheat lists have for that game: [GoldHEN's cheat
repository](https://github.com/GoldHEN/GoldHEN_Cheat_Repository), and on a PS5
[etaHEN's](https://github.com/etaHEN/PS5_Cheats) too. Each file (JSON, SHN or
MC4) says the version of the game it is for — those for the version installed
come first, the others say *another version* — and lists its cheats and who
made them (an MC4 file is encrypted: its cheats show only in the console's
menu). **Send to the console** puts it where the console's cheat menu looks,
named the way it matches the game (`CUSA00207_01.09.json`, a version written
`1.05` or `01_05` in the list becomes `01.05`): `/data/GoldHEN/cheats/<format>/`
on a PS4; on a PS5 the folder of the jailbreak found — `/data/nexHEN/cheats/`,
`/data/OnionHEN/cheats/`, or, with etaHEN and when it is not known which (unless
only OnionHEN's folder is there, and not etaHEN's),
`/data/etaHEN/cheats/<format>/`, where the file is also added to etaHEN's list
(`/data/etaHEN/cheats/<format>.txt`) — etaHEN reads it when it starts, or after
**Reload cheats** in its toolbox. etaHEN 3.0, told by its settings file
(`/data/etaHEN/config.ini`), has one folder, `/data/etaHEN/cheats/`, and no list:
it looks for the file when the game's cheats are opened. A copy left in 2.5B's
folders shows under *Also on the console for this game*, since 3.0 does not see
it. When that settings file is there and cannot be read, nothing is sent. Going
back from 3.0 to 2.5B leaves 3.0's file in place, and the app goes on taking it
for 3.0: open etaHEN's toolbox and change any setting, which writes 2.5B's own, or
delete `config.ini`. nexHEN reads etaHEN's folders and the ones
inside its own too: what is there is listed, and **Delete** takes every copy off.
The dialog says whose folder it is and how to
open the cheats there; with nexHEN on firmware 14.00 or newer, also that some
PS5 games are reported to refuse them. **Delete** takes a file off (and out of
etaHEN's list, with etaHEN); cheat files for the game that the lists do not
name (put there another way) show under *Also on the console for this game*. On
a PS4, **Patches** lists the game patches of
[illusion0001's archive](https://github.com/illusion0001/PS4-PS5-Game-Patch)
for the version installed (60 FPS, no motion blur, skipped intros…), each with
a switch: turning one on sends the game's patch file to
`/data/GoldHEN/patches/xml/<TITLE ID>.xml` and writes `1` in the switch
GoldHEN's game_patch plugin reads for it
(`/data/GoldHEN/patches/settings/0x<hash>.txt`, the same one GoldHEN's own menu
turns on and off); off writes `0`. It applies the next time the game starts,
and only when plugins.ini loads game_patch — the dialog says when it does not.
The lists and the archive are kept on this PC and fetched again after half a
day (**Fetch the lists again** does it now); without the internet, the copy
kept is used and the dialog says so.

While a place is being read for the first time, grey cards with a light
sweeping across stand where its games will be; the other pages do the same for
their lists (saves, the store, the FTP files, the cheats). Pictures are made at
the screen's own pixels — scaled down smoothly, their corners cut — so they
stay sharp on any screen and at any scale.

A card's picture, the first found of:

1. one the app already has for that game (by title ID or serial, from any copy of it seen before);
2. an image beside it named after it (`Game.jpg`, `Game-cover.png`, `<TITLE ID>.jpg`);
3. its own metadata: a package's `ICON0`, an app folder's `sce_sys/icon0.png`;
4. for a PS1/PS2 disc, the cover collection by its serial (the same xlenore collections the converter and emulators use);
5. none: a disc drawn in its place — a CD for PS1, a DVD for PS2, a Blu-ray for the rest — or a folder, payload or archive sign.

The phone page shows the same pictures: the PC looks for them, a moment after
the shared folders were read, and the phone asks only the PC.
A disc whose cue sheet cannot be used is not offered there, nor its data track by
itself, in the sheet's folder or in one below it; the page names the sheet, the
folder it is in and what is wrong.

Pictures and what each file is are kept (in the app's cache folder, by the
file's path, size and date), so a folder opened again shows at once and only
what changed is read again. A folder is shown as soon as it is listed, and
fills in as each thing is read; nothing is read whole.

| Item | Does |
|---|---|
| Path under the title (Library › Desktop › Retro) | Each part goes back there. |
| ‹, Esc, Backspace | One level up (Esc in the search field clears it instead). |
| Arrow keys, Home, End | Move the frame; Enter or Space opens the card. |
| Click on a place or folder | Opens it. |
| Click on a game | Its details: the cover, what it is, and a grouped list (title ID, serial, version, for a package whether it is **Fake (fpkg)** or **Official (store)** and the **firmware** it needs, size, date, place, file); the same warnings as the Queue tab's card; its path along the bottom; one row of buttons — the main one on the right, the others under **…**. What needs the console is left out while its FTP does not answer, and a line says so. |
| Only games · Everything | See above; kept in the settings. |
| Select · Done | See above: several games picked, one thing done to all. |
| Search field | At home: across every place marked *Search* (names two levels into each place, one on the console, none under a whole drive), by game name, file name, folder, extension or place. Inside a place: only there. Ctrl+F goes to it. |
| Filter | All (the chip says *Filter*), Games found, PKG files, Folders, Other supported files. |
| Sort | By type (in sections), by name, newest first. |
| ⟳ | Reads the folder again (at home: every place). |
| ☰ (a folder of this PC) | **Organise packages**: every `.pkg` in the folder and its folders (four levels down; not the recycle bin), renamed from what each says about itself. A name preset — *{TITLE} [{TITLE_ID}] [{CATEGORY}] [v{VERSION}]*, *{TITLE_ID} - {TITLE} ({CATEGORY} {VERSION})*, *{TITLE} ({REGION}) v{VERSION}*, *{CONTENT_ID}* — or one's own with the placeholders {TITLE} {TITLE_ID} {VERSION} {CATEGORY} {REGION} {CONTENT_ID} {FIRMWARE} {TYPE}; **Number them in install order** (00 the game, 01 its update, 02 its add-ons); **A folder per game** (*Title (TITLE ID)*: an update and the add-ons go in their game's). The list shows each file and the name it would get, before anything changes; a second copy of the same package (content ID, kind, version) is marked and left as it is, and a name already taken gets *(2)*. No file is ever renamed over another. A package in parts (*name_0.pkg*, *name_1.pkg*…, and a PS5's *name_sc.pkg*) is one entry: its parts get the new name with the same endings, so they can still be joined, and move all or none; parts that do not join (one is missing), or that changed since the list was made, stay as they are, and the list says why. **Organise** renames them; folders left empty are removed (never the folder organised). Names are made safe on every system (no `: * ? " < > |`, at most 200 bytes). |
| Folder + | Adds a place: a folder of this PC (the system's folder picker), a folder of the console (its path), Desktop, Downloads, Documents, the console's data/pkg, or a whole drive of this PC. |
| Sliders | **Places in the library**: one list, every row the same height and columns — the place (its name, renamed where it is, empty for its folder's; its path under it, which a console place's can be changed in place), **Favourite** ★, **Search** (whether the search looks in it), and 🗑 to take it off — the folder itself is never touched. |

A game's buttons:

| It is | On this PC | On the console |
|---|---|---|
| `.pkg` (PS4 or PS5; its details say which) | **Install on the console** (it downloads it from this PC), **Send to the console** (FTP, to the upload folder), **Show in its folder**. A PS5 package with a PS4 in use: only **Send to the console**, and its details say only a PS5 installs it. | **Install** (PS5: from where it is, followed in the Queue tab; a PS4 installs from Debug Settings → Package Installer, which the details say), **Delete from the console…**. |
| PS1/PS2 disc | **Convert and install**, **Only convert** (the package goes to the output folder), **Send the disc file**, **Show in its folder**. | **Convert and install**, **Only convert** (the package goes back beside the disc), **Delete…**. |
| PS4 app or game folder (`sce_sys/param.sfo`; what a converter leaves before packing, often with a `.gp4`) | **Pack and install**: made into a `.pkg` in the output folder, then sent and installed like a converted game (its card in the Queue tab: Pack, Send, Install); **Only pack**: the package stays in the output folder; **Show in its folder**. The `.gp4` in the folder (or beside it, named after it) is followed when there is one: its files, where each goes in the package, its content ID; paths of the PC it was made on are found again in the folder by their place in the package, and what it leaves out (the converter's notes) stays out. Without one, the whole folder goes in but for the tools' leftovers (`.gp4`, `.complete`, `desktop.ini`…), under the content ID of its `param.sfo`. | — (on the console, a PS4 folder is not packed: copy it to this PC first). |
| PS5 image or app folder | A **folder**: **Make an image and mount it**: made by the converter into one `.ffpkg` image (UFS2, the kind ShadowMountPlus recommends) in the output folder, copied to `/data/homebrew` on the PS5 — one file instead of the folder's thousands, much faster over FTP — and ShadowMountPlus asked to look; nothing is installed. **Only make the image** keeps it in the output folder. An **image** (`.ffpkg`, `.exfat`, `.ffpfs`, `.ffpfsc`): **Send for ShadowMountPlus** copies it to `/data/homebrew` the same way. Either way the card says what ShadowMountPlus did (put it on the home screen now, or did not answer: then **Start ShadowMountPlus again** is offered, never done on its own). And for both: **Make a PS5 package and install**: made into a PS5 fake package (`.pkg`) in the output folder by the converter, then sent and installed on the PS5 like a converted game (its card in the Queue tab: Pack, Send, Install, then what Titan Core does with it); **Only make the PS5 package**; **Show in its folder** (as it is, it is copied to `/data/homebrew` on the PS5, where ShadowMountPlus finds it). The converter is not part of OrbisLink: the first conversion downloads it, or you choose one in the ⋮ menu (see *The converter for PS5 games* below). The game must be decrypted already. | **Put on the home screen** (PS5): moved into the folder ShadowMountPlus mounts from on the same drive, then ShadowMountPlus is asked to scan (when it does not answer, **Start ShadowMountPlus again** is offered). |
| Payload | **Run on the console** (sent from this PC to its loader, once you agree: it runs code on the console, at your own risk). | **Run**, **Delete…**. An [account activator](#sending-a-payload-to-a-ps5) asks first on a PS5. |

Nothing is installed, sent or run by itself: only these buttons do. Every
install, conversion and job shows in the transfers' Queue tab.

Changes are followed: a folder of this PC open, and each place's top
folder, are watched, and read again when something is added or taken away;
a drive taken out while open says so (*… was taken out. Plug it in again and
it opens here.*) and comes back when it is plugged in again; the console's
places follow its FTP coming and going; the console library is read again
after an install or a package put back.

### Captures

The console's screenshots and video clips, read over FTP from
`/user/av_contents` (a PS4 keeps them there, in `photo` and `video`, a folder
per game), newest first. A photo shows a small picture made on this PC from it
(kept, so it is made once, per console); a clip shows ▶. A click shows it
whole (fetched from the console, or the copy on this PC when it was copied),
with **Copy to this PC** and **Pick**; ← and → go to the one before and
after. The circle in a capture's corner picks it, and with some picked a
click picks too (Ctrl+click as well).

A PS5 keeps its originals encrypted, so what can be read over FTP are its own
previews (smaller pictures, under `thumbnails`): those are what is listed,
dated by their name and with no game (they are copied into the folder itself),
and the page says so. Full-size copies come from the console's Media Gallery
(copy to a USB drive). There is no **Delete** on a PS5: deleting a preview would
leave the original. This layout comes from a third-party tool's source and has
not yet been seen on a real PS5.

| Item | Does |
|---|---|
| **Copy all to this PC** / **Copy N to this PC** | Copies them into *Pictures/OrbisLink captures*, a folder per game, named as on the console (characters Windows refuses replaced); one already there with the same size is skipped. Stops at once when the app closes. |
| **Delete from the console…** | Deletes the picked ones from the console, after asking (they are gone for good). PS4 only. |
| 📂 · ⟳ | Opens the folder on this PC · reads the console again. |

### PS1/PS2 converter

1. **Choose games folder…** — the folder with the disc images (`.iso`,
   `.bin/.cue`, `.img`, also in sub-folders). The app finds which are PS1 and
   PS2 games and names them from the emulator's title list.
2. The first conversion downloads the Classics files once (about 109 MB);
   **Download now** does it earlier. Nothing else has to be provided.

Each game's card is the library's (**All games**): the same size, its cover
on top — from the cover collection by its serial, cached once found; a disc
stands in until then — the platform in its corner, the name and the serial
and size under it. The game's dialog shows the cover too, and so does its
card in the Queue tab while it is converted, sent and installed. While it is
on its way, the step's ring sits over the cover with a bar along its bottom,
and the line under the name says the step and how far it is; when it is over
(the package made, sent or installed) the ring turns green with a ✓. Every
game picture in the app has one of a few sizes (a card in a grid, a place on
the library's home, a picture in a row, the large one of a details dialog).

| Item | Does |
|---|---|
| Game card | Opens the game's dialog. |
| ○ on a card (or Ctrl/Shift+click) | Selects it; with several selected, **Continue…** opens one dialog for all. |

### Game dialog

Platform, serial, region, file; **Name on the console** (editable); **Game
settings** (**Change…**, below); where packages are saved (**Change…**).

| Button | Does | Needs |
|---|---|---|
| **Convert only** | Makes the package in the output folder. | Nothing (no console). |
| **Convert and install** | Makes it, sends it over FTP to the folder chosen under *On the console* (made if missing) and installs it. A PS4 installs it from this PC and the copy there is then deleted; a PS5 installs it from where it was put, and that copy is deleted once the app sees it installed (it stays when the PS5 goes on by itself). The package in the output folder is deleted too, unless the app is set to keep it. | FTP of the console in use; the installer for the last step (the queue waits for it). |
| **Send and install** | Shown instead when the package was made before, as it would be made now, and *Use the existing package* is chosen: skips the conversion. One made with other settings, or by a version that made it differently, is not offered. | Same as above. |
| **Send disc file** | Sends the disc image itself over FTP. | FTP. |

**On the console:** where the package goes — **Its memory**
(`/data/OrbisLinkFPKG/`), a **USB drive** (`/mnt/usb0/OrbisLinkFPKG/`) or the
**Extended storage** (`/mnt/ext0/OrbisLinkFPKG/`). The dialog asks the
console which drives it has, and marks *not found* the one that shows
nothing (still selectable: an empty drive shows nothing too). The choice is
kept in the settings.

Without a console connected, the dialog says so, the buttons that send are
off, and **Convert only** still works.

### Game settings

What one game needs of its emulator, everything on *Automatic* until you say
otherwise. Kept by the game's serial as soon as it is chosen (the lines, when
the window closes), and used the next time it is converted; a package made
before keeps what it was made with.

| Setting | Does | For |
|---|---|---|
| **Settings known to help this game** | On for the games the app has settings for (below). Turn it off when a game behaves worse with them. | PS2 |
| **Picture quality** | *Automatic*: PS2 games at twice their resolution, edges smoothed, the most the emulator does. *Sharp pixels*: the same without smoothing. *Highest resolution* (PS1): six times the original. *Original resolution*: for games whose picture shows lines or broken pieces otherwise. | Both |
| **Picture shape** | *Whole screen* (stretched, what *Automatic* does), *4:3* or *16:9*. | PS2 |
| **Wider view** | A 16:9 patch made for this very disc: more of the scene instead of a stretched one. Shown only when there is one: PCSX2's first, else the emulator files' (about 3,500 discs). | PS2 |
| **Patches made for this disc** | Those PCSX2's collection has for it, each under its own name: *50 FPS* or *60 FPS*, *NTSC Mode* (a European game at 60 Hz), 480p, without blur, without black bars. All off, and experimental (below). When there is none the app can use that takes off bloom or blur, the window says so: no other setting does it. | PS2 |
| **Emulator** | *Jak v2* (*Automatic*) or *Rogue v1*, older: a few games run only on that one. | PS2 |
| **Controller** | *Left stick works as the D-pad*, for games older than the DualShock; *Always analog*, for those made for it that do not turn it on by themselves (*Automatic* lets the game choose). | PS1 |
| **60 Hz for a European game** | About 20% faster, as the American version runs. Right for a game that was only slowed down for Europe; others run too fast, or their films and music drift, and a few slow down. Off by default, shown for European discs. | PS1 |
| **Skip the PlayStation logos** | The game starts a few seconds sooner. | PS1 |
| **Lua script for this game** | A script of yours for the PS1 emulator (text, 1 MB at most), put in the package as `scripts/<serial>.lua`. It may be run twice as the game starts, so it must do no harm when repeated. | PS1 |
| **All the discs in one package** | Turned off, each disc of a game on several becomes a package of its own. | Both |
| **Picture on the console** | An image of yours instead of the cover: PNG, JPEG, WebP or BMP, turned and made smaller as needed (a very large one, over some 60 million pixels, as JPEG). One the app cannot read is refused as you choose it. If the file is gone or cannot be read when the game is converted, the conversion stops before anything is made or sent, and the card says so: choose another, or go back to the cover, and **Try again**. | Both |
| **Lines for the emulator's config** | One option each, over everything else. Those the package depends on (the disc, the serial, the folders) are refused. | Both |

Under **Game settings**, the game's dialog also says when the disc's image is
smaller than the disc says it is (it may be cut short), when its cue sheet has
a fault, and when a `.sbi` or `.sub` file beside it holds copy protection data
that a package cannot carry, or cannot be read (the conversion's card says it
too). The game is converted all the same. Most of those files hold the key of LibCrypt, the protection of many European PS1 games: the
app reads it from the `.sbi`, the `.sub` or an image with its subchannel (2448
bytes a sector) and gives it to the emulator, with nothing to choose. A file put
beside the disc later counts from then on. A PS1 disc converted from the console
brings the `.sbi` and the `.sub` there are beside it there, named like its cue
sheet or its image; the card says when one of them could not be brought.

Some games have a different key on each disc. They are still one package, so the
save goes from disc to disc: a small script in it gives the emulator the key of
the disc that is in. Changing the disc from the emulator's menu starts it again
with the other disc, so save on the memory card first. Do not load a saved state
of another disc: the old key may stay. This is not tried on a console yet. When one disc of a game has a key and another has
none, the app says which disc it found no `.sbi` for: the game may stop there.
A `--libcrypt` line of yours takes the place of all the keys found, and is then
used for every disc; one that is not a key (a hexadecimal number with eight bits
set) is refused.

A PS1 game that was already started on the console may keep its old settings
there, so that a new package seems to change nothing, until its application data
is deleted on the console. Its saves may go with it: copy them first. The app
deletes nothing there.

**Patches of a PS2 game.** When you open a PS2 game's settings, or convert one
with such a patch, the app asks GitHub for the one small file that
[PCSX2's collection](https://github.com/PCSX2/pcsx2_patches) has for that very
disc, by its serial and the checksum of its program, and keeps it for three
days ("there is none" too). An answer that is not such a file, as the page of a
network that asks for a login, is not used or kept. PCSX2 only collects the
patches: beside each one is its author, when the file names one, and what the
file says of it, where others have their credit. The collection has no licence,
so OrbisLink carries none of them. They are translated here for the PS2 emulator, and one with anything in it that
cannot be translated exactly is not offered; neither are those against
interlacing, nor a frame rate that is not set in every frame.

- They were made for PCSX2 on a PC. A higher frame rate asks more of the
  console, and many say they need a faster PS2 processor: the game may slow down
  or run too fast. Try one patch at a time.
- Two patches that change the same place in the game are not used together: the
  app says so as you choose the second.
- A patch writes to the same places for as long as the game runs. Some games
  load another program as they go (a menu, a film player, a second game on the
  disc): the patch then writes over that one, which may stop or misbehave. Turn
  the patch off when that happens.
- What was chosen and could not be used (a patch that is gone, or the collection
  could not be read just then) is said on the conversion's card, and that package
  is not offered again as made. Nor is one made with the 16:9 patch of the
  emulator files because the collection could not be read. A script known to help
  the game that the emulator chosen cannot run is said too, and the package is
  offered: you did not choose that script.
- In a package with several discs, the patches are those of the first one.
  Convert the discs apart when they are for a disc that is another program.

**Lines worth knowing**, for the emulator's config. All of them are for trying,
one at a time: none was tried by us.

| Line | For |
|---|---|
| `--ee-cycle-scalar=1.3` | PS2: the emulated processor does less (up to 5.0), for a game that is slow everywhere. Below 1 (`0.77` is about 130%, `0.56` about 180%) it does more, which a frame rate patch may ask for and the console may not manage. |
| `--gs-kernel-cl-up="up2x2skipinterp"` or `"up2x2simple"` | PS2: lines or seams in the picture, without going back to the original resolution. Not for a game whose known settings already use this option. |
| `--gs-optimize-30fps=1` | PS2: a game heavy on graphics that runs at 30 frames a second. |
| `--force-frame-blend=1` | PS2, *Jak v2* only: a picture that shakes. |
| `--guncon` | PS1: a game for the light gun. |
| `--brightness`, `--contrast`, `--gamma`, `--saturation` | PS1: the colours. |
| `--pace-gpu-dma=true` | PS1: faults in the picture. |

Many PS1 options found on the web are for newer versions of the emulator: the
game's dialog says when the one being packed does not know a line.

### What the console takes, and from where

| You have | What happens | From |
|---|---|---|
| A PS4 package (`.pkg`, fake-signed) | Installed by the installer: Remote Package Installer on a PS4, nexHEN's package server, etaHEN's DPI v2 or Prospero Manager on a PS5 (PS4 packages on a PS5 need kstuff loaded; on 14.x some PS4 games start and others do not). | This PC (*Install directly*), or a copy on the console: its memory, a USB drive, the extended storage (PS5: **Install on the console** in the Files tab, or *Send and install*). |
| A PS1/PS2 disc (`.iso`, `.bin/.cue`, `.img`) | Converted here into a PS4 package, then as above. The image itself is not installable; *Send disc file* only copies it. | Same. |
| A PS5 fake package (`.pkg`, `PPSA…`) | Installed by the PS5's installer (nexHEN's package server, 9090, etaHEN's DPI v2, or Prospero Manager), like a PS4 one. It starts with kstuff (up to 11.60), kstuff-ng 1.00 or newer or Titan Core (12.00–13.60), or, experimental, a kstuff made for 14.x (14.00–14.42). | This PC, or a copy on the console, as above. |
| A PS5 game as a folder, or as an image (`.ffpkg`, `.exfat`, `.ffpfs`) | Made into a PS5 fake package here by the converter (Games page), then as above; or not installed: ShadowMountPlus mounts it and puts it on the home screen. Copy it over FTP into a folder it looks in. | `/data/homebrew`, `/mnt/usb0`–`/mnt/usb7` and their `homebrew` folders, `/mnt/ext0`, `/mnt/ext1` and theirs (ShadowMountPlus's own list, first level of sub-folders). |
| A homebrew app from the store | Its folder goes to `/data/homebrew`; ShadowMountPlus registers it. | The Homebrew store page. |

### Conversion card (Queue tab)

Stages: waiting → (emulator files the first time) → cover → converting →
signing → sending → installing → installed. Each step asked for has its own
bar, side by side — Convert and Send for a disc of the console put back
without installing; Convert, Send and Install otherwise; *Convert only* has
one — with its name under it and, in the one under way, how far it is; and
below, while one moves bytes, its speed and the time left. The same game
converted again is a card of its own, with its own send: the earlier one
keeps how it ended. A package the queue does not take says why on its card. Done
(package ready, on the console, installed), the card is green. ✕ cancels
while it runs and removes the card when it is over; ⟲ retries a failed send
or install; 📂 opens the output folder.

### How a package is made

PS2 discs as easy-ps2-fpkg makes them: the "Jak v2" emulator as it
comes, its config with the game's serial, its own `param.sfo` with the game's
IDs and name, the official cover by serial (else the emulator's art), the disc
as `image/disc01.iso`. A PS2 game on CD kept as a raw `.bin` (with its
`.cue`: 2352 bytes a sector) goes in as the ISO inside it — 2048 bytes of
each sector, taken while the package is built, the `.bin` left as it is: the
emulator reads only an ISO, and crashes (CE-34878-0) on the raw image.

PS1 discs as PS Classics fPKG Builder does: the image as `data/disc1.bin`, with
a cue sheet and a table of contents (`disc1.toc`) written for it, which is where
the emulator learns of the music tracks. A game with one file per track is
joined while the package is built, nothing copied first.

The discs of one game — same name, *(Disc 1)*, *(Disc 2)*… or a `.m3u` that
lists them — show as one card and go into one package (up to 4 for a PS1 game,
5 for a PS2 one). With a gap in the numbers, or any doubt, each stays on its
own; *All the discs in one package*, in the game's settings, makes one a disc
when turned off. The package of one disc says which in its file name
(`Name-Disc-1_SLUS12345.pkg`).

A PS1 disc that does not say its serial (some of the first ones) takes it from
its file's name, `SLUS-12345 Name.bin`.

The emulator reads one script a game: the 16:9 patch, the others chosen and the
game's own are written into it together, and only change the game's memory where
it is different. The 16:9 scripts of the emulator files are never used as they
are: some do not load, and others write over the wrong places; those are left
out.

Some PS2 games need more than that. The app carries the settings known for
about 180 serials and small scripts for 41 — flickering or wrong textures,
missing characters, black screens, slowness — from
[PS2-Configs](https://github.com/Exodius/PS2-Configs) (public domain), without
those its authors marked as not tested (some need the newer emulator, and are
left out when *Rogue v1* is chosen), and two of its own: Digimon Rumble
Arena 2, whose menus turn by themselves without `--fpu-no-clamping=1` (tried on
a PS4), and Digimon World 4. A game with none of these gets the emulator's own
config, unchanged (a PS1 game, its serial), but for the folders of patches,
trophies and features that *Rogue v1* names and the package does not have:
those lines are turned off. `scripts/make-classic-games.py` writes the table
(`src/orbislink/fpkg/classic_known_games.h`) from a copy of PS2-Configs.

### The converter for PS5 games

A PS5 game folder (`sce_sys/param.json`, `eboot.bin`) or image is made into a
PS5 fake package or a `.ffpkg` image by a converter, a program of its own that
is not part of OrbisLink. **The game must be decrypted already: neither
OrbisLink nor the converter does that.** The converter used is the first of
these there is:

1. the one you showed with **Use another converter…**, in the ⋮ menu of the game's
   details (ps5upload's or Packwright: each is asked what it is, whatever its name).
   When it is not there any more (moved, or its drive is not connected), a Packwright
   that is installed is used; without one, nothing is converted or downloaded until
   you choose again;
2. [ps5upload](https://github.com/phantomptr/ps5upload)'s (GPL-3.0), downloaded by
   OrbisLink;
3. [Packwright](https://github.com/itsmemac/Packwright) (GPL-3.0), where its
   installer puts it or on the PATH;
4. ps5upload's from its own app, when that has run on this PC (its portable
   version too: it keeps its converter in the same folder of the user).

**When there is none, the first conversion downloads ps5upload's** and then
converts, in one go: the game's details say so before, and the card shows
*Downloading the converter…* first. Several conversions share the one download,
and nothing is downloaded for a folder that is not a PS5 game. With Packwright in
use, **Use ps5upload's converter** in the same menu makes the next conversion
download that one instead. On a system ps5upload makes no converter for, choose one.

It is one version, the one tried with this version of OrbisLink, from its author's
GitHub: 130 to 170 MB, kept with OrbisLink's local data and not in the games
folder. Its SHA-256 is written in OrbisLink, checked when it comes and again before
each conversion: another file is deleted, not run, and the right one downloaded
again. A download cut short, by the app closing too, goes on from there the next
time; a cancelled one goes, unless another conversion waits for it. An antivirus
that holds the file or takes it away is said so on the card. A download that failed
is the answer for every conversion asked for before it ended; **Retry** downloads
again. When a new version of
OrbisLink knows a newer converter, the next conversion downloads it; if it cannot,
it goes on with the one there.

The progress shows on the card; cancelling stops the converter and deletes what
was half made. ps5upload's works in a folder of its own inside the output folder
(`.orbislink-converter-…`, deleted at the end), so nothing else there is touched,
and a package already there under the same name is replaced only once the new one
is complete. With ps5upload's the title ID from the game's `param.json` is added to the
file's name when the folder's name has none (`app0 [PPSA01234].pkg`).

**A file already there is replaced only when it is known to be the same game's**: a card
in the list made it from the same folder or image, or it is a fake package with the same
title ID and version as the game's `param.json`. Anything else stays, and the new one gets
" (2)" in its name, which the card says; so it does when the old one cannot be replaced.
An image does not say what it is, so one made again after OrbisLink was closed, or after
**Clear finished**, is a second file: delete the old one yourself.

The game's folder is only read. The package is read back to name the
card from its `param.json`, and an image must start with the file system its name
says. When the converter refuses a game, the card shows its reason, in English. An
image's name has at most 63 bytes, the longest ShadowMountPlus mounts: a longer one
is cut and ends in a short code and its title ID, so that two of them stay apart.

## Trophy vault

**Trophy vault** (navigation) shows a PS4 user's trophies as the console lists
them, read over FTP (GoldHEN) from `/user/home/<user>/trophy/db/trophy_local.db`
— the console's own list, an SQLite database, the one Apollo Save Tool reads.
The page is laid out like a console's trophy screen, in the app's theme: the
games in a list; a game opened shows its summary on top, its trophies below and
the one picked large on the right. Each game shows its icon (from
`/user/trophy/conf/<NPWR…>/ICON0.PNG`, when the console has it), its progress and
its platinum, gold, silver and bronze. Each trophy shows its own picture when the
console has it, the date it was earned (a hidden one says so until it is) and its
rarity when the console's list carries one (never guessed). Beside the title:
**All games** (back to the list, from a game), the user's name (another user of
the console), **Compare Trophies** (the same game side by side for every user of
the console who has it) and the options menu — every game or only the ones on
this PC; every trophy, only the ones earned or not; the order; copying, opening
the folder and reading the console again.

Keys: ↑ ↓ move, **Enter** opens a game, **R** shows the trophy large, **Shift**
changes the order (default, rarity when known, type, date earned), **Esc** goes
back.

**Copy all to this PC** (or **Copy this game to this PC** in a game) copies each game's
trophy files (`/user/home/<user>/trophy/data/<NPWR…>/`) and the user's list into
*Documents/OrbisLink trophies/<user>/*; a game copied shows **On the PC**. Only read
and copied: nothing is unlocked or written on the console. A PS5 keeps its
trophies another way, which is not read yet.

## Save vault

A place on this PC with a copy of every save, to put back whatever a console
loses and to take a save from one console to another of the same PSN
account (a PS4 game's save goes from a PS4 to a PS5 and back). It needs the
console's FTP (GoldHEN, etaHEN); without it, the page shows what the PC
holds. Backing up only reads the console; sending writes the save where the
console keeps it.

A backup keeps, with the save's encrypted image and key, its entries in the
game's `savedata_meta` folder (its own `param.sfo` and icon), and sending puts
them back: without them the console it goes to lists the save as *Unknown*,
with no icon. A save backed up before this has none; backing it up again from
the console it is on brings them. The saves read are PS4 games' (on a PS4 or a
PS5, which keeps them in `/user/home/<user>/savedata`) and a PS5 game's own
saves (`savedata_prospero`, one image each with its key inside, no listing
data), which are kept apart and only go back over the same save already on
the console.

**Automatic backup** (off until turned on in Settings → Console in use, *Back
up the saves by themselves when the console appears*): a few seconds after
the FTP of the console in use answers, what is new or changed on it is
backed up, at most every six hours a console (kept across restarts, and
counted only once it has run to the end); not while a Remote Play session or
the install queue is running — it waits for the next chance. The saves of the
game that is open are left for later, and after a failure it tries again about
half an hour later. Turning it on
with the console already answering starts it a few seconds later; closing
OrbisLink stops it between two saves, and it goes on at the next start. A notice says
how many, and nothing when there was nothing or the console could not be
read. It never sends anything to a console. Each save keeps its last backups
as always.

Opening the page reads a console — the one in use, or another picked in the
header: every user, every game with saves, and each save with its icon, its
name, what the game wrote about it (chapter, level, percentage…) where the
console lets that be read, its size and where it stands:

| Badge | Means |
|---|---|
| ✓ On the PC | The console's save is the one backed up (or the copy sent there), or its own newer one that was kept when another was sent. |
| ↺ Changed since the backup | The console's save is not the PC's: the game wrote to it after the last backup, or it is that console's own save of that name. |
| ↓ The PC has a newer one | The console has the copy of an earlier backup: a newer one came from another console, or an earlier one was chosen to go back. **Back up** leaves it out (it would put the earlier save over the newer one): send the PC's copy instead. |
| ⇧ Not backed up | Only on the console. |
| USB On a USB drive · On the console's USB drive | Only on a USB drive the PS4 copied it to (below): not on the console, not backed up. |
| 🗄 Only on the PC | Not on this console: it lost it, or it was never there (another console's). |

| Item | Does |
|---|---|
| Console chip (header) | The console whose saves are shown. With more than one console, a click lists them all (with PS4/PS5, and "no FTP" for those whose FTP does not answer) to show another one's saves. |
| **Back up all to PC** | Backs up every save that is not backed up or changed, in one click. |
| **Send what's missing** | Sends back every save this console had and lost (see below). |
| Owners | One chip per owner — the PSN account (PSID) — named after the Account ID kept in the app, else the console's name for its user (`username.dat`), else the PSID; or one per console user whose PSID is not known yet. **Link…** says which of the Account IDs kept in the app (Settings → Account IDs) a console user is. Most of the time it is not needed: a console user's PSID is read from the console's own list of saves, and from the saves themselves where the console lets them be read. A save whose PSID is still not known asks for the link when it is backed up, then goes. With one owner chosen, everything on the page is that owner's. |
| Filters | All · Not backed up (on the console, or only on a USB drive) · Changed (and older) · Only on the PC. |
| Click on a save · **Select all** · **Select <n>** (each game) | Selects; the top strip then offers **Back up to PC**, **Send to <console>** and **Delete…** for the selection. **Select all** selects every save shown, whatever was selected before; once they all are, it is **Select none** and clears the selection. **Select <n>** beside a game's name does the same for that game's saves (**Unselect <n>** once they all are), keeping the rest of the selection. |
| **Send to <console>** | Named after the console it sends to: the one shown, or another picked with the arrow next to it (only consoles whose FTP answers). Always asks first, naming the console and its type: the game has to be closed. For each owner, it shows who gets the saves there: the user of that console with the same PSID. When none is known, it lists that console's users whose PSID is not known, to say which one it is (kept from then on). Each save replaces that user's copy with the latest backup and is checked to have arrived whole (an error otherwise); when the PC does not have the copy that is there, it is kept in the vault first, among the earlier backups. With **one save selected that has more than one backup**, *Which copy* lists them, the latest first and picked: each with its date and time, its size, whether it was made on this PC or kept from the console when another was sent, and, for the console shown, which one it has now when that is known. Another one picked goes in its place; every backup stays, also the ones over the usual number until the next backup or sending of the latest. One the console does not list is also added to its list of saves (below). On a PS5, a PS4 game's saves are those of its PS4 version (CUSA); its PS5 version keeps saves of its own. |
| **Delete…** | From the PC only (it warns when a save is not on the console, as the PC's may be its only copy). |
| Folder chip · ⚙ | Opens the folder on the PC · changes it. |
| ⟳ | Reads the console again. |

PS1/PS2 games converted to packages keep their memory cards as ordinary
PS4 saves, so they are in the vault like any other game.

The vault is laid out as the PS4 lays out the saves it copies to a USB
drive:

```
<vault>/PS4/SAVEDATA/<PSID>/<game>/<save>       the encrypted image
<vault>/PS4/SAVEDATA/<PSID>/<game>/<save>.bin   its key
<vault>/.vault/<PSID>/<game>/<save>/            names, dates, icon, the 4 backups before,
                                                and which console users have which copy
```

The PSID is the owner's PSN account in 16 hex digits, as the PS4 names it.
One save of a game is one save whatever console it is on: the PS4's and the
PS5's copies of it are the same backup. Saves copied in by hand from a PS4's
USB drive (its `PS4` folder into the vault folder) show up as well.

**USB drives.** Saves the PS4 copied to a USB drive (*Settings → Application
Saved Data Management → Copy to USB Storage Device*, which writes the same
`PS4/SAVEDATA/<PSID>/<game>` layout) are looked for too: on the console's
own drives (`/mnt/usb0`–`usb7`, over FTP) and on every drive of this PC with
a `PS4/SAVEDATA` folder at its root. One that is nowhere else shows *On a USB
drive* (or *On the console's USB drive*) and counts as not backed up. The
drive is only read: **Back up** copies the save into the vault folder chosen
in the header, always; **Send to <console>** backs it up there first, then
sends it. A save that is also on the console is backed up from the console.
A vault folder that is itself on a USB drive is not read twice.

A game's name, for saves that do not carry it, comes from the console's
copy of the game's `param.sfo` (`/system_data/priv/appmeta`, then
`/user/appmeta`); a game no longer installed shows its ID. Backups
made by earlier versions move to this layout once their PSID is known.

Sending a save a console does not list: each console keeps a list of each
user's saves (`/system_data/savedata/<user>/db/user/savedata.db`, SQLite —
a PS5 keeps its list of PS4 saves there too), and a save whose files are
there but has no row in it is not shown. So, after sending the files, the
app reads that list, adds the missing rows — the same row Apollo Save Tool
adds when it creates a save: game, save, names, size in 32 KiB blocks,
owner's account and user — checks the result with SQLite and writes it
back, reading it again to make sure it is exactly the edited one (otherwise
the console's own goes back). A row already there is only no longer marked
broken. The list as the console had it is kept first in
`<vault>/.vault/console-lists/<user>/` (the last 5). If a save does not show
yet, restart the console. A PS5 user that never had a PS4 save has no such
list yet: start a PS4 game there once and save, then send again.

What the consoles allow, and why the page works this way:

- A save is two files on the console, `sdimg_<name>` (the encrypted image,
  with the save's own param.sfo inside) and `<name>.bin` (its key); the
  system's own copy of them (`sce_bu_<name>`) is not kept.
- The game open on the console in use (Remote Play's discovery says which)
  is left alone: a save copied while its game writes it comes out
  corrupted, either way.
- A save counts as on the console only with its own image and key: with
  only the system's copies (`sce_bu_`) left, the console shows it broken,
  and it is offered for sending back.
- Saves are kept as the console has them: encrypted, for the account they
  came from. They go only to a console user of that account (the same PSID),
  on any console.

### Save formats, re-signing and what works offline

The backend facts behind the page are in [`docs/saves/`](saves/):

| Page | What it covers |
|---|---|
| [SAVE_MANAGER_ARCHITECTURE.md](saves/SAVE_MANAGER_ARCHITECTURE.md) | The parts in the code and how a backup, a putting back and a re-sign flow through them |
| [PS4_SAVE_FORMATS.md](saves/PS4_SAVE_FORMATS.md) | A PS4 game's save: image, sealed key, `param.sfo`, `PARAMS`, `savedata_meta`, the vault's layout |
| [PS5_SAVE_FORMATS.md](saves/PS5_SAVE_FORMATS.md) | A PS5 game's save: `savedata_prospero`, the key inside the image, `PS5/SAVEDATA` in the vault |
| [RESIGNING_PIPELINE.md](saves/RESIGNING_PIPELINE.md) | Offline metadata re-sign of a decrypted save; re-sign with a jailbroken PS5 (optional); "Prepare for use" (a decrypted save encrypted by a jailbroken PS5); why an encrypted save cannot be re-signed on the PC |
| [OFFLINE_CAPABILITIES.md](saves/OFFLINE_CAPABILITIES.md) | Each operation, for PS4 and PS5 games' saves: offline or not, and what it needs |
| [TESTING.md](saves/TESTING.md) | The tests, what each proves, and what still needs a real console |

PS5 games' saves sit beside PS4 games' in the vault:

```
<vault>/PS5/SAVEDATA/<PSID>/<game>/<save>      the encrypted image (its key inside)
<vault>/.vault/PS5/<PSID>/<game>/<save>/       names, dates, the 4 backups before
```

In the interface (being built), a save's actions are reached as *Save vault →
Details*, *Decrypted saves* and *Re-sign with a jailbroken PS5 (optional)*.
OrbisLink never decrypts or encrypts a save on the PC: a decrypted save
re-signed here is "metadata only" and still has to be encrypted by a console,
and the only full re-sign goes through GarlicTransfer's helper on a
jailbroken PS5, downloaded only when the user agrees (GPL-3.0, see
[`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md)). *Prepare for use…*
on a decrypted save has that PS5 encrypt a copy re-signed for an account,
keeps the result in the vault ("Encrypted by" names the PS5) and can send it
to a console afterwards. The helper knows firmware up to 14.22 (read from its
file): on a PS5 known to have a newer one it is not sent, and the message says
so and names garlic-savemgr v2.0.20 or newer, used on the console (port 8082).

## Homebrew store

The apps of every store turned on, shown together:

| Store | What it has | Checked by | Installs as |
|---|---|---|---|
| **prosperostore.net** (built in) | PS5 homebrew apps, the catalog ProsperoStore reads | Its signature (Ed25519, either of the two keys the catalog publishes) and the SHA-256 of each of its files; a catalog older than one already seen is refused | The app's folder, on a jailbroken PS5 (etaHEN's FTP on, kstuff and ShadowMountPlus running) |
| **PKG-Zone** (built in) | PS4 homebrew packages, some for the PS5 too: the store the PS4's Homebrew Store reads | The MD5 the store gives for its database (`api.php?db_check_hash=true`), and a package's MD5 when the store has one; nothing signs them | A package, downloaded to this PC and installed through the queue on the console in use |
| A store the user adds | Any Homebrew Store laid out as PKG-Zone's (`store.db`, `api.php`, the packages' addresses) | The same | The same |

When no installer answers on the console in use, a line over the apps says so and
how to turn one on, for its jailbreak or for each when it is not known which;
packages can still be sent, and wait in the queue.

An app in more than one store is one card with each store's name below it as
a tag; installing it asks which store to take it from (only those whose copy
goes on the console in use). When a store does not answer, the copy of it
kept from last time is shown, and the header (its tooltip) and the Stores
window say so. The Homebrew Stores answer only to their own app's user agent,
which the app sends. Icons are downloaded once and kept; a Homebrew Store's
are asked for one every two seconds at most, as those stores count the
requests.

The apps are always in order of downloads, the most downloaded first —
whatever filter or search is on. A Homebrew Store says how many times each app
was downloaded one app at a time (`download.php?tid=<ID>&check=true`, as its
own app asks; the database's column for it is not kept up to date), so the
counts are asked for one every three seconds, in the background, and kept on
this PC for a week (`downloads.json` beside the store's database). The first
time, the order forms as they come, and a line under the header says how far
it got; a store that refuses (PKG-Zone answers an error page when asked too
often) is left alone for three minutes, and after a third refusal the rest wait
for the next reading. prosperostore.net gives its own counts in its list; an app
no store counted comes after the counted ones, by name.

| Item | Does |
|---|---|
| Console chip (header) | The console apps go to: the one in use. With several, a click lists them (with PS4/PS5, "no FTP"); picking another makes it the console in use. |
| Search · chips | Search by name, author or title ID · **PS4** / **PS5**: only the apps for that console (with how many; a click again shows both), together with the other chips · All (how many, for the console picked), by kind (apps, games, tools, emulators, media, themes, mods…), **Installed**, **Updates**, **On this PC**. |
| **On this PC** | The app archives (`.zip`) in a folder of this PC (Downloads until another is chosen with **Change…**): each with its name, title ID, version, size and file, whether the PS5 has it (and an older version), and **Install** / **Update** / **Install again**; a ZIP that is not an app says why. **Install a file…** takes any archive. They install the way the catalog's do (staging folder, 777, `/data/homebrew/<TITLE ID>`, ShadowMountPlus), but being the user's own files nothing checks them against the catalog. |
| Sliders (header) · **Stores** | Every store: its name, address, kind and how many apps it has, why it could not be read; a switch shows or leaves out its apps; the user's own have 🗑. **Mirror…** on prosperostore.net's row: a mirror of the catalog of the user's own, tried before the built-in addresses, prosperostore.net and homebrew.page, where it was before (**Built-in addresses** goes back to those alone); whatever it serves is checked against the catalog's signature as always, so a mirror cannot change the apps. **Add a store**: an address (and a name, else its host) is looked at first — a Homebrew Store is added with its apps; a copy of prosperostore.net's catalog becomes its mirror; anything else is said so. |
| A card | Icon, name, and beside it **PS4** (blue) / **PS5** (white): the consoles what its stores hand out runs on (prosperostore.net's folders: the PS5; a package: where its store says, the PS5 only when the PS5 build is that same package); author, version, size, how many times it was downloaded (⤓ 2.7M; the exact number in its tooltip), **Installed** / **Update** / **Coming soon**, or why it does not go on this console (**For the PS5**, **For the PS4**); the stores it is in, as tags. A click opens it. |
| The app's window | What it is (description), version, size, title ID, the consoles it is for (**PS4** / **PS5**) and how many times it was downloaded, date, licence; **In the stores**: each store's copy — an app folder or a package, its version and size, the PS4 firmware it needs, and why it does not go on this console when it does not (a PS4 package the store does not say runs on the PS5; a PS5 build of its own that the store does not hand out at the package's address); for the catalog's, **On the console**: whether it stays in the app sandbox, uses the network, starts helper payloads (as the catalog's scan found), **What's new**, and links to its source code, catalog page and release. |
| **Install on <console>** · **Update on <console>** · **Install again** | From the store picked (asked when more than one can). An **app folder**: downloads the app's ZIP, checks it against the catalog's SHA-256 (a mismatch is not installed), copies its folder to a staging folder of its own on the PS5 (in `/data/orbislink/staging`), sets everything in it to 777 (the console starts an app only then: CE-107750-0 otherwise; a server that cannot is said so), then moves it to `/data/homebrew/<TITLE ID>`. An update asks first whether the app is closed on the console, and replaces nothing when a file of the app's folder changed while the new version was going up. It keeps the copy it replaces in `/data/orbislink/previous/<TITLE ID>-<n>` and deletes none: the message at the end names every one there, to be deleted in **Settings → Storage**. What the user put in the app's folder — games, saves, settings: what the new archive does not have — moves on into the new folder, as copying the new version over the old one would keep it; never onto a file that is there already, and what could not move is named, with where it is. An update cut halfway leaves the copy as `<TITLE ID>-moving-<n>`, and the next install of that app goes on with it. ShadowMountPlus puts it on the home screen: at once when its API lets the network in, else at its next scan (every 15 seconds). A **package**: downloaded to the store's folder of this PC ("Name_TITLEID_v1.00.pkg"; a download that breaks goes on from where it stopped), checked against the store's MD5 when it has one and to be a package at all, then queued to install on the console in use like any other package; one already downloaded whole is used again. |
| After an install | ShadowMountPlus is asked to look at once (its API). When its API does not answer this PC, nothing is started on its own: the window offers **Start ShadowMountPlus again**, which sends its file on the console (the payloads or plugins of etaHEN, nexHEN or OnionHEN, the autoloader, PLDMGR) to the ELF loader (9021). With no copy on the console the button becomes **Download and start**, after saying where from: the payload library's entry, downloaded only when it is pinned with a SHA-256 and checked against it. A new ShadowMountPlus asks the one running to stop and scans everything at once. |
| **Install** / **Update** on an app that shares its title ID with another of the catalog (a few do) | Asked first when an app with that ID is installed: the console keeps only one of them, and both use the same saved data. The same question also asks to close the app on the console first, as any update of an app folder does. |
| **Not on the home screen?** (an installed app folder) | Reads ShadowMountPlus's log on the PS5 (`/data/shadowmount/debug.log`, over FTP) and says what it did with the app: registered it, saw it while it was still changing, could not read its `param.json`, had it refused by the console (with the code), gave up after failed tries, kept another copy with the same title ID, or never saw it (not running, or no log); the log lines about it are shown. It also asks ShadowMountPlus to look again, retrying what it gave up on — when its API lets the network in. Every install asks the same. |
| **Remove** (an app folder) | Asks ShadowMountPlus to uninstall it (when its API lets the network in), then moves its folder to `/data/orbislink/removed/<TITLE ID>-<n>`: nothing in it is deleted, as it may have files of the user's; **Settings → Storage** lists it. Without the API, its icon goes when ShadowMountPlus removes missing games, or by deleting it on the console. A package's app is uninstalled from the library (Installed on the console). |
| Installed, updates | App folders: those in `/data/homebrew` of the PS5. Packages: what the console has in `/user/app`, its version from the system's copy of its `param.sfo`; a store's newer version is an **Update**. |
| Progress | On the card, at the foot of the app's window and as a card in the Queue tab: the stage (downloading, copying to the PS5, putting it in place), the percentage, the speed over the last seconds, how much of how much and the time left. The copy counts the app's files as they reach the PS5. A package's card says **Downloading**, then **In the queue**; the queue's own card follows its install. |
| **Cancel** | Stops an install or a download under way, mid-file too; nothing in place changes. |

The app's folder in the ZIP is the one with `sce_sys/param.json` and
`eboot.bin`, at the top or up to three folders down (a release folder with a
data folder and the licences beside it is common); the shallowest wins, then
the one named after the title ID, and two that tie are refused. What is
beside it in the archive is not installed — as ProsperoStore does.

No package is built for prosperostore.net's apps: on the PS5 the app folder is the
install, which is why apps the catalog offers only as disc images are listed
but not installed. (A PS5 game folder or image of this PC is made into a
PS5 fake package on the Games page, by the converter.)

## Payloads

What a jailbroken console keeps in its payload and plugin folders, read
over its FTP, for the console in use or another picked in the header. What
the page shows follows the console: a PS4 is GoldHEN's; a PS5 shows the
folders of the enabler found on it (etaHEN, nexHEN or OnionHEN) first, then
the autoloader's and Payload Manager's. Another enabler's folder shows only
when it has files, and says that its switches count only when that enabler
loads. When it is not known which enabler runs, the folders that are there
show. With a nexHEN known only by its folder, on a console not yet known to be a
PS4 or a PS5, the page says so and shows none.

| Console | Folder | What it is | Starts by itself when switched on |
|---|---|---|---|
| PS4 | `/data/GoldHEN/payloads` | `goldhen.bin` is GoldHEN itself: the PPPwn loader starts it at every boot (marked **the jailbreak**; deleting it asks twice as clearly). | — |
| PS4 | `/data/payloads` | The payload library Payload Guest lists. | — |
| PS4 | `/data/GoldHEN/plugins` | `.prx` plugins. | Loads with every game: its line in `[default]` of `/data/GoldHEN/plugins.ini` says `=true` (the per-game sections are left alone). |
| PS5 | `/data/etaHEN/payloads`, `/data/etaHEN/plugins` | etaHEN's payloads (`.elf`) and plugins (`.plugin`). | Starts when etaHEN loads: a `<name>.auto_start` file sits next to it, which is how etaHEN marks it. |
| PS5 | `/data/OnionHEN/payloads`, `/data/OnionHEN/plugins` | OnionHEN's payloads and plugins (`.elf`). | Starts when OnionHEN loads: the same `<name>.auto_start` mark (its guide says every plugin in its folder starts anyway). |
| PS5 | `/data/nexHEN/payloads`, `/data/nexHEN/plugins` | nexHEN's payloads (`.elf`, `.self`) and plugins (`.prx`, `.sprx`, `.elf`, `.self`). | No switch here: nexHEN reads no mark, and its own toolbox says what starts. After a rename, an update or a delete, look there too: the page says so. |
| PS5 | `/data/ps5_autoloader` | The autoloader's files. | Listed in its `autoload.txt` (one file name per line, in order; `!<ms>` lines wait between them). Lines that start with `@` are instructions to the autoloader: not listed, and kept as they are. Switching one off takes its wait out with it. A list on a USB drive, or one made for the app you start from, comes before this one. |
| PS5 | `/data/pldmgr/payloads` | PLK's Payload Manager (PLDMGR). It keeps each payload in a slot of its own (`repo/<id>@<hash>/`, `local/<key>/`, with a `meta.json`) and asks other programs not to write there: shown only, to run or download, with **Open Payload Manager** (its page, port 8084) for the rest. Its `autoload.txt` and settings file are then not in the list of settings files. An older one, with no slots: a folder per payload, a `.json` of its details beside each file (added files get a folder of their own; deleting or renaming takes the `.json` along). | In slots: marked when its autoload list names it, not changed from here. Older: listed in `/data/pldmgr/autoload.txt`, the autoloader's format; it starts when the Payload Manager loads. |

| Item | Does |
|---|---|
| Console chip (header) | The console shown; with several, a click lists them (those without FTP say so). |
| **Send from this PC…** | Runs a payload from this PC on the console now, without copying it: choose the file, the port is filled in for it (PS4: GoldHEN's BinLoader, 9090, on in GoldHEN's settings; PS5: ELF to 9021 — elfldr or the jailbreak's own loader —, `.bin` to the jailbreak's 9020, `.lua` 9026, `.jar` 9025, `.js` 50000) and can be changed. Any file can be sent, whatever its name; the dialog says that it runs code on the console, at your own risk. When 9021 does not answer, the page says what to do: with nexHEN, to turn on ELF Loader in its toolbox; else, when Payload Manager answers on the console (`/api/v1/info`, port 8084), that its loader does not accept this PC, with a button that opens its page (from firmware 14.23 on: start the payload from there, or load nexHEN, since elfldr 0.28 does not know that firmware). What happens after a send to a PS5 is [below](#sending-a-payload-to-a-ps5). |
| ⟳ | Reads the console again. |
| **Add…** (each folder) | Copies files from this PC into it; a folder the console does not have yet is made. |
| Switch (each file) | Whether it starts by itself, as the table above says. |
| **Run** | Runs that payload now: fetched from the console and sent to its loader port. |
| ⬇ · ✎ · 🗑 | Downloads it to this PC's downloads folder · renames it (its auto-start follows: the marker, its line in `autoload.txt` or `plugins.ini`) · deletes it, with its auto-start, after asking. |
| **Settings files** · **Edit** | `/data/GoldHEN/plugins.ini` (PS4); on a PS5 `config.ini` of the enabler found (and nexHEN's `payloads.ini` and `plugins.ini`), another enabler's when it is there, `/data/ps5_autoloader/autoload.txt`, and an older Payload Manager's `/data/pldmgr/autoload.txt` and `/data/pldmgr/pldmgr_config.txt`; opened as text (one that cannot be read is not opened, and says why); **Save on the console** writes it back (a file not there yet is made). |
| **What the console answered** | What a payload sent prints, as the PS5's ELF loader passes it back (GoldHEN's BinLoader says nothing); **Clear** empties it. |
| **Order and waits…** (the autoloader, an older PLDMGR) | The autoload list as steps: ↑ ↓ change the order, *wait … ms* is the pause before that one (`!<ms>` in the file; 1000 is one second), ✕ takes it out of the list, **Add a file from the folder** puts one at the end. **Save on the console** writes the list back; comment and `@` lines in it stay at the top. |

A PLDMGR payload's version, from its `meta.json` or `.json`, shows beside its name. Under
each file, what it does: the payload library's description when it is one of
its payloads, else what is known of it (GoldHEN's own plugins, and the
payloads people keep on a PS4 and a PS5: GoldHEN, etaHEN, nexHEN, OnionHEN,
kstuff, kstuff-ng, Payload Manager, Kraken Mount, the FTP servers, ps4debug, app2usb, the dumpers, the update blockers…), else what
kind of file it is and which loader takes it. A description cut short shows
whole in its tooltip.

Without FTP the page says so; payloads from this PC can still be sent.

### Library (PS5)

The community's PS5 payloads: the list PLK's Payload Manager reads
(itsPLK/ps5-payloads-mirror), each payload's latest release mirrored, with
its SHA-256 and where it comes from. What this PC knew last, pictures
included, shows as soon as the tab opens; the list is then read again if it
was last read more than an hour before (⟳ reads it at any time). When the
site does not answer, the last one stays and the page says so. The list is
made once a day, and the page says when: each payload's author (GitHub) is
then asked for their latest release, for about half a minute at most, and one
that is newer is offered in place of the list's, from the author, marked so.
GitHub answers 60 such questions an hour for one address: an answer less than
an hour old is not asked for again. Its file must be the same one (its name
but for the version, in the same repository) and come with GitHub's SHA-256,
and its version must be a later one beyond doubt; else the page names both
versions and the list's stays. When GitHub does not answer or refuses, the
page says so, and what an author gave before stays (refreshed again, it begins
with those left out); a release its author has taken down since gives way to
the list's.

A payload is downloaded once to this PC and used only if its SHA-256 matches.
It comes from its author's own release; the list's mirror is used when the
author's does not answer or is not the file the list names, and for what the
mirror took out of an archive. Nobody is waited for more than 20 seconds
without an answer. The row says which of the two it is to come from, or came
from when the mirror had to give it; the log says it too.

Each payload has the picture the list gives it, in its row and beside its
file on the console; the tools of the testing builds have the one in their
author's repository, and what has none a drawn sign. Pictures are only ever
PNG, JPEG or plain SVG drawings, checked and made small before they are kept
on this PC; none comes with OrbisLink. A console's folders have them once the
library was opened on this PC.

The list is never used for kstuff (in any form), Titan Core, etaHEN,
firmware-library loaders, jailbreaks (the hypervisor's too), or the Linux and
Windows loaders: entries with those names are dropped when it is read.

| Item | Does |
|---|---|
| Search · chips | By name or description · All, by category, **Installed**, **Updates**. |
| A row | Name, version, description, category and date; **Installed**, or **Update: v1.10 → v1.11** when a copy on the console is older (its version from PLDMGR's own file on it, else from its file name), or **Installed: 0.4a** when it is another version, newer or one that cannot be told to be older (0.4 and 0.4a; 1.17beta13b and 1.7beta14a). *in …* says which folders have it. |
| ↗ | Its author's page. Not shown for elfldr, websrv, shsrv and pldmgr, whose own pages link to jailbreaks. |
| **Run** | Runs it now, without installing it: downloaded (or this PC's copy) and sent to the loader port for it (ELF 9021, `.bin` 9020). What it prints shows above the list. |
| **Install…** · **Update…** · **Install again…** | Puts it in a payload folder shown for the console that takes its kind of file: the enabler's, the autoloader's, or an older PLDMGR's (there, in a folder of its name with the same `.json` PLDMGR writes). A PLDMGR that keeps slots installs from its own page. An older copy in that folder is replaced, and whether it started by itself carries over (its marker, or its place in `autoload.txt`). One that may be newer is replaced only after a question that shows both versions. Needs FTP. |

#### Sending a payload to a PS5

The same for **Run** in a console's folder, **Run** in the library and **Send from this
PC…**. A PS4, or a console whose kind is not known, is sent the file as ever,
but for an account activator (below).

- **Before.** Most PS5 payloads hold the list of firmwares they start on (the
  ps5-payload-sdk's start code refuses any other, with no message). When the
  app finds that list and the PS5's firmware is newer than all of it, it asks
  first: *This file knows firmware up to 14.22 and this PS5 has 14.42: it will
  probably not start.* **Send anyway** sends it. It says nothing when it finds
  no such list (a payload without the kit, a packed one, or one whose check was
  changed by hand) or does not know the firmware. The firmware is the one the
  PS5 last gave to the network search while it was the console in use.
- **Before the wrong kstuff.** A file whose name starts with `kstuff` is looked
  into when the PS5's firmware is known. On 14.00 or newer, one without the part
  that the kstuffs made for 14.x have is asked about: *By what is in it, this
  kstuff is for firmware 13.60 and below…* On an older firmware only
  `kstuff-14xx.elf` of kstuff-ng 1.06 is, by its SHA-256. The firmware list above
  does not tell them apart. The same is asked before such a file is switched on
  to start by itself, which reads it from the console first; not when it is put in
  the autoload list with **Add a file from the folder**, or when a newer version
  takes the place of one that starts by itself. `kstuff-toggle` is a switch for
  kstuff, not one: nothing is asked.
- **Two kstuffs.** Only one is to be loaded; nexHEN and Titan Core load the
  one they have inside. Before one of these is switched on to start by itself,
  put in the autoload list with **Add a file from the folder**, or installed
  from the library, in a folder where another already starts by itself, the
  app names that other file and asks. Nothing is deleted or switched off for
  you: turn off the one you do not want. nexHEN up to 1.50 with `kstuff-14xx`
  or kstuff-ng-p2k on 14.00 or newer is not asked about; `nexHEN-PS5.elf`, with no
  version in its name, is, and the question says which version needs it. They are told by
  their names, one folder at a time; files copied with **Add…** are asked
  about when they are switched on, and a list edited as text is not looked at.
- **Before an account activator.** A file named as one of the three the app
  knows (`AIO-Activator.elf`, `np-fake-signin.elf`, `offact.elf`, whatever the
  version in the name, the mark of a copy or the type: `AIO-Activator (2).elf`,
  `offact - Copy.elf`, `AIO-Activator.plugin`) is asked about each time, in the same question as the
  firmware: what it changes, that it cannot be undone from the app, and that it
  is not needed when the account is already activated. The same is asked when it
  is run from the Library page, before it is switched on to start by itself or
  put in the autoload list with **Add a file from the folder**, and said in the
  window that connects NOVA when it is the file chosen there. The name is all the
  app has: an activator under another name goes with no question, and no question
  does not mean that a file was checked. A list edited as text, or on the Files
  page, is not looked at. Nothing is asked on a PS4, nor on a console the app
  takes for one: its type is not saved and nothing found on it says that it is a
  PS5, as etaHEN and OnionHEN do. When what was found runs on both, it asks.
- **After.** For the payloads whose port the app knows (ftpsrv 2121, zftpd
  2120, klogsrv 3232, garlic-savemgr 8082, Payload Manager 8084; told by the
  file's name), and only if that port was closed just before, it asks the port
  for ten seconds and says whether the payload started, or that it seems not to
  have. For the others it says that it cannot see it.

#### Tools from their authors (testing builds)

Built with `ORBISLINK_WITH_PAYLOAD_FETCH` (the testing builds turn it on; the
stable ones do not have it). Seven tools are added to the library from their
authors' own latest GitHub release, never from the list above and never
shipped with OrbisLink (not in the repository, its releases or the
installer):

| Tool | Comes from |
|---|---|
| **Titan Core**: starts installed PS5 fake packages on firmware 12.00–13.60 | `github.com/devchmod/TITAN-CORE`, its latest release's `.elf` (GPL-3.0) |
| **kstuff-lite**: kernel patches that let PS5 fake packages run | `github.com/EchoStretch/kstuff-lite`, its latest release's `.elf` (its repository states no licence) |
| **kstuff-ng**: the same, in version 1.06 for firmware 13.60 and older | `github.com/EchoStretch/kstuff-ng`, `kstuff.elf` (GPL-3.0) |
| **kstuff-14xx**: kstuff-ng for firmware 14.00–14.42 | the same release, `kstuff-14xx.elf`, for as long as it has one |
| **kstuff-ng-p2k**: another author's build of kstuff-ng, one file for firmware 1.00–14.42 | `github.com/Pharaoh2k/kstuff-ng-p2k`, its latest release's `.elf` (GPL-3.0) |
| **nexHEN**: a homebrew enabler, with kstuff-ng inside (2.00 has the one for 14.00–14.42 too; the one in 1.50 stops at 13.60, so there it needs kstuff-14xx) | `github.com/ItsJokerZz/nexHEN`, `nexHEN-PS5.elf` (GPL-3.0-or-later) |
| **etaHEN**: a PS5 homebrew enabler | `github.com/etaHEN/etaHEN`, its latest release's `.bin` or `.elf` named after it (GPL-3.0) |

Each but etaHEN says which firmware it is for (Titan Core up to 13.60;
kstuff-lite up to 14.00, checked at v1.11; the two files of kstuff-ng as above;
kstuff-ng-p2k and nexHEN up to 14.42): on a PS5 known to have another, its row
says that it may not work there. kstuff-ng's row also says that some users
report that 1.06 crashes their console on 13.60 and below, and that 1.05 does
not. Only one kstuff is to be loaded (see [Two
kstuffs](#sending-a-payload-to-a-ps5)), and none is an update of another: a
console with kstuff-ng-p2k is told of a newer kstuff-ng-p2k only. kstuff-ng's
and nexHEN's files have no version in their names, so they are saved with it
(`kstuff-ng_v1.06.elf`); a file called just `kstuff.elf` on the console could
be anyone's, and no row counts it as its own. When GitHub does not answer, what
it said last stays; one of them that fails does not hide the others.

All are checked the same way. The SHA-256 the file must have comes from, in
this order: a checksums file (`SHA256SUMS`) in the same release; else the
SHA-256 GitHub itself gives for the file in that release (its `digest`, which
must read `sha256:` and 64 hex digits); else one pinned in OrbisLink for that
release (none is pinned today, and where the release gives one too, the two
must agree). When none gives a SHA-256, or GitHub's is not a SHA-256, the tool
is not offered and a line under the list says why. So kstuff-lite and etaHEN
are offered whenever their release publishes a checksums file or GitHub gives
the file's SHA-256, and a new version of any of them needs no new OrbisLink.

The file is downloaded only when **Run** or **Install…** is used, kept on this PC,
and used only if its SHA-256 matches; otherwise nothing is sent and the
notice says the SHA-256 did not match.

Each release is trusted on first use: the SHA-256 checked at the first
download of a release (a tool and its tag) is kept in the settings. If the
same release later gives another SHA-256, the file is refused and nothing is
sent to the console: the notice says the file published for that version
changed since it was first downloaded, which a release should never do. Tags
that read as the same version (`v1.0`, `V1.0`, `1.0`) count as one release
here. A release that has a checksums file is checked against it only: if
that file is not at the release's own address, is empty or does not list the
tool's file, the tool is not offered (GitHub's SHA-256 is used only for a release
with no checksums file). There
is no way to accept it from the app. A new release is a new version: it is
asked about as below, checked, and its own SHA-256 kept.

The first time one of them is used, a question shows where it comes from (the
repository), which version (the release tag) and its licence; nothing is
downloaded until **Download** is chosen. The answer is kept for that tool and
that exact release tag. Any other tag asks again (even one that reads as the
same version, such as `V1.0` or `1.0` after `v1.0`), unless **Update automatically** is turned
on in that tool's card (off by default): then newer versions are downloaded
without asking, still checked the same way.

OrbisLink does not provide firmware libraries (fakelibs) or jailbreaks, and
does not download or link to them.

## Settings

OrbisLink keeps a copy of its settings for each of the last seven days it was
used, beside `settings.json`. A settings or pairings file that is damaged is
set aside (`….damaged-<date>`) and told in the window, and the settings go back
to the newest good copy; the same happens when `settings.json` is missing, so
to start afresh delete the `settings.json.copy-…` files as well.

| Section | Holds |
|---|---|
| Consoles | Saved consoles: name, IP, type; add / remove; **Use** makes one the console in use — also during a Remote Play session, which stays on its own console (that one is locked until the session ends). **Edit → Provider**: which console provider installs go through — **Automatic** (the default: the first one on the console that offers it, then the next, then FTP and installing by hand) or one only (NOVA Bridge, GoldHEN · Remote Package Installer, nexHEN, etaHEN, Prospero Manager, or FTP and install by hand), with the versions it was checked at. Kept per console and used at once, without restarting; an install under way keeps its provider. Under them, **Status of the console in use**: what its services already said (the providers found, what each offers and the versions checked, Remote Play, firmware, running title, FTP server, jailbreak from what answers or, failing that, its folder in `/data`, free space where the server gives it, the installer and the provider installs go through, Titan Core), each unknown one with its reason. Read-only. **Health and safety** below it: *Check its settings* reads nexHEN's config.ini over FTP (never changing it) and lists the services it leaves open on the network, warning when the web, shell, debug or Discord RPC server is on; *Save a report to share* writes the diagnostics with addresses, MAC addresses, ids and names taken out. |
| Account IDs (PSID) | PSN accounts for Remote Play: name, Account ID and its own **Remote Play PIN** (optional: 4 digits, the account's passcode, sent when the console asks for it; 8 digits, the pairing PIN, filled in when the account registers — the console shows a new one each time). Each row says which consoles the account is registered on. Editing one account's PIN never changes another's. |
| Console in use | Which console; FTP port, user, upload folder, files at the same time, advanced mode (protected system folders); installer port and install options (and the automatic backup of the saves, see Save vault); local HTTP server (with no address chosen it follows this PC's when that changes: another Wi-Fi, a cable; a download from the old address that still works ends first, and one cut by a network that is out for some seconds goes on when it is back; after longer the console may be asked again, and it starts over). While the address is typed the console is checked; when FTP answers on another port than the typed one, a line says which, with **Use port N**. **Phone page**: a web page on its own port (8800) for a phone on the same network, off until turned on; it shows the address, with a QR code that opens it when the phone's camera is pointed at it (both follow this PC when it gets another address, and there is no code while it is on no network), and a pairing code the phone enters once (it is not in the QR code: the browser would keep it in its history), then the queue live (cancel, pause, retry) and files or folders sent from the phone, which land in a folder of this PC and are then installed or sent over FTP. The round sign beside **Sign out** on the page opens **Look**, kept on that phone: Glass (the default), Tactical, Ember or Bloom; the last two draw a scene with letters at the top of the page, which **Show the scene** turns off and which stands still with reduced motion, on a slow phone, under an open sheet and, with no work under way, after four minutes without a touch. A phone on its side has no room for it. **New code**, **Disconnect devices**, the folder and the largest file allowed. **See and install** turned off leaves a paired phone with whether the console is on and nothing more, from its next request; **Folders the phone sees** are chosen one by one, and what is in them can be installed from the phone. Nothing else can be done from the phone: no settings, payloads or deleting on the console. |
| Remote Play | Resolution, frame rate, bitrate, hardware decoding, rumble, DualSense adaptive triggers and PS5 haptics as rumble (a PS5 only), touchpad from the mouse, full screen on connect, the folder for screenshots and recordings. |
| Personalisation | **Theme**: dark, Orbit · Indigo, Orbit · Graphite, glass, light, Tactical, Ember, Bloom or custom, each with a small picture of itself — the same choice as at the foot of the navigation. Under Orbit the scene is the background (how it moves is **Motion**, under General; see [Orbit](#orbit)), so **Background** has only the light that follows the game. **Background**: the room the app comes with, or a **picture** of one's own (**Choose…**; ↺ goes back to the room); one the app cannot read is refused, with the reason. The app keeps a copy of it, shown out of focus behind the glass (**Blur**, 0–100%). **Colours from the picture**: the background, the panes, the accent, the champagne and the jailbreak colour are taken from the picture, in the light or dark of the theme in use; off, the picture stays with the theme's own colours. Colours changed by hand go on top either way. **Water light**: light moves slowly over the background, as through water — only behind the glass; it rests while Remote Play streams and while the window is in the background. **Light that follows the game**: with Remote Play in the window, a light around the panes follows the game's sound, the low notes from one corner and the rest from the other; a loud low note lights both (in Tactical without a picture of one's own, the lines of its field). It is slow — 0.4 s to light up, 1.25 s to go out — so it never flashes; it is off in full screen, with the app muted, with the window in the background, without a graphics card's drawing and unless Motion is Full. Then the app's colours, on top of the theme picked at the foot of the navigation: accent, jailbreak (GoldHEN gold), available, checking, error, window background, panels, text. A click on a colour opens a picker (square, hue strip, hex code, suggestions); ↺ puts the theme's colour back. **Saved looks**: give the theme and colours in use a name to keep them; **Apply** brings one back (it is then the one ✨ in the navigation brings), 🗑 deletes it. Changes show at once. |
| General | Language, theme, updates (channel: stable or testing), **Tips** (the OrbisLink TV banner on the Consoles page, on by default; applies at once), advanced options. |
| Storage | What OrbisLink left on the drives of the console in use, read over FTP when the section opens: staging folders of transfers that stopped, copies given to an installer that does not say when it is done, and the earlier or removed copies of homebrew apps. Each says whose it is (this PC, another installation, an earlier version), its size and its date, and all of them together. Nothing goes by itself: **Delete…** takes one at a time, after asking, and deletes nothing this PC is at work on nor anything whose size changed since it was listed. Left out: files a stopped save or settings change left beside the original. |

Under the sections, **Update check** looks for a new version now, and
**About OrbisLink** opens the About section in the same window: the app's
emblem, its version, the update channel and the licence (AGPL-3.0-or-later);
**Check for updates**, and — in the builds made by CI, which know their
repository — **Source code** and **Releases**; **Made by**: the creator's
NosferatuZodd7 wordmark (the same on every theme) and Claude, side by side;
then the work OrbisLink stands on, each with its licence, and the console
providers it talks to, each with the versions its interface was checked at.

## Console environment (testing builds)

Built with `ORBISLINK_WITH_CONSOLE_ENV` (the testing builds turn it on).
Read only. *Check its settings* in Settings › Consoles › **Health and
safety** also reads:

- **etaHEN's settings**: `/data/etaHEN/config.ini`, or, only when that
  file is not there, the unofficial port's `config-multifw-experimental.ini`
  (a file that is there but cannot be read is said so, and its defaults are
  shown). Each file is read into memory, at most 64 KiB, without asking its
  size first: some console FTP servers do not know `SIZE`. It lists FTP (1337), Klog
  (9081), DPI (9090), DPI v2 (12800) and Discord RPC (8000) as the file
  sets them. The ELF loader (9021, amber) and the command IPC (9028, red)
  are always on. With etaHEN 3.0's file (the one with sections) FTP is off
  unless the file turns it on, on the port it gives; there is no Discord RPC;
  DPI v2, when on, also lets anyone on the network read the console's files (its
  README says so); the command IPC is a setting, off by default, that answers the console only
  (amber when on); and what is always on is the ELF loader and port 9048
  (amber), where anyone on the network can shut etaHEN down.
- **ShadowMountPlus** on a PS5: the API values of its `config.ini`, read
  into memory, and one `/api/v1/version` request on its port. It says
  whether its API answers this PC, and warns in red when it does, because
  then it answers the whole network. See [SHADOWMOUNT.md](SHADOWMOUNT.md).
- **Firmware advice** from the app's own table (`compat/`, public full
  chains, names as plain text, no links; each chain's primary source, by
  its name and the day it was checked, stays in the repository, in
  `compat/sources.json`, which the app does not include). It
  shows at once, without the network. A firmware the table does not cover
  is "not in this app's table", never "no public jailbreak". When the
  console is unlocked now, or its firmware is covered, an amber note says
  that updating may take that away. It is advice, never an order. The
  table's date shows, and it is called old after 180 days.

Colours: amber for the usual services (FTP, the loader), red only for a
shell, a debugger, the command IPC on 9028 (etaHEN 2.5B's, and nexHEN's daemon,
which launches payloads, installs packages and changes its settings for
anyone on the network, with no password) or ShadowMountPlus answering the
network. No port is probed for this: what is known comes from the status
check, the providers and the settings files. The diagnostics have a
ShadowMountPlus line in *Console safety*.

## ShadowMountPlus (experimental)

Built with `ORBISLINK_WITH_SHADOWMOUNT` (the testing builds turn it on).
Shown in the navigation for a PS5 only, marked *Experimental*. The page
asks ShadowMountPlus's API when it opens. When the API does not answer
this PC, one card says why (console-only address, API off, not running,
not installed, or FTP not answering, so it can't tell). Then come the
red network warning and three tabs:

- **Games**: name, id, version, platform, folder, image or package, and
  drive. Buttons: Mount/Unmount, Move… (to another drive it offers) and
  Uninstall…. A button that is off says why under the row, in words.
- **Upload**: files or a folder of this PC, sent through the queue to one
  of the drives it offers (external first, *recommended*). The internal
  drive needs a ticked backup box.
- **Settings**: API, LAN access, removing missing games and where it
  looks. Read only.

How moves, uploads and their failures behave is in
[SHADOWMOUNT.md](SHADOWMOUNT.md).

## What needs what

| Action | Console connected? | FTP | Installer | Remote Play registration |
|---|---|---|---|---|
| Convert only | no | — | — | — |
| Convert and install / Send and install | yes | yes | waits for it | — |
| Send disc file, Send over FTP | yes | yes | — | — |
| Install directly | yes | — | yes | — |
| Files tab (browsing also works while an upload runs) | yes | yes | — | — |
| Remote Play | yes | — | — | yes |
| Save vault: back up, send to a console | yes | yes | — | — |
| Save vault: see or delete what the PC holds | no | — | — | — |
| Save vault: decrypted saves (inspect, duplicate, metadata re-sign) | no | — | — | — |
| Save vault: re-sign with a jailbroken PS5 (optional) | a PS5 with an ELF loader (9021); internet once for the helper | — | — | — |
| Save vault: "Prepare for use…" a decrypted save | a PS5 with an ELF loader (9021); internet once for the helper; FTP of the console it is sent to | — | — | — |
| Homebrew store: look at the apps | no (internet) | — | — | — |
| Homebrew store: install, update, remove an app folder (also from an archive of this PC) | a PS5 | yes | — | — |
| Homebrew store: install a store's package | yes (the console in use) | as for any package | yes (waits for it) | — |
| Library: uninstall a game or its update | a PS4 | yes | Remote Package Installer | — |
| Payloads: see, add, rename, delete, auto-start, edit settings | yes | yes | — | — |
| Payloads: run one now | yes | to run one from the console | — | — |
| Payloads library: look, run one now | internet | — | — | — |
| Library: this PC's places and USB drives, their covers, search | no (internet for disc covers) | — | — | — |
| Library: the console's places; put on the home screen, run | yes | yes | — | — |
| Library: install a package, convert and install a disc | yes | yes | yes (waits for it) | — |
| Library: only convert a console disc (the package stays in its folder) | yes | yes | — | — |
| Library: only pack a PS4 app folder of this PC | no | — | — | — |
| Library: what the console has installed; copy it to this PC | yes | yes | — | — |
| Library: pack and install a PS4 app folder of this PC | yes | yes | yes (waits for it) | — |
| Payloads library: install, update | yes | yes | — | — |
| ShadowMountPlus page: games, mount, move, uninstall, settings (testing builds) | a PS5 whose ShadowMountPlus API answers this PC | to read its settings when its API is silent | — | — |
| ShadowMountPlus page: upload | a PS5 | yes | — | — |

## Where it lives in the code

| Area | Files |
|---|---|
| Window, transfers, drop handling | `qml/orbislink/Main.qml` |
| Navigation, toolbar and its console selector | `qml/orbislink/SideNav.qml`, `TopBar.qml`, `ConsoleChip.qml`, `LogoButton.qml` |
| Shared pieces: the glass material, page head, tag, eyebrow | `Plate.qml`, `PageHeader.qml`, `Tag.qml`, `Eyebrow.qml`, `GlassBackground.qml` |
| Consoles page, Remote Play stage, keyboard map dialog | `StreamArea.qml`, `ConsoleCard.qml`, `AddConsoleCard.qml`, `KeyboardMap.qml` |
| Queue and conversion cards | `TransferPanel.qml`, `JobCard.qml` (store and library cards), `StageLoader.qml` |
| Prepare the console (`prepare`) | `PrepareDialog.qml`, `NovaRegisterDialog.qml`, `src/orbislink/console/prepare_lines.*` (from what is known to the lines), `src/orbislink/qt/prepare_controller.*` (their words, and registering through NOVA), `src/orbislink/qt/prepare_host.*` (what the other controllers know) |
| Files tab | `FtpBrowser.qml`, `FtpFolderPicker.qml` |
| Games page | `GamesView.qml`, `GameCard.qml`, `GameDialog.qml`, `ClassicSettings.qml` |
| Library (`shelf`) | `ShelfView.qml` (the view, keys, details, places), `SourceCard.qml`, `FolderCard.qml`, `TitleCard.qml` (the game card), `ShelfTile.qml` (what they share), `CoverArt.qml`, `DiscPlaceholder.qml`; `src/orbislink/qt/shelf_controller.*` (places, USB drives, moving around, the work thread, watching, search, filter, sort, buttons); `src/orbislink/library/shelf.*` (reading a folder of this PC or of the console, telling things apart, pictures, folder previews, the cache); `src/orbislink/library/installed_titles.*` (what the console has installed, and the names of its copies); `src/orbislink/library/pkg_organizer.*` and `OrganizeDialog.qml` (organising a folder's packages); the copies themselves in `src/orbislink/qt/library_controller.*` |
| Console library (`consoleLibrary`) | `src/orbislink/qt/library_controller.*` (the console's `OrbisLinkFPKG` folders and the buttons for things on the console), `src/orbislink/library/console_library.*` (kinds, drives, `param.json`/`param.sfo`, reads in blocks), `src/orbislink/qt/shadowmount_control.*` (asking ShadowMountPlus to scan, or starting it again) |
| Everything the QML calls (`app`) | `src/orbislink/qt/app_controller.*` |
| Games (`games`) | `src/orbislink/qt/games_controller.*` |
| Save vault (`saves`) | `SavesView.qml`, `src/orbislink/qt/saves_controller.*`, `src/orbislink/saves` |
| Homebrew store (`store`) | `StoreView.qml`, `src/orbislink/qt/store_controller.*` (the stores together, installing from each), `src/orbislink/store` (prosperostore.net's catalog `store_catalog.*`, a Homebrew Store's addresses and checks `hb_store.*`), `src/orbislink/qt/hb_store_db.*` (reading a `store.db`, through Qt Sql) |
| Payloads (`payloads`) | `PayloadsView.qml`, `src/orbislink/qt/payloads_controller.*`, `src/orbislink/payloads/payload_layout.*` (folders, `autoload.txt`, `plugins.ini`), `src/orbislink/net/payload_sender.*` (to a loader port) |
| Remote Play (`stream`) | `src/orbislink/qt/stream_controller.*` |
| Queue, FTP, installer | `src/orbislink/queue`, `ftp`, `installer` |
| Package builder, disc scanner, Classics files | `src/orbislink/fpkg` |
