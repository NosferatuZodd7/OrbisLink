// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QtGlobal>

QT_BEGIN_NAMESPACE
class QQmlApplicationEngine;
QT_END_NAMESPACE

namespace orbislink::designselftest {

// --selftest-focus: the keyboard alone, in the window as built. Tab goes
// round the window without a trap and reaches every sidebar item and every
// console card, each showing its focus ring; F6 moves to another pane;
// Settings opened from the keyboard is reached section by section in its
// rail; the log dialog keeps Tab inside it; and Esc closes both and gives
// the focus back to the item that opened them. One line a step, which
// tests/CMakeLists.txt checks; returns the number of faults.
int focus(QQmlApplicationEngine &engine);

// --selftest-themes: the five themes switched at runtime, each under
// Motion Full, Reduced and Off, with Settings, the log dialog and the
// console menu opened and closed in each; under Off the Orbit scene draws
// no frame. Prints "Themes: N switched, ...";
// QML warnings are caught by the test's FAIL_REGULAR_EXPRESSION.
int themes(QQmlApplicationEngine &engine);

} // namespace orbislink::designselftest
