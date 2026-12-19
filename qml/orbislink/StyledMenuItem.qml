// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A row of a menu: 36 px, a 16 px icon column, the text; the danger colour
// for the one that destroys something (it goes last, after a divider).
//
// The highlight is inset at the sides with its own corners (concentric with
// the menu's), so it never touches the menu's rounded edges.
import QtQuick
import QtQuick.Controls.Basic

MenuItem {
    id: control
    property string iconName: ""
    property bool danger: false
    implicitHeight: Theme.menuRowHeight
    font: Theme.typeBody
    // The width the row needs to show its text whole (a menu widens to its
    // widest item), and whether the text is cut short anyway.
    readonly property real naturalWidth: label.implicitWidth + 60 + leftPadding + rightPadding
    readonly property bool truncated: label.truncated

    readonly property color tone: !control.enabled ? Theme.textDisabled
                                : control.danger ? Theme.buttonDangerText
                                : Theme.textPrimary

    HoverHandler {
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    contentItem: Row {
        leftPadding: Theme.space4
        rightPadding: Theme.space4
        spacing: Theme.space3
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            name: control.iconName
            size: Theme.iconControl
            color: !control.enabled ? Theme.textDisabled
                 : control.danger ? Theme.buttonDangerText : Theme.textSecondary
        }
        Text {
            id: label
            anchors.verticalCenter: parent.verticalCenter
            // Elided only when the menu cannot grow any wider.
            width: Math.min(implicitWidth, Math.max(0, control.availableWidth - 60))
            text: control.text
            // Menus list console-supplied paths: never markup that could fetch.
            textFormat: Text.PlainText
            color: control.tone
            font: control.font
            elide: Text.ElideRight
        }
    }

    background: Rectangle {
        anchors.fill: parent
        anchors.leftMargin: Theme.space1
        anchors.rightMargin: Theme.space1
        radius: Theme.radiusRow
        color: !control.highlighted ? "transparent"
             : control.danger ? Theme.errorFill : Theme.hoverFill
        Behavior on color { ColorAnimation { duration: Theme.fast } }
    }
}
