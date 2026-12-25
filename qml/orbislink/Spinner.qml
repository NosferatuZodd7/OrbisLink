// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A short wait: an arc of the accent turning over the track. It turns only
// while `running` and Motion is not Off (then it stands still; the word
// beside it says what is happening). Where a list or a grid is on its way,
// skeletons (SkeletonRow, SkeletonTile) stand in instead.
import QtQuick

Item {
    id: spinner

    property bool running: visible
    property real size: Theme.iconControl
    property real thickness: Math.max(2, Math.round(size / 8))
    // Where its colours come from: Theme, or Theme.stageLook on the stage.
    property var look: Theme
    property color color: look.progressFill

    implicitWidth: size
    implicitHeight: size

    Accessible.role: Accessible.Animation
    Accessible.name: qsTr("Working")

    // The track.
    Rectangle {
        anchors.fill: parent
        radius: width / 2
        color: "transparent"
        border.width: spinner.thickness
        border.color: spinner.look.trackFill
    }

    // The arc, a quarter and a bit of the ring.
    Canvas {
        id: arc
        anchors.fill: parent
        antialiasing: true
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            var r = (Math.min(width, height) - spinner.thickness) / 2
            ctx.lineWidth = spinner.thickness
            ctx.lineCap = "round"
            ctx.strokeStyle = spinner.color
            ctx.beginPath()
            ctx.arc(width / 2, height / 2, r, -Math.PI / 2, Math.PI * 0.15)
            ctx.stroke()
        }
        RotationAnimator on rotation {
            from: 0
            to: 360
            duration: Theme.spinnerTurn
            loops: Animation.Infinite
            running: spinner.running && spinner.visible && Theme.spinnerTurns
        }
    }
    onColorChanged: arc.requestPaint()
    onSizeChanged: arc.requestPaint()
}
