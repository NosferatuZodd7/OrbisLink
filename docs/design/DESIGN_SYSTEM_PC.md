# OrbisLink (PC): design system for the redesign

**Orbis (direction C) is implemented; A (Calm) and B (Layered) were not.** The owner chose C, and the app has no
style setting or selector. This document holds what was shared by the three directions explored, and each
direction's values; only C's values (`qml/orbislink/Tokens.mjs`, the `Theme` singleton) ship, with two ideas grafted
from B: baked shadows under floating surfaces and the Orbit scene's rule. A and B's sections stay as the record of
what was weighed. The gallery with the pictures, the critic's verdicts and the recommendation is
[DIRECTIONS_PC.md](DIRECTIONS_PC.md). The findings it answers are in [AUDIT_PC.md](AUDIT_PC.md).

- The owner asked for a deeper redesign in the spirit of current macOS and Windows 11 desktop apps: layout and
  components screen by screen, type, spacing, radii, elevation, materials and motion. Every function stays, nothing is
  removed, and click counts may only go down.
- "Inspiration yes, copy no." No Apple, Microsoft, Sony or PlayStation marks, no SF Symbols or Segoe Fluent Icons, no
  fonts that cannot be bundled, no pixel copies of their screens. Icons stay Lucide (ISC). Fonts are OFL only.
- The three directions share one set of token names and one component set. A direction changes values, never names,
  so the implementation is one component set with three skins.
  - **A Calm** (macOS-inspired; called "Clear" in the brief)
  - **B Layered** (Fluent-inspired)
  - **C Orbis** (the logo's own look)
- Implemented in the Orbis style for all five themes (Graphite `dark`, Glass, Light, Orbit · Graphite, Orbit ·
  Indigo); a saved theme and custom colours keep their meaning. Fonts are only the bundled Figtree and JetBrains Mono
  (Archivo was not added). The design guard (`scripts/check-qml.py`, ctest `qml_checks`) keeps literals out of every
  file but the token files and the owner's keeps (`scripts/design-allowlist.txt`), and the layout report
  (`--layout-report`, ctest `gui_layout_<en|pt>_<theme>`) checks containment, overlap, cut text, one height per
  control size and whole-pixel edges in each of the five themes. `design_contrast` checks every pair at WCAG 2.2 AA
  in the five token sets and with hostile custom colours; `gui_focus_<en|pt>_<theme>` goes round the window, Settings
  and a dialog by keyboard; `gui_theme_cycle_<theme>` switches the five themes live under Motion Full, Reduced and
  Off. All of them run on the software renderer.

## 1. Kept by the owner

These four stay as they are in every direction. They only pick up shared tokens (colour, type family); none is
redrawn.

| What | Where | Rule |
|---|---|---|
| The controller outline in the keyboard map | `ControllerSketch.qml`, `KeyboardMap.qml` | Unchanged drawing |
| The credit in About | `AboutPage.qml` | Unchanged; the trademark and non-affiliation line sits beside it (RED-04, done) |
| The trophy screen look | `TrophiesView.qml`, `TrophyGlyph.qml` | Unchanged, "Compare Trophies" wording included |
| PS4 / PS5 as the console card title | `ConsoleCard.qml` | Stays the title, set in `typeConsoleKind`, always smaller than the page title |

## 2. Principles

1. **One first thing per view.** One title and at most one primary button. The console in use gets the primary; other
   consoles get secondaries.
2. **Materials say what is where.** Translucency is for the frame (backdrop, chrome). What you read and act on sits on
   solid surfaces. Menus, popovers and dialogs are opaque: Qt 6.4 has no live blur, so a see-through dialog shows the
   page behind as sharp ghost text (measured 1.25-1.31:1 in Calm round 1). Never glass on glass.
3. **Colour means something.** Selection, primary action, state or focus, nothing else. One accent per theme. Warm hue
   only for warnings.
4. **Strong type, few sizes.** Page title, card title, body, caption, mono. 12 px floor. Sentence case. No spaced
   capitals and no eyebrow above a page title.
5. **Dense where the work is, calm elsewhere.** Lists, the queue, the file browser and logs use compact rows.
   Dashboards, empty states and dialogs have more room. Mono only for what is copied or compared (IP, path, title ID,
   port, version, live numbers).
6. **Every pointer target has a keyboard path** with one visible focus ring. Tab order follows the screen, F6 moves
   between panes, and Ctrl+1 to Ctrl+8 open the pages (done in d0320f5).
7. **Motion explains a change and then stops.** One easing, three durations, a Reduced and an Off mode. Nothing loops
   at rest.
8. **The software renderer is a first-class target.** Every material has a flat form that looks intended.
9. **Inspired by, not copied.** Take principles from Apple and Microsoft and nothing that is theirs. The logo and its
   colours are the identity.

## 3. Rules every screen follows

| Rule | What it means in practice |
|---|---|
| **A state is colour + word + icon** | Never a colour alone. One table of states feeds the console chip, the card, the status line and the accessible names (CON-03): Ready (`check-circle`, ok), Not registered for Remote Play (`warning`, warn), Not responding (`circle-x`, error), In rest mode (`info`, info), Checking… / Waking… / Connecting… (`loader`, neutral, turning only while busy). Service rows: Answers, Checking…, Not answering, Not running, Not checked yet. The pure hue is for the icon, dot and edge (≥ 3:1). Its `Text` variant is mixed toward `textPrimary` until it reaches ≥ 4.5:1 on its fill. |
| **One primary per view** | Primary = the one thing the view is for (Play on the console in use, Install, Send, Copy to this PC). Wake, Register this PC and Play on a console that is not in use are secondary. A destructive confirm uses danger-solid, and Cancel holds the focus. |
| **One focus look** | One ring for every control, shown only for keyboard focus (`visualFocus`), never on a mouse click. It is distinct from selection and hover: focus is a ring, selection is a fill plus an edge or bar, hover only raises the fill. A selected item that has focus shows both. Each direction's ring is in section 9. |
| **One selection look** | Where you are: the current page, the chosen tab or segment, the console in use, selected rows and tiles. A fill plus an accent mark with ≥ 3:1: a 2 px edge (A, C) or a 3 px bar (B). Never colour alone (Calm round 1 failed here at 1.00:1). |
| **One way to pick tiles** | Library, converter and captures: the round mark in a tile's corner picks it (tooltip "Pick, to do several at once" / "Leave out"); with some picked, the actions sit on the one floating `ShelfTile.SelectionBar` ("%n picked", chip buttons, close "Pick none"). A toolbar above a grid holds only what needs no pick (the captures' counts and "Copy all to this PC"). |
| **Jailbreak = padlock + HEN name in neutral text** | A neutral tag with the open-padlock icon (Lucide `lock-open`/`unlock`) and the HEN's name (GoldHEN, etaHEN) in `tagText`. The user's custom "Jailbreak" colour tints only the icon (`henIcon`). No card wash, no warm fill (COL-04). No firmware range and no link next to it. |
| **Disabled says why** | A disabled button keeps its label, and the reason is written in text beside or under it at ≥ 4.5:1 ("Sala PS4 is not responding, so it cannot take a copy."). A tooltip alone is not enough. |
| **Errors replace, never overlap** | A `StateView` replaces the content area: icon, title, one sentence on what to check in the user's language, a primary action, an optional second way out, and "Details" with the raw error in mono. A failed read is never shown as empty. A hint that names a place has a button that opens it. |
| **Words** | Sentence case. pt-PT uses "tu". One name per action through a flow ("Install" → "Installing…" → "Installed"). The main console button is labelled by state: Play, Wake, Register this PC, Connecting…. Confirms name their object ("Forget Sala PS4?"). Help dialogs end in "Close". |
| **Example data in pictures** | "Sala PS4" (192.0.2.10), "Quarto PS5" (192.0.2.24), "PlayerOne", "… de Exemplo", PPSA00000. Art is abstract generated placeholders. |
| **Red lines** | No exploit names or wording, no links to them, no keys, no piracy sources, in the app and in mockups. |

## 4. Token model

Names are camelCase because they become properties of the `Theme` singleton. The full model, with the mapping of
every current `Theme.qml` property to its new name (keep, rename, merge or retire, with line numbers), was written
in the foundation phase. The parts the implementation needs are below.

Rules: a colour is a token or it does not exist (today 121 hex values, 397 `Qt.rgba` literals and 83 shades are made
in place). Text is never under 12 px or under 4.5:1, measured over the worst backdrop pixel. Disabled text is exempt
but stays visible: ≥ 2.5:1 (C holds it at ≥ 3:1).

### 4.1 Surfaces, back to front

| Token | What it is | Current name |
|---|---|---|
| `backdropBase`, `backdropDeep` | Behind everything: still picture, gradient, room or Orbit | `background`, `backgroundDeep` |
| `surfaceBase` | The window | `panel` at `glassWindow` |
| `surfaceChrome` | Sidebar and toolbar | `sidebar`, `glassPrimary` |
| `surfaceContent` | The page and the transfers pane | white at `glassPrimary` |
| `surfaceRaised` | Cards, settings groups, list containers | `glassSubtle`, `cardTop`/`cardBottom`, `panelAlt` |
| `surfaceSunken` | Wells: logs, file lists, code | `Plate.sunken` fill |
| `surfaceOverlay` | Menus, popovers, tooltips, toasts | `menuFill`, `glassSecondary` |
| `surfaceDialog` | Dialogs and sheets | `dialogFill` |
| `scrim` | Behind a modal | `scrim` |
| `stageIdle`, `hudFill`, `hudEdge`, `onStage`, `onStageMuted` | The Remote Play stage and its bar, always dark | same |

Each surface has a flat colour, which is what the software renderer draws and what contrast is checked on, plus a GPU
opacity per theme (section 9).

### 4.2 Text, accent, buttons, interaction

| Group | Tokens |
|---|---|
| Text | `textPrimary` (≥ 7:1 on content), `textSecondary` (≥ 4.5 everywhere, aim 7), `textTertiary` (≥ 4.5 everywhere, selection included), `textDisabled` (exempt, ≥ 2.5), `accentText`, `onAccent` |
| Accent | `accent`, `accentHover`, `accentPressed`, `accentSubtle` |
| Buttons | `buttonPrimaryFill`/`Text` (moves the hard-coded ivory out of `StyledButton.qml:45-46`), `buttonSecondaryFill`/`Text`/`Edge`, `buttonSubtle*`, `buttonDangerText`/`Edge`, `buttonDangerSolidFill`/`Text` |
| Interaction | `focusRing` (+ `focusRingInner` in B, `focusRingOnSelection` in A), `focusGap`, `selectionFill`, `selectionEdge`, `selectionText`, `hoverFill`, `pressedFill` |
| State | `ok`, `warn`, `error`, `info`, each with `…Text` and `…Fill` |
| Tags | `tagFill`, `tagText`, `henIcon` |
| Strokes | `strokeSubtle` (decorative), `strokeControl` (field edge, off switch, checkbox: ≥ 3:1), `divider`, `strokeHighlight`, `trackFill` |
| Elevation | `elevation1` (window), `elevation2` (menus, toasts), `elevation3` (dialogs): one 9-slice PNG each, per light and dark |
| Art | `artPalette` (dark and light, for `DiscPlaceholder`): `cd`, `dvd`, `bd` disc tints; `glassTop`, `glassBottom`, `shadow`, `glint`, `glintSoft`, `hub`, `hubEdge`, `holeEdge`; `faceMix`, `labelMix` (how far the face and label lean to the theme's surfaces), `edgeAlpha`, `ringAlpha`. Derived in `Theme.qml`: `coverVeil` (a cover under a step under way) and `standbyAlpha` (a track standing by) |

### 4.3 Shape, space, size, type: per direction

| Token | A Calm | B Layered | C Orbis | Today |
|---|---|---|---|---|
| `radiusTag` / `radiusControl` / `radiusRow` | 6 / 8 / 6 | 4 / 4 / 4 | pill / pill / 10 | pills, 12, literals 10-14 |
| `radiusCard` / `radiusPane` / `radiusDialog` / `radiusWindow` | 12 / 14 / 14 / 18 | 8 / 8 / 8 / 8 | 18 / 24 / 24 / 30 | 18 / 24 / 24 / 34 |
| Spacing | 4 px grid: `space1` 4, `space2` 8, `space3` 12, `space4` 16, `space5` 20, `space6` 24, `space8` 32, `space10` 40, `space12` 48 | same | same | 592 spacing literals, 13 px ×110 |
| `pagePadding` / `groupGap` / `dialogPadding` | 28 / 24 / 24 | 24 / 20 / 24 | 32 / 28 / 24 | 26-30 by hand |
| `controlHeight` / large / `chipHeight` / `tagHeight` | 30 / 40 / 24 / 20 | 32 / 40 / 24 / 20 | 36 / 44 / 28 / 24 | 28-38 mixed |
| `rowHeight` / two-line | 32 / 46 | 36 / 52 | 40 / 56 | 34-60 |
| `navItemHeight`, `sideNavWidth` / folded | 30, 220 / 64 | 36, 240 / 56 | 40, 232 / 72 | 40, 232 / 76 |
| `toolbarHeight`, `inspectorWidth`, `paneGap` | 48, 300, 8 | 48, 360, 0 | 56, 360 (Games inspector 330), 12 | 56, 360, 12 |
| Icons (inline, control, nav, empty, hero) and stroke | 14, 16, 18, 24, 40; 1.5 | same; 1.5 | same; 1.75 | 24 sizes, 7 strokes |
| Fonts | Inter + Inter Display (new, OFL), JetBrains Mono | Figtree, JetBrains Mono (both bundled) | Figtree, Archivo SemiCondensed ExtraBold (new, OFL; the TV app's face), JetBrains Mono | Figtree, JetBrains Mono |
| `typeHero` | Inter Display 700 34/40 | Figtree 600 40/52 | Archivo 800 44/48 | 36 |
| `typeTitle` (page title) | Inter Display 700 26/32 | Figtree 600 28/36 | Archivo 800 32/36 | 28 |
| `typeConsoleKind` (PS4/PS5) | Inter Display 700 22/26 (the in-use hero card: 34) | Figtree 600 24/30 (the hero: 40) | Archivo 800 28/30 | 34 |
| `typeHeading` / `typeCardTitle` | Inter 600 17/22 / 600 15/20 | Figtree 600 20/28 / 600 16/22 | Figtree 700 20/26 / 700 17/22 | 20 / 18 |
| `typeBody` / `typeLabel` / `typeCaption` | Inter 13/18 / 500 13 / 12/16 | Figtree 14/20 / 500 14 / 12/16 | Figtree 14/20 / 600 14 / 12/16 | 14, 13 by hand / – / 12 |
| `typeMono` | JetBrains Mono 12/16 | 13/18 (12/16 small) | 13/18 | 11-12 |
| `typeGroupLabel` (replaces eyebrows) | Inter 600 12, sentence case | Figtree 600 14 | Figtree 700 13 | `Eyebrow` 10 px capitals |
| Text size setting | `Theme.textScale` 1.00 / 1.15 / 1.30 multiplies every type token (ACC-18); C shows 130 % drawn | | | none |

Without the owner's OK for a new font, Figtree takes every role in A and C.

## 5. Shared components: one of each

| Component | Anatomy and rules | Replaces today |
|---|---|---|
| **Shell** | Sidebar (logo, pages, Transfers, Log and diagnostics, theme switcher with names in tooltips and `Accessible.name`, Settings, fold) · toolbar (console chip, the service indicators (Remote Play, FTP, the installer and, in builds with it, NOVA) with word + shaped dot, refresh, log, transfers toggle with count) · page · transfers pane · status line with a state icon. The pane is always beside the page, never over it (section 5.1); closed, the page takes the width back; every page clips to its pane (DEN-01 to DEN-03). | `Main.qml`, `SideNav.qml`, `TopBar.qml`, `ThemeSwitcher.qml` |
| **State mark** | `StateMark.qml`: a small disc whose shape says the state: ✓ available, ! no answer, ⋯ checking, × not available, – does not apply. The service indicators, NOVA's sidebar entry (at the icon's corner when folded), its page and its line in Settings use it, always beside a word or with one in the accessible name. | the shapes inside `ServiceIndicator.qml` |
| **NOVA's page** | `NovaView.qml` over `Plate` cards. The cable (`NovaLink.qml`, a Canvas: no Shapes) is the state: whole, cut near the console with a bar or a cross, or dashes; the one primary button sits in the gap, or is the last of the three steps when the console restarts first. It moves only while something is under way, with Motion Full and the window in front; still, it says the same. Free space: a skeleton only on the first reading, then the numbers change in place. | the NOVA card in Settings |
| **Page header** | Title (`typeTitle`), one summary line that may wrap, actions on the right (at most one primary, then secondaries, subtle icons, "⋯"). Tabs on their own row. No eyebrow. The same height and baseline on every page. | `PageHeader.qml` + `Eyebrow.qml` above titles |
| **Card** | `surfaceRaised`, `radiusCard`, 1 px `strokeSubtle`. Slots: title row (title, meta, "⋯") · one status row (icon + state word + detail) · body · action row. States: rest, hover (fill only), selected or in use (selection look), focus (ring), offline (texts in `textSecondary`, never whole-card opacity). Enter = main action, Menu key = menu. | `Plate`, 72 hand-drawn pills, console card, tip card |
| **Console card** | Kind (owner keep) as the title, then the name, IP in mono, the jailbreak tag, one status row, the account chip, and the main button by state. Forget stays at 2 clicks (A and B: "⋯" → Forget with a 5 s Undo toast; C: the trash arms in place into "Forget Sala PS4?", then Undo). | `ConsoleCard.qml`, ✕ twice |
| **List row** | 1- or 2-line height; leading art, icon or switch · title + secondary line · trailing meta in mono, right-aligned · one labelled main action ("Run", "Install", "Restore") + "⋯". Actions always visible, not on hover only. Enter = main action, Shift+F10 = menu, Delete = delete with confirm. | each page's own row |
| **Buttons** | `StyledButton` variants primary, secondary, subtle (with `link`, in the accent: "Change ›", "More settings ›"), danger, danger-solid; sizes chip, regular, large; icon-only always with `Accessible.name`. Hover raises the fill; pressed adds `pressedFill` and, under Motion Full only, scale 0.98. | 296 `StyledButton`, 28 hand-made |
| **Field** | One height, `strokeControl` edge ≥ 3:1, label above, help or error below with an icon, placeholder in `textTertiary`. Mono variant for IP, port, path. Search with a leading icon and a clear button. Pickers use `chevron-down`, never a text "▾". | `StyledField`, `InlineField`, `AccountIdField`, `StyledCombo` |
| **Tabs and segmented control** | "Pick one of a few". The chosen segment carries the selection look and slides in `normal`. C splits it in two: a text `TabBar` with a sliding azure mark for views of a page, and pill segments that only filter. | `StyledTab`, `FilterPill` |
| **Tag** | Neutral, state (tone fill, text and icon), jailbreak (section 3), kind (PS4, PS5, App, Game), count badge. 12 px SemiBold. | `Tag` + 72 hand-drawn pills |
| **State view** | Empty (an invitation to act), loading (a skeleton of the real layout after 300 ms), error (with Details), offline (a banner above the console section), unsupported (Trophy vault on a PS5). Replaces the content area. | 12 empty states, error states in four shapes |
| **Banner** | Tone icon, one sentence, one action, optional close; above what it concerns. | six hand-drawn banners |
| **Toast** | Bottom centre, icon + sentence + one action (Undo, Try again, Open), 5 s, ok/error/info. | two toasts |
| **Dialog** | One shell: header (group label over the title `typeHeading`; close, and ‹ back when there is one, centred on the title's first line; after a ‹ the title and its group label start past it, indented from the body's column by design), body that scrolls with a fade under the header, footer (tertiary left, its label on the body's column; Cancel + primary right; when they do not fit on one line the buttons stack at the full width of the footer, one edge). Widths 440 / 600 / 840. Opaque, `elevation3`. Esc closes; focus returns to the opener; the focused control scrolls into view. | `ShelfTile.DialogGlass` ×44, `Plate` ×27, two headers, 59 footers |
| **Menu, tooltip** | One row height, icons in one column (kept in every row as soon as one has an icon, so the texts start on one line), danger items last after a separator, shortcut hint on the right. Under its button, above it when there is no room below, never over it, 12 px clear of the window's edge (`StyledMenu.openFrom`). Tooltips after 500 ms. | `StyledMenu`, `StyledMenuItem`, menus built in place |
| **Progress** | One `ProgressTrack` with no knob, the value written beside it; one 3-beat `Pulse`; one skeleton sweep; one spinner that turns only while busy. | queue bars, `StageLoader`, `Sparkle` |
| **Remote Play launch view** | The console as type, the account, resolution and frame-rate segments bound to the same setting as Settings, Play (large primary), Files (FTP). The in-session bar stays inside the stage, grouped, with words on its toggles ("Mic: off", "Sound: on", "Recording 00:42"); End the session last, in danger. | `StreamArea.qml` stage and HUD |

### 5.1 The transfers pane and the window's width

The pane pushes the page and never covers it, from the smallest window (900 x 480) up. Page widths are with the pane
open, the sidebar as in the third column.

| Window width | Pane | Sidebar | Page |
|---|---|---|---|
| ≥ 1440 (`dockMinWindow`) | 360 px (`inspectorWidth`), open when the app starts | Unfolded, 232 px | 800 px at 1440 |
| 1140 to 1439 (`compactWindow`) | 360 px, closed when the app starts | Folds to its icons (72 px) while the pane is open | 660 px at 1140, 959 px at 1439 |
| 900 to 1139 | 320 px (`inspectorCompact`), closed when the app starts | Folded; unfolding it closes the pane, and opening the pane folds it | 460 px at 900, 699 px at 1139 |

- **Page under 600 px (`pageNarrow`):** one column. The header's actions go under the summary, on as many lines as they
  take; a page with a tall head (`PageSlot.qml`) is at least 760 px tall (`pageShortHeight`; 570 px when it is not
  narrow) and scrolls as a whole, so its list always has room; a console card's buttons go under its text; a list
  row's secondary columns go to its second line, or to its "⋯", and its buttons under it when they leave no room for
  its name; the bar over the picture folds its lesser buttons into "⋯". No action is dropped.
- **Pane under 480 px tall:** the pinned folders fold into the pin button of the address bar.
- **Pane at 320 px:** file dates show the day alone.
- **Pane closed with jobs under way:** the 72 px column (`QueueRail.qml`), with as many jobs as fit whole and "+N" for
  the rest.
- **Remote Play:** the pane closes when a session starts, so the picture has the room, and comes back when it ends; opened
  during one, it narrows the picture. In full screen it is not shown.

Checked by the ctests `gui_layout_live_*` (each page with the pane open and closed) and `gui_layout_pane_*` (every
surface of the pane).

## 6. Motion

- **One easing** for entries and exits: `Theme.ease`, cubic Bézier (0.2, 0, 0, 1). In QML:
  `easing.type: Easing.BezierSpline; easing.bezierCurve: [0.2, 0, 0, 1, 1, 1]`. `easeSpring` is retired.
- **Three durations:**
  - `fast` 120 ms: hover, press, focus ring, colour
  - `normal` 200 ms: menus, tooltips (after their 500 ms delay), tabs, the sliding selection, toasts, progress fills
  - `slow` 320 ms: dialogs (fade + 0.98 scale), the transfers pane slide, page cross-fade
- **Finite loops only:** one `Pulse` at 1 200 ms per beat, at most three beats, then still. One skeleton sweep of
  1 300 ms. The logo breathes once at start and on hover (C), then stays still.
- **One setting**, `Theme.motion`: Full, Reduced or Off, in Settings → General. It starts from the system's animation
  setting where Qt can read it, and from Reduced under the software renderer. The Orbit animation and the water light
  keep their own switches, and the global setting caps them.

| Behaviour | Full | Reduced | Off |
|---|---|---|---|
| Hover, focus, colour | `fast` | `fast` | instant |
| Menus, dialogs, pane, page change | fade + move or scale | fade only, `fast` | instant |
| Press scale | 0.98 | none | none |
| Spinner | turns | turns (it is information) | still icon + the waiting word |
| Skeleton sweep, pulses, logo breath | finite, as above | still | still |
| **Orbit scene** | 30 fps | 15 fps | still frame |
| Orbit, other cases | 0 fps while the window is inactive or a stream is playing (done in dfd6877 for inactive). B also holds Orbit at 0 fps on pages without a hero or stage | same | same |
| Water light (Glass) | 20 fps steps, stops after 30 s idle | off | off |
| Progress fills | animate | jump | jump |

## 7. Constraints and fallbacks: Qt 6.4.2 and the software renderer

The rule is to design for Qt 6.4 and the software renderer first. Anything that needs Qt 6.5 or later, or a GPU, is
an optional extra on top of a complete flat design. It is never what makes the hierarchy readable.

| Target | Qt | What it lacks |
|---|---|---|
| Linux builds and the build machine | 6.4.2 | `QtQuick.Effects` (MultiEffect arrived in 6.5), Qt5Compat effects, Qt Shader Tools (no `.qsb`, so no `ShaderEffect`) |
| Windows releases | 6.8.1 | Nothing. MultiEffect is used only by `OrbitSoft.qml`, loaded on 6.5+ with a hardware API |
| Software renderer (`QT_QUICK_BACKEND=software`) | either | Shaders of any kind; `layer` is unreliable for Canvas lines |

| Effect | How it is built | Fallback under software |
|---|---|---|
| Frosted frame | A backdrop that is already blurred (baked PNG, the room, a user picture blurred once in C++) under translucent `Rectangle` veils | The same picture, or the flat colour |
| Live blur, backdrop filter | **Not used.** Not available on 6.4 or under software | – |
| Menus, popovers, dialogs | Opaque. B adds a 3 % noise tile | Same |
| Panes over the moving Orbit scene | ≥ 0.82 opaque: A 0.86 content, C 0.95 content and 0.90 chrome, B content fully opaque with chrome at 0.80 | Orbit starts at Reduced, or shows its still frame |
| Shadows | One 9-slice PNG per elevation and per light/dark, drawn with `BorderImage` (B's are already made) | Identical: it is an image |
| Glows | Baked PNGs drawn with `Image` (A's `hero-glow.png`, C's in-use glow). No radial gradient: that would need `Shape` | Identical, or left out |
| Gradients, fades, scrims | `Gradient`, vertical or horizontal only | Identical |
| Rounded corners | `Rectangle.radius`, one value for all four corners (per-corner radii arrive in 6.7). Circular arcs, not squircles | Antialiased by QPainter |
| Rounded pictures | Corners cut in C++, as the cover provider does today. C's Orbit still on the stage: a Canvas with a rounded `ctx.clip()`, painted once. Theme previews: PNGs with rounded alpha corners. The live video: a 9-slice frame over its corners | Identical |
| Focus ring | Bordered `Rectangle`s around the target. Inside a clipped `ListView`, `GridView` or `Flickable`, the ring is drawn inside the delegate and the view keeps a margin | Identical |
| Icons | The existing `Icon.qml` path: Shape on GPU, Canvas under software. **No new `Shape` use anywhere else.** C ran a smoke test on 6.4.2: the Canvas path passed 8 of 8 runs under software; the Shape path crashed 8 of 8, so the guard must stay. Not yet run on a GPU | Canvas |
| Fonts | Static TTFs only (no variable axes, no font features in 6.4: live numbers use JetBrains Mono) | Identical |
| Hairlines at 150 % | `max(1, floor(dpr)) / dpr` logical px (B), so strokes stay one device pixel | Identical |

Performance: nothing loops at rest. Hover changes a fill or an edge, never animates a large area; B's pointer
"reveal" light was dropped for that reason (and because it is a Windows 10 signature). Lists use delegates.

Layout: window 1280x800 to 1920x1080, scale 1 and 1.5. Pointer targets ≥ 24 px (WCAG 2.2 2.5.8). pt-PT strings are
about 20 % longer and must fit at 1280 px.

## 8. Compatibility

- The five saved theme names (`dark`, `glass`, `light`, `orbit-graphite`, `orbit-indigo`) keep working in every
  direction. An unknown name still falls back to `dark`. What each name shows is in section 9.
- The custom colours keep their eight keys (accent, hen, ok, warn, error, background, panel, text). Derived tokens
  (hover, pressed, subtle, `onAccent`, the `Text` variants) are computed and nudged toward `textPrimary` until they
  pass.
- Whether existing installs on `dark` move to a new default is the owner's decision (DIRECTIONS_PC.md section 6).

## 9. The three directions: values and measured contrast

These are the values the three directions were judged on, measured on their mockups. Only C shipped, and some of
its values moved while it was built; the values and contrast of the five themes as shipped are in section 10.

How to read the contrast columns:

- **Token**: computed from the flat (opaque) token colours. That is what the software renderer draws.
- **Pixels**: measured by the critic on the mockup PNGs. The background is the region's most common colour; the
  foreground is the ink pixel with the most contrast.
- **Round 2**: the designer's re-measurement on the revised PNGs. These have not been reviewed by the critic again.

Text needs 4.5:1, and large text, UI parts and focus need 3:1. **FAIL** marks a pair below that in the critic's
round-1 review, with the fix that round 2 made.

### 9.1 A Calm (macOS-inspired)

A translucent frame around solid content. A still blue-hour backdrop, baked from the logo's colours, shows through the
sidebar and an 8 px frame. Everything you read sits on one near-opaque rounded pane. The one accent is the logo azure.

| Token | Dark | Light |
|---|---|---|
| `backdropBase` | #10172A + baked glows | #DDE2EA + baked glows |
| `surfaceBase` / `surfaceChrome` | #15181F / #202329 | #E9ECF1 / #E1E5EB |
| `surfaceContent` / `surfaceRaised` / `surfaceSunken` | #1A1D23 / #24272E / #131519 | #FFFFFF / #F5F6F8 / #EEF0F3 |
| `surfaceOverlay` / `surfaceDialog` | #2A2D35 / #22252B (opaque) | #FCFCFD / #FFFFFF (opaque) |
| `textPrimary` / `textSecondary` / `textTertiary` / `textDisabled` | #EDEFF3 / #B5BBC6 / #A0A6B1 / #5F6570 | #111318 / #4C5260 / #545A67 / #9096A2 |
| `accent` / `accentText` / `onAccent` | #4FC3FF / #6FCFFF / #04121F | #0A6FAE / #0A6FAE / #FFFFFF |
| `buttonPrimaryFill` / `Text` | #4FC3FF / #04121F | #0A6FAE / #FFFFFF |
| `focusRing` / `focusRingOnSelection` | #4FC3FF / #EDEFF3 | #0A6FAE / #111318 |
| `selectionFill` / `selectionEdge` | #1F3A4C / #4FC3FF, 2 px | #DCEAF5 / #0A6FAE, 2 px |
| `ok` / `warn` / `error` (icon hues) | #4CD69A / #F2B544 / #FF6B78 | #0F7A50 / #8A5A12 / #C4303D |
| `okText` / `warnText` / `errorText` | #84DFB9 / #F0C981 / #F999A3 | #106042 / #6C4814 / #972934 |
| `strokeControl` | #7D838E | #7A808C |
| Materials (GPU opacity) | Calm backdrop: base 0.25, chrome 0.50, content 0.94. Glass (room): 0.66 / 0.60 / 0.94. Orbit: sidebar 0.60 / 0.70, content 0.86. Overlays and dialogs 1.0 everywhere. Software: everything 1.0 | same |
| Focus | 2 px ring, 3 px gap; on an item that is already selected the ring turns `textPrimary` | same |

| Pair | Dark | Light | Source | Status |
|---|---|---|---|---|
| `textPrimary` on content | 14.66 | 18.58 | token | pass |
| `textSecondary` / `textTertiary` on raised | 7.75 / 6.11 | 7.24 / 6.40 | token | pass |
| `textTertiary` on `selectionFill` | 4.86 | 5.64 | pixels (dark), token (light) | pass, tightest |
| Primary button label | 9.52 | 5.39 | pixels | pass |
| Links ("Try again", "Learn more", "Source") | – | 4.56 / 4.98 | pixels | pass, thin |
| Status line, summary | 7.7-8.8 | | pixels | pass |
| Tags; tags on game art | 5.9-9.3; 11 | | pixels | pass |
| `okText` / `warnText` / `errorText` on raised | 9.42 / 9.52 / 7.20 | 7.00 / 7.54 / 7.24 | token | pass |
| Disabled text (exempt) | 1.69-2.42 | | pixels | exempt; the reason line under it is 6.11 dark, 6.40 light |
| Focus ring against the page | 8.52 | 5.34 | pixels | pass |
| Field edge / unselected radio / off switch | 3.92 / 3.46 / 3.92 | 3.67 / 3.17 / 3.67 | pixels | pass |
| **Selected segment** (fill against track) | **1.00 FAIL** (1 px edge 1.72) | **1.00 FAIL** (1.34) | pixels | Round 2: a 2 px accent edge on every chosen segment. Measured 8.52 dark, 5.33 light (Store), 6.52 (stage), 7.53 / 4.98 (Settings) |
| **Selected Store row** | **1.26 FAIL** | **1.13 FAIL** | pixels | Round 2: the same 2 px edge. 8.52 / 5.33 |
| **Selected tile** fill | **1.44 FAIL** | **1.22 FAIL** | pixels | Round 2: the 2 px edge (one selection look) |
| **Add console card edge** | **1.43 FAIL** | **1.24 FAIL** | pixels | Round 2: `strokeControl`. 3.92 / 3.67 |
| **Dialog ghost text** (page through the dialog) | **1.31 FAIL** | **1.25 FAIL** | pixels | Round 2: dialogs and menus opaque. No ghost left |
| **Focus vs "in use"** (ring and edge 1 px apart, same azure) | read as one outline | | pixels | Round 2: a 3 px gap, and the ring is white (dark) or near-black (light) on selected items. 13.9:1 dark, 18.5:1 light |
| Translucent, round 2 tightest | `textSecondary` on the theme track over Orbit 4.53; `textTertiary` on the sidebar over Orbit 4.56; over the Calm backdrop 4.75 / 4.77 | `textTertiary` on the sidebar over the room 4.71; `accentText` on raised 4.98 | round 2 | pass, 0 failures in 7 set/backdrop combinations × 67 pairs |

### 9.2 B Layered (Fluent-inspired)

There is one tinted base for the sidebar and toolbar and one opaque content layer for everything you read. In the
Glass and Orbit themes the backdrop shows through the chrome at 20 %. On Consoles and on the Remote Play stage, a hero
is cut out of the layer and the backdrop shows there at full strength. Selection is a neutral fill plus a 3 px accent
bar. The focus ring has two tones. Type is Figtree, already bundled. The accent is logo azure in dark and cobalt in
light.

| Token | Dark | Light |
|---|---|---|
| `backdropBase` | #121722 (still gradient + glow PNG) | #DDE3EE |
| `surfaceBase` = `surfaceChrome` (the tinted base) | #14171D | #E3E7EE |
| `surfaceContent` / `surfaceRaised` / `surfaceSunken` | #20242C / #2B3039 / #181B21 | #F4F6F9 / #FFFFFF / #EDEFF3 |
| `surfaceOverlay` / `surfaceDialog` | #2E333C / #2C3039 (opaque, 3 % noise) | #FBFBFC / #FFFFFF |
| `textPrimary` / `textSecondary` / `textTertiary` / `textDisabled` | #F3F4F7 / #C3C7D0 / #A9AEB9 / #6A6F79 | #1A1C20 / #50555F / #5E636B / #9A9EA6 |
| `accent` / `accentText` / `onAccent` | #4FC3FF / #7DD3FF / #04121F | #2E4BDB / #2E4BDB / #FFFFFF |
| `buttonPrimaryFill` / `Text` | #4FC3FF / #04121F | #2E4BDB / #FFFFFF |
| `focusRing` (2 px outside) / `focusRingInner` (1 px gap) | #F3F4F7 / #14171D | #1A1C20 / #FFFFFF |
| `selectionFill` / `selectionEdge` (3 px bar) | #323B4B / #4FC3FF | #E1E7FB / #2E4BDB |
| `ok` / `warn` / `error` | #4CD69A / #F2B544 / #FF6B78 | #0E7A52 / #8A5A12 / #C42B3C |
| `okText` / `warnText` / `errorText` | #8BE2BE / #F2CD88 / #FBA3AC | #0D614C / #6A491C / #96263B |
| `strokeControl` (field bottom stroke) | #8A8F99 | #7C818B |
| Materials | `dark`, `light`, Custom: base opaque, tinted once 85/15 from the backdrop's average. `glass` and both Orbit themes: chrome at 0.80 over the backdrop; content, raised and dialogs opaque; the hero shows the backdrop under a side scrim. Orbit runs only while a hero or the stage is visible | same |

| Pair | Dark | Light | Source | Status |
|---|---|---|---|---|
| Primary button label | 9.52 | 6.68 | pixels | pass |
| Danger solid label | 6.93 | | pixels | pass |
| `textSecondary` on content, status line | 9.05 | 7.16 | pixels | pass |
| `textTertiary` on content / raised / `selectionFill` | 6.35 / 5.71 / 5.20 | – / – / 4.66 | pixels | pass, thin in light |
| Placeholders | 4.95-5.01 | 5.69 | pixels | pass |
| Links | 7.06-8.28 | 6.12-6.68 | pixels | pass |
| Tags (etaHEN, ok, warn, info, error) | 6.26-7.26 | 6.28-9.82 | pixels | pass |
| Menu, tooltip, toast, toast Undo | 12.3, 10.6, 12.0, 7.60 | Undo 6.24 | pixels | pass |
| HUD over a white frame: `onStage` / `onStageMuted` / danger | 9.42 / 4.98 / 5.1 | | computed | pass |
| Off toggle outline / field bottom stroke | ~3.9 / 4.24 | ~3.7 / 3.91 | pixels | pass |
| Selection bar against `selectionFill` | 6.32 | 5.47 | pixels | pass |
| Focus: the gap against the accent / the ring against the page | 8.32 / > 14 | 6.68 / > 14 | pixels | pass on every fill |
| Disabled (exempt) | 2.3-2.7 | 2.48 | pixels | exempt |
| **"⋯" overflow glyph** (its only boundary) | 3.58 | **2.58 FAIL** | pixels | Round 2: a 32 px secondary button with dots in `textPrimary`. 9.9 dark, 17.06 light |
| **Pointer "reveal" light on rows** (meta text under it) | **4.30-4.50 FAIL**, selected + hovered ~3.88 | | pixels | Round 2: removed |
| Translucent, round 2 tightest | `textSecondary` on chrome at 0.80 with hover 4.87; `textTertiary` on `selectionFill` 5.07 | `textTertiary` on chrome 4.88 | round 2 | pass, 0 failures in 380 pairs |
| Over backdrops (round 2 pixels) | hero summary over Orbit 9.8, over Glass 10.27; sidebar text over Orbit 16.55 | | round 2 | pass |

### 9.3 C Orbis (the logo's own look)

The logo's galaxy is the room the app lives in. The Orbit scene sits behind calm indigo panes. Titles, the PS4/PS5
kind and the stage hero are set in Archivo SemiCondensed ExtraBold, the TV app's face. Each colour has one job:

- violet: the one button to press
- indigo with a violet edge: where you are
- azure: links, progress, the nav mark and the tab mark
- aquamarine: Ready
- amber: warn

Controls are pills. The saved name `dark` stays **Graphite**, a neutral, still look on its own neutral surfaces.

| Token | Dark (Orbit · Indigo) | Light (lavender paper) | Graphite (`dark`) |
|---|---|---|---|
| Backdrop | Orbit scene, Indigo (still frame under Motion Off) | gradient #EEEAFB → #E6E2F7 + glow | gradient #1A1D23 → #0A0B0E + one glow |
| `surfaceBase` / `surfaceChrome` (opacity) | #0B0919 / #110E26 (0.90 / 0.90) | #FFFFFF / #F3F1FB (0.92 / 0.88) | #0F1115 / #14161B |
| `surfaceContent` (opacity) / `surfaceRaised` / `surfaceSunken` | #0B0919 (0.95) / #17132F / #07060F | #FFFFFF (0.95) / #F7F5FD / #EFECF8 | #0F1115 / #191C22 / #0A0B0E |
| `surfaceOverlay` / `surfaceDialog` | #161233 (0.97) / #120F2A (1.0: a sheet that showed the page through it read as a fault) | #FCFBFF / #FFFFFF (1.0) | #1D2026 / #16181D |
| `textPrimary` / `textSecondary` / `textTertiary` / `textDisabled` | #EEF0FF / #B9BCE4 / #9C9ECD / #6E6C98 | #120E33 / #4A4675 / #5A5683 / #8783A9 | #EDEFF3 / #B5BBC6 / #9AA1AE / #737985 |
| `accent` = `accentText` (azure, links and progress) | #5AD7FF | #3D5CF0 (text #3248C1) | as dark |
| `buttonPrimaryFill` / `Text` (violet) | #9C86FF / #0B0919 | #5532D6 / #FFFFFF | as dark |
| `focusRing` (2 px, 2 px gap) | #F2F4FF | #120E33 | as dark |
| `selectionFill` / `selectionEdge` | #2A2160 / #B3A1FF | #E8E2FF / #5532D6 | #262A3A / #B3A1FF |
| `ok` / `warn` / `error` | #4ADBA0 / #F5B83D / #FF7F8D | #0E7A52 / #8A5A12 / #C42B3C | as dark |
| `okText` / `warnText` / `errorText` | #94E4CB / #F2D194 / #F7B2C0 | #0F5F4A / #6C471A / #98243A | as dark |
| `strokeControl` | #8A86C0 | #747099 | #8A909C |
| Glass (`glass`) | the dark set over the room recoloured in the logo's colours (a proposal), chrome 0.84, content 0.90 | | |

| Pair | Dark | Light | Source | Status |
|---|---|---|---|---|
| `textPrimary` on content | 17.37 | 18.48 | token | pass |
| Page summary / status line | 10.50 / 10.60 | 8.59 | pixels | pass |
| Card hint (tertiary on a hovered card) | 5.81 | **5.60** (lowest text) | pixels | pass |
| Search placeholder | 7.86 | 5.65 | pixels | pass |
| "Try again" / "Change" links | 8.95 / 8.48 | 6.31 / 5.91 | pixels | pass |
| "Ready" on selection / "Not responding" | 9.57 / 8.58 | 6.08 / – | pixels | pass |
| Primary (violet) label | 6.80 | 7.46 | pixels | pass |
| Warn tag / ok tag | 9.90 / 9.73 | 6.84 / 6.39 | pixels | pass |
| Mono tertiary (sizes, paths) | 6.99 | 6.09 | pixels | pass |
| Stage texts over the Orbit still; HUD "End the session" | 10.21-13.38; 9.78 | | pixels | pass |
| Focus ring, both sides | ~15 or more | ~15 or more | pixels | pass |
| Switch on / off track | 6.80 / 5.34 | 7.46 / 3.74 | pixels | pass |
| Progress fill against track | 8.21 | 4.18 | pixels | pass (the value is also written) |
| Theme switcher icons / HUD icons | 10.92 / 14.98 | 7.43 | pixels | pass |
| **Disabled label on its old fill** (exempt, but below the designer's claimed 2.54) | 1.97 | 2.38 | pixels | Exempt, but fixed in round 2: disabled buttons have no fill. 3.03 dark, 3.07 light, 3.20 Graphite; "Copy to Sala PS4" 3.64 / 3.32; its reason line 5.81 / 5.63 |
| Round 2 tightest | `strokeControl` on content 5.33; `textTertiary` on selection 5.51; Graphite `textTertiary` on a hovered card 5.39; Glass `strokeControl` 5.32; stage `onStageMuted` 5.77 | `strokeControl` on sunken 3.47; progress on track 3.96 | round 2 | pass, 0 failures in 427 pairs |

The critic found no failing pair in C, even in round 1 (`aa_pass: true`).

### 9.4 Not measured yet

- A real screen reader.
- Windows, and a GPU run of the icon smoke test (every ctest GUI test runs on the software renderer).
- The 150 % scale on a real screen. It is captured (`ORBISLINK_SHOTS_SCALE=1.5`, Orbit · Indigo, every screen) and the
  layout report runs at 1366x768 at 150 %, but not on a physical display.
- A user's own background picture: the veil is not raised from the picture's brightest tone. The translucent panes
  are checked over any backdrop instead (section 10.2), so text stays at AA over a white picture too.

Custom colours are no longer unmeasured: `design_contrast` runs `Theme.apply()` with five hostile sets in all five
themes (section 10.2).

## 10. As implemented: the five themes

Every theme is drawn in the Orbis style. The saved names keep their meaning: an install on `dark` opens on Graphite,
now cool instead of warm, and no saved value is migrated. The values below are `qml/orbislink/Tokens.mjs` as shipped
(`resolve()` merges the shared tokens, the dark or light set, and the graphite or glass overrides). A number in
brackets is the opacity a pane is drawn at over the backdrop. No blur is used anywhere, so the software renderer
draws the same panes at the same opacity; it only holds the Orbit scene to the Reduced rate.

### 10.1 Token values

| Token | Graphite (`dark`) | Glass | Light | Orbit · Graphite | Orbit · Indigo |
|---|---|---|---|---|---|
| Backdrop | graphite-still | room | paper | orbit-graphite | orbit-indigo |
| `backdropBase` | `#0A0B0E` | `#06050D` | `#ECE9F8` | `#0A0B0E` | `#06050D` |
| `surfaceBase` (opacity) | `#0F1115` (0.9) | `#0B0919` (0.9) | `#FFFFFF` (0.92) | `#0F1115` (0.9) | `#0B0919` (0.9) |
| `surfaceChrome` (opacity) | `#14161B` (0.9) | `#110E26` (0.84) | `#F3F1FB` (0.88) | `#14161B` (0.9) | `#110E26` (0.9) |
| `surfaceContent` (opacity) | `#0F1115` (0.95) | `#0B0919` (0.9) | `#FFFFFF` (0.95) | `#0F1115` (0.95) | `#0B0919` (0.95) |
| `surfaceRaised` | `#191C22` | `#17132F` | `#F7F5FD` | `#191C22` | `#17132F` |
| `surfaceSunken` | `#0A0B0E` | `#07060F` | `#EFECF8` | `#0A0B0E` | `#07060F` |
| `surfaceOverlay` (opacity) | `#1D2026` (0.97) | `#161233` (0.97) | `#FCFBFF` (0.97) | `#1D2026` (0.97) | `#161233` (0.97) |
| `surfaceDialog` (opacity) | `#16181D` (1) | `#120F2A` (1) | `#FFFFFF` (1) | `#16181D` (1) | `#120F2A` (1) |
| `textPrimary` | `#EDEFF3` | `#EEF0FF` | `#120E33` | `#EDEFF3` | `#EEF0FF` |
| `textSecondary` | `#B5BBC6` | `#B9BCE4` | `#4A4675` | `#B5BBC6` | `#B9BCE4` |
| `textTertiary` | `#9AA1AE` | `#9C9ECD` | `#5A5683` | `#9AA1AE` | `#9C9ECD` |
| `textDisabled` | `#737985` | `#6E6C98` | `#8783A9` | `#737985` | `#6E6C98` |
| `accent` | `#5AD7FF` | `#5AD7FF` | `#3D5CF0` | `#5AD7FF` | `#5AD7FF` |
| `accentText` | `#5AD7FF` | `#5AD7FF` | `#3248C1` | `#5AD7FF` | `#5AD7FF` |
| `buttonPrimaryFill` | `#9C86FF` | `#9C86FF` | `#5532D6` | `#9C86FF` | `#9C86FF` |
| `buttonPrimaryText` | `#0B0919` | `#0B0919` | `#FFFFFF` | `#0B0919` | `#0B0919` |
| `buttonSecondaryFill` | `#23272E` | `#221C45` | `#FFFFFF` | `#23272E` | `#221C45` |
| `focusRing` | `#F2F4FF` | `#F2F4FF` | `#120E33` | `#F2F4FF` | `#F2F4FF` |
| `selectionFill` | `#262A3A` | `#2A2160` | `#E8E2FF` | `#262A3A` | `#2A2160` |
| `selectionEdge` | `#B3A1FF` | `#B3A1FF` | `#5532D6` | `#B3A1FF` | `#B3A1FF` |
| `ok` | `#4ADBA0` | `#4ADBA0` | `#0E7A52` | `#4ADBA0` | `#4ADBA0` |
| `warn` | `#F5B83D` | `#F5B83D` | `#8A5A12` | `#F5B83D` | `#F5B83D` |
| `error` | `#FF7F8D` | `#FF7F8D` | `#C42B3C` | `#FF7F8D` | `#FF7F8D` |
| `okText` | `#94E4CB` | `#94E4CB` | `#0F5F4A` | `#94E4CB` | `#94E4CB` |
| `warnText` | `#F2D194` | `#F2D194` | `#6C471A` | `#F2D194` | `#F2D194` |
| `errorText` | `#F7B2C0` | `#F7B2C0` | `#98243A` | `#F7B2C0` | `#F7B2C0` |
| `strokeControl` | `#8A909C` | `#8A86C0` | `#747099` | `#8A909C` | `#8A86C0` |
| `tagText` | `#DCE0E8` | `#DEDEF6` | `#2E2A57` | `#DCE0E8` | `#DEDEF6` |

Shared by all five (section 4.3, C column, with Figtree in every role):

- Radii: tag and control pill; row 10, card 18, pane 24, dialog 24, window 30.
- Spacing: 4 px grid, `pagePadding` 32, `groupGap` 28, `dialogPadding` 24, `cardPadding` 16, `cardGap` 16.
- Sizes: `controlHeight` 36, large 44, `chipHeight` 28, `tagHeight` 24, `rowHeight` 40 (two lines 56),
  `menuRowHeight` 36, `navItemHeight` 40, `sideNavWidth` 232 (folded 72), `toolbarHeight` 56.
- Icons: 14, 16, 18, 24, 40 at stroke 1.75. Focus: 2 px ring, 2 px gap. Selection mark 3 px.
- Type: `typeTitle` 700 32/36, `typeConsoleKind` 700 28/30, `typeHeading` 700 20/26, `typeCardTitle` 700 17/22,
  `typeBody` 14/20, `typeLabel` 600 14/20, `typeChip` 600 13/18, `typeCaption` 12/16, `typeMono` 13/18.
- Motion: `fast` 120, `normal` 200, `slow` 320 ms, ease (0.2, 0, 0, 1), press scale 0.98 under Full only.

Backdrops: Graphite a still graphite picture; Glass the room recoloured in the logo's colours; Light lavender paper;
the two Orbit themes the Orbit scene in graphite or indigo (its still frame under Motion Off, 15 fps under Reduced).

### 10.2 Contrast as tested

`ctest -R design_contrast` (`scripts/check-contrast.py`) checks 102 pairs per theme from the tokens above: every
text level on every surface, the state words on their tints and on every surface, button labels on their rest, hover
and pressed fills, tags, the selected row, strokes, the focus ring and the progress fill. A translucent pane is
checked at both ends, over a black and over a white backdrop pixel, so the result holds over the Orbit scene, the
room, the paper and a picture of one's own. With `--gui` it also runs the app's `Theme.apply()` with five hostile
custom-colour sets (white text on a white panel, a black accent, a yellow warning, a red background, all eight keys)
in all five themes: 30 themes, every pair at WCAG 2.2 AA, 0 failures.

| Pair (minimum) | Graphite (`dark`) | Glass | Light | Orbit · Graphite | Orbit · Indigo |
|---|---|---|---|---|---|
| textPrimary on content (4.5) | 14.68 | 13.84 | 16.54 | 14.68 | 15.82 |
| textSecondary on chrome (4.5) | 7.11 | 6.47 | 5.91 | 7.11 | 7.92 |
| textTertiary on selection (4.5) | 5.48 | 5.51 | 5.42 | 5.48 | 5.51 |
| accentText on raised (4.5) | 10.24 | 10.76 | 6.86 | 10.24 | 10.76 |
| buttonPrimaryText on buttonPrimaryFill (4.5) | 6.81 | 6.81 | 7.46 | 6.81 | 6.81 |
| buttonSecondaryText on buttonSecondaryFill (4.5) | 13.23 | 14.05 | 18.48 | 13.23 | 14.05 |
| buttonDangerSolidText on its fill (4.5) | 7.77 | 7.77 | 5.59 | 7.77 | 7.77 |
| okText on okFill (4.5) | 8.18 | 8.82 | 5.98 | 8.18 | 8.82 |
| warnText on warnFill (4.5) | 8.26 | 8.88 | 6.45 | 8.26 | 8.88 |
| errorText on errorFill (4.5) | 7.50 | 7.95 | 6.10 | 7.50 | 7.95 |
| tagText on tagFill (4.5) | 10.31 | 11.04 | 10.87 | 10.31 | 11.04 |
| selectionText on selection (4.5) | 12.37 | 12.49 | 14.74 | 12.37 | 12.49 |
| strokeControl on raised (3) | 5.32 | 5.34 | 4.30 | 5.32 | 5.34 |
| strokeControl on sunken (3) | 6.14 | 6.00 | 3.99 | 6.14 | 6.00 |
| focusRing on selection (3) | 12.99 | 12.90 | 14.74 | 12.99 | 12.90 |
| selectionEdge on raised (3) | 7.69 | 8.08 | 6.91 | 7.69 | 8.08 |
| progressFill on sunken (3) | 11.81 | 12.09 | 4.52 | 11.81 | 12.09 |
| textDisabled on raised (2.5) | 3.90 | 3.64 | 3.32 | 3.90 | 3.64 |
| onStageMuted on hudFill over white (4.5) | 6.02 | 6.02 | 6.02 | 6.02 | 6.02 |

Closest to its minimum, per theme: Graphite and Orbit · Graphite `textDisabled` on a secondary button 3.43 (needs 3;
the lowest text is `textTertiary` on the chrome, 5.28); Glass `textTertiary` on the chrome 4.65; Light `textTertiary`
on the chrome 4.63; Orbit · Indigo `textDisabled` on a secondary button 3.23 (lowest text: a pressed primary button's
label, 5.45).

The same themes are checked on the screen by the GUI self-tests, all on the software renderer:
`gui_layout_<en|pt>_<theme>` (containment, overlap, anything drawn over a control, controls cut by a page or list
they cannot be scrolled into, cut text, one height per control size, whole-pixel edges, cards in a row sharing
height; at 900x480, 1280x800, 1440x900 and 1920x1080, with `gui_layout_scaled_*` at 150 % and `gui_layout_live_*`
against consoles that answer, see [tests/README.md](../../tests/README.md)), `gui_focus_<en|pt>_<theme>` (a keyboard round with a visible ring) and
`gui_theme_cycle_<theme>` (the five themes switched live under Motion Full, Reduced and Off, no QML warning). The
final capture matrix (five themes in English at 1280x800; Orbit · Indigo and Light in pt-PT; Orbit · Indigo at
1920x1080 and at 150 %) wrote a layout report beside every picture; see [BEFORE_AFTER.md](BEFORE_AFTER.md).

## 11. Looks of their own: Tactical, Ember and Bloom

Three optional themes ([`THEMES.md`](THEMES.md) has what the apps share of them) change more than colours. They are data too: a set in `TOKENS` and a line in `THEMES`
(`Tokens.mjs`); no screen asks for one by name.

| Token | What it does | The first five | Tactical | Ember, Bloom |
|---|---|---|---|---|
| `cornerShare` | A control's corner as a share of its height: `Theme.corner(height)` | 0.5 (a pill) | 0 (square) | 0.5 |
| `strokeWidth`, `controlStroke` | `Theme.hairline` and a button's outline, in px | 1, 1 | 1.5, 2 | 1, 1 |
| `typeSet` | What a type role changes: weight, size, spacing, capitals | none | condensed capitals | a serif for the large roles |
| `accentLabels` | The names of groups in the accent | no | yes | yes |
| `solidChoice` | The chosen segment filled as the primary is | no | yes | no |
| `marks` | The signs beside the pages' names (`MARKS`, `SignText.qml`) and outlined tags | no | yes | no |
| `caution` | The caution band over a dialog (`CautionBand.qml`) | none | amber | none |
| `scene` | The scene drawn with letters (`SceneSlot.qml`, `AsciiScene.qml`) | none | none | `bonfire`, `bloom` |
| `glowPicture` | The glow under the card in use | the theme's shade's | amber | amber, rose |

Rules for the three: what is round by nature (a dot, a disc, a spinner) stays round; the signs are never the only name; the
scene has a place of its own, never behind text and never with Remote Play on the stage; nothing flashes. Contrast,
layout, focus and the live switch are checked for them by the same tests as for the others.
