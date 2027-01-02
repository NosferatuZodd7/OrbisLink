// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A row chosen by its round mark: a name, a line about it under the name and,
// on the right, its size. One that cannot be chosen has an icon in its place.
import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: row
    property string name: ""
    property string note: ""
    property string size: ""
    property bool can: true
    property bool on: false
    property string iconName: "minus"
    property color iconColor: Theme.textSecondary
    property color noteColor: Theme.textSecondary

    enabled: can
    padding: 0
    implicitHeight: Math.max(Theme.rowHeight, words.implicitHeight + 2 * Theme.space2)
    Accessible.role: can ? Accessible.CheckBox : Accessible.StaticText
    Accessible.checked: can && on
    Accessible.name: [name, note, size].filter(function (t) { return t.length > 0 }).join(", ")
    HoverHandler { cursorShape: row.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
    background: Rectangle {
        radius: Theme.radiusRow
        color: row.enabled && row.hovered ? Theme.hoverFill : "transparent"
        FocusRing {
            visible: row.visualFocus
            gap: 0
            radius: Theme.radiusRow
        }
    }
    contentItem: Item {
        Rectangle {
            id: mark
            visible: row.can
            x: Theme.space2
            y: Theme.space2 + Math.round((Theme.lineBody - height) / 2)
            width: Theme.space5
            height: width
            radius: Theme.corner(width)
            color: row.on ? (row.enabled ? Theme.buttonPrimaryFill : Theme.trackFill) : "transparent"
            border.width: row.on ? 0 : 2 * Theme.hairline
            border.color: Theme.strokeControl
            Icon {
                anchors.centerIn: parent
                visible: row.on
                name: "check"
                size: Theme.iconInline
                color: row.enabled ? Theme.buttonPrimaryText : Theme.textSecondary
            }
        }
        Icon {
            visible: !row.can
            anchors.centerIn: mark
            name: row.iconName
            size: Theme.iconInline
            color: row.iconColor
        }
        Column {
            id: words
            anchors.left: mark.right
            anchors.leftMargin: Theme.space3
            anchors.right: sizeText.left
            anchors.rightMargin: Theme.space2
            y: Theme.space2
            ElideText {
                width: parent.width
                text: row.name
                color: row.can ? Theme.textPrimary : Theme.textSecondary
                font: Theme.typeBodyStrong
            }
            ElideText {
                width: parent.width
                visible: text.length > 0
                text: row.note
                color: row.noteColor
                font: Theme.typeCaption
                wrapMode: Text.WordWrap
                maximumLineCount: 2
            }
        }
        Text {
            id: sizeText
            textFormat: Text.PlainText
            anchors.right: parent.right
            anchors.rightMargin: Theme.space2
            y: Theme.space2 + Math.round((Theme.lineBody - height) / 2)
            text: row.size
            color: Theme.textSecondary
            font: Theme.typeMonoSmall
        }
    }
}
