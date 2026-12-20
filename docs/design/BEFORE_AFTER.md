# OrbisLink (PC): before and after the Orbis redesign

The owner chose direction C, Orbis ([DIRECTIONS_PC.md](DIRECTIONS_PC.md)), and it is what the app now draws in all
five themes. Directions A and B were explored and not shipped; there is no style setting. This page shows the real
app, not mockups: the same six key screens before the redesign and after it, then the light theme and the five themes
side by side. The values behind them, and their tested contrast, are in
[DESIGN_SYSTEM_PC.md](DESIGN_SYSTEM_PC.md) section 10.

How the pictures were made:

- **Before**: the app before the redesign, in the default theme (then called Dark, saved name `dark`), English,
  1280x800, scale 1, captured with `scripts/screenshots.sh`.
- **After**: the redesigned app, built from this branch, in the same default theme, captured with the same script
  at the same size. The default did not change: the same saved theme `dark`, now called Graphite and a cool grey
  instead of a warm one.
- Example data only: "Sala PS4", "Quarto PS5", addresses in 192.0.2.x, "… de Exemplo" titles. The capture runs
  with no network, so nothing real can appear.
- Only these sheets are committed, in [`before-after/`](before-after/). Each holds pictures with only the critical
  PNG chunks (no text or time chunks).

## The six key screens

| Screen | Capture | What changed |
|---|---|---|
| [Consoles](before-after/01-consoles.png) | `06-remote-play` | The default theme turns from warm to cool grey. The console in use is the one card with a violet button. Forget arms in place, then offers Undo. |
| [Games](before-after/02-games.png) | `70-library-place` | The console's library: one header pattern, tiles on one grid, the inspector beside them, one selection look. |
| [Homebrew store](before-after/03-store.png) | `17-store` | Before, the store could not be read on the capture network. After, an example store's catalogue; the stores that could not be read carry a warning tag. |
| [Payloads](before-after/04-payloads.png) | `18-payloads-ps5` | Each folder is one card. Each payload is one row with its switch, its size and one labelled Run. |
| [Settings · Appearance](before-after/05-settings.png) | `92-settings-personalisation` | Dark is now called Graphite and stays the default. Each theme says what it is; the saved names do not change. |
| [Remote Play](before-after/06-remote-play.png) | `50-session` | The stage stays dark in every theme. The session bar is grouped and ends with End the session. |

![Consoles, before and after](before-after/01-consoles.png)

![Games, before and after](before-after/02-games.png)

![Homebrew store, before and after](before-after/03-store.png)

![Payloads, before and after](before-after/04-payloads.png)

![Settings, before and after](before-after/05-settings.png)

![Remote Play, before and after](before-after/06-remote-play.png)

## Light

The same six screens in the light theme (saved name `light`), English, 1280x800.

![The six screens in Light](before-after/07-light-overview.png)

## The five themes

Consoles and the console's library in each theme: Graphite (`dark`), Glass (`glass`), Light (`light`),
Orbit · Graphite (`orbit-graphite`) and Orbit · Indigo (`orbit-indigo`). One set of shapes, sizes and spacing; only
the colours and the backdrop change.

![The five themes](before-after/08-five-themes.png)

## The full set that was checked

Every screen the capture script knows (about 100 per set: each page, dialog, menu, empty state and error state) was
captured from this branch, with the script's layout report on, in this matrix:

| Theme | Language | Size | Scale |
|---|---|---|---|
| Graphite, Glass, Light, Orbit · Graphite, Orbit · Indigo | English | 1280x800 | 1 |
| Orbit · Indigo, Light | Portuguese (Portugal) | 1280x800 | 1 |
| Orbit · Indigo | English | 1920x1080 | 1 |
| Orbit · Indigo | English | 1280x800 | 1.5 |

The layout report found nothing in any of them: no control outside its card, no text cut by its box, nothing off
the window. Every Light and Orbit · Indigo picture was also looked at, and a sample of the others. Text that ends in
an ellipsis is long by design and shows whole in its tooltip (the store's note, for one). The full set is kept
outside the repository with the design work; the README pictures in [`docs/images/`](../images/) are the default
theme, made the way CI makes them.

Not measured here: a screen reader, a real 150 % screen (the 1.5 set is captured, not seen on hardware), and the
Windows build on a real GPU. See [DESIGN_SYSTEM_PC.md](DESIGN_SYSTEM_PC.md) section 9.4.
