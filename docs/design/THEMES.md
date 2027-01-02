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
| Shape | Square, every part of it. One line for a frame, two for what is chosen | Rounded, as the app's own (8, 12, 16) | as Ember |
| Names | Condensed letters; the name of a place or a group in amber capitals | The name of a place in a serif; the rest as the app's own | as Ember |
| Buttons | Square, outlined in amber; the primary one filled | The app's own, in the theme's colours | as Ember |
| Behind | A faint field of hexagons | Charcoal with the fire's light in a corner | The same with the rose's |
| Its own | Caution band over a dialog that warns; a sign for each page | The bonfire | The rose |

## The rules

They are what keeps every page looking like the same theme. Each is one decision for the whole app, in a token or a
shared part: no page decides again.

1. **The older themes do not move.** What changes does so only in these three: pictures of the others, before and after,
   show no different pixel.
2. **Shape.** In Tactical everything is square: cards, buttons, badges, step numbers, switches, keys, bars, dots. Only
   the logo, a disc's artwork, a controller's drawing, a spinner and a progress ring are round. Ember and Bloom keep the
   app's own shapes.
3. **Titles in Tactical.** A place (a page, a section of the settings): amber capitals, the largest. A group: amber
   capitals, small. A thing (a dialog, an empty page, a console, a card): cream, as it is written. There are no titles
   in cream capitals.
4. **Capitals in Tactical** are for the app's own short words: page titles, group labels, tabs, buttons, filters, tags.
   Never for a sentence, the navigation, a menu, a list, the label of a field beside it, a unit (KB/s, 720p), the name
   of a product (GoldHEN; a page of its own has it as a title), nor anything a person, a game or a file brought.
5. **The serif in Ember and Bloom** names a place: a page, a section, a dialog, an empty page, the kind of a console.
   Cards, rows, labels, buttons and groups stay in the app's own font.
6. **Two lines in Tactical.** One line (1 px) for every frame, field and button; two only for what is chosen or in use.
   Bright amber on a page's or a dialog's buttons; dim amber on the small ones, the fields and the frames; dimmer still
   when it cannot be used.
7. **A frame means it can be pressed or typed in.** A tag is a fact: a fill at its own width, without an edge. Only a
   state (good, warning, error) has one, and only in Tactical.
8. **What is chosen looks the same everywhere.** One of a few: filled with amber and dark letters in Tactical; a tinted
   fill and an edge of two lines in Ember and Bloom. In a list: a tinted fill and a bar at the start. Under the mouse, a
   pale wash, never the accent. Off is grey, never the accent.
9. **Each colour has one job.** Accent: the main action, what is chosen, the name of a group, a link, progress. Green:
   ready or finished. Yellow: a warning. Red: an error, or deleting. Blue or lilac: the icon of a piece of information.
   A jailbreak, a platform, a version and a count are neutral or in the accent, never in the colour of a state.
10. **One main button** for a page or a dialog; what stands beside it is quieter.
11. **Messages and menus are calm.** The words in the normal ink; the tone only in the icon, the edge and a faint fill.
    Menus let nothing through. There is one scroll bar, in the theme's tone. A divider is on the edge between two rows.
12. **The scene has a place of its own,** at least 200 px high, with a gap to what is beside it, and is gone before every
    edge. Never under another page, over what could not be read, in a list, or near Remote Play. A picture drawn for
    another theme (the stage Remote Play starts on, the discs) takes this theme's colours.
13. **What is copied or compared is in the monospaced font:** addresses, identifiers, paths, sizes, ports, file names.
14. **The light that follows a game's sound** (`SoundLight.qml`) is behind the panes, never over the picture, in the
    theme's two fill colours; in Tactical it is the lines of the field that light up, and with a picture of one's own the
    two colours. It follows the sound in 0.4 s up and 1.25 s down. That alone does not keep it from flashing: it is within
    the limit because little of it shows between the panes, so wider gaps are to be measured again. Gone with reduced motion, in full
    screen or in the background; muted, it fades. It moves only with the game's pictures: no frame is made for it alone.

On a TV and on the phone page the same rules hold with each app's own sizes. Focus is the theme's ring outside the item,
and is never drawn as what is chosen is.

## Colours

`#AARRGGBB` where there are eight digits. Every text pair holds WCAG 2.2 AA on its surface (`scripts/check-contrast.py`).

| Role | Tactical | Ember | Bloom |
|---|---|---|---|
| Background | `#060405` | `#0B0A09` | `#0B090B` |
| Surface (card) | `#0F0809` | `#181614` | `#181417` |
| Surface, above (menu) | `#12090A` | `#211E1B` | `#201A1E` |
| Surface, secondary (button) | `#0B0607` | `#2A2622` | `#282126` |
| Surface, sunken (field) | `#060405` | `#0D0B0A` | `#0C0A0C` |
| Text | `#F4E8DC` | `#E8E2D8` | `#EFE4E8` |
| Text, secondary | `#B9ADA3` | `#AAA39A` | `#B3A4AB` |
| Accent | `#F08724` | `#FF9B38` | `#F2789F` |
| Accent as text | `#F59A3E` | `#F0A457` | `#F48FB0` |
| Primary button, and its text | `#F08724`, `#060405` | `#D88A32`, `#160C04` | `#E8729A`, `#1D060E` |
| Chosen: fill, edge | `#2B1607`, `#F08724` | `#291E14`, `#D88A32` | `#2B1720`, `#E0668E` |
| **Focus ring** | `#FFF3E4` | `#FFD9A0` | `#FFD3E1` |
| Under the mouse | `#0FF4E8DC` | `#12FFD9A0` | `#12FFD3E1` |
| Edge of a card | `#73F08724` | `#26E9BD72` | `#26F2B8CB` |
| Edge of a field (and of a small button, in Tactical) | `#B86A22` | `#85766A` | `#96768A` |
| Divider | `#3DF08724` | `#21E9BD72` | `#21F2B8CB` |
| Good | `#5EE39B` | `#7DBB87` | `#7FBF88` |
| Warning | `#F2C230` | `#E6CB5A` | `#E6CB5A` |
| Error, and as text | `#F0382E`, `#FF7A70` | `#DE7466`, `#EDA79B` | `#F0564A`, `#FF9A8F` |
| Delete button, and its text | `#E3352B`, `#0A0102` | `#C2402B`, `#FFF4F0` | `#C73A24`, `#FFF4F0` |
| Information | `#4C96FF` | `#8FA9BC` | `#A5A3D2` |
| Jailbreak's padlock | `#C2B5A8` | `#C9BBA6` | `#CDB6C0` |
| A tag's fill | `#24F08724` | `#14FFE9C8` | `#14FFD9E4` |

## Type

All under the SIL Open Font License 1.1, cut to what is used by `scripts/make-theme-fonts.py`; the files and their
licences are in `third-party/theme-fonts`. An app ships the licence of each font it ships.

| | Tactical | Ember, Bloom |
|---|---|---|
| Page titles | Barlow Condensed Bold, capitals, 36 px, +1.3 px | EB Garamond SemiBold, 37 px |
| Dialogs, empty pages | Barlow Condensed Bold, 24 px, +0.5 px | EB Garamond SemiBold, 26 px |
| Groups, buttons, tabs, tags | Barlow Condensed SemiBold and Bold, capitals, 14 px, +0.8 px (groups +1.1 px) | the app's own |
| Text | Barlow Condensed Medium, 16 px where the others have 14 | the app's own |
| Numbers, addresses | Share Tech Mono | the app's own |
| Signs | Shippori Mincho B1, only the signs below | none |

Capitals are drawn, never written: the text stays as it is for a screen reader and for translation. What a person wrote
(a console's name, a file) never goes to capitals.

**Tactical's signs**, in the secondary text, at 78 % of their width, never the only name of anything and skipped by a
screen reader. They stand beside a page's title, as tall as its letters, and at the end of each page's row in the
navigation, after any state or count; nowhere else: consoles 端末, games 遊戯, store 配給, saves 記録庫, trophies 勲章, payloads
装填, ShadowMount 接続, NOVA 新星, transfers 転送, settings 設定, log 診断, warning 警告.

**Tactical's caution band:** stripes of 45°, `#EAA626` and the background, 8 px high across the top of a dialog
that warns, deletes or writes over something. The others have a line of 2 px in the accent. It does not move.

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
  pages that are empty (the TV and the phone page may also use one that loads). Never over or under Remote Play, a video,
  another page or a list, nor where something failed.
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
