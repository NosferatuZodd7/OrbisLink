// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A game of the library, whole: the game, its updates and its DLC, each with a
// round mark to choose it or why it does not go to the console, and one button
// that installs what is chosen. What the console lacks comes chosen; what a
// person changes is kept while the list behind it is read again.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: parts

    property var card: ({})
    readonly property var pieces: card.pieces || []
    // What was chosen or left by hand, by each piece's file; the rest is as the card says.
    property var byHand: ({})
    readonly property string key: card.key || ""
    onKeyChanged: byHand = ({})
    readonly property string address: app.consoleAddress // another console lacks other things
    onAddressChanged: byHand = ({})

    signal install(var paths)
    signal consoles()

    readonly property string consoleName: app.consoleName || ""
    // A PS4 with only its installer answering takes packages too.
    readonly property bool open: app.canUseFtp || app.canInstallDirectly
    readonly property var otherConsoles: app.consoles.filter(function (c) { return c.address !== app.consoleAddress })

    function idOf(piece) { return (piece.ids || [])[0] || "" }
    function wanted(piece) {
        var id = idOf(piece)
        return id.length > 0 && !piece.why && (byHand[id] === undefined ? piece.chosen === true : byHand[id])
    }
    // An update or DLC goes only with its game there, on its way, or chosen here.
    readonly property bool gameGoes: pieces.some(function (p) { return p.kind === "game" && wanted(p) })
    function why(piece) { return piece.why || (piece.kind !== "game" && !card.reach && !gameGoes ? "nogame" : "") }
    readonly property var may: pieces.filter(function (p) { return !p.why && idOf(p).length > 0 })
    readonly property var chosen: pieces.filter(function (p) { return why(p) === "" && wanted(p) })
    readonly property real chosenBytes: chosen.reduce(function (sum, p) { return sum + p.size }, 0)
    readonly property bool noRoom: open && chosen.length > 0 && shelf.room >= 0 && chosenBytes > shelf.room
    readonly property alias button: installButton
    readonly property alias consolesButton: consolesButton

    function toggle(piece) {
        var next = Object.assign({}, byHand)
        var on = !wanted(piece)
        if (on && piece.kind === "game") // one copy of the game at most
            pieces.forEach(function (p) { if (p.kind === "game") next[parts.idOf(p)] = false })
        next[idOf(piece)] = on
        byHand = next
    }
    // "01.12" is "1.12".
    function plain(version) { return (version || "").replace(/^0+(?=\d)/, "") }
    // Why it does not go; or, of an update that goes, what the console has now.
    function says(piece) {
        switch (why(piece)) {
        case "installed": return qsTr("Installed")
        case "queued": return qsTr("In the queue")
        case "old": return qsTr("The console has a newer one")
        case "covered": return qsTr("Not needed: %1 already brings it").arg(plain(piece.there))
        case "nogame": return qsTr("Needs the game")
        case "type": return qsTr("Only for PS5")
        }
        return piece.kind === "update" && piece.there ? qsTr("The console has %1").arg(plain(piece.there)) : ""
    }
    readonly property var stateTag: {
        switch (card.state) {
        case "missing": return { text: qsTr("%n missing", "", card.lacks), tone: "info", icon: "download" }
        case "queued": return { text: qsTr("In the queue"), tone: "info", icon: "arrow-up-down" }
        case "complete": return { text: qsTr("Complete"), tone: "ok", icon: "check" }
        case "there": return { text: qsTr("Installed"), tone: "ok", icon: "check" }
        case "nogame": return { text: qsTr("The game is missing"), tone: "warn", icon: "warning" }
        case "unknown": return { text: qsTr("Not known yet"), tone: "neutral", icon: "" }
        case "type": return { text: qsTr("Only for PS5"), tone: "warn", icon: "warning" }
        }
        return { text: qsTr("To install"), tone: "neutral", icon: "" }
    }
    readonly property var remark: {
        if (card.state === "complete")
            return { text: qsTr("All of it is on %1 already.").arg(consoleName), icon: "check" }
        if (card.state === "there")
            return null
        if (consoleName.length === 0)
            return { text: qsTr("Choose a console to install it."), icon: "plug" }
        if (!open)
            return { text: qsTr("%1 does not answer, so what it has is not known. Turn it on to install.").arg(consoleName), icon: "warning" }
        if (shelf.readingConsole)
            return { text: qsTr("Reading what %1 has…").arg(consoleName), icon: "refresh" }
        if (card.state === "nogame")
            return { text: qsTr("The game is not on this PC, nor on %1. Without it the console takes neither the update nor the DLC.").arg(consoleName), icon: "warning" }
        if (noRoom)
            return { text: qsTr("It does not fit: %1 has %2 left once its queue is done.").arg(consoleName).arg(app.queue.bytesText(Math.max(0, shelf.room))), icon: "warning" }
        return null
    }

    spacing: Theme.space2

    // One package: its mark, or the icon of why it stays; its name; its size.
    component PartRow: PickRow {
        property var piece: ({})
        readonly property string reason: parts.why(piece)
        can: reason === "" && parts.idOf(piece).length > 0
        on: parts.wanted(piece)
        enabled: can && parts.open
        name: piece.kind === "addon" ? (piece.title || qsTr("DLC"))
              : piece.version ? qsTr("Version %1").arg(parts.plain(piece.version))
              : piece.kind === "update" ? qsTr("Update") : qsTr("Game")
        note: parts.says(piece)
        size: piece.sizeText || ""
        iconName: reason === "installed" ? "check" : reason === "queued" ? "arrow-up-down" : "minus"
        iconColor: reason === "installed" ? Theme.ok : reason === "queued" ? Theme.info : Theme.textSecondary
        noteColor: reason === "installed" ? Theme.okText : reason === "queued" ? Theme.infoText : Theme.textSecondary
        onClicked: parts.toggle(piece)
    }

    Repeater {
        model: [["game", qsTr("Game")], ["update", qsTr("Update")], ["addon", qsTr("DLC")]]
        delegate: ColumnLayout {
            id: group
            required property var modelData
            readonly property var rows: parts.pieces.filter(function (p) { return p.kind === modelData[0] })
            visible: rows.length > 0
            Layout.fillWidth: true
            spacing: Theme.space1
            RowLayout {
                Layout.leftMargin: Theme.accentLabels ? 0 : Theme.space2
                spacing: Theme.space2
                Text {
                    textFormat: Text.PlainText
                    text: group.modelData[1]
                    color: Theme.groupLabelText
                    font: Theme.typeGroupLabel
                }
                Tag {
                    visible: group.rows.length > 1
                    text: group.rows.length
                    mono: true
                }
            }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: list.implicitHeight
                radius: Theme.radiusRow
                color: Theme.surfaceSunken
                border.width: Theme.hairline
                border.color: Theme.strokeSubtle
                Column {
                    id: list
                    width: parent.width
                    Repeater {
                        model: group.rows.length
                        delegate: PartRow {
                            required property int index
                            width: list.width
                            piece: group.rows[index] || ({})
                            Rectangle {
                                visible: parent.index > 0
                                x: Theme.space2
                                width: parent.width - 2 * x
                                height: Theme.hairline
                                color: Theme.divider
                            }
                        }
                    }
                }
            }
        }
    }

    RowLayout {
        visible: parts.remark !== null
        Layout.fillWidth: true
        spacing: Theme.space2
        readonly property string icon: parts.remark ? parts.remark.icon : ""
        Icon {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: Math.round((Theme.lineCaption - height) / 2)
            name: parent.icon
            size: Theme.iconInline
            color: name === "check" ? Theme.ok : name === "warning" ? Theme.warn : Theme.textSecondary
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: parts.remark ? parts.remark.text : ""
            color: parent.icon === "check" ? Theme.okText : parent.icon === "warning" ? Theme.warnText : Theme.textSecondary
            font: Theme.typeCaption
            wrapMode: Text.WordWrap
        }
    }

    StyledButton {
        id: installButton
        visible: parts.may.length > 0 && parts.card.state !== "nogame"
        Layout.fillWidth: true
        Layout.topMargin: Theme.space1
        primary: true
        iconName: "download"
        enabled: parts.open && parts.chosen.length > 0 && !parts.noRoom && !shelf.readingConsole
        readonly property bool asOffered: parts.chosen.length === parts.may.length
            || parts.may.every(function (p) { return parts.wanted(p) === (p.chosen === true) })
        readonly property string what: parts.chosen.length === 0 || parts.may.length === 1 ? qsTr("Install")
                                     : !asOffered ? qsTr("Install %n", "", parts.chosen.length)
                                     : parts.card.state === "missing" ? qsTr("Install what is missing") : qsTr("Install all")
        text: parts.chosen.length === 0 ? what : what + " · " + app.queue.bytesText(parts.chosenBytes)
        onClicked: parts.install(parts.chosen.map(parts.idOf))
    }
    StyledButton {
        id: consolesButton
        visible: parts.otherConsoles.length > 0 && parts.pieces.some(function (p) { return parts.idOf(p).length > 0 })
        Layout.fillWidth: true
        Layout.topMargin: Theme.space1
        iconName: "gamepad"
        // All of it is here: only another console may still want it.
        text: parts.card.state === "complete" ? qsTr("Install on another console") : qsTr("Install on several consoles")
        onClicked: parts.consoles()
    }
}
