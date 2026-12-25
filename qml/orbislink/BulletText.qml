// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A paragraph of help text whose lines may be a list: each line that starts
// with "• " is a bullet in its own column, its text wrapping in a second
// column (never back under the bullet); other lines are plain paragraphs.
// Body type on a fixed line height, so the baselines sit on the grid.
import QtQuick

Column {
    id: list

    property string text: ""
    property color color: Theme.textPrimary
    property font font: Theme.typeBody
    property int horizontalAlignment: Text.AlignLeft

    readonly property var lines: text.length > 0 ? text.split("\n") : []
    spacing: 0

    Accessible.role: Accessible.StaticText
    Accessible.name: text

    Repeater {
        model: list.lines
        Item {
            id: line
            readonly property bool bullet: modelData.indexOf("• ") === 0
            width: list.width
            height: body.implicitHeight
            Text {
                textFormat: Text.PlainText
                visible: line.bullet
                text: "•"
                color: list.color
                font: list.font
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineBody
            }
            Text {
                id: body
                x: line.bullet ? Theme.space4 : 0
                width: parent.width - x
                text: line.bullet ? modelData.slice(2) : modelData
                textFormat: Text.PlainText
                color: list.color
                font: list.font
                horizontalAlignment: list.horizontalAlignment
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineBody
                wrapMode: Text.WordWrap
            }
        }
    }
}
