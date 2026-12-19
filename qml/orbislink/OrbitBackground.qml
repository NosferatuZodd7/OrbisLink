// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The Orbit theme's background: the scene of Orbit.mjs drawn on a Canvas,
// in its 16-second loop (the same frames as the TV's video), recoloured by
// the theme's palette. About 90 polygons a frame.
//
// fps 30, 15 (Reduced) or 0: at 0 the frame on screen stays, and nothing is
// drawn until it moves again (Main.qml sets 0 while Remote Play streams, the
// window cannot be seen or is not the active one, or the animation is Off). Never run, it shows the
// loop's first frame, the TV's still.
//
// The soft filter (the prototype's quarter-size copy laid back over the
// frame) is a MultiEffect blur over the canvas, in OrbitSoft.qml: it needs
// QtQuick.Effects (Qt 6.5 or later) and a GPU renderer. Without them the
// Loader below stays off (no failed import in the log) and the canvas is
// shown alone.
import QtQuick
import "Orbit.mjs" as Orbit

Item {
    id: orbit

    property var scenePalette: Orbit.PALETTES.graphite
    property int fps: 30
    // Seconds into the loop: each frame depends only on this.
    property real time: Orbit.STILL.t
    // Frames drawn so far (read by the tests and the frame-time measurement).
    property int frames: 0

    onScenePaletteChanged: canvas.requestPaint()

    // Drawn by the CPU, on its own thread so the interface never waits for
    // it, and at no more pixels than 960x540 (the prototype's own size), scaled
    // up: the cost grows with the pixels and the soft look hides the scaling.
    // shortcut: a fixed cap; make it a setting if a sharper picture is wanted
    // on fast machines.
    Canvas {
        id: canvas
        objectName: "canvas"
        readonly property real k: Math.min(1, Math.sqrt(960 * 540 / Math.max(1, orbit.width * orbit.height
                                                                         * Screen.devicePixelRatio * Screen.devicePixelRatio)))
        width: Math.max(1, Math.round(orbit.width * k))
        height: Math.max(1, Math.round(orbit.height * k))
        scale: orbit.width / width
        transformOrigin: Item.TopLeft
        smooth: true
        renderStrategy: Canvas.Threaded
        onPaint: {
            Orbit.render(getContext("2d"), orbit.time, width, height, orbit.scenePalette, true)
            orbit.frames++
        }
    }

    Timer {
        id: tick
        property real last: 0
        interval: Math.round(1000 / Math.max(1, orbit.fps))
        repeat: true
        running: orbit.fps > 0 && orbit.visible
        onRunningChanged: last = Date.now()
        onTriggered: {
            var now = Date.now()
            // A long stall (a busy machine) does not jump the scene ahead.
            var step = last > 0 ? (now - last) / 1000 : interval / 1000
            orbit.time = (orbit.time + Math.min(0.25, step)) % Orbit.CYCLE
            last = now
            canvas.requestPaint()
        }
    }

    Loader {
        anchors.fill: parent
        readonly property var qtVersion: (typeof qtRuntimeVersion === "string" ? qtRuntimeVersion : "6.4")
                                         .split(".").map(Number)
        active: (qtVersion[0] > 6 || qtVersion[1] >= 5) && !Theme.software
                && GraphicsInfo.api !== GraphicsInfo.Unknown && GraphicsInfo.api !== GraphicsInfo.Software
        source: "OrbitSoft.qml"
        onLoaded: item.source = canvas
    }
}
