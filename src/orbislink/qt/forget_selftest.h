// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QtGlobal>

QT_BEGIN_NAMESPACE
class QQmlApplicationEngine;
QT_END_NAMESPACE

namespace orbislink::forgetselftest {

// Forgets a console from its card in the window as built (--selftest-forget)
// and prints one line a step, which tests/CMakeLists.txt checks: the trash
// arms the card; the armed button hides the card at once and keeps the
// console saved; the notice's Undo brings the card back; forgotten again,
// the console leaves the list when the notice goes.
void run(QQmlApplicationEngine &engine);

} // namespace orbislink::forgetselftest
