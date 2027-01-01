// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Keyboard focus on a control drawn by hand (a sidebar item, a card, a
// chip): the one ring every control draws, 2 px in Theme.focusRing (at least
// 3:1 on every surface), `gap` outside the shape it is put in. A pill by
// default; set radius to the shape's radius + gap otherwise. Shown only for
// keyboard focus: callers bind `visible` to activeFocus or visualFocus.
import QtQuick

Rectangle {
    property real gap: Theme.focusGap

    anchors.fill: parent
    anchors.margins: -gap
    radius: Theme.corner(height)
    color: "transparent"
    border.width: Theme.focusWidth
    border.color: Theme.focusRing
}
