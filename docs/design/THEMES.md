# Tactical, Ember and Bloom: one look in every app

What OrbisLink (Windows, Linux), OrbisLink TV and the phone page share of the three optional themes. Each app puts it
into its own theme system; no code has to be shared except, where it can be used, the scenes' (`src/orbislink/ascii`).
On the PC the values live in `qml/orbislink/Tokens.mjs`, which wins if this page ever differs.

**They are options.** The themes each app already had stay as they are, and stay the default. The choice is kept, and a
saved name an app does not know is its default theme. Saved names: `tactical`, `ember`, `bloom`.

## What each one is

| | Tactical | Ember | Bloom |
|---|---|---|---|
| Idea | A control room: amber lines on black | Dark-fantasy warmth: charcoal by a bonfire | Ember's shapes at night, by a rose |
| Shape | Square. Frames of 1.5, outlines of 2 | Rounded, as the app's own (8, 12, 16) | as Ember |
| Names | Condensed capitals, page titles in amber | Page titles in a serif; the rest as the app's own | as Ember |
| Buttons | Square, outlined in amber; the primary one filled | The app's own, in the theme's colours | as Ember |
| Behind | A faint field of hexagons | Charcoal with the fire's light in a corner | The same with the rose's |
| Its own | Caution band over dialogs; a sign beside each page's name | The bonfire | The rose |

## Colours

`#AARRGGBB` where there are eight digits. Every text pair holds WCAG 2.2 AA on its surface (`scripts/check-contrast.py`).

| Role | Tactical | Ember | Bloom |
|---|---|---|---|
| Background | `#060405` | `#090A0C` | `#0B090B` |
| Surface (card) | `#0F0809` | `#151619` | `#181417` |
| Surface, above (menu) | `#12090A` | `#1D1E22` | `#201A1E` |
| Surface, secondary (button, field) | `#0B0607` | `#24252A` | `#282126` |
| Text | `#F4E8DC` | `#E8E2D8` | `#EFE4E8` |
| Text, secondary | `#B9ADA3` | `#AAA39A` | `#B3A4AB` |
| Accent | `#F08724` | `#FF9B38` | `#F2789F` |
| Accent as text | `#F59A3E` | `#F0A457` | `#F48FB0` |
| Primary button, and its text | `#F08724`, `#060405` | `#D88A32`, `#160C04` | `#E8729A`, `#1D060E` |
| Chosen: fill, edge | `#241206`, `#F08724` | `#291E14`, `#D88A32` | `#2B1720`, `#E0668E` |
| **Focus ring** | `#FFF3E4` | `#FFD9A0` | `#FFD3E1` |
| Edge of a card | `#73F08724` | `#26E9BD72` | `#26F2B8CB` |
| Divider | `#3DF08724` | `#21E9BD72` | `#21F2B8CB` |
| Good | `#5EE39B` | `#7DBB87` | `#7FBF88` |
| Warning | `#F2C230` | `#E9BD72` | `#E6BE7A` |
| Error, and as text | `#F0382E`, `#FF7A70` | `#DE7466`, `#EDA79B` | `#E37A62`, `#F0AC9A` |
| Information | `#4C96FF` | `#8FA9BC` | `#A5A3D2` |

## Type

All under the SIL Open Font License 1.1, cut to what is used by `scripts/make-theme-fonts.py`; the files and their
licences are in `third-party/theme-fonts`. An app ships the licence of each font it ships.

| | Tactical | Ember, Bloom |
|---|---|---|
| Page titles | Barlow Condensed Bold, capitals, +1.3 px | EB Garamond SemiBold |
| Names, labels, buttons | Barlow Condensed SemiBold and Bold, capitals, +0.8 px | the app's own |
| Text | Barlow Condensed Medium, 16 px where the others have 14 | the app's own |
| Numbers, addresses | Share Tech Mono | the app's own |
| Signs | Shippori Mincho B1, only the signs below | none |

Capitals are drawn, never written: the text stays as it is for a screen reader and for translation. What a person wrote
(a console's name, a file) never goes to capitals.

**Tactical's signs**, in the accent or the secondary text, at 78 % of their width, never the only name of anything and
skipped by a screen reader: consoles 端末, games 遊戯, store 配給, saves 記録庫, trophies 勲章, payloads 装填,
ShadowMount 接続, NOVA 新星, transfers 転送, settings 設定, log 診断, warning 警告.

**Tactical's caution band:** stripes of 45°, `#EAA626` and the background, 8 px high across the top of a dialog. It
does not move.

## On a TV

- Focus is the theme's ring, 3 dp, outside the item, with the scale the app already uses; the chosen item that is not
  in focus keeps only its edge. In Tactical the ring is square.
- Ember and Bloom may let the focused card's glow breathe once when focus arrives (200 ms); nothing repeats.
- Type keeps the app's TV sizes: only family, weight, spacing and capitals come from here.

## The scenes

`src/orbislink/ascii` is C++17 with no dependency. `makeScene("bonfire")` or `"bloom"`; `resize(columns, rows, aspect)`
once per size; then `draw(seconds, look, cells)` fills **the caller's own block** of `columns * rows` cells and allocates
nothing. `paint()` turns cells into premultiplied pixels with letters drawn beforehand by the app (95 of them, white on
nothing, in its monospaced font). A scene is a function of the second alone, so a picture may be skipped at any time.

- **Where:** the home page, in a place of its own beside the cards or behind them where nothing is read through it; and
  pages that are empty (the TV and the phone page may also use one that loads). Never over or under Remote Play, a video, or a list.
- **Nothing to read:** the scene is a drawing. It takes no focus, no click, and a screen reader skips it.
- **When it stops:** Remote Play on, app or window not in front, page not showing it, reduced motion (then one still
  picture, `stillSecond(name)`), or turned off by the person.
- **Never on the thread that draws the app.** One picture at a time; the next is not asked for before the last is shown.

| Ceiling | PC | TV | Phone page |
|---|---|---|---|
| Letters | what fits at 9 px | 96 × 54 | 48 × 40 |
| Pictures a second | 60 | 30 (Bloom 24) | 20 |
| Time for one (`draw` + `paint`) | half of its interval | a third of its interval | a third of its interval |
| When over it, or a third of them not shown in time, for 40 pictures | 30, then 20, then letters 1.4 times larger | 20, then 12, then the still picture | the still picture |

One picture on the development PC, one core: bonfire 96 × 54, 0.3 + 0.3 ms; bloom 96 × 54, 1.1 + 0.3 ms. A slow TV's
core takes about ten times as long: to be measured there, and the ceiling lowered if it needs it.

**What the person sets** (kept): the scene shown or not; sparks or loose letters (50, 100, 170 %); glow (same steps);
speed (same steps); lighter drawing (20 pictures a second, letters 1.4 times larger).

**Another scene** is one class and one line in `kScenes` (`ascii_scene.cpp`); the tests run over every scene there. A
theme names its scene in one token.

## What stays out

Names, logos, emblems, characters, music or pictures of any game, film or series. The starting points were the look of
old instrument panels and a fire by a sword; everything here is drawn by this project's own code. Nothing flashes more
than three times a second.
