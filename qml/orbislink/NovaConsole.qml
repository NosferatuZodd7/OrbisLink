// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The console itself on NOVA's page (NovaView.qml): how it is now, turning it off and restarting it, and its own queue of
// installs. Only what its NOVA says is shown: a reading that does not come has no line, and nothing here is guessed.
// The readings come from NovaController, which NovaSpace.qml has read; the rest goes to NovaConsoleController.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: root

    // Side by side, or one under the other.
    property bool wide: true
    // For its words: sizes, and the locale numbers are written in.
    required property NovaSpace space
    // The card is on the screen of a console that this PC is logged in to.
    property bool follows: false
    spacing: Theme.space3

    signal pairAgain()

    // ── since the page was opened: each reading, the last 72 (6 minutes, as NovaController asks every 5 s)
    property var cpu: []
    property var soc: []
    property var times: []
    readonly property real seconds: times.length > 1 ? (times[times.length - 1] - times[0]) / 1000 : 0
    property bool waited: false
    function reading(name) { const value = novaState.sensors[name]; return value === undefined ? null : value }
    function keep() {
        waited = true
        times = times.concat([Date.now()]).slice(-72)
        cpu = cpu.concat([reading("cpu.temperature")]).slice(-72)
        soc = soc.concat([reading("soc.temperature")]).slice(-72)
    }
    function begin() {
        cpu = []
        soc = []
        times = []
        waited = false
        if (anyReading) // from the last time it was seen, still good
            keep()
    }
    onFollowsChanged: {
        if (follows)
            begin()
        followInstalls()
    }
    Connections {
        target: nova
        function onSensorsRead() { if (root.follows) root.keep() }
    }
    Connections {
        target: novaState
        function onConsoleIdChanged() { root.begin(); root.followInstalls() }
        function onPortChanged() { root.followInstalls() }
        function onInstallsStateChanged() { root.followInstalls() }
    }
    function followInstalls() {
        if (follows && novaState.installsState === "ready")
            novaConsole.watchInstalls(novaState.consoleId, novaState.address, novaState.port)
        else
            novaConsole.stopInstalls()
    }
    Component.onCompleted: if (follows) { begin(); followInstalls() }
    Component.onDestruction: novaConsole.stopInstalls()

    readonly property bool anyReading: Object.keys(novaState.sensors).length > 0
    readonly property bool hasCpu: cpu.some(function (v) { return v !== null })
    readonly property bool hasSoc: soc.some(function (v) { return v !== null })
    readonly property real memory: {
        const used = reading("memory.used"), total = reading("memory.total")
        return used !== null && total > 0 ? used / total : -1
    }
    readonly property var bars: [
        { label: qsTr("Fan"), value: reading("fan.duty") },
        { label: qsTr("Processor in use"), value: reading("cpu.load") },
        { label: qsTr("The game's memory"), value: memory < 0 ? null : memory }
    ].filter(function (bar) { return bar.value !== null })
    function since(seconds) {
        const minutes = Math.floor(seconds / 60), hours = Math.floor(minutes / 60)
        return hours >= 24 ? qsTr("%1 d %2 h").arg(Math.floor(hours / 24)).arg(hours % 24)
             : hours > 0 ? qsTr("%1 h %2 min").arg(hours).arg(minutes % 60) : qsTr("%1 min").arg(minutes)
    }

    // ── what it may do
    readonly property bool powerBusy: novaConsole.powerBusy && novaConsole.powerAddress === novaState.address
    readonly property bool mayPower: novaState.powerState === "ready" && !novaConsole.powerBusy && !nova.busy
    property string inTheWay: ""
    property bool restart: false
    function askPower(again) {
        const before = novaConsole.beforePower(novaState.address)
        inTheWay = before.blocked
        if (inTheWay.length > 0)
            return
        restart = again
        powerConfirm.warning = before.installing.length > 0
            ? qsTr("The console is installing «%1»: that would stop halfway.").arg(before.installing) : ""
        powerConfirm.open()
    }
    ConfirmDialog {
        id: powerConfirm
        objectName: "novaPowerConfirm"
        heading: root.restart ? qsTr("Restart %1?").arg(novaState.consoleName) : qsTr("Turn %1 off?").arg(novaState.consoleName)
        body: qsTr("What is open on it closes, and what a game has not saved is lost. The jailbreak and NOVA stop too: run them "
                   + "again once the console is back on. Remote Play from this app closes first.")
        confirmText: root.restart ? qsTr("Restart") : qsTr("Turn off")
        onConfirmed: novaConsole.power(novaState.consoleId, novaState.address, novaState.port, root.restart)
    }
    ConfirmDialog {
        id: controlConfirm
        objectName: "novaControlConfirm"
        harmless: true
        heading: qsTr("Let this PC control the console?")
        body: qsTr("This PC can then turn the console off, restart it, and install what is already on it. It is saved in NOVA's "
                   + "settings on the console and works once the console was restarted; a code on the TV then gives it to this PC alone.")
        confirmText: qsTr("Allow")
        onConfirmed: nova.allowControl(novaState.consoleId, novaState.address, novaState.ftpPort)
    }
    ConfirmDialog {
        id: toolboxConfirm
        objectName: "novaToolboxConfirm"
        heading: qsTr("Send NOVA's toolbox all the same?")
        body: qsTr("NOVA cannot tell whether nexHEN, etaHEN or OnionHEN is running on the console. Two of them at once can hang it. "
                   + "Send it only if you ran none of them since the console was turned on.")
        confirmText: qsTr("Send")
        onConfirmed: nova.sendToolbox(novaState.consoleId, novaState.address, true)
    }
    Connections {
        target: nova
        function onToolboxAsked() { if (root.follows) toolboxConfirm.open() }
    }

    // A line of the card at the side.
    component Row: ColumnLayout {
        property string label: ""
        property string value: ""
        property string more: ""
        Layout.fillWidth: true
        spacing: Theme.space2
        Accessible.role: Accessible.StaticText
        Accessible.name: label + ": " + value + " " + more
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space1
            ElideText {
                Layout.fillWidth: true
                text: parent.parent.label
                color: Theme.textSecondary
            }
            Text {
                textFormat: Text.PlainText
                text: parent.parent.value
                color: Theme.textPrimary
                font: Theme.typeBodyStrong
            }
            Text {
                textFormat: Text.PlainText
                visible: text.length > 0
                text: parent.parent.more
                color: Theme.textSecondary
                font: Theme.typeCaption
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Theme.hairline
            color: Theme.divider
        }
    }

    GridLayout {
        Layout.fillWidth: true
        columns: root.wide ? 2 : 1
        columnSpacing: Theme.space3
        rowSpacing: Theme.space3

        // ── how it is
        NovaParts.Card {
            objectName: "novaNow"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredWidth: 65

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2
                NovaParts.Heading { text: qsTr("Now") }
                Text {
                    textFormat: Text.PlainText
                    visible: root.hasCpu || root.hasSoc
                    text: qsTr("Since you opened this page")
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                }
            }
            GridLayout {
                visible: root.hasCpu || root.hasSoc
                Layout.fillWidth: true
                columns: root.hasCpu && root.hasSoc ? 2 : 1
                columnSpacing: Theme.space6
                NovaChart {
                    visible: root.hasCpu
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    label: qsTr("Processor")
                    values: root.cpu
                    seconds: root.seconds
                }
                NovaChart {
                    visible: root.hasSoc
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    label: qsTr("Chip")
                    values: root.soc
                    seconds: root.seconds
                }
            }
            Rectangle {
                visible: root.bars.length > 0 && (root.hasCpu || root.hasSoc)
                Layout.fillWidth: true
                implicitHeight: Theme.hairline
                color: Theme.divider
            }
            RowLayout {
                visible: root.bars.length > 0
                Layout.fillWidth: true
                spacing: Theme.space6
                Repeater {
                    model: root.bars.length
                    ColumnLayout {
                        id: bar
                        required property int index
                        readonly property var what: root.bars[index] || ({ label: "", value: 0 })
                        readonly property string percent: qsTr("%1%").arg(Math.round(what.value * 100))
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        spacing: Theme.space2
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space2
                            ElideText {
                                Layout.fillWidth: true
                                text: bar.what.label
                            }
                            Text {
                                textFormat: Text.PlainText
                                text: bar.percent
                                color: Theme.textPrimary
                                font: Theme.typeBodyStrong
                            }
                        }
                        ProgressTrack {
                            Layout.fillWidth: true
                            value: bar.what.value
                            fill: Theme.textSecondary
                            Accessible.name: bar.what.label + ": " + bar.percent
                        }
                    }
                }
            }
            NovaParts.Small {
                objectName: "novaNowNote"
                visible: !root.anyReading
                font: Theme.typeBody
                text: novaState.sensorsState === "missing" ? qsTr("The NOVA on the console cannot read its sensors: a newer one does.")
                    : novaState.sensorsState === "off" ? qsTr("The console's sensors are turned off in NOVA's settings. Connecting NOVA turns "
                                                              + "them on, for when the console is next restarted.")
                    : root.waited ? qsTr("The console gives no reading now.") : qsTr("Reading the console…")
            }
            Item { Layout.fillHeight: true }
        }

        // ── which one it is, and its two buttons
        NovaParts.Card {
            objectName: "novaWho"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredWidth: 35

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2
                Icon {
                    name: "gamepad"
                    size: Theme.iconControl
                    color: Theme.textSecondary
                }
                ElideText {
                    Layout.fillWidth: true
                    text: novaState.consoleName
                    font: Theme.typeCardTitle
                }
                Tag {
                    visible: text.length > 0
                    text: novaState.type === "ps5" ? "PS5" : novaState.type === "ps4" ? "PS4" : ""
                }
            }
            Row {
                visible: root.reading("system.uptime") !== null
                label: qsTr("Turned on for")
                value: visible ? root.since(root.reading("system.uptime")) : ""
            }
            Row {
                label: qsTr("HEN")
                value: app.jailbreaks[novaState.address] || qsTr("not known")
            }
            Repeater {
                // The disks that have a number, the console's own first.
                model: novaState.disks.filter(function (disk) { return disk.state === "space" }).slice(0, 3)
                Row {
                    required property var modelData
                    label: modelData.disk === "internal" ? qsTr("Free space") : root.space.diskName(modelData.disk)
                    value: root.space.sizeText(modelData.free)
                    more: qsTr("of %1").arg(root.space.sizeText(modelData.total))
                }
            }
            Item { Layout.fillHeight: true }

            NovaParts.Small {
                objectName: "novaPowerNote"
                visible: text.length > 0
                color: root.inTheWay.length > 0 ? Theme.errorText : Theme.textSecondary
                text: root.inTheWay.length > 0 ? root.inTheWay
                    : novaState.controlWaits ? qsTr("Saved on the console. Restart it, run the jailbreak again and press Reconnect; a code on "
                                                    + "the TV comes last.")
                    : novaState.powerState === "off" ? qsTr("Turning it off or restarting it from here has to be allowed first.")
                    : novaState.powerState === "refused" ? qsTr("The console allows it, and this PC has yet to be given it: pair again.")
                    : novaState.powerState === "missing" ? qsTr("The NOVA on the console cannot turn it off: a newer one does.")
                    : novaState.powerState === "unavailable" ? qsTr("NOVA cannot turn the console off right now.") : ""
            }
            StyledButton {
                objectName: "novaAllowControl"
                visible: novaState.powerState === "off" && !novaState.controlWaits
                enabled: !nova.busy
                text: qsTr("Allow…")
                onClicked: controlConfirm.open()
            }
            StyledButton {
                objectName: "novaPairControl"
                visible: novaState.powerState === "refused"
                enabled: !nova.busy
                iconName: "link"
                text: qsTr("Pair again")
                onClicked: root.pairAgain()
            }
            RowLayout {
                visible: novaState.powerState === "ready" || novaState.powerState === "unavailable"
                Layout.fillWidth: true
                spacing: Theme.space3
                StyledButton {
                    objectName: "novaRestart"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    enabled: root.mayPower
                    iconName: "rotate-ccw"
                    text: qsTr("Restart")
                    onClicked: root.askPower(true)
                }
                StyledButton {
                    objectName: "novaTurnOff"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    enabled: root.mayPower
                    iconName: "power"
                    text: qsTr("Turn off")
                    onClicked: root.askPower(false)
                }
            }
        }
    }

    // ── its own queue of installs (a PS5's: NOVA's toolbox has it)
    NovaParts.Card {
        id: queue
        objectName: "novaInstalls"
        visible: novaState.type === "ps5"
        Layout.fillWidth: true

        readonly property bool ready: novaState.installsState === "ready"
        readonly property var rows: ready ? novaState.installs : []
        readonly property string other: app.jailbreaks[novaState.address] || ""
        function isOver(row) { return row.state !== "waiting" && row.state !== "installing" }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space2
            NovaParts.Heading { text: qsTr("Installs") }
            StyledButton {
                objectName: "novaQueuePause"
                visible: queue.ready && !novaState.installsPaused && queue.rows.some(function (row) { return !queue.isOver(row) })
                chip: true
                enabled: !novaConsole.installsBusy
                text: qsTr("Pause")
                onClicked: novaConsole.queueAction("pause")
            }
            StyledButton {
                objectName: "novaQueueClear"
                visible: queue.rows.some(queue.isOver)
                chip: true
                enabled: !novaConsole.installsBusy
                text: qsTr("Clear finished")
                onClicked: novaConsole.queueAction("clear")
            }
        }
        Banner {
            objectName: "novaQueuePaused"
            visible: queue.ready && novaState.installsPaused
            Layout.fillWidth: true
            tone: "warn"
            text: qsTr("The console's queue is paused: nothing installs until somebody says to go on. After NOVA's toolbox starts "
                       + "again it is always so.")
            StyledButton {
                chip: true
                enabled: !novaConsole.installsBusy
                text: qsTr("Go on")
                onClicked: novaConsole.queueAction("resume")
            }
        }
        Banner {
            visible: novaConsole.installsNote.length > 0 && queue.ready
            Layout.fillWidth: true
            tone: "error"
            text: novaConsole.installsNote
        }
        NovaParts.Small {
            objectName: "novaQueueNote"
            visible: queue.rows.length === 0
            font: Theme.typeBody
            text: queue.ready ? (novaState.installsKnown ? qsTr("The console's queue is empty. What you install from here goes into it once it "
                                                                + "is on the console, and then finishes even with this PC turned off.")
                                                         : qsTr("Reading the console's queue…"))
                : novaState.installsState === "missing" ? qsTr("The NOVA on the console has no queue of installs: a newer one does.")
                : novaState.installsState === "off" || novaState.installsState === "refused"
                  ? qsTr("The console can have a queue of installs of its own, that goes on with this PC turned off. It comes with the "
                         + "permission to control the console, above.")
                : queue.other.length > 0
                  ? qsTr("%1 is running, so the console's own queue is not: installs go through %1, as always.").arg(queue.other)
                  : qsTr("NOVA's toolbox is not running on the console, so its queue of installs is not there.")
        }
        StyledButton {
            objectName: "novaSendToolbox"
            visible: novaState.installsState === "unavailable" && queue.other.length === 0
            enabled: !nova.busy
            iconName: "upload"
            text: qsTr("Send NOVA's toolbox")
            onClicked: nova.sendToolbox(novaState.consoleId, novaState.address)
        }
        Repeater {
            model: queue.rows.length
            ColumnLayout {
                id: entry
                required property int index
                readonly property var row: queue.rows[index] || ({ id: "", title: "", size: 0, state: "", percent: -1, by: "", why: "" })
                readonly property bool over: queue.isOver(row)
                readonly property string word: row.state === "waiting" ? qsTr("waiting", "an install")
                    : row.state === "installing" ? (row.percent >= 0 ? qsTr("installing %1%").arg(row.percent) : qsTr("installing"))
                    : row.state === "installed" ? qsTr("installed", "an install") : row.state === "failed" ? qsTr("not installed")
                    : row.state === "cancelled" ? qsTr("cancelled", "an install") : qsTr("handed to the console")
                readonly property string more: row.state === "failed" ? row.why
                    : row.state === "handed" ? qsTr("Look among the games whether it was installed.") : ""
                Layout.fillWidth: true
                spacing: Theme.space2
                Rectangle {
                    visible: entry.index > 0
                    Layout.fillWidth: true
                    implicitHeight: Theme.hairline
                    color: Theme.divider
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space3
                    Icon {
                        name: entry.row.state === "installed" ? "check-circle" : entry.row.state === "failed" ? "circle-x" : "package"
                        size: Theme.iconControl
                        color: entry.row.state === "installed" ? Theme.ok : entry.row.state === "failed" ? Theme.error : Theme.textSecondary
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space2
                            ElideText {
                                Layout.fillWidth: true
                                text: entry.row.title
                                font: Theme.typeBodyStrong
                            }
                            Text {
                                textFormat: Text.PlainText
                                text: entry.word
                                color: entry.row.state === "failed" ? Theme.errorText : Theme.textPrimary
                                font: Theme.typeBodyStrong
                            }
                        }
                        NovaParts.Small {
                            text: [root.space.sizeText(entry.row.size),
                                   entry.row.by.length > 0 ? qsTr("asked by %1").arg(entry.row.by) : "", entry.more]
                                  .filter(function (part) { return part.length > 0 }).join(" · ")
                        }
                        ProgressTrack {
                            visible: entry.row.state === "installing" && entry.row.percent >= 0
                            Layout.fillWidth: true
                            Layout.topMargin: Theme.space1
                            value: entry.row.percent / 100
                            Accessible.name: entry.row.title + ": " + entry.word
                        }
                    }
                    StyledToolButton {
                        objectName: "novaQueueCancel"
                        // Its place stays, so that the words of every line end together.
                        opacity: entry.over ? 0 : 1
                        enabled: !entry.over && !novaConsole.installsBusy
                        chip: true
                        danger: true
                        iconName: "close"
                        ToolTip.visible: hovered
                        ToolTip.delay: Theme.tooltipDelay
                        ToolTip.text: qsTr("Take it off the console's queue")
                        onClicked: novaConsole.queueAction("cancel", entry.row.id)
                    }
                }
            }
        }
    }
}
