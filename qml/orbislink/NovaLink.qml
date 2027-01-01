// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The console and this PC as the two ends of a cable, and the cable as the
// state: whole while NOVA answers; cut on the console's side when it does
// not; only dashes while it was never made. The page's one button sits in the
// gap: it is the piece that is missing. When the console has to restart first,
// the three steps are under it and the button is the last of them
// (NovaSteps.qml). What is shown is novaState's; the words say all of it too.
import QtQuick

Plate {
    id: root

    // A low window: smaller ends and less air, so the button is in sight.
    property bool shallow: false
    // The window can be seen: else nothing moves.
    property bool awake: true
    property bool available: true
    signal mainClicked()
    signal reconnectClicked()
    signal checkClicked()
    signal connectClicked()

    readonly property string state_: novaState.name
    readonly property string action: novaState.panel.action || ""
    readonly property bool restartFirst: novaState.panel.restartFirst === true
    // What waits for a restart of the console: a newer NOVA, or what was chosen on this page.
    readonly property bool pending: restartFirst
                                    || (novaState.waits && (state_ === "on" || state_ === "silent" || state_ === "busy"))
    readonly property string updateText: qsTr("Update")
    readonly property string mainText: action === "connect" ? qsTr("Connect NOVA") : action === "pair" ? qsTr("Pair")
        : action === "reconnect" ? qsTr("Reconnect") : action === "update" ? updateText
        : action === "install" ? qsTr("Install") : action === "check" ? qsTr("Check again") : ""
    // While NOVA runs, "Check again" is a small button under the words: nothing is missing.
    readonly property bool inGap: mainText.length > 0 && !pending && !(state_ === "on" && action === "check")
    readonly property string version: novaState.unbroken(novaState.panel.version || "")
    readonly property string newest: novaState.unbroken(novaState.panel.newest || "")

    readonly property string heading: state_ === "on"
        ? (action === "update" ? qsTr("There is a newer version")
           : action === "pair" ? qsTr("Connected, one permission is missing")
           : novaState.waits ? qsTr("Connected, the console still has to restart") : qsTr("Connected"))
        : state_ === "silent" ? (pending ? qsTr("Waiting for the console") : qsTr("No answer"))
        : state_ === "busy" ? qsTr("Working…")
        : state_ === "error" ? qsTr("Could not connect") : qsTr("Not connected")
    readonly property string sentence: {
        const console_ = novaState.consoleName
        if (state_ === "busy")
            return novaState.message.length > 0 && !novaState.failedMessage ? novaState.message : qsTr("Talking to %1.").arg(console_)
        if (state_ === "error")
            return (novaState.failedMessage ? qsTr("The last try with %1 did not work. The reason is below.")
                                            : qsTr("The last try with %1 did not work.")).arg(console_)
        if (state_ === "on") {
            if (action === "update")
                return qsTr("%1 has NOVA %2. These three steps move it to %3.").arg(console_).arg(version).arg(newest)
            if (action === "install")
                return qsTr("%1 has NOVA %2: it does not say exactly which one. These three steps install the newest, %3.")
                       .arg(console_).arg(version).arg(newest)
            if (action === "pair")
                return qsTr("The notices need a permission this PC was paired without. Pair it again to use them.")
            if (novaState.waits)
                return qsTr("What you chose starts to work after these three steps.")
            return version.length > 0 ? qsTr("NOVA is running on %1. Version %2.").arg(console_).arg(version)
                                      : qsTr("NOVA is running on %1.").arg(console_)
        }
        if (state_ === "silent") {
            if (pending)
                return qsTr("Once the jailbreak is running on %1, press “%2”.").arg(console_).arg(mainText)
            if (action === "update")
                return qsTr("%1 is paired, but NOVA does not answer. With the jailbreak running, “%2” installs %3.")
                       .arg(console_).arg(updateText).arg(newest)
            return qsTr("%1 is paired, but NOVA does not answer. If you restarted it, run the jailbreak first.").arg(console_)
        }
        if (action === "pair")
            return qsTr("NOVA is running on %1, and this PC is not paired with it yet. NOVA gives a code, and you type it here.")
                   .arg(console_)
        if (action === "check")
            return qsTr("NOVA is running on %1, and this PC is not logged in to it.").arg(console_)
        return qsTr("With the jailbreak running on %1, the app sends NOVA and pairs this PC. The first time, it asks you to confirm.")
               .arg(console_)
    }

    readonly property color tone: state_ === "busy" ? Theme.progressFill : Theme.stateColor(novaState.mark)
    readonly property bool narrow: width < 640
    readonly property int seal: shallow ? 52 : narrow ? 68 : 88
    readonly property int side: shallow || narrow ? 112 : 152
    readonly property int edge: shallow || narrow ? Theme.space3 : Theme.space6
    readonly property int half: inGap ? Math.round(mainButton.height / 2) : Theme.space2
    // A heading as wide as the cable is over the seals too: they go down, clear of it.
    readonly property real lineY: headingRow.y + headingRow.height
                                  + Math.max((shallow ? Theme.space2 : Theme.space3) + half,
                                             headingRow.width > cable.width - Theme.space2 ? seal / 2 + Theme.space1 : 0)
    readonly property real told: Math.max(said.y + said.height, consoleEnd.y + consoleEnd.height, pcEnd.y + pcEnd.height)
    implicitHeight: (steps.visible ? steps.y + steps.height : told) + (shallow ? Theme.space3 : padding)

    // One end of the cable: a round seal, its name and one fact.
    component End: Item {
        id: end
        property string letters: ""
        property string name: ""
        property string detail: ""
        property bool lit: false
        width: root.side
        y: root.lineY - root.seal / 2
        height: words.y + words.height
        Rectangle {
            objectName: "novaSeal"
            anchors.horizontalCenter: parent.horizontalCenter
            width: root.seal
            height: root.seal
            radius: Theme.corner(width)
            color: end.lit ? Theme.withAlpha(root.tone, 0.16) : Theme.tagFill
            border.width: 2 * Theme.hairline
            border.color: end.lit ? root.tone : Theme.strokeControl
            Text {
                textFormat: Text.PlainText
                visible: end.letters.length > 0
                anchors.centerIn: parent
                text: end.letters
                color: Theme.textPrimary
                font: root.shallow ? Theme.typeBodyStrong : Theme.typeHeading
            }
            Icon {
                visible: end.letters.length === 0
                anchors.centerIn: parent
                name: end === pcEnd ? "monitor" : "gamepad"
                size: root.shallow ? Theme.iconEmpty : Theme.space8
                color: Theme.textPrimary
            }
        }
        Column {
            id: words
            y: root.seal + (root.shallow ? Theme.space1 : Theme.space2)
            width: parent.width
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: end.name
                textFormat: Text.PlainText
                color: Theme.textPrimary
                font: Theme.typeBodyStrong
                wrapMode: Text.Wrap
            }
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: end.detail
                textFormat: Text.PlainText
                color: Theme.textSecondary
                font: Theme.typeCaption
                wrapMode: Text.Wrap
            }
        }
    }

    // The console lights up only when NOVA answers from it.
    End {
        id: consoleEnd
        x: root.edge
        letters: novaState.type === "ps4" ? qsTr("PS4") : novaState.type === "ps5" ? qsTr("PS5") : ""
        name: novaState.consoleName
        detail: novaState.address
        lit: root.state_ === "on"
    }
    End {
        id: pcEnd
        x: root.width - width - root.edge
        name: qsTr("This PC")
        detail: novaState.paired ? qsTr("paired") : qsTr("not paired")
        lit: root.state_ === "on" || (novaState.paired && root.state_ !== "busy")
    }

    // The cable, in one drawing, from ring to ring, with room for the button.
    Canvas {
        id: cable
        objectName: "novaCable"
        x: consoleEnd.x + (consoleEnd.width + root.seal) / 2
        width: pcEnd.x + (pcEnd.width - root.seal) / 2 - x
        height: Theme.space8
        y: root.lineY - height / 2
        readonly property real room: root.inGap ? mainButton.width : 0
        // Joined, it grows from this PC to the console.
        property real joined: root.state_ === "on" ? 1 : 0
        Behavior on joined {
            enabled: root.awake
            NumberAnimation { duration: Theme.slow; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease }
        }
        // The dashes run to the console while something is under way.
        property real run: 0
        readonly property bool moving: root.state_ === "busy" && root.awake && Theme.loops
        NumberAnimation on run {
            running: cable.moving && Theme.loops
            from: 0
            to: 18
            duration: Theme.spinnerTurn
            loops: Animation.Infinite
        }
        readonly property var look: [root.state_, room, joined, run, width, root.tone, Theme.textSecondary]
        onLookChanged: requestPaint()
        onPaint: {
            const c = getContext("2d"), m = height / 2, w = width
            const left = (w - room) / 2, right = (w + room) / 2
            c.reset()
            c.lineCap = "round"
            // A wide faint sleeve and a bright core.
            function piece(a, b) {
                if (b - a < 8)
                    return
                c.strokeStyle = Theme.withAlpha(root.tone, 0.22)
                c.lineWidth = 12
                c.beginPath(); c.moveTo(a + 6, m); c.lineTo(b - 6, m); c.stroke()
                c.strokeStyle = root.tone
                c.lineWidth = 4
                c.beginPath(); c.moveTo(a + 2, m); c.lineTo(b - 2, m); c.stroke()
            }
            // By hand: Qt 6.4's Canvas has no setLineDash.
            function dashes(a, b, tone, shift) {
                c.strokeStyle = tone
                c.lineWidth = 4
                const n = Math.floor((b - a + 6) / 18)
                let x = a + 2 + (b - a - (n * 18 - 6)) / 2
                for (let i = 0; i < n; ++i, x += 18) {
                    c.beginPath()
                    c.moveTo(Math.max(a + 2, x - shift), m)
                    c.lineTo(Math.max(a + 2, x - shift + 8), m)
                    c.stroke()
                }
            }
            if (root.state_ === "on") {
                if (room > 0) {
                    piece(0, left)
                    piece(right, w)
                } else {
                    piece(w * (1 - joined), w)
                }
            } else if (root.state_ === "busy") {
                dashes(0, w, root.tone, run)
            } else if (root.state_ === "off") {
                dashes(8, left - 8, Theme.textSecondary, 0)
                dashes(right + 8, w - 8, Theme.textSecondary, 0)
            } else {
                // It leaves this PC and is cut before the console: a bar for no answer, a cross for an error.
                const cut = left / 2
                if (room > 0)
                    piece(right, w)
                piece(cut + 14, room > 0 ? left : w)
                dashes(4, cut - 14, Theme.textSecondary, 0)
                c.strokeStyle = root.tone
                c.lineWidth = 3
                c.beginPath()
                if (root.state_ === "error") {
                    c.moveTo(cut - 6, m - 6); c.lineTo(cut + 6, m + 6)
                    c.moveTo(cut + 6, m - 6); c.lineTo(cut - 6, m + 6)
                } else {
                    c.moveTo(cut - 7, m + 9); c.lineTo(cut - 1, m - 9)
                    c.moveTo(cut + 1, m + 9); c.lineTo(cut + 7, m - 9)
                }
                c.stroke()
            }
        }
    }

    Row {
        id: headingRow
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.shallow ? Theme.space3 : root.padding
        spacing: Theme.space2
        StateMark {
            y: Math.round((Theme.lineHeading - height) / 2)
            state_: novaState.mark
        }
        Text {
            textFormat: Text.PlainText
            objectName: "novaHeading"
            width: Math.min(implicitWidth, root.width - 2 * root.padding - Theme.space6)
            text: root.heading
            color: Theme.textPrimary
            font: Theme.typeHeading
            wrapMode: Text.WordWrap
            // Read out when the state changes.
            Accessible.role: Accessible.AlertMessage
            Accessible.name: root.heading + ". " + root.sentence
        }
    }

    StyledButton {
        id: mainButton
        objectName: "novaMain"
        visible: root.inGap
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.lineY - height / 2
        primary: true
        large: !root.shallow
        maximumWidth: cable.width - Theme.space4
        enabled: root.available && !nova.busy
        text: root.mainText
        onClicked: root.mainClicked()
    }

    Column {
        id: said
        // Between the two ends; under them on a narrow page.
        readonly property bool under: root.width - 2 * (root.side + root.edge) < 280
        anchors.horizontalCenter: parent.horizontalCenter
        y: under ? Math.max(consoleEnd.y + consoleEnd.height, pcEnd.y + pcEnd.height) + Theme.space3
                 : root.lineY + root.half + (root.shallow ? Theme.space1 : Theme.space3)
        width: Math.min(root.width - 2 * (under ? root.padding : root.side + root.edge + Theme.space2), 560)
        spacing: root.shallow ? Theme.space1 : Theme.space2
        Text {
            objectName: "novaSentence"
            // On a narrow page it would push the button out of sight, and steps 2 and 3 say the same.
            visible: !(said.under && root.pending && root.state_ === "silent")
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: root.sentence
            textFormat: Text.PlainText
            color: Theme.textSecondary
            font: Theme.typeBody
            wrapMode: Text.Wrap
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: Theme.space2
            StyledButton {
                objectName: "novaReconnect"
                visible: novaState.panel.orReconnect === true && !nova.busy
                chip: true
                text: qsTr("Reconnect")
                onClicked: root.reconnectClicked()
            }
            // Reconnect sends the file kept here: the way to the newest one, or to a file from this PC.
            StyledButton {
                objectName: "novaOther"
                visible: root.action === "reconnect"
                enabled: root.available && !nova.busy
                chip: true
                text: qsTr("Another version…")
                onClicked: root.connectClicked()
            }
            StyledButton {
                objectName: "novaCheck"
                visible: root.state_ === "on"
                enabled: !nova.busy
                chip: true
                iconName: "refresh"
                text: qsTr("Check again")
                onClicked: root.checkClicked()
            }
        }
    }

    NovaSteps {
        id: steps
        visible: root.pending
        x: root.padding
        y: root.told + (root.shallow ? Theme.space2 : Theme.space3)
        width: root.width - 2 * root.padding
        // What it will be once the console is back.
        action: root.state_ !== "on" ? root.mainText : root.action === "check" ? qsTr("Reconnect")
              : root.action === "pair" ? qsTr("Connect NOVA") : root.mainText
        available: root.available
        onActionClicked: root.mainClicked()
    }
}
