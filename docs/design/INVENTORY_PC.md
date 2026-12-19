# OrbisLink (PC): inventory of the interface

What exists in the interface, how it is reached and which states it has. No opinions here; the judgements are in
[`AUDIT_PC.md`](AUDIT_PC.md).

Sections 1 to 12 were read from the code (`qml/orbislink/`, app 1.4.4, Qt 6.4.2), so a state listed there is
"present in code". Section 13 lists what was then captured on screen with example data, and what could not be
captured. Where neither settled a point the text says **not checked**.

- 95 `.qml` files (37,970 lines), plus `Icons.js`, `Orbit.mjs`, `qmldir`, `orbislink.qrc`.
- 62 `Dialog {}`, 3 `Popup {}`, 26 `Menu {}`, 21 native file/folder dialogs (8 `FileDialog`, 13 `FolderDialog`, in 12 files; `QtQuick.Dialogs`).
- Entry point: `Main.qml` (`ApplicationWindow`, 1280×800, minimum 900×560, `Main.qml:10-15`).
- The default colour (which theme, which tokens, where each palette and the saved choice live) and the token census
  are summarised in `AUDIT_PC.md` (sections 1 and 2.2). The census script and its raw counts were kept out of the
  repository.

"Clicks from the dashboard" assumes the app is open on its first page (`view: "home"`, `Main.qml:74-77`) with the
first-run wizard already done.

## 1. Build flags and how QML sees them

| CMake option (default OFF) | `CMakeLists.txt` | What QML reads | What it shows |
|---|---|---|---|
| `ORBISLINK_WITH_NOVA` | `:34` | `nova.built` (the `nova` object always exists, `main.cpp:423`; `built` is false without the flag, `nova_controller.h:57`) | "Connect NOVA… · Experimental" and NOVA rows in `ConsoleStatus.qml:46,184-188,546-560`; `NovaConnectDialog.qml`, `NovaPairDialog.qml` (`ConsoleStatus.qml:595-596`) |
| `ORBISLINK_WITH_TRANSFER` | `:40` | context property `transfer`: the controller, or a null `QVariant` (`main.cpp:424-427`); QML tests `typeof transfer !== "undefined" && transfer !== null` | Menu item "Send the registration to a TV… · Experimental" (`ConsoleChip.qml:247-256`) → `TransferDialog.qml`; group "Sending to a TV" in Settings → Remote Play (`SettingsDialog.qml:59,1052-1072`) |
| `ORBISLINK_WITH_CONSOLE_ENV` | `:46` | `app.consoleEnvBuilt` (`app_controller.h:172`, constant) | Longer "Health and safety" text and ShadowMountPlus's version in `ConsoleStatus.qml:410-416` |
| `ORBISLINK_WITH_SHADOWMOUNT` | `:52` | context property `shadowMount`: the controller or null (`main.cpp:434-437`) | Nav item "ShadowMountPlus" on a PS5 only (`SideNav.qml:296-304`), page `ShadowMountView.qml` (`Main.qml:694-704`), "Open ShadowMountPlus" (`ConsoleStatus.qml:494-506`) |

Two more switches that are not "testing only" but change what exists:

| Switch | What QML reads | Effect |
|---|---|---|
| `ORBISLINK_ENABLE_STREAM` (default ON, `CMakeLists.txt:28`) | `stream`, `stream2` (null when off), `streamBuiltIn` (`main.cpp:573-579`) | No Remote Play: card button disabled with "Remote Play is not in this build" (`ConsoleCard.qml:162,600-602`), foot note `StreamArea.qml:667-669`, no network search in Add console (`AddConsoleDialog.qml:142`) |
| Store library present (`TARGET orbislink_store`, `CMakeLists.txt:248,425`) | `store` (null without it, `main.cpp:429-432`) | Nav item and page "Homebrew store" (`SideNav.qml:264-270`, `Main.qml:683-693`) |

The testing builds turn the four flags on (`release.yml:119-124`, `ci.yml:152-154`). Everything marked
"Experimental" in the interface carries the word in its label or eyebrow (`ConsoleChip.qml:253`,
`ConsoleStatus.qml:549`, `NovaConnectDialog.qml:54`, `TransferDialog.qml:64`, `ShadowMountView.qml:199,218`,
`SideNav.qml:302`).

Screenshot-only context properties (`demoView`, `demoTheme`, `demoSettings`, …, `main.cpp:581-596`) drive
`scripts/screenshots.sh`; they are not user features.

## 2. Legend

States, as found in code: **Empty** (nothing to list), **Loading** (skeleton, spinner or a turning refresh icon),
**Error**, **Offline** (the console or one of its services does not answer), **Success**, **Disabled**,
**Testing** (only in testing builds, section 1). "–" means none was found by reading and grepping the file.

## 3. The shell

| Element | File | How it is reached | States in code |
|---|---|---|---|
| Window, room and glass frame | `Main.qml:283-314`, `GlassBackground.qml`, `OrbitBackground.qml`, `Plate.qml` (`level: "window"`) | Always | Theme: room picture or Orbit scene (`Main.qml:286-289`); full screen hides the frame (`:312-313`) |
| Navigation | `SideNav.qml` | Always (hidden in full screen) | Open 232 px / folded 76 px (`Theme.qml:137-138`; folds by itself under 1140 px, `Main.qml:214`). **Offline**: "no FTP" pill on Save vault, Trophy vault, Payloads (`SideNav.qml:276,284,292`). **Disabled**: Transfers at 50% opacity with the reason as its hint (`:315-318`). **Testing**: ShadowMountPlus item (`:296-304`). Live dot while Remote Play runs (`:251-257`). Theme switcher hidden when the pane is shorter than 600/700 px (`:334`) |
| Toolbar | `TopBar.qml` | Always (hidden in full screen) | Console chip, three service indicators (hidden with no console, `:36`), refresh, log, transfers with count badge (`:76-92`). **Disabled**: transfers at 45% opacity (`:74`) |
| Console chip (toolbar) | `ConsoleChip.qml` | Toolbar, left | **Empty**: "No console yet / Add one to begin" (`:130,139`). **Loading**: "looking…" (`:140`). **Offline**: "not connected" (`:141`). Compact under 620 px. Click opens menu `picker` (`:183`) |
| Service indicator ×3 | `ServiceIndicator.qml` | Toolbar | available / checking… (dot breathes) / not answering / not running / not checked yet (`:139-143`); hover card with the hint (`:147`) |
| Status line | `Main.qml:471-518` | Foot of the page pane | `app.statusMessage` with a green check, local HTTP address, version. No error variant: always the "ok" icon (`:492-497`) |
| Toast | `Main.qml:924-1011` | `app.notify` (`:873`) and `toast.show` from 12 call sites in 10 files | ok (green dot) / error (red dot and ring); 5 s (`:1010`); one at a time, the newer replaces the older |
| Tooltip look | `Main.qml:881-920` | Every attached `ToolTip` (198 uses in 39 files) | One shared glass tooltip |
| Transfers pane | `Main.qml:522-607` | Nav "Transfers", toolbar button, F9, "FTP" on a console card, or by itself when files are queued (`:772-775`) | Docked 360 px, or floating over the page when the window is narrow (`:63-65`). **Disabled**: does not open while neither FTP nor the installer has answered; a toast says why (`:243-252`, text `:78-81`). Tabs "Queue (n)" / "Files (FTP)" only when both exist (`:577-596`) |
| Queue rail | `QueueRail.qml` | By itself: the pane closed while jobs run (`Main.qml:68,611-623`); over the picture in full screen (`:631-651`) | Running / waiting jobs with rings; click reopens the pane |
| Drop overlay | `DropOverlay.qml`, `DropZone.qml` | Dragging files over the window (`Main.qml:709-741`) | Two zones, "Send over FTP" and "Install directly". **Disabled**: a zone that cannot be used fades and says why (`DropZone.qml`, `DropOverlay.qml:150`). A drop outside both zones, or on a disabled one, closes the overlay with no message (`DropOverlay.qml:58-71`) |
| Page over Remote Play | `SectionOverlay.qml` | Any page opened while a session is on screen (`Main.qml:174-179,460-467`) | Opacity slider, title bar, ✕ |

## 4. Pages

| Page | File | Clicks from the dashboard | Empty | Loading | Error | Offline | Success | Disabled | Testing |
|---|---|---|---|---|---|---|---|---|---|
| Consoles (dashboard) | `StreamArea.qml:448-690` | 0 (logo or "Consoles" returns to it) | "Add the first console to begin." and the Add console card (`:481-482,606-610`) | Card "Checking…", "Searching…", "Waking…", "Connecting…" (`ConsoleCard.qml:164-171`) | Foot note with the session's failure text (`:670-671`) | Card "Not responding" at 85% opacity (`ConsoleCard.qml:170,205`); foot note "Check the IP in the settings…" (`:675-677`) | "Ready", "Registered", card lit 4 s after registering (`:1566-1571,1594-1599`) | No Remote Play in the build (`:667-669`); click lock while a request is out (`ConsoleCard.qml:107-127`) | – |
| Remote Play stage | `StreamArea.qml:154-355,692-1230`, `StreamVideo.qml` | 1 ("Remote Play" on a card) | – | Spinner with "Waking %1…" / "Connecting to %1…" and Cancel (`:197-211`) | "The console is not streaming this screen" (`:257-266`); sound pill "No sound" (`:1029,1046-1051`) | – | Picture, HUD bar | HUD shows icons only when narrow (`:719-731`) | – |
| Games → All games | `GamesView.qml`, `ShelfView.qml` | 1 | 5 variants: place cannot be read / nothing found / no places yet / no games here / nothing to show (`ShelfView.qml:793-825`) | `SkeletonTile` (`:783`), "Reading…" in the header (`GamesView.qml:82`) | "This place cannot be read" with the reason (`:797,802`) | Actions that need the console are left out; "More can be done with it once a console's FTP answers." (`:1048-1051,1227`); a missing place "· not found" (`:1910`) | Toast from `shelf.notice` (`:349`); "Installed" tag (`:1133`) | 12 `enabled:` bindings, e.g. bulk bar (`:729,737,756`) | – |
| Games → PS1/PS2 converter | `GamesView.qml:190-520`, `GameCard.qml` | 2 (Games, tab) | No folder chosen (`:356-365`); "No discs here" (`:465-472`) | `SkeletonTile` grid (`:443-458`); emulator files strip "Downloading… %" (`:224-226`) | Strip "could not be downloaded" with "Try again" (`:228,234`); card state "Failed" (`:285`) | – | Card state "Installed" (`:284`) | – | – |
| Games → Captures | `CapturesView.qml` | 2 (Games, tab) | "No captures on the console" (`:167`) | Status text in the header (`:81`); spinner in the viewer (`:389`) | "The whole picture could not be fetched now" (`:401`) | "The console's FTP is not answering" (`:166,168`) | Toast (`:51`) | Buttons off while busy or without FTP (`:99,106,124`); no delete on a PS5 (`:138`) | – |
| Homebrew store | `StoreView.qml` | 1 | "Nothing here." / "No app archives (.zip) in this folder…" with a way on (`:946-970`); "Every store is turned off" (`:227`) | `SkeletonRow` (`:915`); "Reading the stores…" (`:226`); "Ordering by downloads… n of m" (`:338-339`) | Per-store banner "could not be read" / "did not answer (kept from last time)" (`:323-325`); "The catalog could not be read" (`:950`) | Banner: no jailbroken console, or FTP not answering (`:375-378`) | "Installed" / "Update" tags (`:621-623`); progress words (`:164-172`) | 11 `enabled:` bindings | Whole page only with the store library (section 1) |
| Save vault → Vault | `SavesView.qml` | 1 | "No saves on the console or on the PC." / "Nothing here." (`:1593-1606`) | `SkeletonRow` (`:1563`); busy status in the header (`:533`) | Toasts (`:257,290,397`); "FTP did not answer" in the send dialog (`:1929`) | "…FTP is not answering: this is what the PC holds." (`:783`); "No console to read" (`:1595`) | "Everything on the console is backed up on the PC." (`:787`) | 13 `enabled:` bindings (`:680,696,733,853`…) | – |
| Save vault → Decrypted | `DecryptedSavesPanel.qml` | 2 (Save vault, tab) | "No decrypted saves yet" (`:364`) | Refresh icon turns (`:120-121`); no skeleton | Result dialog "No copy was made" (`:855`) | – | Result dialog "A re-signed copy was made" (`:855`) | 11 `enabled:` bindings | – |
| Trophy vault | `TrophiesView.qml` | 1 | "No game's trophies are copied to this PC yet." / "Read the console…" (`:527-528`); filter empty (`:675-676`) | Status text in the header only (`:395`); no skeleton or spinner | Toast (`:161`) | "The trophies are read over the console's FTP (GoldHEN)." (`:526`) | – | Buttons off while busy (`:444,856,865`) | – |
| Trophy vault on a PS5 | `TrophiesView.qml:525` | 1 | "A PS5 keeps its trophies another way, which this does not read yet." The nav item stays; nothing else can be done here | – | – | – | – | – | – |
| Payloads → On the console | `PayloadsView.qml:387-869` | 1 | Folder "Not on this console yet. Adding a file makes the folder." (`:591`) | `SkeletonRow` (`:463`) | "What the console answered" log block (`:847`) | "No FTP to read the console with" with "Read the console again" (`:400-440`) | Toast (`:177`) | 21 `enabled:` bindings in the file | – |
| Payloads → Library | `PayloadsView.qml:871-1203` | 2 (Payloads, tab) | "No payload here." with "Show all" (`:1046-1055`) | `SkeletonRow` (`:1015`); "Reading the payload list…" (`:958`) | Banner with "Try again"; "Shown: the list from last time." (`:941-946`) | "…FTP is not answering: installing needs it. ▶ runs a payload without it." (`:960`) | "Installed" / "Update: a → b" (`:1127-1129`) | – | – |
| ShadowMountPlus | `ShadowMountView.qml` (tabs: games, upload, settings) | 1 | "ShadowMountPlus lists no games yet…" (`:481`); "Nothing chosen yet." (`:663`); "has not been asked yet" (`:274`) | Refresh icon turns (`:245-246`); no skeleton | "The console stopped answering during the move…" (`:385`); "Its settings could not be read." (`:740`) | Start row (`ShadowMountStartRow.qml`) | – | Each disabled action says why in words (`:558,579,594`) | Whole page (flag, and a PS5 in use) |
| Transfers → Queue | `TransferPanel.qml`, `JobCard.qml` | 1 (nav, toolbar or F9) | "The queue is empty — Drag .pkg files onto the window." (`:1318-1345`) | Step loaders (`StageLoader.qml`), "working out the time…" (`:1404`) | Row "Failed" with "Try again" (`:336,668,999,1107`) | Banner "Waiting for Remote Package Installer…" / "Waiting for an installer…" with "Try now" (`:558-572`) | "Installed", "On the home screen", "Sent" (`:335,1259-1271`); "Clear finished" (`:618,803`) | 3 `enabled:` bindings | nexHEN and ShadowMount rows depend on the console, not on a flag |
| Transfers → Files (FTP) | `FtpBrowser.qml` | 1 ("FTP" on a console card) or 1-2 (Transfers, tab) | "This folder is empty." / "Nothing here has “x” in its name." (`:881-883`) | `SkeletonRow` ×8 (`:907-921`); row spinner (`:829`); "deleting…", "getting it…" (`:804-805`) | "This folder could not be opened." with the server's text and "Try again" (`:881,888-903`); notice "Could not open it" (`:2012`) | The tab is not offered without FTP (`Main.qml:577-601`) | Notice pill "n item(s) added to the queue." (`:208`) | 10 `enabled:` bindings | Server menu only in Advanced mode (`:1723`) |

Settings is a dialog (section 5.1). About is its last section (`AboutPage.qml`).

## 5. Dialogs, popovers and menus

All dialogs are `QtQuick.Controls` `Dialog` parented to `Overlay.overlay`, with a scrim
(`Overlay.modal: Rectangle { color: Theme.scrim }`, 62 times in 31 files).

### 5.1 Opened from the shell (`Main.qml:743-758`)

| Dialog | File | Reached by | States |
|---|---|---|---|
| Settings | `SettingsDialog.qml` (1,957 lines) | Nav "Settings" (1 click), Ctrl+, ; also from a card's "Manage accounts…" (section 1), the theme switcher's ✨ with no custom look (section 4) | Sections (rail, `:581-588`): 0 Consoles (`ConsoleManager.qml` with `ConsoleStatus.qml`), 1 Account IDs (`AccountManager.qml`), 2 Console in use, 3 Remote Play, 4 Personalisation, 5 General, 6 About; plus "Update check" (`:618-626`). Cancel / Save foot (`:1881-1886`). **Testing**: "Sending to a TV" group; Stable-channel box in pink (`:1724-1776`) |
| ‑ Consoles | `ConsoleManager.qml` | Settings (opens on it) | "in use" tag, registration known / unknown (`:331-334`); edit form in place (`:413-490`); two-click confirm on "Remove" and "Forget registration" (`:379,391`); **Disabled**: "The only console in the list cannot be removed." (`:397`); session lock text (`:28,217`); orphan registrations (`:517-548`) |
| ‑ Console status | `ConsoleStatus.qml` | Inside Consoles | Rows with a state each: answers / checking… / does not answer / not running / not asked yet (`:151-158`); many "not known: …" values (`:197-244`). **Testing**: NOVA rows and buttons, console environment |
| ‑ Account IDs | `AccountManager.qml`, `AccountIdField.qml` | Settings → Account IDs (2) | **Empty**: "No Account ID saved yet." (`:133`); inline edit; ID validity shown by the field |
| ‑ Personalisation | `SettingsDialog.qml:1119-1668`, `ColorPicker.qml` (popup) | Settings → Personalisation (2) | Theme cards (6, `:1179-1190`), Orbit palette and animation, background picture, blur slider, water light, 8 colours with reset, saved looks |
| ‑ About | `AboutPage.qml` | Settings → About (2) | Update button off while checking or downloading (`:152`) |
| ‑ Switch to stable? | `SettingsDialog.qml:1896` | Settings → General → pink "STABLE" box | Confirm |
| Log and diagnostics | `DiagnosticsDialog.qml`, `KlogPanel.qml` | Nav or toolbar (1), Ctrl+L | Tabs "Application log" / "Console log (klog)". **Empty**: "Nothing logged yet." (`:429`); klog "Connect to see…", "Connected. Waiting…", "No line holds…" (`KlogPanel.qml:351-354`); "No console is in use." (`:107`) |
| First-run wizard | `FirstRunWizard.qml` | By itself on first launch (`Main.qml:866-868`); Settings button later | 3 steps (`:164`). Probe line: Checking… / found / partly / "No answer from %1" / idle (`:38-49`). Skip also saves (`:314`). The IP is typed: no network search here |
| Update available | `UpdateDialog.qml` | By itself 6 s after start when a release is newer (`main.cpp`, `Main.qml:762`) | "Install now" or "Open the page" (`:72`); "This release came with no notes." (`:163`) |
| Upload conflict | `UploadConflictDialog.qml` | By itself when a dropped file's name is taken (`Main.qml:763`) | Overwrite / rename / skip, "do the same for the rest" |
| Service help | `ServiceHelpDialog.qml` | By itself when a feature needs FTP or the installer and it is down (`Main.qml:764`) | Steps for a PS4 or PS5; "Open Payloads" (`:129`) |
| Disc images dropped | `DiscDropDialog.qml` | By itself when PS1/PS2 images are dropped on "Install directly" (`Main.qml:766-770`) | **Empty**: "No disc that can be converted" (`:56`) |

### 5.2 Opened from the dashboard and Remote Play (`StreamArea.qml`)

| Dialog / menu | Where | Reached by | States |
|---|---|---|---|
| Add console | `AddConsoleDialog.qml` | "Add console" card (1); Settings → Consoles → "Add console…" | **Loading**: `SkeletonRow` and "Searching…" (`:99,125`). **Empty**: "No console answered…" (`:144`). **Disabled**: no search without Remote Play (`:142`); "Already added" (`:217`) |
| Register this PC | `StreamRegisterDialog.qml` | By itself when a connection finds no registration (`StreamArea.qml:1563`); link icon on the card in use | **Loading**: spinner "Talking to the console…" (`:87-93`). Register off until 8 digits and a valid ID (`:109`). Result as a toast |
| Which account? | `AccountPickerDialog.qml` | By itself on connect with 2+ accounts and none chosen (`StreamArea.qml:37-40`) | "Registered here" / "Needs registering" per row (`:209`) |
| Console PIN | `StreamArea.qml:1611` | By itself when the console asks for the login PIN | **Error**: "The console refused that PIN…" in red (`:1688-1694`) |
| Keyboard map | `StreamArea.qml:1238`, `KeyboardMap.qml`, `ControllerSketch.qml`, `ControllerProfiles.qml` | HUD controller pill during a session | View / edit modes; controller connected or not (`:1347-1349`) |
| Rest mode? | `StreamArea.qml:1495` | HUD power button | Confirm |
| Menus | `secondMenu` (`:356`), `layoutMenu` (`:373`), `qualityMenu` (`:930`) | HUD | – |
| Account menu on a card | `ConsoleCard.qml:431` | Account chip on the card in use | "not registered here" suffix (`:451`); "Manage accounts…" |
| Console menu | `ConsoleChip.qml:183` | Toolbar chip (1) | Saved consoles, "Check the services now", "Show the consoles"; **Testing**: "Send the registration to a TV…" |
| Send the registration to a TV | `TransferDialog.qml` | Toolbar chip → menu item (2) | **Testing**. "No registration can be sent…" (`:98`); "Looking for TVs…" (`:149`); connecting / waiting / cancelling (`:221,271`) |
| NOVA pair, Connect NOVA | `NovaPairDialog.qml`, `NovaConnectDialog.qml` | Settings → Consoles → console status (3+) | **Testing** |
| OrbisLink TV details | `SiblingTipCard.qml:118` | Banner under the cards | Static; "Don't show again" |

### 5.3 Opened from the pages

| Owner | Dialogs (line) | Menus / popups (line) |
|---|---|---|
| `ShelfView.qml` | Console folder by path (958), game details (1038), delete file (1320), delete files (1390), uninstall (1484), copy to this PC (1563), places (1775); `OrganizeDialog.qml`, `CheatsDialog.qml`, `ArchivePasswordDialog.qml` (945-949) | filter (838), sort (857), add place (874), more actions (1293) |
| `GamesView.qml` | `GameDialog.qml` (524) | – |
| `CapturesView.qml` | viewer (331), delete captures (457) | – |
| `StoreView.qml` | app details (1029), replace (1559), which store (1613), stores (1723), catalog address (1950), `ConfirmDialog` (1019) | install target (1537) |
| `SavesView.qml` | delete from PC (1721), send (1790), link user (2168), re-sign (2278), re-sign progress (2573), `SaveDetailsDialog.qml` (1708) | platform (1089), sort (1141), pick (1184), source console (2124), target console (2145) |
| `DecryptedSavesPanel.qml` | name (400), delete (488), re-sign offline (546), result (841), `PrepareSaveDialog.qml` (two dialogs: setup 54, progress 411) | – |
| `TrophiesView.qml` | trophy large (870), compare (909) | user (794), options (810) |
| `PayloadsView.qml` | run from this PC (1321), rename (1400), delete (1462), settings-file editor (1535), order and waits (1614) | install to (1208), add step (1249), console (1272) |
| `ShadowMountView.qml` | 4 × `ConfirmDialog` (103-123) | move (135) |
| `FtpBrowser.qml` | rename (1426), delete (1526), server command (1748), permissions (1814), text editor (1985), `FtpFolderPicker.qml` (1510, with its own new-folder popup at 429) | row (1188), sort (1669), picked (1695), server (1723) |
| `TransferPanel.qml` | `ArchivePasswordDialog.qml` (1548) | – |
| `ConsoleSwitch.qml` | – | console (100) |

Dialog scaffolding is not one component. Two headers exist: `DialogHeader.qml` (46 uses in 22 files) and
`ShelfTile.DialogHead` (14 uses in 8 files, `ShelfTile.qml:213`). Two backgrounds: `ShelfTile.DialogGlass` (43 uses)
and `Plate { level: "secondary" }` (27). 59 dialog feet are built in place (`footer: Item { … }`). `ConfirmDialog.qml`
is the shared confirm but is used in only 2 files (5 instances); 15 other confirms are written out by hand.

## 6. Notices

| Kind | Where | Lifetime |
|---|---|---|
| Toast (glass pill, bottom centre) | `Main.qml:924-1011`; callers: `Main.qml:251,874`, `CapturesView.qml:51`, `CheatsDialog.qml:55`, `ConsoleManager.qml:352`, `PayloadsView.qml:177`, `SavesView.qml:257,290,397`, `ShelfView.qml:349`, `StoreView.qml:198`, `StreamArea.qml:1730`, `TrophiesView.qml:161` | 5 s |
| Notice pill inside the file list | `FtpBrowser.qml:927-959` | 2.6 s; a second, separate toast |
| Status line | `Main.qml:486-517` | Until the next message |
| Help line at the foot of the dashboard | `StreamArea.qml:638-690` | While the state lasts |
| Inline banners | Store (`StoreView.qml:316-380`), Payloads library (`PayloadsView.qml:930-950`), queue paused (`TransferPanel.qml:545-575`), ShadowMount start row (`ShadowMountStartRow.qml`), PS5 captures (`CapturesView.qml:138`), Remote Play running (`ConsoleManager.qml:217`) | While the state lasts; each drawn by hand |
| Desktop notification | C++ notifier (`main.cpp:612`) | **not checked** |

## 7. Cards

| Card | File | Used by | States |
|---|---|---|---|
| Console | `ConsoleCard.qml` | Dashboard grid (`StreamArea.qml:536-603`) | in use (ring, `ornate`), jailbreak (warm wash, tag), statuses in section 4, spotlight, confirm-removal (✕ twice within 3.5 s, `:88-93`), click lock |
| Add console | `AddConsoleCard.qml` | Dashboard | idle (dashed) / hover |
| OrbisLink TV tip | `SiblingTipCard.qml` | Dashboard, under the cards, when a console is saved (`StreamArea.qml:615-620`) | dismissible |
| Shelf tile (base) | `ShelfTile.qml` | `SourceCard`, `FolderCard`, `TitleCard`, `GameCard` | hover, current, picked, installed ring |
| Place | `SourceCard.qml` | Library home | available / faded, favourite star |
| Folder | `FolderCard.qml` | Library | covers or sign alone |
| Game / app / file | `TitleCard.qml` | Library | kind tag, "installed", picked mark |
| PS1/PS2 disc | `GameCard.qml` | Converter | ready / converting / on its way / installed / failed (`GamesView.qml:281-285`) |
| Job | `JobCard.qml`, rows in `TransferPanel.qml` | Queue | running card / waiting or finished row |
| Store app, payload, save, trophy, capture, FTP row | drawn inside their page files | – | each page has its own row or card delegate |
| Skeletons | `SkeletonRow.qml` (9 uses in 7 files), `SkeletonTile.qml` (2 uses) | Lists and grids | – |
| Placeholders | `CoverArt.qml`, `DiscPlaceholder.qml` | Any cover | no picture / loading |

## 8. Reusable controls

Instances are counted as `Name {` in every `.qml` file except the control's own
(`grep -ho "\bName *{" *.qml`); the number in brackets is how many files.

| Control | File | Instances (files) | Variants / states |
|---|---|---|---|
| Glass pane | `Plate.qml` | 92 (36) | window / primary / secondary / subtle; ornate; sunken; hoverable |
| Button | `StyledButton.qml` | 296 (44) | primary / secondary / danger / danger solid / chip; disabled; focus ring; "loader" icon spins |
| Icon button | `StyledToolButton.qml` | 80 (22) | active, hover |
| HUD button | `HudButton.qml` | 9 (1) | over the picture |
| Round close | `DialogHeader.GlassDisc` | – | inline component (`DialogHeader.qml:29`) |
| Field | `StyledField.qml` | 48 (25) | focus glow |
| Inline field | `InlineField.qml` | 2 (1) | rest / hover / edit |
| Account ID field | `AccountIdField.qml` | 6 (6) | valid / not, three forms shown |
| Combo | `StyledCombo.qml` | 20 (11) | – |
| Switch | `StyledCheck.qml` | 27 (19) | on / off, focus ring |
| Tab | `StyledTab.qml` | 19 (8) | with `ShelfTile.TabTrack` (8) or a track built in place (`Main.qml:584`) |
| Filter pill | `FilterPill.qml` | 9 (2) | chosen, count, icon |
| Tag | `Tag.qml` | 44 (19) | neutral / accent / ok / warn / error / brass; solid |
| Menu row | `StyledMenuItem.qml` | 72 (11) | danger |
| Eyebrow | `Eyebrow.qml` | 61 (33) | – |
| Page head | `PageHeader.qml` | 10 (10) | eyebrow, title, subtitle, actions |
| Dialog head | `DialogHeader.qml` / `ShelfTile.DialogHead` | 46 / 14 | two components for one job |
| Rule | `EngravedRule.qml` | 10 (9) | with a star |
| Spinner | `Spinner.qml` | 10 (9) | – |
| Step loader | `StageLoader.qml` | 4 (4) | converting / sending / receiving / installing / waiting / done / failed |
| Icon | `Icon.qml`, `Icons.js` (Lucide) | 146 (52) | painted fallback under software rendering |
| Console switch | `ConsoleSwitch.qml` | 3 (3) | chip / heading |
| Theme switcher | `ThemeSwitcher.qml` | 1 | row / column |
| Colour picker | `ColorPicker.qml` | 1 | popup |
| Empty state | `ShelfTile.EmptyState` | 4 (3) | the other pages draw their own (see `TOKEN_CENSUS.md`) |
| Slider | none shared | 2, styled in place (`SettingsDialog.qml:1398`, `SectionOverlay.qml:175`) | – |
| Scroll bar | none shared | 25 plain `ScrollBar {}` (Basic style) | – |
| Text area | none shared | 3, styled in place (`FtpBrowser.qml:2070`, `PayloadsView.qml:1572`, `UpdateDialog.qml`) | – |

## 9. Main task flows, in clicks from a cold start

Typing and the system's own file dialogs are named, not counted.

| Task | Shortest path | Clicks | Notes |
|---|---|---|---|
| Add a console, first launch | Wizard opens by itself → type the IP → Next → Next → Start | 3 | "Skip" is 1 click and also saves (`FirstRunWizard.qml:314`). No network search in the wizard: the address is typed (`:371-420`) |
| Add a console, later | "Add console" card → "Add" on a console found on the network | 2 | By hand: type the IP, then "Add" or Enter. It becomes the console in use (`AddConsoleDialog.qml:27-33`) |
| Switch console without connecting | Toolbar chip → the console | 2 | A click on another console's card switches **and** starts Remote Play or FTP (`StreamArea.qml:19-22`) |
| Start Remote Play (registered, one account) | "Remote Play" on the card, or the card itself | 1 | Wakes a console in rest mode by itself |
| Start Remote Play (2+ accounts, none chosen) | card → account → Continue | 3 | `AccountPickerDialog.qml` |
| Start Remote Play (not registered) | "Remote Play" → type PIN and Account ID → "Register" → "Remote Play" again | 3 | After a good registration the dialog closes and the card lights up; the connection is not resumed (`StreamArea.qml:1566-1571`) |
| Install a package by drag and drop | Drag a `.pkg` over the window → drop on "Install directly" | 0 (one drag) | The only way to install a file from anywhere on the PC |
| Install a package from the library | Games → a place → the package → "Install on the console" | 4 | More when the file is inside folders, or the place must be added first (+2 and a folder dialog) |
| Install a file already on the console | "FTP" on the card → row "More" → "Install on the console" | 3 | Only where `app.installsFromConsole` (`FtpBrowser.qml:1307-1312`) |
| Install a homebrew app | Homebrew store → app → "Install on <console>" | 3 | +1 when it is in more than one store; +1 "Replace" when the package is on the console |
| Remove (uninstall) a game | Games → the console's library → the game → "…" → "Uninstall…" → "Uninstall" | 6 | "Uninstall" is always under "…" (`ShelfView.qml:1052-1061`). No bulk uninstall: the pick bar offers Copy, Delete, Convert, Install (`:721-760`) |
| Remove a homebrew app | Homebrew store → app → "Remove" → "Remove" | 4 | – |
| Update a game from a package on this PC | Games → the console's library → the game → "Install from this PC" | 4 | Or drag the update package (0 clicks). No online update check for games was found in QML |
| Update a homebrew app | Homebrew store → "Updates" → app → "Update on <console>" | 4 | +1 "Replace" for a package |
| Send a payload that is on the console | Payloads → ▶ on its row | 2 | Sent at once, no question (`PayloadsView.qml:726-734`) |
| Send a payload from this PC | Payloads → "Send from this PC…" → "Choose the file…" → (file dialog) → "Send" | 4 | – |
| Run a community payload (PS5) | Payloads → Library → ▶ | 3 | – |
| Browse FTP | "FTP" on the console card | 1 | Or Transfers / F9, then the "Files (FTP)" tab when the queue has jobs |
| Upload a file over FTP | Drag over the window → drop on "Send over FTP" | 0 (one drag) | No "Upload…" button in the file list |
| Back up saves | Save vault → "Back up all to PC" | 2 | The page reads the console when it opens (`SavesView.qml:376-386`) |
| Restore a save | Save vault → the save's row → "Send to <console>" → confirm | 4 | Or "Send back what's missing" → confirm (3), shown only when something is missing (`:868-881`) |

## 10. Dead ends and unexplained stops

Found by reading; none was reproduced.

1. **Install and upload are drag-and-drop only.** The empty queue says "Drag .pkg files onto the window."
   (`TransferPanel.qml:1343`) and the FTP list has no upload button. There is no file picker for either.
2. **A drop that misses says nothing.** Dropped outside both zones, or on a zone that cannot be used, the overlay
   closes and no notice follows (`DropOverlay.qml:58-71`, `Main.qml:727-733`).
3. **Registration does not go on to connect.** After "Register" succeeds the user is back on the cards and has to
   press "Remote Play" again (`StreamArea.qml:1566-1571`).
4. **Advice with no way to act on it.** Text that names a place in Settings but offers no button:
   "Check the IP in the settings…" (`StreamArea.qml:676`), "Add yours under Settings → Consoles…"
   (`StoreView.qml:375`), "add them under Settings → Account IDs." (`SavesView.qml:2204`).
5. **The toolbar chip with no console.** Its tooltip says "Click to add one" (`ConsoleChip.qml:53`) but the click
   only returns to the dashboard (`:170-171`, `Main.qml:229-237`); the Add dialog is one more click away.
6. **The only console cannot be removed** (`ConsoleManager.qml:397`), and the card of the console in use has no
   ✕ (`ConsoleCard.qml:348`): removing it means Settings → Consoles.
7. **Trophy vault on a PS5** is a page with one sentence (`TrophiesView.qml:525`); the nav item is still offered.
8. **The first-run wizard asks for a typed IP** while Add console finds consoles by itself; step 2 names only
   GoldHEN and PS4 settings paths (`FirstRunWizard.qml:496-498`) whatever the console is.
9. **Disabled buttons that explain themselves in a tooltip** bound to `hovered`
   (`ConsoleCard.qml:600-602`, `GameDialog.qml:490-491`, `SavesView.qml:696-699`, `TransferDialog.qml:133`).
   Whether a disabled control reports hover, and so whether the reason ever shows, was **not checked**.
10. **The transfers pane refuses to open** on a Remote-Play-only console; a 5 s toast explains
    (`Main.qml:243-252`), and the nav item's hint repeats it. Explained, but the reason is gone after 5 s.
11. **A game's details with nothing usable** show "More can be done with it once a console's FTP answers."
    (`ShelfView.qml:1227`) with no link to the service help.
12. **The status line cannot show an error**: it always carries the green check (`Main.qml:492-497`).

## 11. Third-party identity and red lines: what to look at

Listed here without a verdict; the audit's findings RED-01 to RED-08 judge them. One item found later is not in the
list below: `src/orbislink/payloads/payload_layout.cpp:212-224` describes a PS5 exploit and links its repository and
other jailbreak repositories (RED-01).

- `ControllerSketch.qml` is "traced from" `src/icons/dualshock.svg` (`:13-14`): the outline of Sony's controller,
  with the △ ◯ ✕ ▢ symbols in fixed colours (`:29-32`; the same four in `KeyboardMap.qml:118-121`). The symbols
  and the controller's shape are Sony's.
- `TrophiesView.qml` says it is "laid out as a console's trophy screen" (`:3-5`) and uses the console's wording:
  "Compare Trophies" (`:453`), "Ultra Rare / Very Rare / Rare / Common" (`:67`), platinum / gold / silver / bronze
  cups (`TrophyGlyph.qml`, drawn by code).
- Console cards and chips print "PS4" / "PS5" as large text (`ConsoleCard.qml:320`); "PlayStation",
  "PlayStation 2", "PlayStation Network", "DualSense" appear as plain words (`GameDialog.qml:151`,
  `AccountManager.qml:79`, `SettingsDialog.qml:1037`). No Sony logo file was found in `qml/` or `src/icons/`.
- Icons are Lucide (ISC, `Icons.js:3-5`); fonts are Figtree and JetBrains Mono (`THIRD_PARTY_NOTICES.md:11`).
- Words to check against the red lines, not judged: "starts after the exploit" (`PayloadsView.qml:140`); links
  "Its page, at its author's" for community payloads (`PayloadsView.qml:716,1173`); the built-in store list
  (homebrew.page and PKG-Zone, `StoreView.qml:3-13`). Whether any of these is a problem was **not checked**.

## 12. Not checked by reading

The audit measured some of these on a running app (sizes, overlaps, contrast, Tab order, CPU); see `AUDIT_PC.md`.
What is still open from the code reading:

- What a screen reader says. 34 of the 95 files set `Accessible.name` or `Accessible.role` (141 lines); the other 61
  set none.
- Keyboard reach beyond the three pages driven by the audit: `Keys.on…` / `activeFocusOnTab` appear in 16 files.
- The first frame: `Theme.qml` starts with an older navy palette (`Theme.qml:40-102`) until `applyTheme()` runs in
  `Component.onCompleted` (`Main.qml:846-848`). Whether that navy is ever painted was not checked.
- C++ behaviour behind `app.*` calls, beyond the lines cited.
- What "Skip" saves in the wizard when the address is empty (`FirstRunWizard.qml:125-138`).

## 13. Capture matrix

Captured with `scripts/screenshots.sh` (opt-in variables `ORBISLINK_SHOTS_THEME`, `_LANG`, `_SIZE`, `_SCALE`,
`_EXTRA=1`, `_ONLY`), app 1.4.4 built RelWithDebInfo with Remote Play, NOVA, transfer, console environment and
ShadowMountPlus on, on Qt 6.4.2 under Xvfb with no window manager. Each run had its own network namespace with the
fake console: only example data appears (consoles "Sala PS4" and "Quarto PS5" at 192.0.2.x, accounts "PlayerOne" and
"PlayerTwo", games "… de Exemplo", temporary folders under `/tmp/tmp.*`). The pictures themselves (1,184 PNGs, about
0.9 GB) are not in the repository; the annotated crops the audit uses are in [`audit/`](audit/).

| Folder (theme_language_size@scale) | Pictures | Pixels |
|---|---|---|
| `dark_en_1280x800@1` | 88 | 1280x800 |
| `dark_en_1280x800@1.5` | 88 | 1920x1200 |
| `dark_en_1920x1080@1` | 88 | 1920x1080 |
| `dark_en_1920x1080@1.5` | 88 | 2880x1620 |
| `dark_pt_PT_1280x800@1` | 88 | 1280x800 |
| `dark_pt_PT_1280x800@1.5` | 88 | 1920x1200 |
| `dark_pt_PT_1920x1080@1` | 88 | 1920x1080 |
| `dark_pt_PT_1920x1080@1.5` | 88 | 2880x1620 |
| `glass_en_1280x800@1` | 88 | 1280x800 |
| `light_en_1280x800@1` | 88 | 1280x800 |
| `light_pt_PT_1280x800@1` | 20 | 1280x800 |
| `orbit-graphite_en_1280x800@1` | 88 | 1280x800 |
| `orbit-graphite_pt_PT_1280x800@1` | 20 | 1280x800 |
| `orbit-indigo_en_1280x800@1` | 88 | 1280x800 |
| `orbit-indigo_pt_PT_1280x800@1` | 88 | 1280x800 |

Total 1184. "88" is the full set (the 20 README pictures plus 68 extra states); "20" is the README set only.

The auditors added their own runs for things the matrix does not show: `A11Y/` (64: Tab cycles, focus-ring zooms,
pointer-target census, 150 % on a 1366x768 screen), `MOT/` (22: hover, page and theme switches caught mid-way,
software rendering), `TV/` (5: Orbit Indigo pt_PT at 1920x1080), `ux_check/` (4: Orbit Indigo en at 1920x1080) and
`VIS/` (3 zoom crops).

### Shots in a full run

| Shot | Screen | State | Main QML |
|---|---|---|---|
| `01-queue` | Consoles + transfers panel | queue with an install under way and two waiting | `TransferPanel.qml` |
| `02-drop-overlay` | Window | file drag overlay | `DropOverlay.qml` |
| `03-ftp-browser` | Consoles + transfers panel | console files (FTP) listed | `FtpBrowser.qml` |
| `04-settings` | Settings | Consoles page | `SettingsDialog.qml` |
| `05-file-menu` | Consoles + transfers panel | file row menu open | `FtpBrowser.qml` |
| `06-remote-play` | Consoles (Remote Play idle stage) | two consoles, idle | `StreamArea.qml` |
| `07-register-console` | Dialog | register the PC for Remote Play | `StreamRegisterDialog.qml` |
| `08-diagnostics` | Dialog | log and diagnostics | `DiagnosticsDialog.qml` |
| `09-wizard` | First-run wizard | step 1 | `FirstRunWizard.qml` |
| `10-update` | Dialog | update available | `UpdateDialog.qml` |
| `11-remote-play-light` | Consoles (Remote Play idle stage) | idle; always the light theme (README picture) | `StreamArea.qml` |
| `12-keyboard-map` | Dialog | keyboard map with controller profiles, P highlighted | `KeyboardMap.qml` |
| `13-games` | Games | PS1/PS2 converter with discs | `GamesView.qml` |
| `14-library` | Games | PS5 library places | `ShelfView.qml` |
| `15-saves` | Save vault | PS4 saves listed | `SavesView.qml` |
| `16-payloads` | Payloads | PS4 payloads and plugins | `PayloadsView.qml` |
| `17-store` | Homebrew store | PS5; no internet in the namespace, so the could-not-read state | `StoreView.qml` |
| `18-payloads-ps5` | Payloads | PS5 payloads and autoloader | `PayloadsView.qml` |
| `19-about` | Settings | About page | `AboutPage.qml` |
| `20-orbislink-tv` | Consoles | OrbisLink TV tip card | `SiblingTipCard.qml` |
| `30-no-consoles` | Consoles | empty: no console yet | `StreamArea.qml` |
| `31-no-consoles-games` | Games | no console yet | `ShelfView.qml` |
| `32-first-run` | First-run wizard | very first start | `FirstRunWizard.qml` |
| `33-wizard-on-the-console` | First-run wizard | step 2 | `FirstRunWizard.qml` |
| `34-wizard-remote-play` | First-run wizard | step 3 | `FirstRunWizard.qml` |
| `35-console-off` | Consoles | console in use does not answer | `StreamArea.qml` |
| `36-console-off-games` | Games | console off | `ShelfView.qml` |
| `37-console-off-saves` | Save vault | console off | `SavesView.qml` |
| `38-console-off-payloads` | Payloads | console off | `PayloadsView.qml` |
| `39-console-off-queue` | Dialog over the queue | installer not answering (PS5), job pending | `ServiceHelpDialog.qml` |
| `40-ftp-refused` | Consoles + transfers panel | error: FTP not answering, no-FTP badges | `SideNav.qml` |
| `41-ftp-refused-help` | Dialog | error: FTP is not running on the console | `ServiceHelpDialog.qml` |
| `42-add-console` | Dialog | add console: searching, skeleton rows | `AddConsoleDialog.qml` |
| `43-console-menu` | Menu | console chip menu | `ConsoleChip.qml` |
| `44-account-menu` | Menu | console card account menu | `ConsoleCard.qml` |
| `45-account-picker` | Dialog | which account to connect with | `AccountPickerDialog.qml` |
| `46-login-pin` | Dialog | console login PIN | `StreamArea.qml` |
| `47-send-to-tv` | Dialog | send the registration to a TV (transfer, testing builds) | `TransferDialog.qml` |
| `48-orbislink-tv-details` | Dialog | OrbisLink TV details | `SiblingTipCard.qml` |
| `50-session` | Remote Play session | demo stream (black picture), stage bars | `StreamArea.qml` |
| `51-session-rest-mode` | Dialog over the session | confirm: put the console in rest mode | `StreamArea.qml` |
| `52-page-over-the-picture` | Games over the session | page overlay | `SectionOverlay.qml` |
| `53-keyboard-map-end` | Dialog | keyboard map scrolled to its end | `KeyboardMap.qml` |
| `55-queue-under-way` | Transfers panel | active install with progress, two waiting | `JobCard.qml` |
| `56-upload-under-way` | Transfers panel | active FTP upload with progress | `JobCard.qml` |
| `57-upload-conflict` | Dialog | upload conflict: file already on the console | `UploadConflictDialog.qml` |
| `58-disc-dropped` | Dialog | disc dropped | `DiscDropDialog.qml` |
| `59-delete-file` | Dialog | confirm: delete a file | `ConfirmDialog.qml` |
| `60-folder-made` | Consoles + transfers panel | success toast: folder created | `Main.qml` |
| `60-move-to` | Dialog | move to: console folder picker | `FtpFolderPicker.qml` |
| `61-queue-done` | Transfers panel | queue finished (PS5) | `TransferPanel.qml` |
| `62-installer-gone` | Dialog over the queue | installer stopped answering mid-install (PS4) | `ServiceHelpDialog.qml` |
| `63-disc-details` | Dialog | disc (converter) details | `GameDialog.qml` |
| `64-captures` | Games | captures tab, loading | `CapturesView.qml` |
| `65-game-details` | Dialog | installed game details | `GameDialog.qml` |
| `66-cheats` | Dialog | cheats: loading skeletons (no internet in the namespace) | `CheatsDialog.qml` |
| `67-archive-password` | Dialog | archive password | `ArchivePasswordDialog.qml` |
| `68-organise` | Dialog | organise a place | `OrganizeDialog.qml` |
| `69-places` | Dialog | manage places | `ShelfView.qml` |
| `70-library-place` | Games | console library place open | `ShelfView.qml` |
| `71-library-details` | Dialog | library item details | `GameDialog.qml` |
| `72-store-ps4` | Homebrew store | PS4; could-not-read state | `StoreView.qml` |
| `73-store-local` | Homebrew store | local tab | `StoreView.qml` |
| `74-payloads-library` | Payloads | PS5 Library tab: list could not be read (no internet); the error row overlaps the description | `PayloadsView.qml` |
| `75-trophies` | Trophy vault | PS4: empty, not read yet | `TrophiesView.qml` |
| `76-saves-decrypted` | Save vault | decrypted tab, one save | `DecryptedSavesPanel.qml` |
| `77-save-details` | Dialog | save details | `SaveDetailsDialog.qml` |
| `78-prepare-save` | Dialog | prepare save for use | `PrepareSaveDialog.qml` |
| `79-saves-ps5` | Save vault | PS5: empty, with the error toast (saves could not be read) | `SavesView.qml` |
| `80-trophies-ps5` | Trophy vault | PS5: not supported message | `TrophiesView.qml` |
| `81-shadowmount` | ShadowMountPlus (testing builds) | Games tab: one game on a USB drive, LAN warning | `ShadowMountView.qml` |
| `82-shadowmount-upload` | ShadowMountPlus (testing builds) | Upload tab, nothing chosen | `ShadowMountView.qml` |
| `83-shadowmount-settings` | ShadowMountPlus (testing builds) | Settings tab (read only) | `ShadowMountView.qml` |
| `84-settings-consoles-end` | Settings | Consoles page, end (console status with NOVA) | `ConsoleStatus.qml` |
| `85-nova-pair` | Dialog | NOVA pair (testing builds): code field, Bridge did not answer | `NovaPairDialog.qml` |
| `86-nova-connect` | Dialog | NOVA connect (testing builds) | `NovaConnectDialog.qml` |
| `87-settings-accounts` | Settings | Account IDs page (account manager) | `AccountManager.qml` |
| `88-settings-console` | Settings | Console in use page | `SettingsDialog.qml` |
| `89-settings-console-end` | Settings | Console in use page, end | `SettingsDialog.qml` |
| `90-settings-remote-play` | Settings | Remote Play page | `SettingsDialog.qml` |
| `91-settings-remote-play-end` | Settings | Remote Play page, end | `SettingsDialog.qml` |
| `92-settings-personalisation` | Settings | Personalisation page | `SettingsDialog.qml` |
| `93-settings-personalisation-end` | Settings | Personalisation page, end | `SettingsDialog.qml` |
| `94-settings-colour` | Settings | colour picker open | `ColorPicker.qml` |
| `95-settings-general` | Settings | General page | `SettingsDialog.qml` |
| `96-settings-general-end` | Settings | General page, end | `SettingsDialog.qml` |
| `97-about-end` | Settings | About page, end | `AboutPage.qml` |
| `98-console-log` | Dialog | diagnostics: console (kernel) log tab, not connected | `KlogPanel.qml` |

### What was sampled

Nobody looked at all 1,184 pictures one by one. A checker confirmed that none is a flat colour and that none of 31
pairs of states is identical. By eye: the capture pass looked at 12 full-size pictures and 6 contact sheets covering
all 88 shot names (light, glass, dark en and dark pt_PT) plus 9 more from Orbit, 1920x1080 and 1.5; the UX review
about 40 (mostly Orbit Indigo pt_PT 1280x800); the visual review 31 across all five themes, both languages, both sizes
and both scales; the TV comparison about 30; the motion and accessibility reviews worked mainly from their own runs.
The 1920x1200 (1280x800@1.5) and 2880x1620 (1920x1080@1.5) folders were opened for a few shots only.

### What could not be captured

- A queue job that **failed** (red row): the fake console cannot fail an install. Nearest states: `62-installer-gone`
  (job back to Pending, with the help dialog), `39-console-off-queue`, `41-ftp-refused-help`.
- The **homebrew store catalogue** and the **payload Library** with content: the namespace has no internet, so
  `17-store`, `72-store-ps4` and `74-payloads-library` show the could-not-read state.
- The **cheats list** with content: `66-cheats` shows the failed fetch (same reason).
- **Remote Play with a real picture**: `50-session` is the demo stream, a black stage; `51` and `52` sit over it.
- **NOVA paired**: `85-nova-pair` shows "Bridge did not answer"; `86-nova-connect` has no file chosen.
- The **console (kernel) log** with lines: `98-console-log` shows the tab not connected.
- **Captures** with content: `64-captures` shows the read failing. The **trophy vault** with trophies: `75` is the
  not-read-yet state, `80` the PS5 message.
- **Controller profiles** as their own dialog: only inside `12-keyboard-map` / `53-keyboard-map-end`.
- **Hover and focus states** and the **system file dialogs**: not in the matrix. Hover and focus were captured
  separately for a few controls (`MOT/`, `A11Y/`).
- **Windows** (Qt 6.8.1, a window manager, real GPU) was not captured at all.

### Known faults in the pictures

- `11-remote-play-light` is always the light theme, by the script's design.
- The transfers pane is closed in some `01-queue` pictures (for example `light_pt_PT_1280x800@1` and
  `dark_en_1920x1080@1`) and open in others.
- At 1920x1080 the transfers pane is drawn squashed over the page in several pictures (audit DEN-01). It was seen in
  three separate runs, but the capture rig's start-up resize may be part of the cause; it was not reproduced by hand.
- `dark_en_1280x800@1/19-about.png` was taken mid-fade; the other 14 copies are fine.
- Tooltips in `14`, `15`, `16` and `36` come from where the pointer happened to sit.
- The pictures in the 1x folders that are not scene shots were taken with three runs in parallel and not retaken.
