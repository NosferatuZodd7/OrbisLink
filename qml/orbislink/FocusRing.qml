// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Keyboard focus on a control drawn by hand (a sidebar item, a card, a
// chip): the ring the buttons draw, a little outside the shape it is put in.
// A pill by default; set radius to the shape's radius + gap otherwise.
import QtQuick

Rectangle {
    property real gap: 3

    anchors.fill: parent
    anchors.margins: -gap
    radius: height / 2
    color: "transparent"
    border.width: 2
    border.color: Theme.alpha(Theme.accent, 0.6)
}
