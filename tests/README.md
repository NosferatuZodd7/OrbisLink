# Tests

`ctest --test-dir build` runs everything: the unit tests (`test_*`), the
integration test against the fake console (`tools/mock-console`), and, in a
build with the window (`orbislink-gui`), the window's self-tests offscreen
(`gui_*`, `design_*`, `qml_checks`, `translations_complete`), and
configures of the project with a stable release's version, which must refuse
the testing-only options (`stable_refuses_*`).

## Layout

The layout check (`src/orbislink/qt/layout_report.h`) walks the window and
fails on a control past its card or the window, covered by anything that is
not part of it (a pane, a popup that is no menu, modal dialog or
list of the control that opened it, another card, a picture, a fill of 60 %
or more over the whole window, a text's letters), cut by a page or list it cannot
be scrolled into, on text cut short, elided to under three letters or cut
by its box, card, button or the window, on an odd control height, on cards of
unequal height in a row and on edges between pixels. A control is one of
the Styled controls or any item a user clicks (accessible role Button,
CheckBox, RadioButton, PageTab or ListItem, or Tab focus with a click
handler). Every list or page that scrolls is measured to its end, down and
sideways. A notice (Toast) that comes up by timing is left out of the
measure, in the ctests and beside the captures (whether the picture caught it
or not); `toast` in the list of pages shows one on purpose and measures the
page under it, and `toast:long` a long one; neither may reach the transfers pane.

| Test | What |
|---|---|
| `gui_layout_rules` | each rule fires on a broken fixture and stays quiet on a correct one |
| `gui_layout_<en\|pt>_<theme>` | the pages, each also under a notice, Settings' sections and two dialogs, with consoles that never answer (the built-in stores off) |
| `gui_layout_live_<en\|pt>_<theme>` | the pages, each also under a notice, and Settings' sections with consoles that answer (`with-mock-consoles.py`: FTP and the installer) and the Store with a catalog (`tools/mock-console/mock_store.py`, the built-in stores off), with the transfers pane closed and open |
| `gui_layout_pane_<en\|pt>_<theme>` | every surface of the transfers pane in one run: the files (listed, picked, filtered, downloading, empty, loading, failed), their menus and dialogs, the queue in each state, the column left when the pane closes, the installer and the FTP gone (`kPaneSurfaces` in `layout_report.cpp`; `with-mock-consoles.py --pane`) |
| `gui_layout_pages_<en\|pt>_<theme>` | Games, the converter, Captures, the Store, Payloads, Saves, Trophies and ShadowMountPlus: each state, menu and dialog, with nothing yet and then with the made-up libraries of `layout_pages_data.py` (`with-mock-consoles.py --pages`) |
| `gui_layout_pane_scaled_<en\|pt>_<theme>` | the same at 1280x800 and a real 150 % |
| `gui_layout_scaled_<en\|pt>_<theme>` | 1280x800 at a real 150 % (`QT_SCALE_FACTOR=1.5`) |
| `gui_layout_store_error_<en\|pt>` | the Store when its catalog cannot be read (a refusing proxy on this machine) |
| `gui_layout_no_outbound` | with the settings of the runs whose consoles never answer, every page asks the internet for nothing (`no-outbound.py`) |
| `design_layout_reports_*` | the reader of the reports beside the captures |

`-DORBISLINK_LAYOUT_MATRIX=full` (the default) runs the five themes at
900x480 (the window's minimum), 1280x800, 1440x900 and 1920x1080, plus the
150 % runs, in English and Portuguese. `subset` runs dark and light at
1280x800 and 900x480 in both languages, without the 150 % runs. CI
(`.github/workflows/ci.yml`, job linux-nova) runs `full` on pushes to beta
and by hand (Run workflow), `subset` on every other push and on pull
requests.

`scripts/screenshots.sh` with `ORBISLINK_SHOTS_LAYOUT=1` (set in CI) writes
`NAME.layout.txt` beside each capture and fails the run on any fault
(`scripts/check-layout-reports.py`).

