# OrbisLink (PC): the three redesign directions

**The owner chose C, Orbis; it is implemented. A and B were not implemented** and the app has no style selector.
A and B stay documented here as explored, not shipped. What shipped, the real app in the five themes against the
app before the redesign, is in [BEFORE_AFTER.md](BEFORE_AFTER.md); the five themes' values and their tested
contrast are in [DESIGN_SYSTEM_PC.md](DESIGN_SYSTEM_PC.md) section 10.

This page is the gallery that led to the choice, kept as the record. For each direction it shows:

- the idea
- before/after for the six key screens
- the light theme and the component sheet
- the critic's verdict and the issues still open
- how it maps to QML

It ends with a comparison, a recommendation and the decisions the owner must make. The shared rules and every token
value, with measured contrast, are in [DESIGN_SYSTEM_PC.md](DESIGN_SYSTEM_PC.md).

How the pictures were made:

- **Before**: a capture of today's app in the default theme (Graphite, the saved name `dark`), English, 1280x800,
  scale 1, made with `scripts/screenshots.sh`.
- **After**: the direction's mockup in its dark set, same size. Mockups are HTML rendered to PNG, with example data
  only and abstract art.
- The HTML sources and the full sets (pt-PT, 1920x1080, 150 %, Glass and Orbit, empty and error states) are kept
  outside the repository with the design work. Only these sheets are committed, in [`directions/`](directions/).
- The pairs are the same in all three directions:

| Screen | Before | Note |
|---|---|---|
| Consoles | `06-remote-play` (dashboard, two consoles, idle) | |
| Games | `70-library-place` (the console library place) | |
| Homebrew store | `17-store` | The capture machine had no internet, so today's store shows its read error. The after shows the catalogue |
| Payloads | `18-payloads-ps5` | |
| Settings | `92-settings-personalisation` (Appearance) | |
| Remote Play | `50-session` (today's session stage) | Today there is no launch view. The after shows the new launch view and the in-session bar |

About the critic's verdicts: an independent critic reviewed each direction's first round and measured contrast on the
PNG pixels. Each designer then made a second round that answers the critic point by point. The verdicts below are the
round-1 verdicts. **Round 2 has not been reviewed again.** Its numbers are the designer's own measurements.

---

## 1. A Calm (macOS-inspired)

**Idea.** A translucent frame around solid content.

- A still, pre-baked blue-hour backdrop shows through the source-list sidebar and an 8 px frame. Its azure, aquamarine,
  indigo and violet glows come from the logo.
- Everything you read or act on sits on one near-opaque rounded pane, which holds the toolbar, the page and the
  status line.
- Menus and dialogs are fully opaque.
- Titles are Inter Display. The one accent is the logo azure.
- Round 2 added three things:
  - **One selection look:** a fill plus a 2 px accent edge, on every selected item.
  - **A separate focus ring:** white or near-black, set 3 px outside that edge.
  - **More presence on the dashboard:** the console in use is a wide hero card with a baked logo-colour glow, Play,
    Quality… and Files (FTP), and a Services panel.

| | |
|---|---|
| Consoles | ![Calm, Consoles](directions/calm-01-consoles.png) |
| Games | ![Calm, Games](directions/calm-02-games.png) |
| Homebrew store | ![Calm, Store](directions/calm-03-store.png) |
| Payloads | ![Calm, Payloads](directions/calm-04-payloads.png) |
| Settings | ![Calm, Settings](directions/calm-05-settings.png) |
| Remote Play | ![Calm, Remote Play](directions/calm-06-remote-play.png) |

Light: ![Calm, light overview](directions/calm-light-overview.png)

Components: ![Calm, components](directions/calm-components.png)

**Also drawn:**

- pt-PT (Consoles, Games, Store, Payloads, Settings, Connecting)
- Glass, Orbit · Graphite and Orbit · Indigo, from the app's own `Orbit.mjs` still frame
- the flat software form
- 1920x1080 with the docked transfers pane, and 150 %
- the empty dashboard at 1280 and 1920
- Forget with its Undo toast
- Games with the console off, and the captures read error (en, pt-PT light)
- the catalogue error (en, pt-PT), About, Remote Play Connecting, and "not streaming this screen"

41 mockups in all.

**Click counts:**

- Forget a console: 2, as today ("⋯" → Forget this console, then a 5 s Undo toast; Delete on a focused card does the
  same).
- Change quality, then play: 3 at 1280 px (Quality… → 720p → Play) and 2 from 1600 px, where the quality is inline.
  Today it takes 6.

**Critic, round 1: needs work; AA fail.**

- Selection was colour alone: the chosen segment measured 1.00:1 against its track.
- Dialogs were see-through, with ghost text at 1.25-1.31.
- Focus and "in use" merged into one outline.
- The materials were nearly invisible (10/255 from the flat form).
- The dashboard was 40 % empty.
- Forget took 3 clicks.
- One gesture had two meanings.
- pt-PT, 1920, 150 % and the states were not drawn.

Round 2 answers all 12 points. Its contrast re-check gives 0 failures in 7 set/backdrop combinations × 67 pairs
(DESIGN_SYSTEM_PC.md section 9.1).

**Still open after round 2:**

- **Not drawn:** Payloads with the console off, the Payloads Library tab and Send dialog, the Store no-jailbreak
  banner, the empty "On this PC" tab, the Games loading skeleton in context, ShadowMountPlus.
- **Shadows:** the 9-slice shadow PNGs are not made yet.
- **150 % on a 1080p screen:** the dashboard just fits 720 logical px, so with a taskbar the page scrolls.
- **Copying risk, low to moderate:** the Settings dialog (a source list, thumbnail theme cards, grouped inset rows
  with switches on the right) still reads like macOS System Settings as a pattern.
- **Icons:** about 25 more Lucide icons go through `Icon.qml`'s Shape path. No new Shape type, but more exposure to
  the Qt 6.4 crash; pre-rasterising is worth considering.
- **Needs the owner's OK:** bundling Inter and Inter Display (new `third-party/inter/` and a notices entry). Without
  it, Figtree takes every role.
- **Assets:** the two baked backdrops are about 0.9 MB each in qrc.
- **User pictures:** the rule that raises the veil over a bright user picture is not built.

**QML mapping, in short:**

- **Backdrop and veils:** the backdrop is an `Image` of a baked PNG (no radial gradient). "Vibrancy" is two
  full-window `Rectangle` veils (base 0.25, chrome 0.50); under software both are opaque.
- **Content pane:** a `Rectangle` at 0.94 with radius 14 and a lit top hairline.
- **Shadows:** `BorderImage` 9-slices.
- **Focus:** `FocusRing.qml` kept, 2 px ring with a 3 px gap, switching to `focusRingOnSelection` on selected items.
  Inside clipped views it is drawn inside the delegate.
- **Hero glow:** an RGBA `Image` with transparent edges, so it needs no rounded clip.
- **New components:** `Card`, `ListRow`, `SegmentedControl`, `StateView`, `Banner`, `Toast`, `RemotePlayLaunch` (in
  `StreamArea.qml`), `ActivityCard`.
- **Games:** `GameDialog` becomes a 300 px inspector inside the page, which is real work in `GamesView` and
  `ShelfView`.
- **Settings:** stays a dialog (840x680), with About as one of its pages. Changes apply at once (owner question Q8).

---

## 2. B Layered (Fluent-inspired)

**Idea.** Crisp and efficient.

- One tinted base for the sidebar and toolbar, one opaque content layer for everything you read, and one window onto
  the backdrop where it earns its place.
- In Glass and both Orbit themes, the chrome is the base at 0.80, so the room or the scene shows at 20 % around the
  page.
- On Consoles and on the Remote Play stage, a hero is cut out of the layer. The backdrop shows there at full strength
  under a side scrim.
- Orbit runs only while a hero or the stage is visible. Elsewhere it holds its frame at 0 fps.
- Selection is a neutral fill plus a 3 px accent bar: leading in vertical lists, bottom in horizontal sets. The focus
  ring has two tones.
- Type is Figtree, already bundled. JetBrains Mono is only for what is copied or compared.
- There is one console switcher in the whole app (the toolbar chip), and exactly one primary per view.

| | |
|---|---|
| Consoles | ![Layered, Consoles](directions/fluent-01-consoles.png) |
| Games | ![Layered, Games](directions/fluent-02-games.png) |
| Homebrew store | ![Layered, Store](directions/fluent-03-store.png) |
| Payloads | ![Layered, Payloads](directions/fluent-04-payloads.png) |
| Settings | ![Layered, Settings](directions/fluent-05-settings.png) |
| Remote Play | ![Layered, Remote Play](directions/fluent-06-remote-play.png) |

Light: ![Layered, light overview](directions/fluent-light-overview.png)

Components: ![Layered, components](directions/fluent-components.png)

**Also drawn:**

- pt-PT (Consoles, Payloads, Settings)
- Glass, Orbit · Graphite, Orbit · Indigo and Custom
- 150 %, with a 1 device px hairline
- the empty dashboard at 1280 and 1920, and 1920 with the transfers pane docked
- state boards for Games, Store, Payloads and Remote Play: multi-select, loading, console off, unreadable place,
  captures failed, install under way, no jailbroken console, catalogue error in pt-PT, Library tab, Send and Delete
  dialogs, Connecting, rest-mode confirm, not streaming
- Appearance in full, About, and the Remote Play session at real size

31 mockups in all, several of them boards of states. Software render: 0 differing pixels from the GPU render of
Orbit · Indigo.

**Click counts:**

- Forget a console: 2, as today ("⋯" → Forget this console, then Undo; or Delete).
- Change quality, then play: 3, starting from the hero's "720p · 60 fps ›" button.
- Store: a split primary, "Install on Quarto PS5", with a chevron for the other consoles.

**Critic, round 1: needs work; AA fail.**

- It is a real redesign, but it reads as a generic admin dashboard: the surface levels were 1.045-1.11:1 apart, and
  translucency was invisible at 8 %.
- Orbit was paid for at full cost while barely visible.
- The pointer "reveal" light took meta text to 4.30:1 and is a Windows 10 signature.
- In light, the "⋯" glyph was 2.58:1.
- Two console switchers.
- Cut titles and download counts.
- Settings content was missing (Colours, Saved looks, Tips, Advanced).
- Annotations were left inside the product UI.
- The "Mica" naming.

Round 2:

- Surfaces step 1.15-1.17 apart.
- The chrome is at 0.80 and the hero is a hole.
- The reveal light and the "Mica" name are gone.
- "⋯" is a 32 px secondary button, measured 17.06:1 in light.
- Shadows are generated.
- Settings is complete.

Its re-check gives 0 failures in 380 pairs (DESIGN_SYSTEM_PC.md section 9.2).

**Still open after round 2:**

- **Settings becomes a page** in the main window. That means refactoring the 1,989-line `SettingsDialog.qml`, the
  largest code cost of any direction.
- **Copying risk, low to medium:** the sliding leading bar in the sidebar, the Settings page with grouped setting
  cards and search at the top right, the white outer focus ring and the Undo toast together read close to Windows 11
  NavigationView and the Settings app.
- **Empty space:** at 1280 the idle Remote Play stage still leaves a large empty area (visible on the sheet).
- **Two "Add console" buttons** on the empty Consoles page: the card and the toolbar slot. The designer kept both on
  purpose.
- **Stale sheet:** `components.png` still shows a page-level "Quarto PS5 ⌄" picker in the sizes row, which the
  screens dropped.
- **pt-PT strings** the designer wrote need the owner's review (console card, ⋯ menu, Store error, Payloads folders,
  Appearance hints).
- **User pictures:** they need a small C++ `brightest` tone before the 0.80 chrome is safe over them.

**QML mapping, in short:**

- **Base:** one `Rectangle` filling the window. `Theme.paletteFrom` mixes it 85/15 with the backdrop's average once.
- **Content layer:** a `Rectangle` with radius 8 whose three outer corners are clipped by the window (negative
  margins), so no per-corner radii are needed.
- **Hero:** a transparent `Item` in a `Column`, with a horizontal `Gradient` scrim.
- **Selection bar:** one `Rectangle` per list that follows `currentItem` with `Behavior`.
- **Focus:** two bordered `Rectangle`s.
- **Overlays:** opaque, with a tiled noise `Image` at 0.03 and the e2 9-slice shadow. The shadow PNGs exist
  (e1/e2/e3, dark and light).
- **Hairline:** `max(1, floor(dpr)) / dpr`.
- **Fonts and effects:** no new font, no MultiEffect, `ShaderEffect`, Qt5Compat or new Shape.

---

## 3. C Orbis (the logo's own look)

**Idea.** The logo's galaxy is the room the app lives in.

- The Orbit scene (Indigo, from the real `Orbit.mjs`) sits behind calm indigo panes. Content is 0.95 opaque and chrome
  0.90. Every card is solid, and anything floating is opaque.
- Archivo SemiCondensed ExtraBold, the TV app's face, sets the titles, the PS4/PS5 kind and the stage hero. Figtree
  carries the work and JetBrains Mono the values.
- Each colour has one job:
  - violet: the one button to press
  - indigo with a violet edge: where you are
  - azure: links, progress and the tab mark
  - aquamarine: Ready
  - amber: warn
- Everything is a pill.
- Tabs are text with a sliding azure mark; pills only filter. There is one breadcrumb pattern.
- The saved name `dark` stays the neutral, still **Graphite** look, so nobody's look changes by accident.

| | |
|---|---|
| Consoles | ![Orbis, Consoles](directions/orbis-01-consoles.png) |
| Games | ![Orbis, Games](directions/orbis-02-games.png) |
| Homebrew store | ![Orbis, Store](directions/orbis-03-store.png) |
| Payloads | ![Orbis, Payloads](directions/orbis-04-payloads.png) |
| Settings | ![Orbis, Settings](directions/orbis-05-settings.png) |
| Remote Play | ![Orbis, Remote Play](directions/orbis-06-remote-play.png) |

Light: ![Orbis, light overview](directions/orbis-light-overview.png)

Components: ![Orbis, components](directions/orbis-components.png)

**Also drawn:**

- pt-PT (Consoles, Payloads, Settings, the catalogue error)
- the flat form, Glass over the recoloured room, and Graphite
- the empty dashboard at 1280 and 1920
- 1920 with the transfers pane docked (Consoles and Games), and 1280 with it floating
- Games loading, console off, captures error, and text at 130 %
- Store catalogue error and "On this PC" empty
- Payloads Library, its error and the Send dialog
- Settings → Consoles, and About
- Remote Play Connecting, "not streaming" with the sidebar's "Remote Play · live", and the rest-mode confirm

41 mockups in all.

**Click counts:**

- Forget a console: 2 by mouse, as today. The trash arms into "Forget Sala PS4?" in the same place, then an Undo
  toast follows. This is the two-step pattern `ConsoleManager.qml` already uses.
- Change quality, then play: 3 (Change › → 720p → Play).
- Make another console the one in use: 1. A card's body means only that.

**Critic, round 1: needs work; AA pass.** The critic measured every text pair at ≥ 4.5:1 and every UI pair at
≥ 3:1. The issues were about layout and coverage:

- Portuguese was cut in the TV tip card.
- Tabs looked like filters.
- An enabled "Copy to Sala PS4" while that console was offline.
- Many states not drawn, the transfers pane first among them.
- The Games header wrapped.
- Forget took 3 clicks.
- The card body had two meanings.
- Two primaries on the component sheet.
- Mixed breadcrumbs.
- Icon-only toggles in the session bar.
- Settings controls shown that do nothing in the current theme.
- Lists cut hard, with no fade.
- Graphite quietly dropped.
- Disabled text at 1.97-2.38.
- Faint scene shapes behind text.
- The method for rounded clipping not named.

Round 2 answers all 19 points. Its re-check gives 0 failures in 427 pairs over four sets plus the stage
(DESIGN_SYSTEM_PC.md section 9.3).

**Still open after round 2:**

- **Needs the owner's OK:** bundling Archivo SemiCondensed ExtraBold (new `third-party/archivo/` and an OFL notice).
  Without it, Figtree Bold takes the titles and some of the TV kinship is lost.
- **Shipping the recoloured room picture** for Glass (`room-orbis`, a proposal) is the owner's call.
- **Icon smoke test:** run on Qt 6.4.2 under software only. The machine had no OpenGL, so the GPU path is untested.
- **Text at 130 %** was simulated by scaling font sizes in CSS. 150 % scale was not drawn.
- **Small states not drawn:**
  - the Store install's other step words
  - the no-jailbreak banner (on the sheet only)
  - the empty Games place
  - Payloads with the console off
  - Account IDs
- **Copying risk, low:** the floating inset sidebar, the pill toolbar band and the lavender light mode echo the
  macOS 26 shell as principles. The Orbit scene and the indigo/violet identity keep it its own.

**QML mapping, in short:**

- **Orbit:** `OrbitBackground.qml` as today. Default palette Indigo; starts at Reduced under software; still frame at
  Motion Off or while the window is inactive.
- **Panes:** alpha `Rectangle`s, with a lit top line drawn as a bordered Rectangle clipped to its top.
- **Shadows and the in-use glow:** 9-slice `BorderImage`s.
- **Pills:** `radius: height / 2`.
- **New components:** `TabBar` (a Row of delegates plus one sliding mark) and `SegmentedControl`.
- **Rounded clipping:**
  - the stage still: a Canvas with a rounded `ctx.clip()`, painted once
  - the theme previews: PNGs with rounded corners
  - the live video: a 9-slice frame laid over its corners
- **Transfers pane:** docks at ≥ 1440 px. Below that it floats, opaque, with `elevation2`, and the page does not
  reflow.
- **Games:** the inspector is 330 px inside the page and turns back into `GameDialog` below 900 px of page width.
- **Settings:** stays a dialog, with a Background group that follows the theme.
- **Fonts and effects:** no MultiEffect, Qt5Compat, shaders or new Shape.

---

## 4. Comparison

| | A Calm | B Layered | C Orbis |
|---|---|---|---|
| Spirit | macOS: translucent frame, solid content, soft corners | Windows 11: tinted base, layers, crisp 4/8 px corners | The logo and the TV app: Orbit, indigo, pills, bold titles |
| Default look (`dark`) | Calm greys over a blue-hour backdrop | Graphite with a still azure glow | **Graphite kept**, neutral and still; Orbit · Indigo is the reference look |
| Translucency | Sidebar and frame over a still backdrop; content 0.94 | Chrome 0.80 in Glass and Orbit; the hero is a hole; everything else opaque | Content 0.95, chrome 0.90; the scene shows in the gaps and the sidebar |
| Brand presence | Medium (a logo-colour glow on the hero card) | Medium (hero over the backdrop) | High, close to the TV app |
| Fonts | Inter + Inter Display (**new**) | Figtree (bundled) | Figtree + Archivo (**new**, from the TV app) |
| Selection / focus | Fill + 2 px edge / accent ring, white on selected items, 3 px gap | Fill + 3 px bar / two-tone ring | Fill + violet edge / near-white ring, 2 px gap |
| Settings | Dialog | **A page** (large refactor) | Dialog |
| Forget a console (today 2) | 2, Undo toast | 2, Undo toast | 2, arms in place + Undo |
| Quality, then play (today 6) | 3 (2 from 1600 px) | 3 | 3 |
| Mockups | 41 | 31 (several are state boards) | 41 |
| AA, round 1 (critic, pixels) | **Fail**: selection 1.00, dialog ghost 1.25-1.31, Add-card edge 1.24-1.43 | **Fail**: light "⋯" 2.58; reveal light 4.30 | **Pass** (lowest text 5.60 light) |
| AA, round 2 (designer) | 0 failures / 469 checks | 0 / 380 | 0 / 427 |
| Qt 6.4 + software | Buildable. Risks: Inter files, 0.9 MB backdrops, the inspector rework, icons through the Shape path | Most buildable: all opaque, shadows already made, no new font. Cost: Settings as a page | Buildable: rounded clip method named, icon test run under software. Risks: Archivo, Orbit CPU (starts Reduced in software), GPU icon test not run |
| Copying risk (critic) | Low-moderate (Settings ≈ System Settings pattern) | Low-medium (NavigationView + Settings page pattern) | Low (macOS 26 shell as a principle) |

## 5. Recommendation

**C Orbis**, taking two things from B.

Why C:

- **AA:** it is the only direction that passed AA on the pixels in the critic's first round. Its second round fixed
  the layout and coverage points without touching colour.
- **Brand:** it carries the brand the owner already approved in the TV app, which is the owner's own quality
  reference: the Orbit scene, the Archivo titles, and PS4/PS5 set large as the card title.
- **Neutral look kept:** it keeps Graphite as the saved `dark` look, so no install changes look unless the owner
  decides it should.
- **Coverage:** it draws the most of the hard cases. The transfers pane docks or floats without reflow, text at
  130 % fits, every Remote Play state is drawn, and so is About.
- **Cost:** Settings stays a dialog, which avoids B's largest refactor.

From B, take two things:

- the generated 9-slice shadow PNGs and the hairline rule `max(1, floor(dpr)) / dpr` for crisp strokes at 150 %
- B's rule for Orbit: animate only where the scene is really seen (in C, the Remote Play stage), and hold the frame
  elsewhere. In C the scene shows only faintly behind 0.90 chrome and in 12 px gaps, so a held frame there looks
  almost the same and saves the 98-136 % CPU that Orbit costs under software. This is a choice for the owner: the
  moving sidebar is part of C's character.

Before any code, draw C at 150 % and make the five missing small states.

If the owner wants the result to feel closer to a Windows 11 app and wants no new font, **B** is the safe second
choice. It is the easiest to build, but it is the furthest from the TV app. If the owner wants the most macOS-like
calm, A is complete enough to build, but it needs Inter and carries the System Settings resemblance.

## 6. Decisions for the owner

What became of each, after the implementation (phase 3):

1. **Which direction**: C, Orbis, with B's baked shadows and Orbit rule. A and B were not implemented.
2. **Default look (Q4)**: not changed. Existing and new installs keep `dark` (now a cool Orbis graphite) until the
   owner decides; no saved choice is migrated.
3. **New fonts**: none. Only the bundled Figtree and JetBrains Mono; Archivo was not added.
4. **Forget a console**: the Undo pattern, 2 clicks (arm in place, then Undo on the notice for 5 s; NAV-06).
5. **Settings applies at once (Q8)**: not done; Settings keeps Cancel and Save.
6. **Accent presets shared with the TV app (Q10)**: not done.
7. **Red-line wording**: still open. The autoloader line and RED-01 wait for the owner's wording.
8. **Glossary (TYP-03)**: still open for "Account IDs (PSN)" in the Settings sidebar.
9. **pt-PT strings**: the strings the screens use went into the `.ts` files as "tu"; an owner's read is still
   welcome.
10. **Assets shipped**: C's room recoloured in the logo's colours (Glass), a still graphite (Graphite), lavender
    paper (Light), the shadow PNGs and the theme thumbnails.

The questions as they were asked:

1. **Which direction**: A, B or C. The recommendation above is C, with B's shadows and Orbit rule.
2. **The default look and existing installs (Q4).** Either migrate existing installs that are on `dark` **once** to
   the new default, or give the new default **only to new installs**. The recommendation is only new installs: in C,
   `dark` stays Graphite, and the new default (Orbit · Indigo, if chosen) is offered on first run and in the sidebar
   switcher. A one-time migration would change someone's chosen look without asking.
3. **New fonts:** Inter and Inter Display (A), or Archivo SemiCondensed ExtraBold (C). Either means a new folder
   under `third-party/`, a line in `THIRD_PARTY_NOTICES.md` and in About's notices. B needs none.
4. **Forget a console.** NAV-06 asked for a confirm, which would make it 3 clicks. All three directions keep it at 2:
   A and B with an Undo toast, C by arming in place and then an Undo toast. Accept the Undo pattern, or accept 3
   clicks.
5. **Settings applies at once (Q8)**, without Save. Save would stay only where fields are validated (address and
   ports).
6. **Accent presets shared with the TV app (Q10).**
7. **Red-line wording:** the Payloads autoloader description says "starts after the exploit"
   (`PayloadsView.qml:140`). Mockups use reworded lines; the app text needs the owner's wording. The exploit entry
   itself (RED-01, open question 3) is also still open.
8. **Glossary (TYP-03):** "Account IDs (PSN)" in the pt-PT Settings sidebar, against "IDs de conta (PSN)". The pt-PT
   interface uses "Account ID" in dozens of strings.
9. **pt-PT strings written for the mockups** need the owner's review before they go into the `.ts` files.
10. **Assets to ship:**
    - A: two baked backdrops of about 0.9 MB each
    - C: the room picture recoloured in the logo's colours for Glass
    - B: its shadow PNGs, which are small
