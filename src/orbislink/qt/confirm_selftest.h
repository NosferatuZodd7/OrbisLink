// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QtGlobal>

QT_BEGIN_NAMESPACE
class QQmlApplicationEngine;
QT_END_NAMESPACE

namespace orbislink::confirmselftest {

// Drives the Store's removal question (ConfirmDialog) in the window as built
// (--selftest-confirm) and prints one line a step, which tests/CMakeLists.txt
// checks: it opens with the focus on Cancel, Esc closes it with nothing
// confirmed, Confirm confirms exactly once, and a consent box keeps the
// confirm button off until it is ticked. Then a payload of this PC: the
// warning shows for every file name, and none keeps it from being sent; and
// the library's question before a tool's first download opens.
void run(QQmlApplicationEngine &engine);

} // namespace orbislink::confirmselftest
