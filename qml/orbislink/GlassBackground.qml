// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The window's backdrop, behind the panes, for the themes without the Orbit
// scene (Theme.backdropKind):
//   "graphite-still" (Graphite)  a still graphite gradient, a faint azure glow
//   "room"           (Glass)     the room out of focus, recoloured in the
//                                logo's colours: what makes clearer panes
//                                read as glass
//   "paper"          (Light)     lavender paper
// All three are pictures painted once (scripts/make-room.py); there is no
// live blur to pay for. Or a picture of one's own (Settings → Appearance),
// shown the same way: the app keeps a blurred copy of it
// (AppController::backgroundUrl), under a veil in the theme's own colour,
// since nobody chose it for its contrast.
//
// Over it, when asked for and only with Motion at Full, light moves as
// through water: two sheets of the same caustic pattern
// (scripts/make-caustics.py) drifting across each other, stepped 20 times a
// second. It rests while Remote Play streams, while the window is in the
// background and after 30 s without the pointer moving; at rest the sheets
// stay where they were, a still picture.
import QtQuick

Item {
    id: room
    clip: true

    readonly property bool custom: app.backgroundUrl.length > 0
    readonly property bool streaming: typeof window !== "undefined" && window !== null && window.anyStreaming === true
    readonly property bool water: app.backgroundMotion && Theme.motion === "full"
    readonly property bool moving: water && awake && !streaming
                                   && Qt.application.state === Qt.ApplicationActive
    // Seconds of drift: every sheet's place is a function of it.
    property real time: 0
    property bool awake: true

    Rectangle {
        anchors.fill: parent
        color: Theme.backdropBase
    }

    Image {
        anchors.fill: parent
        source: room.custom ? app.backgroundUrl
              : Theme.backdropKind === "room" ? "qrc:/icons/room-orbis.jpg"
              : Theme.backdropKind === "paper" ? "qrc:/icons/paper-light.jpg"
              : "qrc:/icons/graphite-still.jpg"
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        smooth: true
        cache: true
    }

    Rectangle {
        anchors.fill: parent
        visible: room.custom
        color: Theme.backdropBase
        opacity: 0.30
    }

    // ── The water light
    Timer {
        interval: 50
        repeat: true
        running: room.moving
        onTriggered: room.time += 0.05
    }
    // Rests after 30 s without the pointer moving over the window.
    // shortcut: the pointer is the only sign of use read here (keys are not);
    // read the window's input events if the light should keep moving while
    // someone types.
    Timer {
        id: idle
        interval: 30000
        running: room.water && room.awake
        onTriggered: room.awake = false
    }
    HoverHandler {
        onPointChanged: {
            room.awake = true
            idle.restart()
        }
    }

    Item {
        id: sheets
        anchors.fill: parent
        visible: room.water
        // White light reads less on a light backdrop: a little more of it there.
        readonly property real gain: Theme.light ? 1.8 : Theme.glass ? 1.2 : 1.0
        // A slow swell in the brightness of the nearer sheet (0.55 to 1).
        readonly property real swell: 0.775 + 0.225 * Math.sin(room.time * 2 * Math.PI / 11.3)
        function drift(period, tile) { return (room.time % period) / period * tile }

        // The larger, slower sheet, turned a little.
        Image {
            id: wide
            readonly property int tile: 860
            readonly property real span: Math.ceil(Math.hypot(room.width, room.height) / tile + 2) * tile
            width: span
            height: span
            x: (room.width - span) / 2 - sheets.drift(140, tile)
            y: (room.height - span) / 2 - sheets.drift(190, tile)
            rotation: 24
            source: "qrc:/icons/caustics.png"
            sourceSize: Qt.size(tile, tile)
            fillMode: Image.Tile
            smooth: true
            opacity: 0.06 * sheets.gain
        }

        // The smaller sheet, drifting the other way: where the two cross,
        // the light gathers and parts as it does under moving water.
        Image {
            id: near
            readonly property int tile: 560
            width: room.width + tile * 2
            height: room.height + tile * 2
            x: -tile + sheets.drift(100, tile)
            y: -tile + sheets.drift(72, tile)
            source: "qrc:/icons/caustics.png"
            sourceSize: Qt.size(tile, tile)
            fillMode: Image.Tile
            smooth: true
            opacity: 0.09 * sheets.gain * sheets.swell
        }
    }
}
