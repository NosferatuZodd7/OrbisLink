// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The icon button of bars, headers and lists: an icon with no frame until
// the mouse gets there (the subtle button, icon only). 36 px, or 28 with
// `chip` inside a card or a row. Takes an icon from Icons.js (iconName) or,
// failing that, its text. It is named by its tooltip, which shows after
// the usual delay.
import QtQuick
import QtQuick.Controls.Basic

ToolButton {
    id: button

    property bool danger: false
    // Shown lit, as a toggle that is on.
    property bool active: false
    property bool chip: false
    property string iconName: ""
    property real iconSize: chip ? Theme.iconInline : Theme.iconControl
    // The icon turns: something it started is under way.
    property bool spinning: false

    implicitWidth: chip ? Theme.chipHeight : Theme.controlHeight
    implicitHeight: implicitWidth
    font: Theme.typeLabel
    // Most are icons with only a tooltip, which Qt 6.4 does not read as the name.
    Accessible.name: text.length > 0 ? text : ToolTip.text
    Accessible.onPressAction: if (enabled) clicked()
    ToolTip.delay: Theme.tooltipDelay

    scale: down ? Theme.pressScale : 1.0
    Behavior on scale { NumberAnimation { duration: Theme.fast; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease } }

    readonly property color tone: !enabled ? Theme.textDisabled
                                : danger ? Theme.buttonDangerText
                                : active || hovered ? Theme.textPrimary
                                : Theme.buttonSubtleText

    HoverHandler {
        cursorShape: button.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    background: Rectangle {
        radius: Theme.corner(height)
        color: button.active ? Theme.selectionFill : "transparent"
        border.width: button.active ? Theme.hairline : 0
        border.color: Theme.selectionEdge

        Rectangle {
            anchors.fill: parent
            radius: Theme.corner(height)
            color: button.down ? Theme.pressedFill : Theme.hoverFill
            opacity: button.enabled && (button.down || button.hovered) ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.fast } }
        }

        FocusRing {
            visible: button.visualFocus
        }
    }

    contentItem: Item {
        Icon {
            anchors.centerIn: parent
            visible: button.iconName.length > 0
            name: button.iconName
            size: button.iconSize
            color: button.tone
            spinning: button.spinning
        }
        Text {
            textFormat: Text.PlainText
            anchors.centerIn: parent
            visible: button.iconName.length === 0
            text: button.text
            font: button.font
            color: button.tone
        }
    }
}
