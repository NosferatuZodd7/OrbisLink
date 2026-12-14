// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QtGlobal>

QT_BEGIN_NAMESPACE
class QQmlApplicationEngine;
QT_END_NAMESPACE

namespace orbislink::siblingtipselftest {

// Drives the card about OrbisLink TV in the window as built
// (--selftest-sibling-tip) and prints one line a step, which
// tests/CMakeLists.txt checks: shown or hidden; the click opens the details;
// the releases button asks for the exact URL (caught here, no browser
// opens); "Don't show again" hides it and saves that; the switch in
// Settings brings it back; the "×" hides it again.
void run(QQmlApplicationEngine &engine);

} // namespace orbislink::siblingtipselftest
