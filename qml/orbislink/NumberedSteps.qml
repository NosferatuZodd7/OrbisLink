// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Steps to follow, numbered: each number on a small disc (tag height),
// centred on the first line of its text, the text wrapping in its own
// column. Body type on a fixed line height. Empty steps are left out.
//
//   NumberedSteps { width: …; steps: [qsTr("On the console: …"), qsTr("…")] }
import QtQuick

Column {
    id: list

    property var steps: []
    property color color: Theme.textPrimary

    spacing: Theme.space2

    Repeater {
        model: list.steps.filter(function (s) { return s.length > 0 })
        Item {
            width: list.width
            height: Math.max(Theme.tagHeight, body.y + body.implicitHeight)
            Accessible.role: Accessible.StaticText
            Accessible.name: (index + 1) + ". " + modelData
            Rectangle {
                id: disc
                width: Theme.tagHeight
                height: width
                radius: Theme.corner(width)
                color: Theme.tagFill
                border.width: Theme.hairline
                border.color: Theme.strokeSubtle
                Text {
                    textFormat: Text.PlainText
                    anchors.centerIn: parent
                    text: index + 1
                    color: Theme.tagText
                    font: Theme.typeMonoSmall
                }
            }
            Text {
                id: body
                textFormat: Text.PlainText
                x: disc.width + Theme.space3
                // The first line's centre on the disc's.
                y: Math.round((Theme.tagHeight - Theme.lineBody) / 2)
                width: parent.width - x
                text: modelData
                color: list.color
                font: Theme.typeBody
                wrapMode: Text.WordWrap
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineBody
            }
        }
    }
}
