// SPDX-License-Identifier: AGPL-3.0-or-later
//
// "Waiting on something": a small dot of the tone that pulses three beats
// (Motion Full), then stays still. Under Reduced or Off it is still from the
// start. Every wait has the same rhythm (Theme.pulseBeat).
import QtQuick

Rectangle {
    id: pulse

    property color tone: Theme.progressFill
    // Start the three beats again (a new wait).
    function restart() { beats.restart() }

    implicitWidth: Theme.space2
    implicitHeight: Theme.space2
    radius: Theme.corner(width)
    color: tone

    SequentialAnimation {
        id: beats
        running: pulse.visible && Theme.loops
        loops: Theme.pulseBeatsMax
        // Stopped mid-beat (Motion turned down, the dot hidden): whole again.
        onRunningChanged: if (!running) pulse.opacity = 1
        NumberAnimation { target: pulse; property: "opacity"; to: Theme.pulseDimOpacity; duration: Theme.pulseBeat / 2 }
        NumberAnimation { target: pulse; property: "opacity"; to: 1; duration: Theme.pulseBeat / 2 }
    }
}
