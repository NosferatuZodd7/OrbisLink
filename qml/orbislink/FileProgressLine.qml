// SPDX-License-Identifier: AGPL-3.0-or-later
//
// One of several files on their way at the same time: { name, percent }.
import QtQuick
import QtQuick.Layouts

RowLayout {
    property var file
    Layout.fillWidth: true
    Layout.preferredWidth: 1 // side by side, each has as much
    spacing: 8
    Text {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        text: file.name
        color: Theme.textSecondary
        font.pixelSize: Theme.fontCaption
        elide: Text.ElideMiddle
    }
    Text {
        textFormat: Text.PlainText
        text: Math.floor(file.percent) + "%"
        color: Theme.textSecondary
        font.family: Theme.fontMono
        font.pixelSize: Theme.fontCaption
    }
}
