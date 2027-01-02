// SPDX-License-Identifier: AGPL-3.0-or-later
//
// While Remote Play has the stage, the background rests (its drawing would take time from the picture). Over it, and behind
// the panes, a light follows the game's sound: the low notes from one corner, the rest from the other; in Tactical, the lines
// of its field. Nothing is drawn again for it: only opacity and scale change, which is the graphics card's work.
//
// It never flashes: from nothing to full takes 0.4 s, and back 1.25 s, whatever the sound does.
import QtQuick
import QtQuick.Shapes

Item {
    id: light
    clip: true

    // The sessions it listens to; one that is muted gives silence.
    property var sessions: []
    property real low: 0
    property real rest: 0
    function towards(now, asked) { return asked > now ? Math.min(asked, now + 0.25) : Math.max(asked, now - 0.08) }

    Timer {
        property real lowNow: 0
        property real restNow: 0
        interval: 100
        repeat: true
        running: true
        onTriggered: {
            var low = 0
            var rest = 0
            for (var i = 0; i < light.sessions.length; ++i) {
                var level = light.sessions[i].soundLevel()
                low = Math.max(low, level.x)
                rest = Math.max(rest, level.y)
            }
            light.low = lowNow = light.towards(lowNow, low)
            light.rest = restNow = light.towards(restNow, rest)
        }
    }
    Behavior on low { NumberAnimation { duration: Theme.fast } }
    Behavior on rest { NumberAnimation { duration: Theme.fast } }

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
        visible: Theme.soundLines.toString().length > 0
        source: Theme.soundLines
        fillMode: Image.PreserveAspectCrop
        opacity: Theme.soundGlow * Math.max(light.low, light.rest)
    }
}
