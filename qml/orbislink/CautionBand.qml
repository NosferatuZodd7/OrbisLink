// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Tactical's caution band: slanted stripes along the top of a dialog that
// warns. Not there in the other themes.
import QtQuick

Image {
    visible: Theme.caution.length > 0
    height: Theme.space2
    source: visible ? "qrc:/icons/caution.png" : ""
    sourceSize: Qt.size(Theme.space4, Theme.space2)
    fillMode: Image.TileHorizontally
    horizontalAlignment: Image.AlignLeft
}
