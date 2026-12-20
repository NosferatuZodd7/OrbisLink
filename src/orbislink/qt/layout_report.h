// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QStringList>

QT_BEGIN_NAMESPACE
class QQmlApplicationEngine;
class QQuickItem;
class QQuickWindow;
QT_END_NAMESPACE

namespace orbislink::layoutreport {

// Walks the items under `root` (the window's content, or only its overlay
// while a dialog is open) and returns one line per fault, in scene
// coordinates:
//   contain  a control (button, field, combo, tag, tab, segmented, switch)
//            crosses its card or plate, inset by 4 px (a dialog: by 16 px)
//   window   a control past the window's edge
//   overlap  two visible sibling controls drawn over each other
//   cut      a visible text cut with "…" that has no tooltip (ElideText
//            and texts with their own tooltip are fine)
//   size     a control at a height its size does not have (28/36/44,
//            fields 28/36, tags 20/24, tabs 36)
//   row      cards side by side (same top) with different heights
//   snap     at scale 1, a control or card not on a whole pixel (blurred edges)
// Items scrolled out of a clipping view are skipped. Empty: clean.
QStringList check(QQuickWindow *window, QQuickItem *root = nullptr);

// --layout-report <file>: the same lines for the window as it is, written
// next to a screenshot ("clean" when there is nothing to say).
bool write(QQuickWindow *window, const QString &path);

// --selftest-layout <pages>: opens each page in turn (home, games, store,
// payloads, saves, trophies, settings, settings:N for its section N (0-6),
// diagnostics, confirm (the Store's removal question); comma separated;
// "size=910x560" resizes the window for the pages after it) and prints
// "Layout <page> <WxH>: clean" or "...: N fault(s)" and the lines. Returns
// the number of faults.
int run(QQmlApplicationEngine &engine, const QStringList &pages);

} // namespace orbislink::layoutreport
