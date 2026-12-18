// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QtGlobal>

QT_BEGIN_NAMESPACE
class QQmlApplicationEngine;
QT_END_NAMESPACE

namespace orbislink {
class ShadowMountController;
}

namespace orbislink::shadowmountselftest {

// Drives ShadowMountPlus's page in the window as built
// (--selftest-shadowmount) against a made-up PS5 on 127.0.0.1, and prints
// one line a step, which tests/CMakeLists.txt checks: the page finds it and
// shows the network warning, a game name holding an <img> fetches nothing,
// and Uninstall sends nothing after Esc and exactly one request after Confirm.
void run(QQmlApplicationEngine &engine, ShadowMountController &controller);

} // namespace orbislink::shadowmountselftest
