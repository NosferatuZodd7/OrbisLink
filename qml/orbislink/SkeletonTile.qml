// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A placeholder game tile while a place is being read, of a tile's size
// (ShelfTile): the 16:9 picture in the track colour where the cover will be
// (the same corners and padding as a tile's) and two lines where its name
// and facts will be. One band of light crosses it
// once (Motion Full), as SkeletonRow does for lists.
import QtQuick

Item {
    id: tile

    property int artSize: Theme.gameTile
    property int artHeight: Math.round(artSize * 9 / 16)
    // Cards side by side start their sweep a little apart, like a wave.
    property int delay: 0

    width: artSize + 2 * Theme.space2
    height: artHeight + Theme.gameTileNames + 4 * Theme.space2

    readonly property color block: Theme.trackFill

    Rectangle {
        id: art
        x: Theme.space2
        y: Theme.space2
        width: tile.artSize
        height: tile.artHeight
        radius: Theme.radiusRow
        color: tile.block
        clip: true

        Rectangle {
            id: shine
            visible: Theme.loops
            width: Math.round(parent.width * 0.6)
            height: parent.height
            x: -width
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0.0; color: "transparent" }
                GradientStop { position: 0.5; color: Theme.sheen }
                GradientStop { position: 1.0; color: "transparent" }
            }
            SequentialAnimation on x {
                running: tile.visible && Theme.loops
                PauseAnimation { duration: tile.delay }
                NumberAnimation { from: -shine.width; to: art.width; duration: Theme.skeletonSweep }
            }
        }
    }
    Rectangle {
        anchors.top: art.bottom
        anchors.topMargin: Theme.space3
        x: Theme.space2
        width: Math.round(tile.artSize * 0.72)
        height: Theme.space3
        radius: Theme.corner(height)
        color: tile.block
    }
    Rectangle {
        anchors.top: art.bottom
        anchors.topMargin: Theme.space8
        x: Theme.space2
        width: Math.round(tile.artSize * 0.46)
        height: Theme.space2
        radius: Theme.corner(height)
        color: tile.block
    }
}
