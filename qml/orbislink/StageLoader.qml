// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Where a game is on its way to the console, as a ring that fills up with a
// symbol in the middle. Each step has its own colour and its own symbol, so
// a glance says which one it is:
//
// * converting — amber, a disc;
// * sending    — blue, an arrow up;
// * receiving  — blue, an arrow down (a copy coming to this PC);
// * installing — green, a box.
//
// Waiting for its turn (another game is being converted, sent or
// installed) it stands by: a quiet grey ring around the step's symbol. When
// a step begins, its symbol pulses three beats (the one Pulse rhythm, Motion
// Full only) and then stays still: the ring's fill is what moves.
//
// Finished steps keep the colour with a still symbol (✓, or ! on failure,
// ✕ in grey when cancelled); a journey over and done ("done") is green
// with a ✓.
import QtQuick

Item {
    id: loader

    property string stage: ""
    property real percent: 0
    // Queued, not started: it stands by.
    property bool waiting: false

    readonly property bool converting: stage === "converting" || stage === "converted"
    readonly property bool sending: stage === "sending" || stage === "sent"
    readonly property bool receiving: stage === "receiving" || stage === "received"
    readonly property bool installing: stage === "installing" || stage === "installed"
    readonly property bool active: stage === "waiting" || stage === "converting"
                                   || stage === "sending" || stage === "receiving" || stage === "installing"
    readonly property bool standing: stage === "waiting" || (waiting && active)
    readonly property color tone: stage === "error" ? Theme.error
                                : stage === "done" ? Theme.ok
                                : standing ? Theme.textSecondary
                                // Green is only "done" and yellow only a warning where the accent says "at work".
                                : Theme.accentLabels && active ? Theme.accent
                                : converting ? Theme.warn
                                : sending || receiving ? Theme.accent
                                : installing ? Theme.ok
                                : Theme.textSecondary

    // There a job that waits has its picture and its place in the list, and no ring.
    readonly property bool needless: Theme.accentLabels && standing
    opacity: needless ? 0 : 1

    implicitWidth: Theme.iconHero
    implicitHeight: Theme.iconHero

    // The track and the filled part.
    Canvas {
        id: ring
        anchors.fill: parent
        readonly property real fill: loader.standing ? 0
                                   : loader.active ? Math.max(0.04, Math.min(1, loader.percent / 100))
                                   : 1
        onFillChanged: requestPaint()
        Connections {
            target: loader
            function onToneChanged() { ring.requestPaint() }
            function onStandingChanged() { ring.requestPaint() }
        }
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            // A fine ring: the track faint, the part done in the step's
            // colour.
            var r = width / 2 - 2.5
            ctx.lineWidth = Math.max(2, Math.round(width / 16))
            ctx.lineCap = "round"
            ctx.strokeStyle = Theme.alpha(loader.tone, loader.standing ? 0.32 : 0.18)
            ctx.beginPath()
            ctx.arc(width / 2, height / 2, r, 0, 2 * Math.PI)
            ctx.stroke()
            if (fill <= 0)
                return
            ctx.strokeStyle = loader.tone
            ctx.beginPath()
            ctx.arc(width / 2, height / 2, r, -Math.PI / 2, -Math.PI / 2 + 2 * Math.PI * fill)
            ctx.stroke()
        }
    }

    Icon {
        id: glyph
        anchors.centerIn: parent
        name: loader.stage === "error" ? "alert"
            : loader.stage === "cancelled" ? "close"
            : !loader.active ? "check"
            : loader.stage === "waiting" ? "history"
            : loader.converting ? "disc"
            : loader.sending ? "upload"
            : loader.receiving ? "download"
            : "package"
        // In step with the ring, at any size.
        size: Math.max(10, Math.round(loader.width * 0.45))
        color: loader.tone
    }

    // A step begins (or it starts to wait): the symbol pulses three beats,
    // then stays still; the ring says the rest. Motion Full only.
    onStageChanged: if (active) beats.restart()
    onStandingChanged: if (active) beats.restart()
    SequentialAnimation {
        id: beats
        running: loader.active && loader.visible && Theme.loops
        loops: Theme.pulseBeatsMax
        onRunningChanged: if (!running) glyph.opacity = 1
        NumberAnimation { target: glyph; property: "opacity"; to: Theme.pulseDimOpacity; duration: Theme.pulseBeat / 2 }
        NumberAnimation { target: glyph; property: "opacity"; to: 1; duration: Theme.pulseBeat / 2 }
    }
}
