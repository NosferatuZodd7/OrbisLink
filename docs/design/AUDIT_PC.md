# OrbisLink (PC): design audit

App 1.4.4 on Qt 6.4.2, branch `claude/pc-design-review`, December 2026. Read section 1 first; the rest is reference.

**Scope.** The whole interface of the desktop app: shell, pages, dialogs, the five themes, English and pt-PT,
1280x800 and 1920x1080, scale 1 and 1.5. The aim is not a redesign. The glass, the sidebar, the console cards and the
Orbit theme stay. The aim is a cooler default colour taken from the new logo, and an app that is more polished,
coherent, legible and pleasant, at the level of the sibling Android TV app.

**How it was made.** Five reviews ran on the same capture matrix: UX, visual design, accessibility, motion and
performance, and a comparison with the TV app. A separate critic then checked each finding against the pictures and
the code. Here, findings from different reviews that describe one problem are merged. A finding the critic refuted is
dropped (section 5). The priority given is the critic's when it differed from the reviewer's. Where a point could
only be read in the code, or a number could not be reproduced, the finding says so.

- The [inventory](INVENTORY_PC.md) lists what exists and how it is reached; its section 13 is the capture matrix, what
  was sampled and what could not be captured.
- The annotated pictures are in [`audit/`](audit/): numbered pink boxes, with a legend under each picture. A path such
  as `orbit-indigo_pt_PT_1280x800@1/15-saves.png` is a picture from the capture matrix, which is not in the
  repository (`scripts/screenshots.sh` makes it again).
- Priorities: **alta** (fix before calling the app polished), **média**, **baixa**.
- "What was done" lists the fixes (commits dfd6877 to b21d7e2, then the Orbis redesign, work packages WP0 to WP13)
  and the owner's keeps. Findings still empty were not taken up; see [DESIGN_SYSTEM_PC.md](DESIGN_SYSTEM_PC.md) and
  [DIRECTIONS_PC.md](DIRECTIONS_PC.md).
- Every picture and example uses example data only: consoles "Sala PS4" and "Quarto PS5" at 192.0.2.x, account
  "PlayerOne", games "… de Exemplo".

---

## 1. Summary for the owner

### 1.1 The default colour, exactly

The default theme is the one named **`dark`**. The app shows it as "Dark", and the code and docs call it Graphite.

- **Where it is chosen.** In C++ at `src/orbislink/settings/settings_store.h:211` (`std::string theme = "dark"`). A
  missing or unknown name falls back to it at `settings_store.cpp:471` and `:615-616`. In QML at
  `qml/orbislink/Theme.qml:32` (`name: "dark"`) and in the `applyBase` fallback at `:328`.
- **Where the palette lives.** It is the last branch of `applyBase`, `Theme.qml:442-477`:

| Token | Value | Line | Note |
|---|---|---|---|
| `background` | #141416 | :444 | neutral grey, hue 240° |
| `panel` | #28282C | :446 | neutral grey, hue 240° |
| `glassWindow` | 0.30 | :449 | how much `panel` covers the window pane |
| inner panes | white at 0.06 | :450 | |
| `text` / `ink` | #F4F1EA / #FAF8F4 | :456-457 | warm ivory |
| `textMuted` | #A9A49C | :458 | warm grey |
| `accent` | #9EBCD8 | :461 | the only cool colour |
| `warn` | #E2B66E | :466 | hue 37° |
| `brass` | #D8C3A0 | :470 | hue 37°: every eyebrow (61 uses in 33 files) and ornate pane edges |
| `hen` | #C9A473 | :474 | hue 34°: jailbreak tags and the card wash |
| primary button | fill #F4F1EA, text #16161A | `StyledButton.qml:45-46` | hard-coded outside the theme, in every dark theme including Orbit Indigo |

**Why it reads brown.** Graphite's own surfaces are cool greys. The brown comes from the room picture
`src/icons/room-dark.jpg`, whose average is #534436 (hue 29°). `scripts/make-room.py:21-43` draws it from browns: wall
#46362C, slats #603E26, floor #3A2C24, lamp #FFBE6E. `GlassBackground.qml:42` puts it behind everything under a veil of
only 0.20 of #141416 (`:54-55`), and the window pane covers it with `panel` at just 0.30. So the room sets the colour of
every surface. Measured on `docs/images/01-queue.png`: the whole picture averages #46403C (hue 26°), the page pane
#38312E to #514C4A, the sidebar #2D2B29 and the console card #4D4846. These are low-chroma oranges at 16-28 %
lightness, which people read as taupe or mud. On top of that, every accent sits in one 34-47° band: brass, hen, warn,
the ivory text and the ivory button. The screen has contrast of lightness but none of temperature, and the logo's
azure #4FC3FF (hue 199°) looks like a sticker from another product. See [COL-01](audit/COL-01-default-graphite.png).

**Where the choice is stored.** `settings.json` (`%APPDATA%\OrbisLink`, or `~/.config/orbislink`) holds `theme`, the
custom colours in `theme_colors` (keys accent, hen, ok, warn, error, background, panel, text), saved looks in
`theme_presets`, and `theme_last_custom` / `theme_last_custom_base`. `theme` is written on every save
(`settings_store.cpp:202`), so every existing install already holds `"theme": "dark"`, whether the user chose it or
not. Two consequences:

- Changing the default name at `settings_store.h:211` reaches only new installs.
- Changing Graphite's values or the room picture changes the look for everyone on "dark".

Custom colours are laid over the base (`Theme.qml:244-289`) and survive either change. `stable_channel_defaulted`
(`settings_store.cpp:299`, `:624-625`) is the existing precedent for a one-off change at upgrade.

Orbit Indigo is already close to the logo: its page is hue 244°, and its brass is set from the palette's highlight
#5AD7FF. It still keeps the ivory button, the tan jailbreak tags and a fixed warm warn (COL-03, COL-04).

### 1.2 The ten things that matter most

1. **The default looks brown, and the warm accents are everywhere** (COL-01 to COL-04). The room picture shows through
   thin glass, and six roles share one warm hue: eyebrows, warnings, jailbreak tags, text and the primary button. Even
   Orbit Indigo keeps the ivory button and the tan tags. The direction is an owner decision (section 4).
2. **The transfers pane breaks the layout** (DEN-01 to DEN-03). At 1920x1080 it is drawn squashed over the page. At
   1280x800 it docks by itself and leaves the pages about 600 px wide, so page actions spill into it and text is cut.
   With the pane closed, the dashboard leaves a 370 px empty column.
3. **Overlaps and cut controls on real screens** (DEN-04 to DEN-07). The Remote Play bar is wider than its stage and
   runs over the sidebar. The Payloads Library error is printed over its description. "Add Account ID" is cut and sits
   on the close button. The save vault shows about one save.
4. **Keyboard users cannot move around the app** (ACC-01 to ACC-03). Tab never reaches the sidebar, the Settings
   sections, the console cards, "Add console" or the console picker. Games, Store, Saves, Trophies and Payloads cannot
   be opened without a mouse.
5. **Text fails contrast on Dark and Glass** (ACC-04, ACC-05). The bright room behind the glass drops muted text to
   2.6-3.5:1, and sidebar labels to 2.8-3.9:1. Orbit's 0.82 veil passes everywhere (6-17:1).
6. **Hover does nothing on the Consoles page** (FBK-01). A hover catcher meant for the stream sits over the cards. A
   one-line fix was verified in a copy.
7. **The window never goes idle** (PRF-01). The logo halo breathes forever. With software OpenGL, idle cost 228-253 %
   CPU at 30-38 frames/s in every theme, and 0 % once that one animation was stopped.
8. **Failures look like empty pages, in raw English** (FBK-02, CON-05, FBK-06). Captures says "No captures on the
   console" while a toast says the folder could not be read. Error states have no shared shape, and Portuguese errors
   end in "Couldn't connect to server".
9. **Installing or uploading a file from the PC is drag-and-drop only, and a missed drop says nothing** (NAV-01).
10. **Red lines and third-party marks** (RED-01 to RED-04). The payload table describes a PS5 exploit and links its
    repository, along with other jailbreak repositories. The keyboard map draws a traced DualShock with the coloured
    face symbols. About sets "Claude / ANTHROPIC" as a lock-up. About has no trademark or non-affiliation line.

### 1.3 Counts

109 findings after merging: **22 alta, 55 média, 32 baixa**. 33 annotated pictures. 8 findings dropped as refuted.

| Area | alta | média | baixa | Total |
|---|---|---|---|---|
| 2.1 Visual hierarchy (HIE) | 0 | 5 | 3 | 8 |
| 2.2 Consistency (CON) | 0 | 7 | 6 | 13 |
| 2.3 Typography and wording (TYP) | 0 | 3 | 5 | 8 |
| 2.4 Colour (COL) | 4 | 3 | 2 | 9 |
| 2.5 Density, spacing and layout (DEN) | 7 | 5 | 0 | 12 |
| 2.6 Navigation and flows (NAV) | 1 | 6 | 3 | 10 |
| 2.7 Feedback (FBK) | 2 | 6 | 4 | 12 |
| 2.8 Accessibility (ACC) | 6 | 13 | 2 | 21 |
| 2.9 Performance (PRF) | 1 | 4 | 2 | 7 |
| 2.10 Comparison with the TV (TVC) | 0 | 0 | 2 | 2 |
| 2.11 Third party and red lines (RED) | 1 | 3 | 3 | 7 |
| **Total** | **22** | **55** | **32** | **109** |

---

## 2. Findings

Each table has the same columns. "Sources" are the review ids (UX, VIS, A11Y, MOT, TV) that were merged. A capture in
`audit/` is annotated; any other path is a picture from the matrix.

### 2.1 Visual hierarchy

Each screen should have one clear first thing. Today the card's "PS4" outranks the page title, and several solid
buttons compete for attention.

| ID | Prio | Screen | Capture | What is wrong | Recommendation | Sources | What was done |
|---|---|---|---|---|---|---|---|
| HIE-01 | média | Dashboard, dialogs | `orbit-indigo_en_1280x800@1/01-queue.png`, `…/35-console-off.png` | Every card has a solid ivory "Remote Play", so the dashboard has two or three primaries. The button's own comment calls it "the one solid thing on a screen" (`StyledButton.qml:45`). | One solid primary per view: only the card in use gets the filled button, the others the glass secondary. Take the fill from the theme (COL-03). | TV-03 | Done for the console cards in WP4 (8228479): only the card in use has the primary (Play, Wake or Register this PC, 44 px); the other cards' Play and Files are 28 px secondary chips. The dialogs of WP4 (register, wizard, account picker, Add console) keep one primary each (ade3294, 60f9f89, b9e0e20). |
| HIE-02 | média | Console card | [HIE-02](audit/HIE-02-console-card.png) | The card leads with "PS4"/"PS5" at 34 px (`ConsoleCard.qml:323`), larger than the 28 px page title, and the user's own name comes second. It also puts the console maker's name in the largest type on screen (RED). | Make the console's name the title (22-24 px); move the kind into a small neutral pill top right; IP in mono under the name. | TV-07, inventory §11 | Kept by the owner: PS4/PS5 stays the card title. The redesign keeps it below the page title in size. |
| HIE-03 | média | Console card, toolbar | [HIE-02](audit/HIE-02-console-card.png) | State is spread over an "In use" pill, a jailbreak pill, a "Not registered" line and a "▷ Ready" line whose play icon looks like a button (`ConsoleCard.qml:152-158`). | One status row per card: dot + one state word, then the unlock and its version. "In use" becomes the selection edge, not a pill. | TV-08 | Done in WP4 (8228479): one status row from Theme's state table (icon + word, wrapping to a second line in a narrow card), then the jailbreak tag; "In use" is the selection fill and edge, the "Registered" pill is gone (re-register stays as the link button on the card in use and in "⋯"). |
| HIE-04 | média | Card in use | [HIE-02](audit/HIE-02-console-card.png) (mark 3) | Three concentric edges: outer halo, card edge and an inner brass "ornate" ring (`Plate.qml:105-112`, `ConsoleCard.qml:272`). Over the room it reads as a picture frame. | One 1.5 px accent edge plus the existing lift; drop the inner ring. | VIS-27, TV-04 | | Done in WP0 (9a4a5d3, and the fix after review): `Plate` draws the chosen card with the selection fill and one edge, no inner ring; the console card's own outer ring is gone, so every card's edge lines up with the page header's column. WP4 (8228479): the card in use adds the glow under it (`Plate.glow`), no ring of its own. |
| HIE-05 | média | Register this PC, wizard step 3 | [HIE-05](audit/HIE-05-register-form.png) | The base64/hex/decimal table and the byte-order switch take about a quarter of the dialog before the user does anything; the explanation of an Account ID sits below the fields. | Show only PIN and Account ID with a one-line "Where do I find this?"; put the table and the switch behind "Details". | UX-19 | Done in WP4 (ade3294, 60f9f89): register and wizard step 3 show the PIN and the Account ID with one line saying how the ID was read; the base64/hex/decimal table and the byte-order switch sit behind "Details", the explanation behind "Where do I find this?" (AccountIdField `foldable`, the other uses unchanged). |
| HIE-06 | baixa | Page heads, dialogs | `glass_en_1280x800@1/08-diagnostics.png` | A spaced-capitals eyebrow sits on almost every heading (61 uses) and often repeats the nav ("DASHBOARD / Your consoles"). Hand-made eyebrows use letter spacings 0.6, 2.2 and 4 against the 1.4 token (`ServiceIndicator.qml:103`, `SettingsDialog.qml:923,1768`). | Keep eyebrows only where they add a level (Settings groups, dialogs opened from elsewhere), all from `Eyebrow.qml`. Drop them above page titles. | VIS-22, TV-05 || WP2: `PageHeader` shows no eyebrow (the property stays for the pages that set it, until WP13), and every group label is `Eyebrow.qml`, sentence case, no letter spacing. WP12: the last ones go: no "Diagnostics" over "Log and diagnostics", none over ShadowMountPlus's title; the NOVA dialogs keep theirs ("NOVA Bridge · Experimental"), which says where they come from and that they are experimental. No hand-made eyebrow is left (no `letterSpacing` on a label). |
| HIE-07 | baixa | Payloads rows, Remote Play bar, theme switcher | [DEN-03](audit/DEN-03-pane-squeezes-page.png), [DEN-04](audit/DEN-04-session.png) | Four icon buttons per payload row, 14 icons in the Remote Play bar, five glyphs in the theme switcher. The payload icons do have tooltips. | Label the main row action ("Send"); put the rest in a "⋯" menu. Group the HUD (TV-23 in DEN-04). | UX-30 | Theme switcher done in WP3 (f3d7578): one segmented control with four named segments (Graphite, Glass, Light, Orbit) plus the custom-look button, stacked when the sidebar is folded. Payload rows and the Remote Play bar are not in WP3. Remote Play bar done in WP5 (eaac388): grouped, words on the toggles; when narrow the words go first, then the View group folds into "⋯". Payload rows are not in WP5. WP8: payload rows label their main action (Run, or Download for a file that does not run); Download, Rename and Delete stay one click away beside it under the mouse or the keyboard, and all of them are under "⋯" (Shift+F10 too). The library's rows have Run and Install… labelled, the Install column one width so every Run lines up. |
| HIE-08 | baixa | Settings → Consoles | `orbit-indigo_pt_PT_1280x800@1/04-settings.png` | "Status of the console in use" lists ports, API versions and the raw FTP banner inline in the main settings view. | One line per service (answers / does not answer); ports and versions behind "Technical details". | UX-20 | WP11: the console in use is one line per service (state icon, the word, the port in mono) and per fact; providers, the FTP server's greeting, the game running, Titan Core and the address are behind "Technical details", folded. Health and safety and NOVA are cards of their own whose buttons wrap. |

### 2.2 Consistency

The parts are good, but they are rebuilt by hand in many places, so the same thing looks and moves differently from
page to page.

Token census (94 files, Theme.qml apart; regex counts, good for ranking rather than exact totals):

- 2,617 literal values sit beside 3,740 Theme references.
- How often each property takes its value from Theme: spacing 0.5 % (592 literals), padding 9 %, radius 28 %, font
  size 33 %, margins 50 %, duration 67 %, icon size 0 % (194 literals, and there is no token).
- `Theme.spacing` and `Theme.padding` are never used. 13 px is written 110-115 times and has no token.
- Colours written outside Theme: 121 hex values, 397 `Qt.rgba` literals (337 of them white overlays), and 83 shades
  made in place (58 of them `Qt.darker(state colour, 1.3)` for the light theme).
- Most literals per file: SavesView 191, SettingsDialog 152, StoreView 152, FtpBrowser 139, PayloadsView 136,
  ShelfView 124.

| ID | Prio | Screen | Capture | What is wrong | Recommendation | Sources | What was done |
|---|---|---|---|---|---|---|---|
| CON-01 | média | Dialogs | [CON-01](audit/CON-01-dialog-scroll.png) | Dialogs are built three ways: `ShelfTile.DialogGlass` (44), `Plate` (27) or a bare Rectangle; `DialogHeader` (46) or `ShelfTile.DialogHead` (14); 59 footers built in place. In Settings, scrolled rows pass under the close disc and the top row is cut with no fade. | One `GlassDialog`: glass, header with close, a scroll fade under the header, a standard footer. | VIS-28, inventory §5 | Shell done in WP2 (682a80f, 72112a8): one `GlassDialog` (small 440, medium 600, large 840, xl 980; dialog surface on a scrim; `DialogHeader` with the eyebrow, the title and the close at one place; 24 px padding; a footer whose buttons wrap or stack, never past the dialog). On it: the confirmation dialog, FTP help, disc drop, archive password, upload conflict, file delete and Cheats. Still open: the scroll fade under the header and Settings (WP11); the other dialogs move with their screens. |
| CON-02 | média | All | `A11Y/zoom-ring-dark-toolbar-cardlink.png` | Keyboard focus, "in use" selection and hover are three unrelated looks: a ring at 60 % accent, a glow with extra edges, and a lighter fill. | Three rules: focus is one solid ring 2 px outside the control, the same on every control; selection is one accent edge or fill, never a ring; hover only raises the fill. | TV-04 | Done: one FocusRing (WP0, 451e247) on every control; selection is the selection fill and edge (Plate `selected`, ListRow, SegmentedControl), never a ring; hover only raises the fill. Text fields and text areas show the field's 2 px accent edit edge while typing (15f1618). |
| CON-03 | média | Chip, card, indicators | [CON-03](audit/CON-03-console-off.png) | One console state has three names: the chip says "not connected" (`ConsoleChip.qml:141`), the card "Not responding" (`ConsoleCard.qml:170`), the service indicator "not answering". | One state table (the card's "mood", `ConsoleCard.qml:133-170`) with one label per state, used by chip, card, status line and accessible names. | TV-09 | Chip and status line done in WP3 (3c295e5, ee11aa0): one console mood (`window.consoleMood`) worded by `Theme.stateWord`, so the chip, the status line and the card all say "Not responding" for a console that is off. The service indicators keep their own per-service words. The card (WP4, 8228479) takes its icon, tone and word from the same table (`Theme.stateIcon/stateTone/stateWord`), with the step under way ("Waking the console…") while it connects. |
| CON-04 | média | App-wide | [DEN-03](audit/DEN-03-pane-squeezes-page.png) (mark 3) | Icons come in 24 sizes and 7 stroke weights (`Icon.qml:20` sets 1.75, overridden to 1.4-3). Pickers use a text "▾" (`ConsoleSwitch.qml:60`, `PayloadsView.qml:312`, `SavesView.qml:602`, `StoreView.qml:269`, `TrophiesView.qml:442`) while the toolbar uses an icon chevron; "▶" is used inside prose (`PayloadsView.qml:132,136,960`). | Icon tokens (14 inline, 16 controls, 18 nav, 24 empty states) with one stroke; `chevron-down` for every picker; an inline icon instead of ▶. | VIS-31 | | Part done in WP0 (451e247): icon size tokens (14/16/18/24/40) and one stroke; every console or user picker shows a chevron-down icon instead of "▾" and sits at the header's 36 px. Open: "▶" in Payloads prose (WP8); the picker's place in the header differs per page (beside the title on Payloads, top right on Store, under the subtitle on Games and Trophy vault, in the tab row on Save vault): WP2 gives `PageHeader` one place for it, Games, Store, Payloads, Save vault and Trophy vault move to it in WP6, WP8 and WP9. WP13: done. No "▶" or "▾" left in the interface text; Games has its console switch among the page header's actions; Trophy vault keeps its own row (owner keep). Icons use the size tokens except the trophy look's own (owner keep). |
| CON-05 | média | Store, Cheats, Payloads Library, Captures | [CON-05 store](audit/CON-05-store-error.png), [CON-05 cheats](audit/CON-05-cheats-empty-box.png) | Error states have no shared shape: a bold centred line with one button in the store, an amber line over an empty black box in Cheats, a row printed over text in Payloads (DEN-06), an empty state in Captures (FBK-02). The Cheats retry exists, but only in the header. | One `ErrorState` that replaces the content area: icon, title, one sentence on what to check in the user's language, primary Retry, optional second action, and the raw error under "Details". | TV-14, MOT-18 | Component done in WP2 (d7b2e2e, 10f11dc): `StateView` (empty, error, offline, unsupported, loading after 300 ms): icon, title, one sentence, the actions that wrap, the raw error under Details. Cheats shows it with Try again in place of the empty box; Captures says what to check, with the raw error under Details; the Payloads catalog error is a `Banner` with Try again. The store's error moves with the store. WP7: Captures shows the error, offline and empty states as one `StateView` in the grid's place (Try again and Open the Files (FTP) tab, the raw error under Details, no "0 photos" count over it); Cheats shows its error and both empties (no cheats, no patches) as one `StateView` in the lists' place, never a line over an empty box. WP8: the store's catalog error is a `StateView` in the list's place (what to check in plain words, Try again, Stores, the raw error under Details); its empty folder on this PC is one too (Install a file…, Change…). The Payloads catalog error stays a `Banner` over the list kept from last time, now in plain words with the raw error in its tooltip. |
| CON-06 | média | Tooltips app-wide | `MOT/crop-hover-sidenav.png` | 162 tooltips: about 137 appear at once (Basic default 0 ms) and the rest use six delays (150/700, 300, 400, 500, 600). The sidebar tip covers the row above. | A style-level ToolTip with a 500 ms delay and a short fade; sidebar tips placed to the right of the sidebar. | MOT-13 || Components done in WP1 (0430cbd): every shared control (StyledButton, StyledToolButton, StyledField, Tag, FilterPill, SegmentedControl, ElideText) shows its tooltip after `Theme.tooltipDelay` (500 ms). Tooltips set in screen files get the delay in their WP (guard rule G); sidebar placement in WP3. |
| CON-07 | baixa | Code-wide motion | `dark_en_1280x800@1/55-queue-under-way.png` | Progress fills move at four speeds with two easings (`JobCard.qml:181`, `CapturesView.qml:153`, `FtpBrowser.qml:572`, `GameCard.qml:124`…). Eight pulse rhythms mean "waiting" (480 to 1600 ms). 66 durations are literals; `Theme.slow` is used once; two unrelated springs (`LogoButton.qml:54` overshoot 1.6, toast 1.08). Skeleton sweeps differ (1100 + 500 ms against 1300 ms). | `Theme.pulse` and a `Pulse` component; one `ProgressTrack`; literals mapped to fast/normal/slow; one spring for the toast and the logo press only; one sweep timing. | MOT-19, MOT-20, MOT-21, MOT-22, TV-17 | In part, WP2 (f47ad9b, fd448d0): one `Pulse` (three beats of `Theme.pulseBeat`), one `ProgressTrack` (fill moves at `Theme.normal`), one skeleton sweep (`Theme.skeletonSweep`, one pass), the spinner's turn from the token file; all stop under Motion Reduced/Off. The bars and pulses in JobCard, TransferPanel, GameCard and the other literals move with their screens; the two springs are not touched. WP7: the converter's cards and the captures page show their progress with `ProgressTrack` (`GameCard.qml`, `CapturesView.qml`); no literal duration is left in either. |
| CON-08 | baixa | Dialogs, pages, pane, lists, theme switch | `MOT/page-switch-30ms-light.png`, `MOT/theme-switch-70ms-dark-to-light.png` | Hard cuts where a short transition would explain the change. 75 of 91 dialogs and menus appear with no transition. On a page change two sidebar items look selected for about 160 ms. The transfers pane snaps and the cards reflow in one frame. Lists never animate items being added or removed. Switching theme shows a half-switched frame with a blank button. | Reuse the existing dialog recipe (fade + 0.98 scale) in one dialog component; one sliding selection pill; slide the pane; shared add/remove/displaced transitions; colour Behaviors off while the theme switches. | MOT-05, MOT-07, MOT-08, MOT-09, MOT-10 | Dialogs done in WP2 (682a80f): `GlassDialog` fades in and scales from `Theme.dialogScaleFrom` over `Theme.slow`, only under Motion Full, and closes at once (focus and Esc unchanged, `gui_confirm_en/pt`). The selection pill, the pane slide, list transitions and the theme switch are not in WP2. Selection and page change in WP3 (f3d7578, 3c295e5): one selection fill slides between sidebar items and the page fades in, both over `Theme.normal`, so they shorten under Reduced and stop under Off. The pane still does not slide. |
| CON-09 | baixa | Dialogs over pages | `dark_en_1920x1080@1/57-upload-conflict.png` | `Theme.shadow` is defined and read nowhere; there are 30 hand-made sheens and no elevation scale. | Three elevation tokens (pane, popover, dialog), used by `Plate` and the dialog component. | VIS-29 | | Done in WP0 (9a4a5d3): three elevations as baked 9-slice shadows (`scripts/make-shadows.py`), drawn by `Plate` per level; the dialog shell adopts them in WP2. Closed in WP10 (1d724aa, 41d0a61): the last hand-made dialogs (FTP rename, permissions, text editor, server commands, Move/Copy to…, Send to a TV) are on `GlassDialog`, with the dialog elevation; menus on the overlay surface (`ShelfTile.MenuGlass`). |
| CON-10 | baixa | Trophy vault | [NAV-05](audit/NAV-05-trophies-empty.png) (mark 3) | The page head has no eyebrow or subtitle and sits higher than on every other page; "Compare Trophies" is Title Case (`TrophiesView.qml:453`, `:922`). | Use the same `PageHeader` contract and sentence case. | VIS-24 | Not done by the owner's decision (WP9): the trophy vault keeps its look and "Compare Trophies"; only the token names changed (ce802fb), the captures equal to before. |
| CON-11 | baixa | Queue job, transfers summary | `orbit-indigo_en_1280x800@1/55-queue-under-way.png` | Progress bars end in a white knob (`JobCard.qml:201-208`, `TransferPanel.qml:375-385`), the look of a slider you can drag. | Drop the knob; a soft glow at the leading edge is enough. | MOT-12 | Component done in WP2 (fd448d0): `ProgressTrack`, a 6 px track with no knob and the value in mono beside it. JobCard and TransferPanel still draw their own bar with the knob until they take it. Closed in WP10 (19e500c): queue jobs and the batch use `ProgressTrack` (no knob); the folded rail's ring has no bead; FTP downloads and moves use `ProgressTrack` too (1d724aa). |
| CON-12 | baixa | Primary buttons | `MOT/settings-hover-save.png` | Hover only moves the ivory fill from 0.92 to 1.0 alpha (`StyledButton.qml:52`), so the main action barely answers the pointer. | Raise the sheen or shift the fill by about 6 % on hover. | MOT-23 || Done in WP0/WP1 (0430cbd): the primary changes its fill on hover and press (`buttonPrimaryHover` #AE9CFF, `buttonPrimaryPressed` #8A74EE; Light #4A2BBE / #3F24A6); `design_contrast` keeps its text at 4.5:1 on all three. |
| CON-13 | média | App-wide (code) | – | Shared components exist but are bypassed: 72 hand-drawn pills against one `Tag`, 28 hand-made buttons, 64 hand-drawn dividers against 10 uses of `EngravedRule`, 12 hand-made empty states against 4 uses of the shared one, two toasts (`Main.qml:924`, `FtpBrowser.qml:927`). | Replace them file by file, starting with the top offenders listed above, so later colour and spacing changes reach everything. | census | Closed in WP13 (4e00741): the screens use the shared components (Tag, StateView, ListRow, Banner, one Toast in `Main.qml`, EngravedRule or one-pixel `Theme.divider` row lines), and the design guard is at its final allow-list: only `Theme.qml`, `Tokens.mjs`, `Orbit.mjs`, the owner's keeps (controller outline, trophy look, About's credit) and the colour picker's spectrum hold literals, each with its reason. The old Theme names are gone (a3ae18c) and rule I keeps them out; the games page's EmptyState/DialogGlass wrappers and the old shims (Plate's old level names, `ornate`, the divider's star) went (32b3ba2, 7d0316f). |

### 2.3 Typography and wording

| ID | Prio | Screen | Capture | What is wrong | Recommendation | Sources | What was done |
|---|---|---|---|---|---|---|---|
| TYP-01 | média | App-wide | `orbit-indigo_pt_PT_1280x800@1/65-game-details.png` | The type scale (36/28/20/18/14/12/11/10, `Theme.qml:170-178`) is not followed: 15 distinct size literals, 13 px written about 110 times with no token, body text mixing 12, 13 and 14 inside one dialog. Text tiers: text, ink, textMuted, textSecondary, brass, plus opacities. | One body token (13 or 14), a 15-16 "lead" token, every literal mapped to the scale; two text tiers (text, and secondary at about 72 %) plus disabled. | VIS-21, TV-06 | | Ramp done in WP0 (9a4a5d3): 44/32/28/20/17/14/12 type tokens and mono 13/12 (12 px the smallest token), text tiers primary/secondary/tertiary/disabled. Screens move to the tokens in their WP (literals under 12 px remain there; the shelf tile's caption and the shelf's section count already take the 12 px caption and mono tokens). WP13: done. Rule B counts no size literal outside the owner's keeps (About's credit 3, Trophy vault 4); every other text takes a type token. |
| TYP-02 | média | Page heads, cards | `orbit-indigo_en_1280x800@1/13-games.png` | There is no display face: `fontDisplay` is Figtree like the body (`Theme.qml:167-171`), so page titles barely outrank card titles. | A display face for page titles and the console name only (the TV uses Archivo SemiCondensed ExtraBold, OFL). Owner decision (section 4). | TV-05 | | Done in WP0 within the owner's limits: Figtree Bold with tighter tracking takes the display roles (`Theme.fontDisplay` is the one switch). Open: bundling Archivo (owner). WP6 (8ef6c14): the Games page title is the PageHeader title with no eyebrow; tiles and the inspector use the card-title and body styles. |
| TYP-03 | média | pt-PT, Save vault, Settings | [DEN-05](audit/DEN-05-save-vault-density.png) (marks 2, 6) | English left in the Portuguese interface: "PSN account 1" (the untranslated fallback in `settings_store.cpp:703`), "Title ID", "Updates pela internet" (ts:9325), the placeholder "owner/name", "Account IDs (PSN)" in the Settings nav. One panel says "cópias de segurança", "backup" and "Sem backup". | Translate them ("Conta PSN 1", "ID do título", "Atualizações pela internet", "dono/nome"); pick one word for backup ("cópia de segurança", short "cópia"). | UX-26, VIS-18 | Done in e2ad1dd: "cópia de segurança"/"cópia", "ID do título", "Atualizações", "dono/nome", the unnamed account shown as "Conta PSN N". Open: "Account IDs (PSN)" in the Settings sidebar needs a glossary decision. |
| TYP-04 | baixa | pt-PT | `orbit-indigo_pt_PT_1280x800@1/95-settings-general.png` | 10 strings use the pre-1990 spelling (Actualizações, activado, activa) next to the current one; Settings → General shows "ACTUALIZAÇÕES" over "Procurar atualizações". | Current spelling everywhere in `translations/orbislink_pt_PT.ts`. | UX-24 | Done in e2ad1dd: the 10 pre-1990 spellings are current (ativado, ativa, atualização). |
| TYP-05 | baixa | Send the registration to a TV | `orbit-indigo_pt_PT_1280x800@1/47-send-to-tv.png` | This dialog addresses the user as "você" (ts:12563-12565) while the rest of the app uses "tu". Its last line is also clipped by the divider. | Rewrite in "tu"; give the text room. | UX-25 | Done in e2ad1dd: the TransferDialog text is in "tu". The clipped last line was not seen again; dialog layout goes to the redesign. |
| TYP-06 | baixa | Transfers, store (English) | `dark_en_1280x800@1/55-queue-under-way.png` | "2 file(s)", "3 job(s) to go": the strings already use `%n`, but the English plural forms in `translations/orbislink_en.ts` are filled with "(s)". | Fill the English numerus forms (pt-PT already shows "2 ficheiros"). | VIS-19 | Done in e2ad1dd: the 41 English plural forms are real singular and plural. |
| TYP-07 | baixa | Transfers, dashboard pill | `dark_en_1280x800@1/55-queue-under-way.png` | Prose such as "about 12s left" is in JetBrains Mono, while live speeds are in Figtree and shift as digits change. Qt 6.4 has no font features (tabular figures arrive in 6.7). | Mono only for copyable values (IP, path, ID); live numbers in a fixed-width box, or mono at the secondary tier. | VIS-23, TV-27 | Done in WP10 (19e500c): in the transfers pane prose is in Figtree ("about 12 s left", the state, the batch's "5.7 MB of 9.6 MB to go"), live numbers in mono at the secondary tier (percentages beside the track, speeds, sizes, IDs). |
| TYP-08 | baixa | Help dialogs | `light_en_1280x800@1/41-ftp-refused-help.png` | Bulleted help text wraps back under the bullet. | A small bullet-list component (bullet column + text column). | VIS-20 | Done in WP2 (d7b2e2e, 72112a8): `BulletText`, a bullet column and a text column, so wrapped lines stay clear of the bullet; FTP help and `StateView` use it. |

### 2.4 Colour

The default colour is in section 1.1. Proposed direction, from the visual review and the TV comparison: a cool night
glass at hue 225-235 (background #0D1019, panel #161A26, text #ECF0FA, muted #97A0B8), the logo's azure #4FC3FF for
selection and progress (10.2:1 on #06050D), cobalt or violet for large fills, violet or aquamarine for jailbreak tags,
and warn as the only warm colour. This direction is a proposal for the owner, not a finding.

| ID | Prio | Screen | Capture | What is wrong | Recommendation | Sources | What was done |
|---|---|---|---|---|---|---|---|
| COL-01 | alta | Every screen on the default theme | [COL-01](audit/COL-01-default-graphite.png) | The default reads brown because the room picture, not the palette, sets the colour (section 1.1). Measured: page pane #38312E (hue 18°, saturation 9 %), sidebar #2D2B29, card #4D4846; whole window #46403C. | Keep the glass, panes and cards. Either re-render the room as a cool blue-hour room (or raise the veil to at least 0.45 in a cool colour) and move Graphite towards the logo's blue-black, or make Orbit Indigo (or a cool Graphite) the default. Owner decision (section 4). | VIS-01, TV-01 | | Done in WP0 (9a4a5d3, 28c92ff): Graphite takes the cool Orbis graphite tokens and a still graphite backdrop instead of the warm room; Glass shows the room recoloured in the logo's colours. Open: the default look stays `dark` (Q4, owner). |
| COL-02 | alta | Save vault and everywhere | [COL-02](audit/COL-02-one-warm-hue.png) | Six roles share one warm hue: brass #D8C3A0 (37°), hen #C9A473 (34°), warn #E2B66E (37°) and the ivory text (40-42°). The warning "5" under "no backup" looks like the eyebrow above it. | Keep one warm colour, for warn only. Eyebrows and selection in the logo's azure or indigo; jailbreak tags neutral (COL-04). | VIS-02 | | Done in WP0 (9a4a5d3): warn is the only warm token in the five sets; group labels use textSecondary, the selection and the jailbreak icon the Orbis violet. WP9 (4aecacc): the saves without a backup are a warn tag with the warning sign and the words ("5 without a backup"); the jailbreak is never shown in warn. |
| COL-03 | alta | Every primary button in the dark themes | [COL-03](audit/COL-03-orbit-keeps-warm.png) | The primary is hard-coded ivory (`StyledButton.qml:45-46`, 296 StyledButtons, 55 primary), even on Orbit Indigo: measured #E6E4DE (hue 44°) on a page of hue 244°. | `Theme.primaryFill` and `Theme.primaryText` per theme: cool white #EEF3FF on dark text, or azure #4FC3FF with #06050D text. | VIS-03, TV-03 || Done in WP0/WP1 (9a4a5d3, 0430cbd): the primary is `buttonPrimaryFill`/`buttonPrimaryText` from the token file, violet #9C86FF on #0B0919 in the dark themes and #5532D6 on white in Light; no ivory left in StyledButton. |
| COL-04 | alta | Orbit Indigo / Orbit Graphite, jailbreak tags | [COL-03](audit/COL-03-orbit-keeps-warm.png) | The Orbit palettes are still "placeholders" (`docs/app-guide.md:85-91`, comment at `Theme.qml:330-333`). They keep Graphite's fixed hen #C9A473 and warn (`Theme.qml:361-372`), so the GoldHEN/etaHEN tags and the toolbar ring are the only warm objects on an indigo screen. Jailbreak is shown by a colour. | Draw the jailbreak tag as a neutral glass pill with the padlock icon and the HEN's name, no tint, and drop the card wash. Give each Orbit palette its own warn and primary in `Orbit.mjs`; finalise Indigo as the reference for the default. | VIS-05, TV-02 | | Done in WP0 (9a4a5d3, 0430cbd): the jailbreak tag is neutral with the padlock and the HEN's name, and the console card's jailbreak wash is gone; the Orbit themes take the Orbis accent, warn and states from the token file. |
| COL-05 | média | Sidebar logo | `VIS/logo-in-sidebar.png` | #4FC3FF is written only at `LogoButton.qml:31-32`, as a 0.10 halo that reads grey over brown on Dark, Glass and Light. The only cool token, accent #9EBCD8, is a faded cousin of the azure. | Derive the accent from the logo; tint the halo from the accent. | VIS-04 | Halo done in WP3 (f3d7578): the halo is `Theme.accentSubtle` and breathes only under full motion; the logo image comes from `branding/logo/`. Deriving the accent from the logo is left to the palette work. |
| COL-06 | média | Settings → Personalisation | [COL-06](audit/COL-06-theme-cards.png) | The Dark, Glass and Orbit · Graphite cards are near-identical neutral boxes with hand-written hexes (`SettingsDialog.qml:1179-1188`); none shows the room or the Orbit scene that makes the real difference. | Previews built from the theme branches, with a small picture of each backdrop, and one line under each name. | VIS-06, UX-31 | WP11: Appearance shows the six choices as cards of one size in a grid of three, each with a preview of its own backdrop (rounded thumbs from the backdrops and the Orbit scene, `scripts/make-thumbs.py`), its panes and primary drawn from that theme's tokens, and one line under the name; the chosen card on the selection fill with a check. The Background group shows only what works in the theme (Orbit: palette; Glass or a picture of one's own: picture, its colours, blur, water light; Graphite and Light: the picture row says it is still). |
| COL-07 | média | Colour picker, Orbit Graphite | `orbit-indigo_en_1280x800@1/94-settings-colour.png` | The picker's suggestions are tans, ochre, brown, gold and ivory; Orbit Graphite's highlight is brass [216,195,160] (`Orbit.mjs:28`). | Suggestions from the logo (#4FC3FF, #3D5CF0, #7C5CFF, #3FDFE0, #0A1538) plus the state colours; an "Accent" row of presets with the same names and values as the TV app (Orbis, Aurora, NOVA, SDK, Mono); a cool highlight for Orbit Graphite. | TV-26 | | Part done in WP0: Orbit Graphite's highlight, glow and wire are cool (`Orbit.mjs`); the picker's suggestions and the theme previews in Settings are read from the token file (no colour written in the screen). Open: the accent presets (WP11). WP11: the picker is on the overlay surface and the tokens; its suggestions (the logo's azure and violets from the token file, the states, the surfaces and ink) are reachable by keyboard. Open for the owner (Q10): the accent presets with the TV app's names. |
| COL-08 | baixa | Light theme | `light_en_1280x800@1/01-queue.png` | Warm-grey hairlines (rgba(30,28,24), `Theme.qml:107-119`) and brown hen #9C7442. The "green cast" of the sidebar is weak (4-5 % saturation). | Cool hairlines and a primary in the accent colour, so Light joins the new family. | VIS-07 | | Done in WP0 (9a4a5d3): Light takes the Orbis light tokens: cool hairlines, violet primary #5532D6, violet jailbreak icon. |
| COL-09 | baixa | Settings → General, stable channel box | – | The box uses a pink outside every theme: #FF4FD8, #FF8FE5, #F6C6EC, #141019 (`SettingsDialog.qml:1742-1776`). Seen in the code only; not seen rendered. | Use `Theme.accent` or a theme token. | VIS-08 | Done in b21d7e2: the stable-channel box uses theme colours. The palette itself is replaced by the redesign. |

### 2.5 Density, spacing and layout

The worst visible faults are here. DEN-01 and DEN-02 may share one cause in how the transfers pane is placed
(`Main.qml:526-540`). Reproduce them by hand on a real window before fixing: the capture rig's start-up resize may be
part of DEN-01.

| ID | Prio | Screen | Capture | What is wrong | Recommendation | Sources | What was done |
|---|---|---|---|---|---|---|---|
| DEN-01 | alta | Shell at 1920x1080 | [DEN-01](audit/DEN-01-pane-over-page-1920.png) | The transfers pane is drawn about 110 px wide over the page's top left: eyebrow, pinned folders, Filter and Create overlap the title. Seen in three runs, at 1x and 1.5x (also `dark_en_1920x1080@1/04-settings.png`, `…/42-add-console.png`). At 1920 px `panelFloats` is false (`Main.qml:63-64`), so the dock should take 360 px. Root cause not proven. | Reproduce on a real 1920x1080 window (and by resizing across the `panelFloats` threshold); then make the pane always dock at `Theme.inspectorWidth` when there is room. Add a 1920x1080 shot to CI. | UX-01, VIS-11 | Done in WP3 (3c295e5): the transfers pane is a cell of the shell's row, 360 px plus a 12 px gap from a 1440 px window, and floats opaque with a shadow below that; a change across 1440 keeps the user's open or closed choice. At 1920x1080 (all ten WP3 shots, orbit-indigo) the pane docks beside the page, nothing overlaps and the layout report is clean. A live drag across 1440 was not captured. |
| DEN-02 | alta | Games, Payloads with the pane open | [DEN-02](audit/DEN-02-header-spill.png) | The page header's actions (console switch, refresh, add folder, Places) are drawn at x 855-1170, over the pane's title. A cut "Qua…" chip shows outside the page in `38-console-off-payloads` and `36-console-off-games`. `PageHeader.qml:30-44` would stack the actions if they did not fit, so the header is laid out wider than the visible page. | Find why the header is wider than its page (likely the same cause as DEN-01); clip every page to its pane so nothing can cross into the transfers pane. | UX-02, VIS-12, A11Y-08 | Done in WP3 (3c295e5): the page area clips to its pane (except a full-screen stream) and the docked pane takes its width from the row, so the header is laid out for the visible page; Games at 1280 and 1920 keeps its actions inside the page. WP6 (8ef6c14): the Games header holds only the console switch, refresh and "Install from this PC…"; Places, Add a place and Organise moved to the place bar, so the header fits at 1280 with the pane. |
| DEN-03 | alta | Shell at 1280x800 | [DEN-03 pane](audit/DEN-03-pane-squeezes-page.png), [DEN-03 empty](audit/DEN-03-empty-column.png) | The pane docks by itself (`panelVisible` defaults to true, `Main.qml:20`), leaving Games, Saves, Payloads and Store about 600 px: subtitles and stats cut, one save visible. When it is closed, the page does not widen and a 370 px column stays empty. | Let the page take the freed width when the pane closes. Float the pane over the page below about 1440 px and dock it only when there is room; remember the user's choice. | UX-17, VIS-11 | Done in WP3 (3c295e5): below 1440 px the pane floats over the page and starts closed, so the page keeps its full width; when docked and closed the page takes the freed width. |
| DEN-04 | alta | Remote Play stage with the pane open | [DEN-04](audit/DEN-04-session.png), [FBK-08](audit/FBK-08-rest-mode.png) | The stage is about 572x610 px, portrait, so a 16:9 picture would be 572x322. The HUD bar of 14 controls (`StreamArea.qml:864-1056`) is wider than the stage and its "+" starts over the sidebar gap. Two toggles are bare coloured dots. | Close or float the pane while a session runs. Clamp the bar to the stage and group it: View (fullscreen, picture, stats), Input (controller, keyboard map, mic), Session (rest mode, disconnect last, in the danger style); fold the rest into "⋯"; toggles show an icon and on/off. | UX-05, VIS-13, TV-23 | Done in WP5 (eaac388): the transfers pane floats while a session runs; the bar sits at the foot of the stage, never wider than it, in groups split by hairlines (View, Input, Session), toggles with words (Stats, Mic, Sound, Recording), End the session last in the danger style. When narrow the toggles first keep only their icons, and only then does the View group fold into "⋯" (at 1280x800 every button stays one click away). |
| DEN-05 | alta | Save vault | [DEN-05](audit/DEN-05-save-vault-density.png) | Summary card (about 150 px), accounts row, filter tabs and a toolbar row come before the list, which gets about 100 px: one game header and part of one save at 1280x800. | Collapse the summary to one line with the backup button; merge accounts into the filter row as one "Account" menu; move "Select all" into the list header. | UX-18, VIS-16 | Done in WP9 (4aecacc): the summary card became one line under the title (on the console · on this PC · backed up %, the saves without a backup as a warning tag), Back up all to PC in the header, the accounts in the filter row (the link chip beside it): one segment per owner while they fit, so one click as before, else one menu (41e3f67), Select all at the end of that row and per game in its head, picked saves in the floating selection bar; at 1280x800 the list shows four whole saves and a fifth begun (one before). |
| DEN-06 | alta | Payloads → Library (PS5), could-not-read | [DEN-06](audit/DEN-06-payloads-library-overlap.png) | The error row is centred in a rectangle that overlaps the two-line description (`PayloadsView.qml:925-960`); neither can be read. A "Try again" button already exists (`:944-949`). | Put the error in the layout flow below the description, or use the shared error state (CON-05). | UX-03 | Done in aa8065e: the Payloads Library error sits under the description, no overlap. |
| DEN-07 | alta | Settings → Account IDs | [DEN-07](audit/DEN-07-accounts-add-cut.png) | "+ Add Account ID…" is cut at the dialog edge and drawn over the close disc, in English and pt-PT, at 1280x800 and 1920x1080@1.5 (`AccountManager.qml:75-88`: right margin 40, minimum width 130). | Put the button under the intro text, or in the list's foot, as "Add console…" already is in the Consoles section. | UX-04, VIS-14, A11Y-24 | Done in aa8065e: "Add Account ID" sits under the intro. |
| DEN-08 | média | Sidebar (pt-PT), card, payloads, settings | [CON-03](audit/CON-03-console-off.png) (mark 6), [DEN-03 empty](audit/DEN-03-empty-column.png) (mark 3) | Text is cut with "…" in fixed-width spots, worse in Portuguese: "Cofre de trof…", "PSN accou…", "Arranque automát…", "…discs on this PC mad…", "ainda não registado em nenhuma c…". The sidebar tooltip shows only when folded. | Let subtitles and descriptions wrap to two lines; size the account chip to the name; show the full text in a tooltip whenever a label is cut. | VIS-17, A11Y-23 | Card and chip done in WP4 (8228479): the console's name elides with a tooltip, the state word wraps to two lines instead of being cut, the account chip drops its person icon before cutting the name and shows it whole in its tooltip; buttons and tags never pass the card's 16 px padding (layout report clean in en and pt-PT, at 150 %). Sidebar, payloads and settings stay with their WPs. WP8: payload rows put the switch's word (Auto, Off) under the switch in a column of its own and cut file descriptions with a tooltip; the folder heads put their actions under the title when they do not fit (pt-PT); the layout report is clean on both pages in en and pt-PT, at 150 %. WP11 (settings): every row's label and description wrap instead of being cut; a console's set-up line wraps to a second line in pt-PT; names and IDs that can be long elide with a tooltip; row actions move under the words when they do not fit. The layout self-test checks every section of Settings at 1280x800 and 910x560 in both languages. |
| DEN-09 | média | Dashboard at 1280x800 | [DEN-03 empty](audit/DEN-03-empty-column.png) (mark 2) | The "Add console" card is cut by the help line under the scroll area, with no fade or visible scroll bar. | A fade at the bottom of the card scroll, or move the hint into the card that needs it. | VIS-15 | Card part done in WP4 (8228479): the reason a card needs ("Check that it is on and on this network.", "Files need the console to answer.") is written in that card; the cards of a row share one height. The page's foot line and the scroll fade are WP5's. Page part done in WP5 (0d734c3): the help line moved into the card in use, and a fade at the foot of the card scroll while more is below. |
| DEN-10 | média | Payloads, Save vault | [DEN-03](audit/DEN-03-pane-squeezes-page.png) (mark 3) | Controls side by side come in 28, 32, 36 and 38 px (console chip 28, `FilterPill` 32, `controlHeight` 36, `fieldHeight` 38). | One row height (36) for everything in a row; 28 only for chips inside cards. | VIS-25 || Done for the controls in WP1 (0430cbd, 84b8615, 09de952): buttons 28/36/44, fields and combos 36, FilterPill and segments 28, tags 24; the layout report flags any other height (`gui_layout_en/pt`). Settings' console rows now use chip buttons as the account rows do. WP8: the store and the payloads use the sizes only: rows 56, chips 28 in rows and cards, regular 36 in the header, fields 36, tags 24; the store's catalog cards became rows. WP9: the save vault uses the sizes only: 36 in the header, field 36, segments and chips 28 in the filter row and in rows and banners, rows 40 (game heads) and 56 (saves), tags 24. |
| DEN-11 | média | App-wide (code) | – | Radii and spacing are hand-written: 29 radius values outside the tokens; only 0.5 % of spacing comes from Theme, and there is no token below 12 (8 px ×154, 10 px ×110, 6 px ×60). | A 4-pt spacing scale (4/8/12/16/24) and a radius ladder by level (window 34, pane 24, card 18, control pill, tag 6); replace literals starting with `Plate`, `StyledButton`, `Tag`. | VIS-26 | Closed in WP13 (4e00741): rules C (radius) and D (4 px grid) are at 0 everywhere but the owner's keeps (TrophiesView 5 radii and 12 spacings, KeyboardMap 1 spacing); the layout report finds one height per control size and whole-pixel edges in all 1,300 captures of WP13 (the five themes in English at 1280x800, Light in Portuguese, and Orbit · Indigo in English and Portuguese at 1280x800 and 1920x1080, at 100 % and 150 %). |
| DEN-12 | média | Dashboard with no console | [DEN-12](audit/DEN-12-no-console-1920.png) | The first screen is one dashed card of about 293x238 px in a 1,600 px pane, under a one-line subtitle. | With no console, an empty hero: the logo, "Add your first console", one sentence, a primary "Add console" and a secondary "Setup wizard". Keep the dashed card once a console exists. | TV-15 | Done in WP5 (0d734c3): with no console, an empty hero with the logo, "Add your first console", one sentence, a primary "Add console" and a secondary "Setup wizard". The dashed card stays in the grid once a console exists. |

### 2.6 Navigation and flows

Clicks from a cold start, with the app on the dashboard and the wizard done. Typing and system file dialogs are not
counted. Read from the code.

| Task | Shortest path | Clicks |
|---|---|---|
| Add a console, first launch | Wizard → type the IP → Next → Next → Start | 3 |
| Add a console, later | "Add console" card → "Add" on a console found | 2 |
| Switch console without connecting | Toolbar chip → the console | 2 |
| Start Remote Play, registered, one account | "Remote Play" on the card | 1 |
| Start Remote Play, 2+ accounts, none chosen | Card → account → Continue | 3 |
| Start Remote Play, not registered | "Remote Play" → PIN and Account ID → Register → "Remote Play" again | 3 |
| Install a package by drag and drop | Drop on "Install directly" | 0 (one drag) |
| Install a package from the library | Games → a place → the package → "Install on the console" | 4 |
| Install a file already on the console | "FTP" → row "More" → "Install on the console" | 3 |
| Install a homebrew app | Store → app → "Install on <console>" | 3 |
| Uninstall a game | Games → library → game → "…" → "Uninstall…" → "Uninstall" | 6 |
| Remove a homebrew app | Store → app → Remove → Remove | 4 |
| Update a game from a package on this PC | Games → library → game → "Install from this PC" | 4 |
| Update a homebrew app | Store → Updates → app → "Update on <console>" | 4 |
| Send a payload that is on the console | Payloads → ▶ | 2 |
| Send a payload from this PC | Payloads → "Send from this PC…" → "Choose the file…" → Send | 4 |
| Run a community payload (PS5) | Payloads → Library → ▶ | 3 |
| Browse FTP | "FTP" on the card | 1 |
| Upload a file over FTP | Drop on "Send over FTP" | 0 (one drag) |
| Back up saves | Save vault → "Back up all to PC" | 2 |
| Restore a save | Save vault → row → "Send to <console>" → confirm | 4 |

| ID | Prio | Screen | Capture | What is wrong | Recommendation | Sources | What was done |
|---|---|---|---|---|---|---|---|
| NAV-01 | alta | Install and FTP upload | [NAV-01](audit/NAV-01-drag-only.png) | No file picker accepts `.pkg` files and the FTP list has no upload button: a file anywhere on the PC can only be installed or uploaded by drag and drop. A drop that misses closes the overlay with no message (`DropOverlay.qml:57-70`, `Main.qml:729-732`). Installing from a library place (4 clicks) is the only other way. | "Choose files…" in the empty queue and "Upload files…" in the FTP list, both opening the system picker and then the drop overlay's two choices; a toast when a drop misses. | UX-10, inventory §10 | Part done in b21d7e2: a toast when a drop misses both targets. Open: the file pickers ("Choose files…", "Upload files…"). |
| NAV-02 | média | Captures, dashboard, store, saves | [FBK-02](audit/FBK-02-captures-failed-as-empty.png) (mark 3) | Hints name places with no way to go there: "Check the IP in the settings…" (`StreamArea.qml:676`), "Add yours under Settings → Consoles…" (`StoreView.qml:375`), "…under Settings → Account IDs." (`SavesView.qml:2204`). Captures names "the Files tab", which does not exist (`CapturesView.qml:175`, also `ShelfView.qml:985`). | A button next to each hint that opens the place; name the real place ("the Transfers pane") and open it at `/user/av_contents`. | TV-28, inventory §10 | Done in aa8065e (wording "Files (FTP) tab in Transfers") and b21d7e2 (hint buttons: Remote Play opens Console in use, the store opens Consoles, saves open Account IDs, captures open the Files (FTP) tab). Open: the Shelf hint, left to the redesign (folder picker). |
| NAV-03 | média | Sidebar during Remote Play | [DEN-04](audit/DEN-04-session.png) (mark 3) | The "Consoles" item becomes "Remote Play" with a live dot while a session runs (`SideNav.qml:249-250`), so "Consoles" disappears. | Keep "Consoles" first and add "Remote Play" as its own item only while a session runs. | UX-16 | Done in WP3 (f3d7578): Consoles stays first; "Remote Play" is its own item, with a live mark, only while a session runs. |
| NAV-04 | média | First-run wizard | `orbit-indigo_pt_PT_1280x800@1/32-first-run.png`, `…/33-wizard-on-the-console.png` | Step 1 asks for a typed IP while "Add console" searches the network (`AddConsoleDialog.qml:69`); step 2 lists only GoldHEN and the PS4 settings path (`FirstRunWizard.qml:494-499`); the field label "Start with" does not say what it chooses. | Reuse the Add console search in step 1 with typing as the fallback; branch step 2 on the console found; rename the field ("When it opens, show"). | UX-28 | Not done in phase 3: a wizard reusing the network search is a new function, left for its own change. |
| NAV-05 | média | Trophy vault | [NAV-05](audit/NAV-05-trophies-empty.png) | The empty state asks the user to read the console and offers no button; the only refresh is in the "≡" menu (`TrophiesView.qml:864-866`). The page does read by itself when it opens. On a PS5 the page is one sentence. | A "Read the console" button in the empty state and a refresh icon in the header, as on Saves and Payloads. | UX-11 | Done in b21d7e2: the empty trophy vault has "Read the console". |
| NAV-06 | média | Dashboard | [CON-03](audit/CON-03-console-off.png) (marks 3, 4) | Removing a console is an ✕ on its card, the same glyph that closes the TV tip card below; a second click removes it (`ConsoleCard.qml:163`). | "Forget this console…" last in the card's menu and in a details view, confirmed by "Forget Sala PS4?" with Cancel as the default. | TV-10 | Done in WP4 (8228479): a trash on every card not in use arms in place into a danger "Forget Sala PS4?" (Esc or 4 s disarm, Delete on the focused card arms); the second click hides the card and the notice offers Undo for 5 s before the console leaves the list. "⋯ › Forget this console…" arms the same button (also on the card in use). Still 2 clicks; the TV tip keeps the ✕. Self-test `gui_forget_console`. |
| NAV-07 | baixa | Card not registered | `orbit-indigo_pt_PT_1280x800@1/01-queue.png` | The main button says "Remote Play" when it will ask to register, and after a good registration the user lands back on the cards and must press it again (`StreamArea.qml:1566-1571`). The status line above already says "Not registered". | Label the button by state (Play, Wake, Register this PC, Connecting…), and after registering go straight on to connect. | UX-12, TV-25 | Done in WP5 (0d734c3): the main button reads Play, Register this PC, Wake or Connecting…; after a registration started from the card or from a connection, it goes on to connect. "Register this PC again" only registers. |
| NAV-08 | baixa | Game details | `orbit-indigo_pt_PT_1280x800@1/65-game-details.png` | Uninstall takes six clicks and lives only under "⋮"; the dialog carries a long paragraph about fake packages and dumps. Keeping a destructive action in a menu is a fair choice. | Replace the paragraph with one line and "Learn more"; consider "Uninstall…" as a visible danger button. | UX-21 | Done in WP6 (8ef6c14): the details are an inspector beside the tiles (a dialog below 900 px of page), with "Uninstall…" as a visible danger button: game, Uninstall…, Uninstall (four clicks from six). The paragraph is one line plus "Learn more". |
| NAV-09 | baixa | Toolbar chip with no console | – | Its tooltip says "Click to add one" (`ConsoleChip.qml:53`) but the click only returns to the dashboard (`:170-171`). **Unverified**: read in the code only. | Open the Add console dialog. | inventory §10 | Done in WP3 (ee11aa0): with no console the chip reads "Add console" and opens the Add console dialog. The click was read in the code and not driven in a capture. |
| NAV-10 | média | Settings → About | [RED-03](audit/RED-03-about.png) (mark 2) | About sits inside the Settings dialog with "Setup wizard", Cancel and Save at its foot, though nothing there can be changed; Settings is one modal with a single Save while some parts already apply at once. | Make About its own small page or window with no Save/Cancel (logo, name, one line, version, channel, licence, "Check for updates", credits). In the long run, apply settings at once with undo for the risky ones. | UX-27, TV-19 | WP11: About keeps its place among Settings' sections, but there the footer has no Save or Cancel, only Close (and the Setup wizard on the left); its page is the logo, name, one line, version, channel and licence tags, Check for updates, Source code, Releases, the credit block as the owner keeps it and the thanks as rows. Applying settings at once (Q8) stays open: Save and Cancel are kept on the other sections. |

### 2.7 Feedback

| ID | Prio | Screen | Capture | What is wrong | Recommendation | Sources | What was done |
|---|---|---|---|---|---|---|---|
| FBK-01 | alta | Consoles page | `MOT/hover-console-card-dark.png` (no visible change) | Hovering a console card, "Add console" or their buttons changes nothing. `StreamArea.qml:1231`, a `MouseArea` with `hoverEnabled` meant for the stream, is declared after the cards and takes every hover, so the designed lift, sheen and icon tooltips never appear. A copy with only `enabled: false` on it restored the hover (Qt 6.4.2; 6.8 not checked). | Enable that hover catcher only while a stream is on screen (`enabled: root.streaming`). | MOT-04 | Done in dfd6877: the logo and console chip pulses are finite; hover on the stream only while streaming. |
| FBK-02 | alta | Games → Captures | [FBK-02](audit/FBK-02-captures-failed-as-empty.png) | A failed read is shown as "No captures on the console" while a toast says the folder could not be read. | Show the empty state only after a successful read; on failure show the error state (CON-05) with Retry; drop the toast. | TV-13 | Done in aa8065e: a failed captures read shows an error with Try again, not an empty state. |
| FBK-03 | média | Queue finished | [FBK-03](audit/FBK-03-queue-done.png) | With the only job "Done 100 %", the pill says "1 in the queue · —", the status line "1 file queued.", both badges show 1, the tab "Queue (1)", and Pause stays enabled (`TransferPanel.qml:497`, `enabled: app.queue.count > 0`). | Count only pending and running jobs wherever the count shows; when none are left say "All done" with a check and hide Pause. | UX-06, MOT-11 | Done in WP10 (19e500c): every count (the sidebar's and toolbar's badges, the Queue tab, the consoles' header tag) is the jobs under way or waiting, from one place (`TransferPanel.activeCount`); a finished queue says "All done" with a check at the pane's foot, the tab says "Queue" and Pause (now in the pane's header) shows only while the queue has packages to pause or is paused. The status line's "n file(s) queued." is an event message from the app and stays until the next one. |
| FBK-04 | média | Status line, every page | [FBK-05](audit/FBK-05-installer-three-times.png) (mark 4) | The status line always draws a green check (`Main.qml:491-496`), even while the installer or the console is down. Whether `app.statusMessage` ever carries error text was not checked in C++. | Three states, as the toast has (ok, waiting, error), with a matching icon; on error, click opens the log. | UX-07, inventory §10 | Done in WP3 (3c295e5): the status line shows the console's state icon and word (ready, busy with a turning icon, not responding) and no icon when there is nothing to report; when the console does not respond a click opens the log (Ctrl+L). The C++ status message was not changed. |
| FBK-05 | média | Installer not answering | [FBK-05](audit/FBK-05-installer-three-times.png) | A dialog, a banner at the top of the queue and a paragraph under the job repeat the same instructions at once. | Keep the banner with "Try now" and a "How?" link; show the dialog the first time only; one short line under the job. | UX-08 | Done in WP10 (19e500c): the help dialog comes up only the first time the queue waits for the installer; after that the queue's warning banner has it behind "How?" beside "Try now", and the waiting job says one line ("Waiting for the installer") instead of the instructions. |
| FBK-06 | média | Store, Payloads Library, installer, NOVA (pt-PT) | [CON-05 store](audit/CON-05-store-error.png) | Raw English network errors end Portuguese messages: "…catálogo: Couldn't connect to server", "A NOVA Bridge não respondeu: connection lost". | Map the common network errors to plain sentences in both languages; keep the raw text in the log and under "Details". | UX-09 | WP8: `plainNetworkError` (translate_message.h, `app.plainNetworkError` in QML) says the common failures (name not found, timeout, secure connection, cut connection, error answer, anything else) as what to check, in English and Portuguese; the store's error state and the Payloads library banner use it, the raw text stays in the log and under Details or the tooltip. The installer and NOVA messages are not in WP8. WP12: NOVA: a bridge that does not answer says what to check (the console on, on the same network, NOVA running), a refusal says it was refused and that what it said is in Log and diagnostics; the code and the bridge's words go to the log (`nova_controller.cpp`). The dialogs show a failure on the error banner. The installer's messages already say what to check (`goldhen_rpi_provider.cpp`, `etahen_provider.cpp`, `nexhen_provider.cpp`: "…did not answer: open it on the console"), with the raw error only in the log. |
| FBK-07 | média | Games, Saves, Payloads with the console off | [FBK-07](audit/FBK-07-console-off-games.png) | An unreachable console shows three dimmed "Not available" tiles, not one clear message. | One banner at the top of the console section ("Quarto PS5 is not answering", what to check, Retry, Console settings); hide the per-place placeholders; keep "This PC" working. | TV-16 | Games done in WP6 (8ef6c14): one error banner under the Console heading ("… is not answering", what to check, Try again, Console settings) replaces the console's place cards; This PC keeps working. Saves and Payloads: open. WP8: Payloads with the console off shows one `StateView` (no FTP to read the console with, what to check, Read the console again, Console settings) in the folders' place; Send from this PC stays in the header. WP9 (4aecacc): Saves with the console off show one warning banner (… FTP is not answering: this is what the PC holds, what to check, Read the console again, Console settings) over what the PC holds, and an empty state that says only what the PC has. Closed. |
| FBK-08 | média | Rest mode confirm | [FBK-08](audit/FBK-08-rest-mode.png) | "Rest mode" is the solid primary, Cancel is not the default and the title does not name the console. This dialog is hand-made (`StreamArea.qml:1495-1545`); the shared `ConfirmDialog.qml` already focuses Cancel and uses the danger style. | Use `ConfirmDialog` here, with "Put Sala PS4 in rest mode?". One rule for all confirms: rest mode, forget, delete. | TV-24 | Done in b21d7e2: rest mode asks through ConfirmDialog naming the console, Cancel focused, danger confirm. |
| FBK-09 | baixa | Console card with FTP down | [NAV-01](audit/NAV-01-drag-only.png) (mark 2) | The FTP button disappears and "Remote Play" stretches (`ConsoleCard.qml:606-607`) instead of saying why FTP cannot be used. | Keep the button, disabled, with a one-line reason under the status. | UX-14 | Done in WP4 (8228479): a console known to have FTP keeps "Files (FTP)", disabled, with the reason under the buttons ("Files need the console to answer." or "Its FTP server does not answer."). |
| FBK-10 | baixa | Sidebar with no console | `orbit-indigo_pt_PT_1280x800@1/30-no-consoles.png` | "no FTP" pills sit on Save vault, Trophy vault and Payloads before any console exists, and cut the label. | No pills until a console is added; when shown, a small dot with a tooltip. | UX-15 | Done in b21d7e2: no "no FTP" marks while no console is saved. |
| FBK-11 | baixa | Help dialogs | `orbit-indigo_pt_PT_1280x800@1/41-ftp-refused-help.png` | They end in "OK" only. The queue retries by itself, so a retry button would add little. | Rename "OK" to "Close"; add "Try again" only where nothing retries by itself. | UX-23 | Done in WP10 (19e500c): the help dialogs end in "Close" (with "Open Payloads" as the primary for a PS5's installer); no "Try again": the queue goes on by itself once the service answers. |
| FBK-12 | baixa | NOVA pair dialog | `orbit-indigo_pt_PT_1280x800@1/85-nova-pair.png` | The eyebrow reads only "NOVA Bridge" (`NovaPairDialog.qml:63`), while every other testing feature says "Experimental". | "NOVA Bridge · Experimental", as in `NovaConnectDialog.qml:54`. | UX-33 | Done in e2ad1dd: the NOVA pairing eyebrow reads "NOVA Bridge · Experimental". |

### 2.8 Accessibility

Measured against WCAG 2.2 AA: contrast from pixels and a model of the glass layers, Tab order with a focus logger,
code census for names and roles. No real screen reader was run.

**Contrast per theme.** Text needs 4.5:1, control edges and focus 3:1. Bold marks a failure. The model rows use
the room's median for the room themes and the white core of the scene for Orbit; Orbit Graphite was not modelled.

| Pair | Dark | Glass | Light | Orbit Graphite | Orbit Indigo |
|---|---|---|---|---|---|
| Measured: page subtitle (muted) | **3.51** | **3.28** | 4.71 | 8.87 | 10.03 |
| Measured: card address 192.0.2.10 (mono, muted) | **3.28** | **3.46** | 4.97 | 6.19 | 7.38 |
| Measured: toolbar address (mono, muted) | **2.79** | **2.59** | **4.29** | 6.66 | 7.47 |
| Measured: sidebar "Games" (full text over the room's bright window) | **3.85** | **2.84** | 15.2 | 15.7 | 16.8 |
| Measured: "In use" tag | **3.65** | **3.66** | 5.68 | 4.83 | 4.98 |
| Measured: footer "Local HTTP" | **3.97** | **4.10** | **3.12** | 7.04 | 7.80 |
| Measured: focus ring around the FTP button | **2.79** | – | **1.84** | – | 3.38 |
| Model: muted text on pane / card | 4.53 / **3.77** | 4.51 / **3.56** | 5.34 / 5.66 | – | 7.62 / 6.95 |
| Model: error text on pane | **4.42** | **4.18** | 7.58 | – | 4.83 |
| Model: ok / warn / error tag text | **3.62 / 3.70 / 2.94** | **3.30 / 3.35 / 2.68** | pass | – | **4.21 / 4.32 / 3.44** |
| Model: danger button text | **3.20** | **2.90** | pass | – | **3.79** |
| Model: field placeholder | **3.40** | **3.38** | **3.41** | – | 5.46 |
| Model: brass eyebrow (10 px) | 6.53 | 6.09 | **4.21** | – | 7.36 |
| Model: button / field edge, switch track | **1.41-1.50** | **1.38-1.60** | **1.33-1.38** | – | **1.44-1.54** |

Over the brightest 1 % of the room, Dark and Glass each fail 25 of 33 modelled pairs and plain text falls to 3.43
(Dark) and 2.36 (Glass). Orbit fails 3 to 9 of 33, and its body text always passes. Captures: `dark_en_1280x800@1/`,
`glass_en_1280x800@1/` and `light_en_1280x800@1/01-queue.png`; method and raw numbers in the accessibility review.
The critic re-measured the main ones within about 0.1.

**Keyboard.** On the Consoles page the Tab cycle has 17 stops. Pointer targets with no keyboard path: Consoles 14 of
30, Games 17 of 35, Save vault 11 of 33, Payloads 11 of 22, Store 11 of 26; these are upper bounds, since hover-only
areas may be counted. The only shortcuts are F9, Ctrl+, (Settings), Ctrl+L (log) and F11. No pointer target is under
24 px.

| ID | Prio | Screen | Capture | What is wrong | Recommendation | Sources | What was done |
|---|---|---|---|---|---|---|---|
| ACC-01 | alta | Sidebar | [ACC-01](audit/ACC-01-keyboard-reach.png) | Tab never reaches the logo, the 8 navigation items or the Settings row; they are bare `MouseArea`s (`SideNav.qml:190`, `LogoButton.qml:78`). Games, Store, Saves, Trophies, Payloads and ShadowMountPlus cannot be opened without a mouse. | Make each item focusable with Enter/Space and Up/Down inside the list, with the shared ring; add Ctrl+1…Ctrl+7 for the pages. The look does not change. | A11Y-01, MOT-06 | Done in d0320f5: sidebar items and the logo are Tab stops with Enter/Space and the ring (FocusRing.qml); Ctrl+1 to Ctrl+7 open the pages. |
| ACC-02 | alta | Settings | `A11Y/kb-dark-dlg-02-stab5.png` | Only the open section is in the Tab cycle; the rail items are `MouseArea`s (`SettingsDialog.qml:465-476`). Language, motion and the other preferences are mouse-only (the theme can be chosen from the sidebar switcher). | Focus and keys on the rail item (Up/Down, Enter), first stop when the dialog opens, with the ring on the pill. | A11Y-02 | Done in d0320f5: Settings sections take focus, Enter/Space and Up/Down change section. |
| ACC-03 | alta | Console cards, Add console, toolbar chip | [ACC-01](audit/ACC-01-keyboard-reach.png) (marks 4, 5) | The card itself (`ConsoleCard.qml:292`), its account chip (`:419`), the Add console card (`AddConsoleCard.qml:148`) and the toolbar chip (`ConsoleChip.qml:164`) are mouse-only. By keyboard, consoles are added or switched only through Settings → Consoles. | Make the card a focus target (Enter = use it, Menu key = its menu), the Add card a button, and the chip an `AbstractButton`. | A11Y-03, MOT-06 | Done in d0320f5: console card, account chip, Add console card and console chip take focus with the ring. |
| ACC-04 | alta | Dark and Glass, every page | [ACC-04](audit/ACC-04-contrast-glass.png) | Muted text is under 4.5:1 (subtitle 3.28-3.51, card address 3.28-3.46, toolbar address 2.59-2.79), and so is the Glass toolbar and footer (3.55-3.70). textMuted #A9A49C (`Theme.qml:458`) and #B3AEA6 (`:423`) sit over the room seen through 0.30 and 0.22 glass. | Do what Orbit does: a darker veil behind the text panes (`glassWindow` about 0.6-0.7, or a stronger `GlassBackground` veil), and a lighter textMuted that passes over the room's bright 99th percentile. The room can still show at the margins. Part of the COL-01 decision. | A11Y-05, VIS-10, UX-32 | | Done on the token side in WP0 (9a4a5d3): panes at 0.90/0.95 (Glass 0.84/0.90) over the backdrop, cards solid, textSecondary chosen for 4.5:1 on them. WP0b: `scripts/check-contrast.py` (ctest `design_contrast`, f0aaa18) checks every text, mark, ring and button pair in the five themes, translucent panes over black and over white, and five hostile custom colour sets through the app's own `Theme.apply()`; `Theme.keepContrast()` (1077e8c) nudges custom colours to AA (when one's own accent is nudged, the progress fill and primary button follow it; both are in the checked pairs), and Light's tertiary text went to #5A5683 (4.49 → 4.63 on the sidebar). |
| ACC-05 | alta | Sidebar on Dark and Glass | [ACC-04](audit/ACC-04-contrast-glass.png) (mark 4) | The room's daylight window sits behind the top of the sidebar: even full-strength labels measure 3.85 (Dark) and 2.84 (Glass). | The same darker veil for the sidebar, or a darker, blurred window area in `scripts/make-room.py`, so no backdrop pixel behind text is above about 25 % luminance. | A11Y-06 | | Backdrop part done in WP0 (28c92ff): the warm room's daylight window is gone (graphite still, darker recoloured room, lavender paper) and the sidebar is an opaque-enough chrome pane. Sidebar in WP3 (3c295e5, f3d7578): its own chrome plate set 12 px from the window edge, labels on the text tokens; `design_contrast` passes. |
| ACC-06 | alta | Toolbar, FTP list, sidebar, several pages | – | 22 of 90 icon-only buttons have no text and no `Accessible.name`: `TopBar.qml:59,65,71`, `ThemeSwitcher.qml:64`, `FtpBrowser.qml:1065-1126` (7), `SideNav.qml:352,360,369`, `PayloadsView.qml:1727-1739`, `ShelfView.qml:1253,1920,1946`, `StoreView.qml:1854`, `Main.qml:564`. Most have a tooltip, which Qt 6.4 does not use as the name. The dialog close discs and the HUD buttons are named. | In `StyledToolButton`, `Accessible.name: text \|\| ToolTip.text`, which fixes all of them in one place. | A11Y-07 | Done in d0320f5: StyledToolButton takes its accessible name from its text or tooltip (80 uses). |
| ACC-07 | média | Every focusable control | [ACC-07](audit/ACC-07-focus-ring.png) | The ring is the accent at 0.6 and 2 px (`StyledCheck.qml:41`, `StyledTab.qml:54-55`; `StyledButton.qml:112` uses hoverTone), or 1 px on tool buttons. Light measures 1.85:1 against the card; on Dark and Orbit it passes 3:1 in some places and not others. | One shared ring: 2 px, fully opaque, 2 px outside the control, at least 3:1 against pane and control in every theme (near-white on the dark themes, ink on Light). | A11Y-04 | | Done in WP0 (451e247): one FocusRing, 2 px, opaque, 2 px outside the control, near-white on the dark sets and ink on Light. `design_contrast` checks the ring at 3:1 on every set. |
| ACC-08 | média | Fields, switches, secondary buttons | `dark_en_1280x800@1/14-library.png`, `…/92-settings-personalisation.png` | Control edges measure 1.3-1.6:1 (field edge `StyledField.qml:37`, switch track `StyledCheck.qml:31`). On Light an off switch reads as an empty patch (track 1.31, knob 1.35-1.42). | Fields and the off track get an edge of at least 3:1 (white about 0.40 on dark themes, #1E1C18 at 0.45 on Light). Buttons with text can keep their soft edge. | A11Y-09, A11Y-27 || Done in WP0/WP1 (0430cbd, 36cc974): field, combo and the off switch's track and knob use `strokeControl`, which `design_contrast` holds at 3:1 or more on every surface of the five themes; the off track is a 2 px outline. |
| ACC-09 | média | Tags, Remove buttons | `dark_en_1280x800@1/04-settings.png` | State tags (11-12 px text in the state colour over a 0.16 tint, `Tag.qml:24-33`) and the danger button (`StyledButton.qml:55,67`) are 2.7-3.8:1 on Dark, Glass and Orbit. | Mix the label 40-50 % towards the theme's text colour; keep the hue for tint and border. | A11Y-10 || Done in WP0/WP1 (9a4a5d3, 0430cbd): state tags take `okText`/`warnText`/`errorText`/`infoText` on their tint, and the danger button `buttonDangerText`; `design_contrast` holds them at 4.5:1 in the five themes. WP11: the Remove buttons in Settings (consoles, Account IDs) are the danger variant with the trash icon; Disconnect devices and the NOVA forget actions too. |
| ACC-10 | média | Every text field | `dark_en_1280x800@1/14-library.png` | The placeholder is textSecondary at 0.75 (`StyledField.qml:13`): 3.0-3.4:1 on Dark, Glass and Light. On Orbit it passes. | textSecondary at full opacity; italic or a lighter weight can still mark it as a hint. | A11Y-11 || Done in WP0/WP1 (0430cbd, 1acfc60): the placeholder is `textTertiary` at full opacity, held at 4.5:1 by `design_contrast` (Light's a step darker, 1077e8c); a hint cut short shows whole in a tooltip. |
| ACC-11 | média | Status line and footer | [ACC-12](audit/ACC-12-contrast-light.png) (marks 2-4) | The mono "Local HTTP" footer is 3.12-4.10:1 (drawn at 0.85 alpha and 11 px, `Main.qml:505-514`; the version at 0.7). On Light the status line is 3.68 and the help line 3.78. | Footer in textSecondary at full strength; no text under 0.85 alpha at 11 px. | A11Y-22, UX-32 | Status line done in WP3 (3c295e5): Local HTTP and the version are in `textSecondary` at full strength on the mono caption size; nothing in the status line is drawn at reduced alpha. The page help line is not in WP3. |
| ACC-12 | média | Light theme | [ACC-12](audit/ACC-12-contrast-light.png) (marks 1, 5) | Warn #A8711F fails everywhere (4.16 on white, 3.69 on the page). The brass eyebrow is 4.17-4.3 on the page (passes on the white dialog), and the HEN tag 4.25. | Darken Light's warn (about #8A5A12), its brass and hen, or move the eyebrow to the new cool accent. | VIS-09, A11Y-25 | | Done in WP0 (9a4a5d3): Light's warn is #8A5A12, the jailbreak icon violet and the group labels textSecondary. |
| ACC-13 | média | Settings and other scrolling dialogs | `A11Y/kb-dark-dlg-03-stab10.png` | Tab focuses "Check its settings" at y 813 and "Connect NOVA…" at y 859 while the dialog ends at y 760, and the view does not scroll. | One helper, used by every scrolling dialog, that scrolls the focused item into view. | A11Y-12 | Done in d0320f5: a focused control below the fold of any list or dialog scrolls into view. |
| ACC-14 | média | After any dialog; start-up | – | After Esc, focus goes to the window root and then to the hidden FTP list (height -12), which also holds focus at start-up; its keys handle Delete, Return, F2 and Backspace (`FtpBrowser.qml:135-161, 506-509`). Whether they act on a hidden list with a console connected was not checked. | Give focus back to the control that opened the dialog; first focus on the page's first control; no focus on the FTP list while the pane is hidden. | A11Y-13 | Done in d0320f5: focus returns to where it was when a dialog closes. |
| ACC-15 | média | Games, Consoles | – | Tab order does not follow the screen: on Games it goes shelf, theme switcher (bottom left), collapse, toolbar, page header, tabs. | One focus scope per pane in reading order (sidebar, toolbar, page header, page, transfers); F6 moves between panes. | A11Y-14 | F6 done in WP3 (3c295e5): F6 and Shift+F6 move focus between sidebar, toolbar, page and transfers pane. Tab order inside the pages was not reworked. |
| ACC-16 | média | Sidebar, cards, shelf, Settings rail | – | Custom controls set `Accessible.role: Button` but the codebase has no `Accessible.onPressAction`, so a screen reader cannot press them; `ConsoleChip` and `ServiceIndicator` have no role or name. | Base them on `AbstractButton`, or add focus and the press action; mark the current nav item as selected. | A11Y-15 || Done: StyledButton, StyledToolButton, FilterPill and SegmentedControl segments (WP1, 0430cbd), the sidebar items, ConsoleChip and ServiceIndicator (WP3), cards (WP4), ListRow, Settings rail (WP11); WP13 (a7ffad8) adds the press action to the transfers rail, shelf tiles and place cards, the toggle to a save row, and marks the sidebar's page in view as selected. |
| ACC-17 | média | Whole app | – | No single "reduce motion" setting and the system preference is not read. Orbit's "Reduced" only halves the frame rate (`Orbit.mjs:41-45`): same sweep, jerkier. Water light is a separate switch (`SettingsDialog.qml:1437`). The logo halo, pulses, skeleton shimmer and spinners ignore both. The TV app turns these off when the system's animations are off. | One "Motion: Full / Reduced / Off" under General that drives Orbit, the water light and every loop, started from the system setting; Reduced = a slow small drift or a still frame; decorative loops stop; short fades stay. | A11Y-17, A11Y-18, A11Y-19, MOT-02, TV-18 | | Engine part done in WP0 (9a4a5d3, 28c92ff): the saved `background_animation` is the one Motion setting (Theme.motion): it drives Orbit (still under Off, capped at Reduced under the software renderer), the water light (Full only) and every duration and loop. Open: the row's move to General and the system preference (WP11). WP11: General → Accessibility → Motion (Full / Reduced / Off, one click each) writes the existing `background_animation` (on / reduced / off) at once; Appearance no longer has its own animation row, and the water light runs only over the Glass room or a picture of one's own, under Full. Not done: reading the system's reduced-motion preference as the starting value (needs C++ per platform). |
| ACC-18 | média | Whole app | – | 378 of about 560 font sizes are 12 px or less (12 px ×226, 11 px ×137, 10 px ×15), all in `pixelSize`, and there is no text-size setting: only display scaling makes text bigger. | Smallest reading size 13 px (11 px only for uppercase labels); a `Theme.textScale` (100/115/130 %) in General. | A11Y-20 | 12 px floor done: the smallest type token is 12 (caption and mono, WP0, 9a4a5d3) and no file sets a size literal under 12, except the keyboard map's key caps (owner keep: they scale with the controller outline). The text-size setting (`Theme.textScale`) was not done. |
| ACC-19 | média | 150 % on a 1366x768 laptop | [ACC-19](audit/ACC-19-scale150.png) | The minimum window (900x560, `Main.qml:14-15`) is 1350x840 px at 150 %, taller than the screen; the theme switcher, Settings and the status line fall off. The default 1280x800 is already taller than a 768 px screen at 100 %. Windows behaviour not checked (no window manager here). | Open no larger than the screen's work area; minimum height about 500; below about 620 px fold the sidebar and let the page scroll. | A11Y-21 | Done in WP3 (3c295e5): the window opens no larger than the screen's work area and its minimum height is 480; the sidebar folds below 1140 px, the theme switcher hides on short windows, and below 620 px the floating pane may cover the status line. At 910x512 at 150 % (a 1366x768 work area) in pt-PT nothing falls off and the layout report is clean. Windows not checked. |
| ACC-20 | baixa | Toolbar service indicators | `dark_en_1280x800@1/01-queue.png` (x 580-700, y 40-75) | State is a 7 px coloured dot (`ServiceIndicator.qml:104-110`), explained in a hover card the keyboard cannot reach, with no accessible name. The same states are in words in Settings → Consoles. The dot-contrast figures (1.37-1.99) were not reproduced. | A shape in the dot (check, exclamation, cross); a focusable indicator named "<service>: <state>". | A11Y-16 | Done in WP3 (ee11aa0): each indicator shows a state disc with a shape (check, dots, cross, dash) beside its name, takes keyboard focus, shows its card on focus, and is named "<service>: <state>". Narrow toolbars show the service icon in place of the name. |
| ACC-21 | baixa | Games shelf | – | When an update is pending on the PC, "Installed" is shown only as a green glow (`TitleCard.qml:24,116-121`); the accessible description does not say it. | A small check or "Installed · update on PC" in the tag, and in `Accessible.description`. | A11Y-26 | Done in WP6 (8e5466b): the tile carries a Tag on its art, "Installed · update on PC" (or "add-on on PC") with a download icon, and the tags are read in `Accessible.description`; the glow is gone. |

### 2.9 Performance

Measured on the RelWithDebInfo build (Qt 6.4.2) under Xvfb with no window manager. The default backend there is
OpenGL on Mesa llvmpipe, which draws on the CPU, so its CPU figures are an upper bound for a PC without a GPU driver.
The machine was shared (load 3 to 23), so treat the absolute numbers as rough; the on/off contrasts hold. No real GPU
and no Windows build were measured.

| Measure | Result |
|---|---|
| Cold start to first frame, GL (5 runs) | median 2.47 s (2.37-2.88); critic re-run 2.19 s (3 runs) |
| Cold start, software renderer | median 1.95 s (1.76-2.12) |
| Warm QML cache | GL 1.33 s, software 1.10 s (not re-checked) |
| Idle 20 s, GL llvmpipe, per theme | Dark 253 % CPU / 37.7 frames/s, Glass 247 / 37.1, Light 228 / 36.8, Orbit Graphite 229 / 29.9, Orbit Indigo 238 / 33.9 |
| Same, with only the logo halo stopped | Dark 0 % / 0 frames; Orbit Indigo (animation Off) 0 % / 0 frames. Critic: 326 % against 0 % |
| Idle, software renderer | about 2 % (it repaints only the halo's small area) |
| Orbit in software: On / Reduced / Off | 98-136 % / 37 % / 2 % |
| Window hidden (unmapped) | 0.4-2.5 % CPU, 0 frames |
| Log dialog, filter typed | 4 binding-loop warnings with 11 log lines (220 in a longer run) |
| Icons before the first frame | about 1,004 `Icon` items (counted in a patched copy) |

| ID | Prio | Screen | Capture | What is wrong | Recommendation | Sources | What was done |
|---|---|---|---|---|---|---|---|
| PRF-01 | alta | Every screen, every theme | – | The logo halo breathes forever (`LogoButton.qml:34-39`, `running: logo.visible`, loops Infinite), so the window redraws without end and never goes idle (table above). | Breathe 2-3 times at start and on hover, then stay still; stop under reduced motion. | MOT-01 | Done in dfd6877: the logo halo stops after its pulses, so nothing loops at rest. |
| PRF-02 | média | Toolbar console chip | – | The chip ring pulses for as long as a console is connected (`ConsoleChip.qml:118-123`), the normal state, so the window would keep redrawing even with PRF-01 fixed. Read in the code. | Pulse a few times on connect, then a steady ring; loop only while checking. | MOT-03 | Done in dfd6877: the console chip pulses a few times, then stops. |
| PRF-03 | média | Dark, Glass, Light backgrounds | – | The water light runs 5 infinite animations on two full-window tiled sheets whenever the app is active (`GlassBackground.qml:31-32, 66-131`; on by default, `settings_store.h:230`), and the sheets stay visible while paused (`:62`). **Unverified**: its cost on a real focused desktop was not measured (the app is never "active" without a window manager). | Step it from a 20 fps timer, stop after about 30 s with no input, and hide or bake the sheets when still. | MOT-14 | | Done in WP0 (28c92ff): the water light steps from one 20 fps timer, only under Motion Full, and rests after 30 s without the pointer. Not measured on a real desktop. |
| PRF-04 | média | Orbit themes | `MOT/MOT-sw-orbit-indigo.png` | Orbit keeps 30 fps while the app is merely inactive (`Main.qml:298-302` passes minimised and hidden but not `ApplicationInactive`), though the water pauses then; in software it costs 98-136 % CPU and starts at On. | 0 fps while not active; start at Reduced when software rendering is on. | MOT-15 | Done in dfd6877: Orbit holds a still frame while the window is inactive. |
| PRF-05 | média | Start-up | – | QML is a plain `.qrc` (`CMakeLists.txt:382`) with no ahead-of-time compilation, so every first launch after an install or update is cold (about 1 s slower). Every page except Store and ShadowMount is built at start. | `qt_add_qml_module` or `qtquick_compiler_add_resources`; asynchronous Loaders for Saves, Payloads and Trophies. | MOT-16 | Not done in phase 3: QML ahead-of-time compilation is a build change, left for its own change. |
| PRF-06 | baixa | Orbit on Qt below 6.5 | `MOT/MOT-sw-orbit-indigo.png` | Every Orbit start logs `module "QtQuick.Effects" is not installed` (`OrbitSoft.qml:9`): the Loader is guarded only by the graphics API (`OrbitBackground.qml:73-78`). Windows releases use Qt 6.8.1 (`ci.yml:193`); the cost of the full-window blur there was not measured. | Skip the Loader when the module is missing; measure the blur on a Windows GPU. | MOT-25 | Done in dfd6877: OrbitSoft loads only on Qt 6.5+ with a hardware graphics API. Open: on 6.5+ without QtQuick.Effects the Loader still logs a warning (no crash). |
| PRF-07 | baixa | Log and diagnostics | `dark_en_1280x800@1/08-diagnostics.png` | The filter hides lines with `height: visible ? implicitHeight : 0` (`DiagnosticsDialog.qml:402-413`), which causes a height binding loop and relays out on every keystroke. | Filter the model instead of hiding delegates. | MOT-26 | Done in dfd6877: the log filter runs on the model, no hidden delegates. |

### 2.10 Comparison with the TV app

The Android TV app (`docs/design.md`, its "Premiere" section, and its screenshots) already does several things the
PC should take over. Its `Accent.Orbis` (#5B7CFF to #2FB5F5) is commented "OrbisLink PC" in its `Theme.kt`: the TV
has already chosen the PC's colour.

**Lessons to take**, and where each lands in this audit:

1. Colour means a state, and always comes with a word; the jailbreak is a padlock and a name in neutral text
   (COL-04, HIE-03, ACC-20).
2. One solid primary per screen (HIE-01, COL-03).
3. One focus look, kept apart from selection and hover (CON-02, ACC-07).
4. The console's name is the hero; the kind is a small pill (HIE-02).
5. One word per console state, the same everywhere (CON-03).
6. Shared error, empty and skeleton states, so a failed read never looks empty (CON-05, FBK-02, FBK-07, DEN-12).
7. A display face for page titles and no eyebrows above them (TYP-02, HIE-06).
8. Two text tiers and a 12 px floor (TYP-01, ACC-18).
9. One easing curve (0.2, 0, 0, 1), three durations, and everything off when the system turns animations off
   (ACC-17, CON-07).
10. Confirms name their target and default to Cancel (FBK-08, NAV-06).
11. About is its own page, with a trademark and non-affiliation line (NAV-10, RED-04).
12. Accent presets named after the ecosystem's logos (COL-07).

**Keep on the PC** (do not copy layouts made for a remote): the cards with direct Remote Play and FTP buttons (one
click), the transfers pane, the labelled sidebar with counts, the page summary line, the glass, the live vector Orbit
scene, the registration dialog's numbered steps and Account ID read-back, the Light theme, custom colours and saved
looks, monospace paths, hover, tooltips, drag and drop and menus. Do not copy the billboard hero, keypads, focus
scaling, delayed tabs or the full-screen launch growth.

| ID | Prio | Screen | Capture | What is wrong | Recommendation | Sources | What was done |
|---|---|---|---|---|---|---|---|
| TVC-01 | baixa | Register this PC, Console PIN | [HIE-05](audit/HIE-05-register-form.png), `orbit-indigo_en_1280x800@1/46-login-pin.png` | PIN fields are plain text boxes: the 8-digit example "12345678" looks like a value, and the login PIN shows no length. | A segmented digit field (8 slots, 4 for the login PIN) that types, pastes and deletes like one field and enables the button when full. | TV-22 | Not done in phase 3: the segmented PIN field is left for its own change. |
| TVC-02 | baixa | Dashboard → a console | `orbit-indigo_en_1280x800@1/88-settings-console.png` | A console's facts (address, ports, registration, account, unlock, stream settings) are spread over the card, the chip menu and three Settings sections. | A details view from the card's menu with label-over-value rows (account masked as "ID ending in …"), the stream summary ("1080p · 60 fps · H.264"), and Forget last. | TV-11, TV-12 | Not done in phase 3: a console details view is left for its own change. |

### 2.11 Third party and red lines

These need the owner's decision. They are listed by risk, not by size of fix.

| ID | Prio | Screen | Capture | What is wrong | Recommendation | Sources | What was done |
|---|---|---|---|---|---|---|---|
| RED-01 | alta | Payloads → known payload descriptions | – | `src/orbislink/payloads/payload_layout.cpp:221-224` describes a PS5 browser-and-kernel exploit ("Relapse… for firmware 7.00 to 13.60") and links its GitHub repository; it is translated (ts:15833). Lines 212-219 link other jailbreak and HEN repositories (onionHEN, HyperHEN). This crosses the project's red line on links to exploits. The link is not repeated here. | Remove the exploit's entry and its link; review every link in the table against the red lines (an earlier commit already removed links from the firmware table). | UX-34 | Not done: waits for the owner's decision on the exploit entries and their wording. |
| RED-02 | média | Keyboard map | [RED-02](audit/RED-02-controller-sketch.png) | `ControllerSketch.qml` is traced from `src/icons/dualshock.svg`, with △ ○ ✕ □ in their fixed green, red, blue and pink (also `KeyboardMap.qml:118-121`) and a "PS button" label. The sketch is also cut by the footer. | A generic pad silhouette with neutral face buttons (positions or letters); keep the console's button names as text only; fit it in the scroll area. | VIS-35, inventory §11 | Kept by the owner: the controller outline stays. |
| RED-03 | média | Settings → About | [RED-03](audit/RED-03-about.png) | "Claude" with a spaced "ANTHROPIC" line is set as a lock-up beside the creator's mark in the "Made by" plate (`AboutPage.qml:186, 262-283`). The code says it is words, not a logo, but it reads as a brand lock-up of a third party. | Credit the AI help in one plain line of the credits, with no wordmark styling; keep only the creator's mark in the plate. | VIS-34, TV-19 | Kept by the owner: the credit stays; the trademark line was added beside it (RED-04). |
| RED-04 | média | Settings → About | `orbit-indigo_en_1280x800@1/97-about-end.png` | About says only "No Sony firmware, emulator or game is part of it." (`AboutPage.qml:416`); there is no trademark or non-affiliation line, which the README, the licence and the TV app have. | Add, in English and pt-PT: "PlayStation, PS4, PS5, DualShock, DualSense and Remote Play are trademarks of Sony Interactive Entertainment. OrbisLink is not affiliated with or endorsed by it." | TV-20 | Done in df5d9bb: About has its own trademark and non-affiliation line, in en and pt-PT; the credit is untouched. |
| RED-05 | baixa | Code comments and docs | – | The look is called "Liquid Glass", Apple's name for its design language (`Theme.qml:5`, `docs/app-guide.md:38`, `docs/status.md:160,172`). Not in the interface. | Use an own name ("OrbisLink glass" or "night glass"). | VIS-33 | Done in df5d9bb: "Liquid Glass" is gone from Theme.qml, docs/app-guide.md and docs/status.md ("frosted glass"). |
| RED-06 | baixa | Trophy vault | `light_en_1280x800@1/75-trophies.png` | `TrophiesView.qml:3-5` says it is laid out as a console's trophy screen; `TrophyGlyph.qml` draws shaded platinum, gold, silver and bronze cups; the console's wording ("Compare Trophies", "Ultra Rare"). | A line trophy icon in the app's stroke, grades by theme colour and a text label; own wording. | VIS-36, inventory §11 | Kept by the owner: the trophy screen look stays, "Compare Trophies" wording included. |
| RED-07 | baixa | Settings → Account IDs | [DEN-07](audit/DEN-07-accounts-add-cut.png) (mark 2) | "PLAYSTATION NETWORK" is used as a section eyebrow (`AccountManager.qml:78`). | "Accounts" as the eyebrow; "PSN" only in explanatory text. | VIS-37 | WP11: the group label is "Accounts"; PSN stays in the section's name (as in the mockups' navigation) and in the explanatory text. |

Also to review against the red lines, not judged here: the wording "starts after the exploit" (`PayloadsView.qml:140`),
the community payloads' "Its page, at its author's" links (`PayloadsView.qml:716,1173`) and the built-in store list
(`StoreView.qml:3-13`). Not checked.

---

## 3. Obvious fixes that can go ahead now

Each fix below helps whichever colour direction the owner picks, needs no new design, and touches at most a few
files. Order: biggest gain first.

1. FBK-01: `StreamArea.qml:1231`, add `enabled: root.streaming` to the stream's hover catcher (verified in a copy).
2. PRF-01: `LogoButton.qml:34-39`, a finite halo animation (a few loops at start and on hover).
3. PRF-02: `ConsoleChip.qml:118-123`, pulse on connect only, then a steady ring.
4. PRF-04: `Main.qml:298-302`, Orbit frame rate 0 while the application is not active.
5. DEN-06: `PayloadsView.qml:925-960`, put the Library error row in the layout flow under the description.
6. DEN-07: `AccountManager.qml:75-88`, move "Add Account ID…" under the intro text.
7. FBK-03: count only pending and running jobs wherever `app.queue.count` is shown (pill, status line, nav and
   toolbar badges, tab), and enable Pause on that count (`TransferPanel.qml:497`).
8. FBK-02: `CapturesView.qml`, show an error state with Retry when the read fails, not the empty state.
9. NAV-02: `CapturesView.qml:175` and `ShelfView.qml:985`, name "the Transfers pane" instead of "the Files tab"; add a
   button to the hints at `StreamArea.qml:676`, `StoreView.qml:375` and `SavesView.qml:2204`.
10. NAV-05: `TrophiesView.qml:508-529`, a "Read the console" button in the empty state.
11. NAV-01 (part): `DropOverlay.qml:57-70` / `Main.qml:729-732`, a toast when a drop misses.
12. FBK-08: `StreamArea.qml:1495-1545`, use `ConfirmDialog` for rest mode, naming the console.
13. FBK-10: `SideNav.qml:276,284,292`, no "no FTP" pills while no console is saved.
14. FBK-12: `NovaPairDialog.qml:63`, eyebrow "NOVA Bridge · Experimental".
15. ACC-06: `StyledToolButton.qml`, `Accessible.name` falls back to the tooltip text.
16. ACC-10: `StyledField.qml:13`, placeholder in textSecondary at full opacity.
17. ACC-11: `Main.qml:505-514`, footer and version in textSecondary, no alpha under 0.85.
18. ACC-13: `SettingsDialog.qml` (and other scrolling dialogs), scroll the focused control into view.
19. ACC-14: give focus back to the opener when a dialog closes; no focus on the hidden FTP list.
20. TYP-03 / TYP-04 / TYP-05: `translations/orbislink_pt_PT.ts` (10 old spellings, "você" at ts:12563-12565,
    "Title ID", "Updates pela internet" at ts:9325, "owner/name") and the English fallback "PSN account" at
    `settings_store.cpp:703`.
21. TYP-06: `translations/orbislink_en.ts`, fill the English plural forms.
22. RED-04: `AboutPage.qml:416`, the trademark and non-affiliation sentence, in both languages.
23. RED-05: `Theme.qml:5`, `docs/app-guide.md:38`, `docs/status.md:160,172`, drop "Liquid Glass".
24. RED-07: `AccountManager.qml:78`, eyebrow "Accounts".
25. COL-09: `SettingsDialog.qml:1742-1776`, the stable-channel box from theme tokens.
26. PRF-06: `OrbitBackground.qml:73-78`, skip `OrbitSoft` when `QtQuick.Effects` is missing.
27. PRF-07: `DiagnosticsDialog.qml:402-413`, filter the model instead of hiding lines.

Investigate before fixing (likely one cause, not obvious): DEN-01 and DEN-02 (`Main.qml:526-540`), reproduced by hand
on a real window first.

---

## 4. Open questions for the owner

1. **Default colour.** Which way? (a) Make Orbit Indigo the default, as the logo's family. (b) A cool Graphite: a
   blue-hour room picture and cool tokens, keeping the room idea. (c) Both: a cool Graphite as "Dark", and Orbit
   Indigo first in the theme list. Should existing installs that never chose a theme move too, with a one-off flag
   like `stable_channel_defaulted`?
2. **The room picture.** Keep a room behind the glass (re-rendered cool, with a darker veil for contrast), or drop it
   for the Orbit scene or a plain gradient?
3. **RED-01.** Remove the exploit entry and its link, and review the HEN repository links in the payload table?
4. **RED-02.** Replace the DualShock sketch with a generic pad?
5. **RED-03.** Credit the AI help in plain text instead of the "Claude / ANTHROPIC" lock-up?
6. **RED-06 and HIE-02.** Move away from the console's trophy-screen look, and make the console's name, not
   "PS4"/"PS5", the card title?
7. **Transfers pane.** Docked by default, or floating below about 1440 px and docked only by choice (DEN-03)?
8. **Settings.** Keep one Save for everything, or apply at once with undo (NAV-10)?
9. **Type.** Add a display face for titles (Archivo SemiCondensed ExtraBold, as on the TV), and drop the eyebrows
   above page titles (TYP-02, HIE-06)?
10. **Accent presets.** Share the TV's named accent presets (Orbis, Aurora, NOVA, SDK, Mono) so the two apps match
    (COL-07)?
11. **A name for the look** to replace "Liquid Glass" in code and docs (RED-05).
12. **Wording to review against the red lines**: "starts after the exploit", the community payload links and the
    built-in store list (section 2.11).

---

## 5. Dropped and unverified

Refuted by the critic and dropped:

- UX-13: the dashboard hint is chosen from the console's real state (`StreamArea.qml:666-686`), not fixed text.
- UX-22: "Overwrite" is styled primary, but Enter in the upload conflict dialog means "Keep both"; nothing overwrites
  by accident. A styling preference only.
- UX-29: placeholders measure about 7:1 against 18:1 for typed text on Orbit Indigo, so they are visibly dimmer. They
  fail on the room themes, which is ACC-10.
- VIS-30: dialogs keeping their size on a 1920 window is normal for a desktop app.
- VIS-32: the sidebar switcher has one Orbit entry by design; the two Settings cards are labelled.
- MOT-17: an icon layer is re-rendered only when it changes; turning it off gave no gain when re-measured.
- MOT-24: the Settings rail rows do get a hover fill; the reviewer's threshold hid it.
- TV-21: the dashboard grid already adds columns with width, and 13 px body text at 100 % is normal desktop density.

Unverified or partly verified, kept with a mark in the table: COL-09 (code only), NAV-09 (code only), PRF-03 (cost
not measured), FBK-04 (C++ side not checked), ACC-14 (effect of keys on the hidden list not checked), ACC-20 (dot
contrast figures not reproduced), DEN-01 (root cause not proven; may involve the capture rig).

## 6. Not covered

- A real screen reader (NVDA, Narrator, Orca), Windows text scaling, Windows itself (Qt 6.8.1, a window manager, a GPU).
- Hover, focus and pressed states beyond the few captured in `MOT/` and `A11Y/`.
- States the fake console cannot produce: a failed install, the store, payload library, cheats and captures with
  content, a real Remote Play picture, NOVA paired (inventory section 13).
- The 1920x1200 and 2880x1620 folders beyond a few shots.
- Contrast of the proposed cool colours over the moving Orbit scene (measured only against a flat #06050D).
- How a display face such as Archivo SemiCondensed renders in Qt 6.4.
