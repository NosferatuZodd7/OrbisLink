// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A folder on the shelf, as the console shows its folders: the covers of
// the first things in it side by side on the sunken surface, the folder's
// sign in front, and how many things it holds. An empty or picture-less
// folder shows the sign alone.
import QtQuick

ShelfTile {
    id: card

    property var info: ({})
    readonly property var previews: info.previews || []
    readonly property int count: info.count === undefined ? -1 : info.count

    title: info.title || info.name || ""
    meta: count < 0 ? qsTr("Folder") : qsTr("Folder") + " · " + qsTr("%n item(s)", "", count)

    Rectangle {
        anchors.fill: parent
        radius: card.artRadius
        color: Theme.surfaceSunken
        border.width: Theme.hairline
        border.color: Theme.strokeSubtle
    }

    // Up to three covers, side by side, the height of the picture.
    Row {
        id: covers
        visible: card.previews.length > 0
        anchors.fill: parent
        anchors.margins: Theme.space2
        spacing: Theme.space2
        readonly property int cell: Math.floor((width - 2 * spacing) / 3)
        Repeater {
            model: Math.min(3, card.previews.length)
            CoverArt {
                required property int index
                width: covers.cell
                height: covers.height
                crop: true
                // Concentric with the picture's corners.
                radius: card.artRadius - Theme.space2
                picture: card.previews[index].picture || ""
                placeholder: card.previews[index].placeholder || "bd"
            }
        }
    }

    // The folder's sign: alone in the middle, or on a chip in the corner
    // over the covers.
    Rectangle {
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: card.previews.length > 0 ? Theme.space2 : 0
        anchors.centerIn: card.previews.length > 0 ? undefined : parent
        width: card.previews.length > 0 ? Theme.tagHeight : Theme.iconHero
        height: width
        radius: Theme.corner(height)
        color: card.previews.length > 0 ? Theme.surfaceOverlay : "transparent"
        Icon {
            anchors.centerIn: parent
            name: "folder"
            size: card.previews.length > 0 ? Theme.iconInline : Theme.iconHero
            color: Theme.textSecondary
        }
    }
}
