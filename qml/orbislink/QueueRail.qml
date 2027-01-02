// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The installs panel folded away while jobs go on: a narrow column with the
// whole batch's progress on top (a ring, no knob, the percentage in mono)
// and, under it, each job under way or waiting — its picture with the same
// step in its corner as its row, the one under way on the selection fill.
// Those that do not fit whole in its height are counted at its foot.
// A click opens the panel again; once nothing is left to do, the column
// goes. The pane it sits in draws the surface.
import QtQuick
import QtQuick.Controls.Basic

Item {
    id: rail

    // The TransferPanel whose cards it shows.
    property var panel: null
    signal openRequested()

    // The jobs that fit under the ring (and its rule), and of those the ones
    // shown: one less when the rest are counted in its place.
    readonly property int jobs: panel ? panel.activeCount : 0
    readonly property int room: Math.max(0, Math.floor((height - slots.y - Theme.space1) / (Theme.space10 + thumbs.spacing)))
    readonly property int shownJobs: jobs <= room ? jobs : Math.max(0, room - 1)

    clip: true

    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Show the transfers")
    Accessible.onPressAction: rail.openRequested()

    // Anywhere on it: the panel again.
    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        hoverEnabled: true
        onClicked: rail.openRequested()
        ToolTip.visible: containsMouse && !thumbs.anyHovered
        ToolTip.delay: Theme.tooltipDelay
        ToolTip.text: qsTr("Show the transfers")
    }

    Column {
        id: thumbs
        property bool anyHovered: false
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.topMargin: Theme.space4
        spacing: Theme.space4

        // The batch: how far it is, in a ring (a track and its fill, no
        // knob: it is not a slider).
        Item {
            anchors.horizontalCenter: parent.horizontalCenter
            width: Theme.space12
            height: Theme.space12
            readonly property real fraction: rail.panel ? rail.panel.fraction : 0
            onFractionChanged: total.requestPaint()
            Canvas {
                id: total
                anchors.fill: parent
                Connections {
                    target: Theme
                    function onNameChanged() { total.requestPaint() }
                }
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.reset()
                    var r = width / 2 - 3
                    var cx = width / 2, cy = height / 2
                    ctx.lineWidth = 4
                    ctx.lineCap = "round"
                    ctx.strokeStyle = Theme.trackFill
                    ctx.beginPath()
                    ctx.arc(cx, cy, r, 0, 2 * Math.PI)
                    ctx.stroke()
                    var f = Math.min(1, parent.fraction)
                    if (f <= 0)
                        return
                    ctx.strokeStyle = Theme.progressFill
                    ctx.beginPath()
                    ctx.arc(cx, cy, r, -Math.PI / 2, -Math.PI / 2 + 2 * Math.PI * f)
                    ctx.stroke()
                }
            }
            Text {
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: qsTr("%1%").arg(Math.floor(parent.fraction * 100))
                color: Theme.textPrimary
                font: Theme.typeMonoSmall
            }
        }

        EngravedRule {
            anchors.horizontalCenter: parent.horizontalCenter
            width: Theme.space8
        }
    }

    Column {
        id: slots
        anchors.left: parent.left
        anchors.right: parent.right
        y: thumbs.y + thumbs.height + thumbs.spacing
        spacing: thumbs.spacing

        Repeater {
            model: rail.panel ? rail.panel.model : 0
            delegate: Item {
                id: slot
                required property int index
                required property string key
                required property string section
                readonly property var thumb: rail.panel && rail.panel.cardData[key] ? rail.panel.cardData[key].thumb : null
                readonly property bool lit: section === "running"
                // The list has the finished ones last, so the index counts jobs.
                visible: section !== "finished" && thumb !== null && index < rail.shownJobs
                anchors.horizontalCenter: parent ? parent.horizontalCenter : undefined
                width: Theme.space10
                height: Theme.space10

                // Under way: on the selection fill.
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -Theme.space1
                    radius: Theme.around(Theme.radiusRow, Theme.space1)
                    visible: slot.lit
                    color: Theme.selectionFill
                    border.width: Theme.hairline
                    border.color: Theme.selectionEdge
                }
                Rectangle {
                    anchors.fill: parent
                    radius: Theme.radiusRow
                    color: Theme.surfaceSunken
                    border.width: Theme.hairline
                    border.color: Theme.strokeSubtle
                    opacity: slot.lit ? 1.0 : 0.7
                    CoverArt {
                        id: cover
                        anchors.fill: parent
                        visible: ready
                        crop: true
                        edge: false
                        radius: parent.radius
                        picture: slot.thumb ? slot.thumb.picture : ""
                    }
                    Icon {
                        anchors.centerIn: parent
                        visible: !cover.ready
                        name: slot.thumb ? slot.thumb.icon : "package"
                        size: Theme.iconNav
                        color: Theme.textSecondary
                    }
                }
                Rectangle {
                    visible: !badge.needless
                    anchors.fill: badge
                    anchors.margins: -Theme.focusGap
                    radius: Theme.corner(width)
                    color: Theme.surfaceRaised
                }
                StageLoader {
                    id: badge
                    stage: slot.thumb ? slot.thumb.stage : ""
                    percent: slot.thumb ? slot.thumb.percent || 0 : 0
                    waiting: slot.thumb ? slot.thumb.waiting === true : false
                    width: Theme.space5
                    height: Theme.space5
                    // Inside the picture's corner, clear of the selection frame.
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                }
                HoverHandler {
                    id: hover
                    onHoveredChanged: thumbs.anyHovered = hovered
                }
                ToolTip.visible: hover.hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: slot.thumb ? slot.thumb.title + (slot.thumb.text ? "\n" + slot.thumb.text : "") : ""
            }
        }
        Text {
            textFormat: Text.PlainText
            visible: rail.jobs > rail.shownJobs
            anchors.horizontalCenter: parent.horizontalCenter
            height: Theme.space10
            verticalAlignment: Text.AlignVCenter
            text: "+" + (rail.jobs - rail.shownJobs)
            color: Theme.textSecondary
            font: Theme.typeMonoSmall
        }
    }
}
