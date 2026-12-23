// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QStringList>

QT_BEGIN_NAMESPACE
class QQmlApplicationEngine;
class QQmlEngine;
class QQuickItem;
class QQuickWindow;
QT_END_NAMESPACE

namespace orbislink::layoutreport {

// Walks the items under `root` (the window's content, or only its overlay
// while a dialog is open) and returns one line per fault, in scene
// coordinates:
//   contain  a control (button, field, combo, tag, tab, segmented, switch)
//            crosses its card or plate, inset by 4 px (a dialog: by 16 px);
//            any other item a user clicks (by its accessible role Button,
//            CheckBox, RadioButton, PageTab or ListItem, or Tab focus with a
//            click handler: rail items, pills, rows) must not cross it
//   window   a control, or a text's letters, past the window's edge
//   overlap  two visible sibling controls drawn over each other
//   cover    anything else drawn over a control: another control, a card,
//            a plate (a floating pane), a popup, a filled rectangle, a
//            picture or a fill over the whole window that is not part of
//            it; or a text's letters on a control, either drawn first. Fine
//            over it: a scrim under 60 %, the drop overlay, a menu, a
//            tooltip, a modal dialog with its dimming, and a popup whose
//            parent is the control that opens it (a combo's list)
//   clip     a control or a text cut by a clipping container (a page, a
//            list's side) that cannot be scrolled to show it whole
//   cut      a visible text cut with "…" that has no tooltip (ElideText
//            and texts with their own tooltip are fine), elided to under
//            three letters (tooltip or not), or whose letters run past its
//            own clip, its card, its own button or the window
//   size     a control at a height its size does not have (28/36/44,
//            fields 28/36, tags 20/24, tabs 36)
//   row      cards side by side (same top) with different heights
//   snap     at scale 1, a control or card not on a whole pixel (blurred edges)
// An item out of a list or page's view that scrolling there would show is
// not a fault: each view smaller than its content is scrolled down, then
// sideways, a view at a time and measured again, then put back. Inside a container
// folded to nothing it is hidden on purpose. The window's own notice (its
// Toast "toast") comes and goes by timing: left out, unless `withNotice`.
// Empty: clean.
QStringList check(QQuickWindow *window, QQuickItem *root = nullptr, bool withNotice = false);

// --layout-report <file>: the same lines for the window as it is, written
// next to a screenshot ("clean" when there is nothing to say).
bool write(QQuickWindow *window, const QString &path);

// --selftest-layout <pages>: opens each page in turn (home, games, store,
// payloads, saves, trophies, settings, settings:N for its section N (0-6),
// diagnostics, confirm (the Store's removal question); comma separated;
// "size=910x560" resizes the window for the pages after it, "pane=on" and
// "pane=off" open and close the transfers pane for them; "toast" shows one
// of the app's notices over the page before it, named "<page>+toast", and
// says only what that adds, and whether it is over the transfers pane;
// "toast:long" the same with a long notice) and prints
// "Layout <page> <WxH>: clean" or "...: N fault(s)" and the lines, then
// "Layout: every page measured". A fault listed in the file named by
// ORBISLINK_LAYOUT_KNOWN_FAULTS (tests/layout-known-faults.txt) is printed
// as known and not counted. Returns the number of faults.
int run(QQmlApplicationEngine &engine, const QStringList &pages);

// --selftest-layout-rules: each rule against a deliberately broken fixture
// (it must fire) and a correct one (it must stay quiet). Prints one line per
// rule and "Layout rules: all hold"; returns the number that failed.
int selfTestRules(QQmlEngine &engine);

} // namespace orbislink::layoutreport
