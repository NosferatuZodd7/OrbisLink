// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Orbit's soft filter: a low blur of the scene laid back over it, which hides
// the hard polygon edges and adds a halo of light. The prototype lays a
// quarter-size copy at 0.3 and adds another at 0.22; MultiEffect only blends
// normally, so the added light is approximated by a little brightness.
// Loaded by OrbitBackground.qml where QtQuick.Effects exists (Qt 6.5+).
import QtQuick
import QtQuick.Effects

MultiEffect {
    blurEnabled: true
    blur: 0.4
    blurMax: 24
    brightness: 0.12
    opacity: 0.3
}
