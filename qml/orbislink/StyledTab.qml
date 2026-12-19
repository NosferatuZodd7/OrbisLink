// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A tab: views of one page. Its name, and under the chosen one a 3 px mark
// in the accent, over the hairline the tab bar draws under all of them.
import QtQuick
import QtQuick.Controls.Basic

TabButton {
    id: control
    implicitHeight: Theme.controlHeight
    leftPadding: Theme.space3
    rightPadding: Theme.space3
    implicitWidth: Math.ceil(label.implicitWidth) + leftPadding + rightPadding
    font: Theme.typeLabel
    Accessible.name: text

    HoverHandler { cursorShape: Qt.PointingHandCursor }

    contentItem: Text {
        id: label
        text: control.text
        color: control.checked || control.hovered ? Theme.textPrimary : Theme.textSecondary
        font: control.font
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        Behavior on color { ColorAnimation { duration: Theme.fast } }
    }

    background: Item {
        Rectangle {
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(parent.width - control.leftPadding - control.rightPadding, label.implicitWidth)
            height: Theme.markWidth
            radius: height / 2
            color: Theme.accent
            opacity: control.checked ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.normal } }
        }
        Rectangle {
            anchors.fill: parent
            anchors.bottomMargin: 4
            radius: Theme.radiusRow
            color: Theme.hoverFill
            visible: control.hovered && !control.checked
        }
        FocusRing {
            gap: 0
            radius: Theme.radiusRow
            visible: control.visualFocus
        }
    }
}
