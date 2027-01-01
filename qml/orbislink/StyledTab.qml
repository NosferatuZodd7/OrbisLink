// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A tab: views of one page. Its name, and under the chosen one a 3 px mark
// in the accent, over the hairline the tab bar draws under all of them.
// The first tab's name starts on the page's edge, as the title above it
// (`flush`; tabs that share a bar's width keep their padding).
import QtQuick
import QtQuick.Controls.Basic

TabButton {
    id: control
    implicitHeight: Theme.controlHeight
    property bool flush: TabBar.index === 0
    leftPadding: flush ? 0 : Theme.space3
    rightPadding: Theme.space3
    implicitWidth: Math.ceil(label.implicitWidth) + leftPadding + rightPadding
    font: Theme.typeLabel
    Accessible.name: text

    HoverHandler { cursorShape: Qt.PointingHandCursor }

    contentItem: Text {
        id: label
        textFormat: Text.PlainText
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
            // Under the name, which is not in the middle of a tab with uneven padding.
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.horizontalCenterOffset: (control.leftPadding - control.rightPadding) / 2
            width: Math.min(parent.width - control.leftPadding - control.rightPadding, label.implicitWidth)
            height: Theme.markWidth
            radius: Theme.corner(height)
            color: Theme.accent
            opacity: control.checked ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.normal } }
        }
        FocusRing {
            gap: 0
            anchors.leftMargin: control.flush ? -Theme.space2 : 0
            radius: Theme.radiusRow
            visible: control.visualFocus
        }
    }
}
