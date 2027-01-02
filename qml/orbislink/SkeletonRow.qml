// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A placeholder row while something is loading: blocks in the track colour
// where the picture, the name, the details and the button will be, on the
// raised surface. One band of light crosses it once (Motion Full); after
// that, and under Reduced or Off, it stays still.
import QtQuick

Rectangle {
    id: row
    // A file's line (an icon, its name, its size) instead of a card.
    property bool compact: false
    // A list row's shape (ListRow, two lines): no plate of its own, for a
    // list whose rows have none.
    property bool flat: false
    // A fact's line (its name and, from this x on, what is said of it) instead.
    property real valueX: 0
    readonly property bool fact: valueX > 0
    readonly property bool plate: !compact && !flat && !fact
    // Rows one under the other start their sweep a little apart.
    property int delay: 0

    implicitHeight: compact ? Theme.rowHeight : Theme.rowHeightTwoLine
    radius: Theme.radiusRow
    color: plate ? Theme.surfaceRaised : "transparent"
    border.width: plate ? Theme.hairline : 0
    border.color: Theme.strokeSubtle
    clip: true

    readonly property color block: Theme.trackFill
    readonly property int art: compact ? Theme.iconNav : Theme.space10
    readonly property int textX: Theme.rowPadding + art + Theme.space3

    Rectangle {
        visible: !row.fact
        x: Theme.rowPadding
        anchors.verticalCenter: parent.verticalCenter
        width: row.art
        height: row.art
        radius: row.compact ? Theme.space1 : Theme.radiusRow
        color: row.block
    }
    Rectangle {
        visible: row.fact
        anchors.verticalCenter: parent.verticalCenter
        width: Math.round(row.valueX * 0.6)
        height: Theme.space2
        radius: Theme.corner(height)
        color: row.block
    }
    Rectangle {
        visible: row.fact
        x: row.valueX
        anchors.verticalCenter: parent.verticalCenter
        width: Math.round((parent.width - x) * 0.4)
        height: Theme.space2
        radius: Theme.corner(height)
        color: row.block
    }
    Rectangle {
        visible: !row.fact
        x: row.textX
        y: row.compact ? Math.round((row.height - height) / 2) : Theme.space3 + Theme.space1
        width: Math.round(parent.width * (row.compact ? 0.28 + 0.04 * (row.delay % 3) : 0.32))
        height: Theme.space3
        radius: Theme.corner(height)
        color: row.block
    }
    Rectangle {
        visible: !row.compact && !row.fact
        x: row.textX
        y: Theme.space8
        width: Math.round(parent.width * 0.2)
        height: Theme.space2
        radius: Theme.corner(height)
        color: row.block
    }
    Rectangle {
        visible: !row.fact
        anchors.right: parent.right
        anchors.rightMargin: Theme.rowPadding
        anchors.verticalCenter: parent.verticalCenter
        width: row.compact ? Theme.space12 + Theme.space1 : Theme.space12 * 2
        height: row.compact ? Theme.space2 : Theme.chipHeight
        radius: Theme.corner(height)
        color: row.block
    }

    // The sweep: a soft band crossing from left to right, once.
    Rectangle {
        id: shine
        visible: Theme.loops
        width: Math.round(parent.width * 0.4)
        height: parent.height
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0.0; color: "transparent" }
            GradientStop { position: 0.5; color: Theme.sheen }
            GradientStop { position: 1.0; color: "transparent" }
        }
        x: -width
        SequentialAnimation on x {
            running: row.visible && Theme.loops
            PauseAnimation { duration: row.delay }
            NumberAnimation { from: -shine.width; to: row.width; duration: Theme.skeletonSweep }
        }
    }
}
