// SPDX-License-Identifier: AGPL-3.0-or-later
//
// While Remote Play has the stage, the background rests (its drawing would take time from the picture). Over it, and behind
// the panes, a light follows the game's sound: the low notes from one corner, the rest from the other (a loud low note is in
// both); in Tactical, the lines of its field. Nothing is drawn again for it: only opacity and scale change, which is the
// graphics card's work, and only with a picture of the game, so that the window makes no frame for the light alone.
//
// From nothing to full takes 0.4 s, and back 1.25 s, whatever the sound does. That is not slow enough by itself: what keeps it
// within the limit for flashes is how little shows between the panes (measured: 9 767 px of 21 824). Measure again if that grows.
import QtQuick
import QtQml.Models
import QtQuick.Shapes

Item {
    id: light
    clip: true

    // The sessions it listens to; one that is muted gives silence.
    property var sessions: []
    property real low: 0
    property real rest: 0
    property point asked
    property double heardAt: 0
    property double movedAt: Date.now()
    function towards(now, asked, seconds) { return asked > now ? Math.min(asked, now + 2.5 * seconds) : Math.max(asked, now - 0.8 * seconds) }
    function move() {
        var now = Date.now()
        if (now - movedAt < 30)
            return
        if (now - heardAt >= 100) {
            heardAt = now
            var levels = sessions.map(function (one) { return one.soundLevel() })
            asked = Qt.point(Math.max(0, ...levels.map(function (level) { return level.x })),
                             Math.max(0, ...levels.map(function (level) { return level.y })))
        }
        var seconds = Math.min(0.1, (now - movedAt) / 1000) // after a picture that stood still, no jump
        movedAt = now
        low = towards(low, asked.x, seconds)
        rest = towards(rest, asked.y, seconds)
    }

    Instantiator {
        model: light.sessions
        delegate: Connections {
            required property var modelData
            target: modelData.video
            function onDelivered() { light.move() }
        }
    }

    // A round light in a corner of the window.
    component Glow: Shape {
        id: glow
        required property real level
        required property color tone
        required property real cornerX
        required property real cornerY
        readonly property real reach: 0.75 * Math.max(width, height)
        anchors.fill: parent
        opacity: Theme.soundGlow * level
        scale: 1 + 0.15 * level
        transformOrigin: cornerX > 0 ? Item.TopRight : Item.BottomLeft
        ShapePath {
            strokeWidth: -1
            fillGradient: RadialGradient {
                centerX: glow.cornerX
                centerY: glow.cornerY
                centerRadius: glow.reach
                focalX: centerX
                focalY: centerY
                GradientStop { position: 0; color: glow.tone }
                GradientStop { position: 0.5; color: Theme.alpha(glow.tone, 0.45) }
                GradientStop { position: 1; color: Theme.alpha(glow.tone, 0) }
            }
            startX: 0; startY: 0
            PathLine { x: glow.width; y: 0 }
            PathLine { x: glow.width; y: glow.height }
            PathLine { x: 0; y: glow.height }
            PathLine { x: 0; y: 0 }
        }
    }
    Glow {
        visible: !field.visible
        level: light.low
        tone: Theme.buttonPrimaryFill
        cornerX: 0
        cornerY: height
    }
    Glow {
        visible: !field.visible
        level: light.rest
        tone: Theme.accent
        cornerX: width
        cornerY: 0
    }

    Image {
        id: field
        anchors.fill: parent
        visible: Theme.soundLines.toString().length > 0 && app.backgroundUrl.length === 0 // behind a picture of one's own there is no field
        source: Theme.soundLines
        fillMode: Image.PreserveAspectCrop
        opacity: Theme.soundGlow * Math.max(light.low, light.rest)
    }
}
