// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Tactical's sign for a page (Tokens.MARKS): narrow Japanese capitals beside
// its name. A drawing, never the only name: not read aloud, and not there in
// the other themes.
import QtQuick

Text {
    property string page: ""
    textFormat: Text.PlainText
    visible: text.length > 0
    text: Theme.markOf(page)
    color: Theme.textTertiary
    font.family: Theme.fontMarks
    font.pixelSize: Theme.typeCaption.pixelSize
    transform: Scale { xScale: 0.78 }
    // What it takes across, narrowed.
    readonly property real span: Math.ceil(implicitWidth * 0.78)
    Accessible.ignored: true
}
