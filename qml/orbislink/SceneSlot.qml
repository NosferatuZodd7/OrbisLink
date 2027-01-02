// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A place for the theme's scene: empty in a theme without one, when it is
// set aside in Settings, while `wanted` is false, or with Remote Play on (a
// page may be open over the picture).
import QtQuick

Loader {
    property bool wanted: true
    active: wanted && visible && !window.anyStreaming && Theme.scene.length > 0 && app.scene !== undefined && app.scene.shown
    source: "AsciiScene.qml"
}
