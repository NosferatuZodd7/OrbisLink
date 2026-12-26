// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The video item, in a file of its own.
//
// The "import QtMultimedia" is isolated here on purpose: when OrbisLink
// is built without Remote Play, or when QtMultimedia's QML module is not
// installed, this file is never loaded and the rest of the window opens
// anyway. Having the import in StreamArea.qml would make the whole
// interface fail to load on those machines.
import QtQuick
import QtMultimedia

VideoOutput {
    id: video
    // The session this picture is of: Remote Play's first (stream) or the
    // second one at once (stream2), given when loaded.
    property var ctrl: stream
    // Clicked or keyed: this picture is the one played (two sessions at once).
    signal picked()
    // "fill" stretches to the whole stage; "4:3" gets a 4:3 box from the
    // stage (see StreamArea) and fills it; "fit" keeps the picture as sent.
    fillMode: app.streamAspect === "fit" ? VideoOutput.PreserveAspectFit : VideoOutput.Stretch

    // The keyboard acts as the controller while there is a stream — but not
    // while a page is open over the picture (SectionOverlay): it is that
    // page's then.
    readonly property bool keysToPage: typeof window !== "undefined" && window.overSection.length > 0
    onKeysToPageChanged: if (keysToPage) video.ctrl.releaseAllKeys()
    Keys.onPressed: function(event) {
        if (video.keysToPage) {
            // The picture clicked while the page is open: Esc still closes it.
            if (event.key === Qt.Key_Escape) {
                window.overSection = ""
                event.accepted = true
            }
            return
        }
        if (event.isAutoRepeat)
            return
        if (event.key === Qt.Key_Escape) {
            // In full screen, Esc leaves full screen; outside it, it ends
            // the session. It is what anyone expects.
            if (window.streamFullscreen)
                window.setStreamFullscreen(false)
            else
                video.ctrl.stopStream()
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_F11) {
            window.setStreamFullscreen(!window.streamFullscreen)
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_F9) {
            window.togglePanel()
            event.accepted = true
            return
        }
        // This picture's screenshot (PNG) and recording (the stream as it
        // arrives), on this PC.
        if (event.key === Qt.Key_F12) {
            video.ctrl.capture.takeScreenshot()
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_F10) {
            video.ctrl.capture.toggleRecording()
            event.accepted = true
            return
        }
        event.accepted = video.ctrl.keyPressed(event.key)
    }
    Keys.onReleased: function(event) {
        if (event.isAutoRepeat || video.keysToPage)
            return
        event.accepted = video.ctrl.keyReleased(event.key)
    }
    onActiveFocusChanged: if (!activeFocus && video.ctrl) video.ctrl.releaseAllKeys()

    // The mouse acts as the touchpad: dragging over the picture is the same
    // as dragging a finger on the controller. Clicking is a tap.
    MouseArea {
        anchors.fill: parent
        enabled: video.ctrl.touchpadFromMouse()
        acceptedButtons: Qt.LeftButton
        // Seen while there is no game to play: there is a button to find.
        cursorShape: enabled && video.ctrl.streaming && !video.ctrl.restarting ? Qt.BlankCursor : Qt.ArrowCursor
        hoverEnabled: false

        function normalised(dot) {
            // The video keeps its aspect ratio, so the drawn area may be
            // smaller than the item. The real area is used, otherwise the touch
            // would land offset in the black bars.
            var r = video.contentRect
            if (r.width <= 0 || r.height <= 0)
                return null
            var x = (dot.x - r.x) / r.width
            var y = (dot.y - r.y) / r.height
            if (x < 0 || x > 1 || y < 0 || y > 1)
                return null
            return { "x": x, "y": y }
        }

        onPressed: function(mouse) {
            var p = normalised(mouse)
            if (p)
                video.ctrl.touchBegin(p.x, p.y)
            video.forceActiveFocus()
        }
        onPositionChanged: function(mouse) {
            var p = normalised(mouse)
            if (p)
                video.ctrl.touchMove(p.x, p.y)
        }
        onReleased: video.ctrl.touchEnd()
        onCanceled: video.ctrl.touchEnd()
    }

    Component.onCompleted: if (video.ctrl) video.ctrl.video.setVideoSink(video.videoSink)
}
