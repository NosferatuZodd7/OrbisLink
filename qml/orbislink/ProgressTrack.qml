// SPDX-License-Identifier: AGPL-3.0-or-later
//
// How far something has gone: a 6 px track with the progress fill, no knob
// (it is not a slider), and an optional value beside it in mono ("42 % ·
// about 12 s left"). The fill moves in `normal`, at once under Motion Off.
//
//   ProgressTrack { value: job.progress; valueText: "42 %" }
import QtQuick
import QtQuick.Layouts

RowLayout {
    id: progress

    // 0 to 1.
    property real value: 0
    property string valueText: ""
    property color fill: Theme.progressFill
    readonly property int thickness: Theme.space1 + 2

    spacing: Theme.space3
    Accessible.role: Accessible.ProgressBar
    Accessible.name: valueText.length > 0 ? valueText : Math.round(value * 100) + " %"

    Rectangle {
        id: track
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignVCenter
        implicitHeight: progress.thickness
        radius: Theme.corner(height)
        color: Theme.trackFill
        Rectangle {
            height: parent.height
            width: Math.round(Math.max(0, Math.min(1, progress.value)) * parent.width)
            visible: width > 0
            radius: Theme.corner(height)
            color: progress.fill
            Behavior on width {
                NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease }
            }
        }
    }
    Text {
        textFormat: Text.PlainText
        Layout.alignment: Qt.AlignVCenter
        visible: progress.valueText.length > 0
        text: progress.valueText
        color: Theme.textSecondary
        font: Theme.typeMonoSmall
    }
}
