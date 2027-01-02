// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The state of a service or of NOVA as a small disc in the state's colour that
// carries the state's shape, so it reads without the colour: a check, dots
// while checking, an exclamation mark (it was there and does not answer), a
// cross, a dash. The same one in the toolbar, the sidebar and NOVA's page.
import QtQuick

Rectangle {
    id: mark
    property string state_: "unknown"

    implicitWidth: Theme.iconControl
    implicitHeight: implicitWidth
    radius: Theme.corner(width)
    color: state_ === "available" ? Theme.okFill
         : state_ === "checking" || state_ === "silent" ? Theme.warnFill
         : state_ === "unavailable" ? Theme.errorFill
         : Theme.tagFill
    Icon {
        visible: mark.state_ !== "checking" && mark.state_ !== "silent"
        anchors.centerIn: parent
        name: mark.state_ === "available" ? "check" : mark.state_ === "unavailable" ? "close" : "minus"
        size: Math.round(mark.width * 0.625)
        color: Theme.stateColor(mark.state_)
    }
    // Drawn on whole pixels: at this size an icon's dots come out uneven, and its exclamation mark has a circle of its own.
    Repeater {
        model: mark.state_ === "checking" ? 3 : 0
        Rectangle {
            required property int index
            x: mark.width / 2 - 1 + (index - 1) * 4
            y: mark.height / 2 - 1
            width: 2
            height: 2
            radius: Theme.corner(width)
            color: Theme.stateColor(mark.state_)
        }
    }
    Repeater {
        model: mark.state_ === "silent" ? 2 : 0
        Rectangle {
            required property int index
            x: mark.width / 2 - 1
            y: mark.height / 2 + (index === 0 ? -4 : 2)
            width: 2
            height: index === 0 ? 5 : 2
            radius: index * Theme.corner(width)
            color: Theme.stateColor(mark.state_)
        }
    }
}
