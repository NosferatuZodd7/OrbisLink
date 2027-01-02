// SPDX-License-Identifier: AGPL-3.0-or-later
//
// An on/off setting, drawn as a switch: the label on the left, the switch
// on the right. Off, the track is an outline strong enough to find (at
// least 3:1); on, it is filled in the primary colour.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

CheckBox {
    id: control
    property color labelColor: Theme.textPrimary
    // Off in grey where on is a solid square of the accent: side by side they say nothing else.
    readonly property color offColor: !enabled ? Theme.strokeSubtle : Theme.solidChoice ? Theme.textTertiary : Theme.strokeControl

    implicitHeight: Math.max(Theme.chipHeight, label.implicitHeight)
    // No label, no gap: a switch alone centres on its column.
    spacing: text.length > 0 ? Theme.space3 : 0
    leftPadding: 0
    rightPadding: 0
    topPadding: 0
    bottomPadding: 0
    // A setting row takes the whole width, so every switch lines up on the right.
    Layout.fillWidth: true
    font: Theme.typeBody

    HoverHandler {
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    indicator: Rectangle {
        implicitWidth: Theme.space10
        implicitHeight: Theme.space6
        x: control.width - width - control.rightPadding
        y: Math.round((control.height - height) / 2)
        radius: Theme.corner(height)
        color: control.checked ? (control.enabled ? Theme.buttonPrimaryFill : Theme.trackFill) : "transparent"
        border.width: control.checked ? 0 : (Theme.solidChoice ? 1 : 2) * Theme.hairline
        border.color: control.offColor
        Behavior on color { ColorAnimation { duration: Theme.fast } }

        FocusRing {
            visible: control.visualFocus
        }

        Rectangle {
            height: parent.height - 2 * Theme.space1
            width: height
            radius: Theme.corner(height)
            y: Theme.space1
            x: control.checked ? parent.width - width - Theme.space1 : Theme.space1
            color: control.checked ? Theme.buttonPrimaryText : control.offColor
            Behavior on x { NumberAnimation { duration: Theme.fast; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }
        }
    }

    contentItem: Text {
        id: label
        textFormat: Text.PlainText
        text: control.text
        color: control.enabled ? control.labelColor : Theme.textDisabled
        font: control.font
        wrapMode: Text.WordWrap
        rightPadding: control.indicator.width + control.spacing
        verticalAlignment: Text.AlignVCenter
    }
}
