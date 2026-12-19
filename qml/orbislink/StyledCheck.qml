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

    implicitHeight: Math.max(Theme.chipHeight, label.implicitHeight)
    spacing: Theme.space3
    leftPadding: 0
    rightPadding: 0
    // A setting row takes the whole width, so every switch lines up on the right.
    Layout.fillWidth: true
    font: Theme.typeBody

    HoverHandler {
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    indicator: Rectangle {
        implicitWidth: 40
        implicitHeight: 24
        x: control.width - width - control.rightPadding
        y: Math.round((control.height - height) / 2)
        radius: height / 2
        color: control.checked ? (control.enabled ? Theme.buttonPrimaryFill : Theme.trackFill) : "transparent"
        border.width: control.checked ? 0 : 2 * Theme.hairline
        border.color: control.enabled ? Theme.strokeControl : Theme.strokeSubtle
        Behavior on color { ColorAnimation { duration: Theme.fast } }

        FocusRing {
            visible: control.visualFocus
        }

        Rectangle {
            width: 16
            height: 16
            radius: 8
            y: 4
            x: control.checked ? parent.width - width - 4 : 4
            color: control.checked ? Theme.buttonPrimaryText
                 : control.enabled ? Theme.strokeControl : Theme.strokeSubtle
            Behavior on x { NumberAnimation { duration: Theme.fast; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }
        }
    }

    contentItem: Text {
        id: label
        text: control.text
        color: control.enabled ? control.labelColor : Theme.textDisabled
        font: control.font
        wrapMode: Text.WordWrap
        rightPadding: control.indicator.width + control.spacing
        verticalAlignment: Text.AlignVCenter
    }
}
