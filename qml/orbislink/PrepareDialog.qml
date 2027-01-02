// SPDX-License-Identifier: AGPL-3.0-or-later
//
// "Prepare the console": what the app found about the console in use, a line
// for each thing, with at most one button to press (PrepareController). It
// opens by itself the first time, and from then on from the console's card,
// the consoles' page with none yet, and Settings. Opening it only reads;
// what changes something is a button, and the lines follow by themselves.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog

    title: qsTr("Prepare the console")

    readonly property bool hasStream: typeof stream !== "undefined" && stream !== null
    readonly property bool hasNova: typeof nova !== "undefined" && nova !== null && nova.built
    readonly property bool hasConsole: app.consoleAddress.length > 0 && app.consoles.length > 0
    // Another one asked for; with none in use there is nothing else to do.
    property bool changing: false
    readonly property bool choosing: changing || !hasConsole
    readonly property bool searching: hasStream && stream.scanning
    // Not read-only: the layout check fills them in.
    property var lines: prepare.lines
    property var found: hasStream ? stream.scanResults : []
    readonly property var playLine: lines[5] || ({})

    function begin() {
        pressed = false
        changing = false
        open()
        if (choosing)
            search()
    }
    function search() {
        if (hasStream)
            stream.scanNetwork()
    }

    // The ones that answered this search, then the saved ones, with what the app knows of them already.
    readonly property var choices: {
        const all = [], seen = ({})
        for (const one of found) {
            const saved = app.consoles.filter((c) => c.address === one.address)[0]
            seen[one.address] = true
            all.push({ name: saved ? saved.name : one.name, address: one.address, kind: one.kind || (saved ? saved.type : ""),
                       state: one.state, saved: saved !== undefined })
        }
        for (const one of app.consoles)
            if (!seen[one.address])
                all.push({ name: one.name, address: one.address, kind: one.type, state: answering(one.address), saved: true })
        return all
    }
    function answering(address) {
        const seen = !hasStream ? "" : address === stream.address ? stream.consoleState : (stream.consoleStates[address] || {}).state
        return seen === "ready" || seen === "standby" ? seen
             : app.ftpReachable[address] === true || (address === app.consoleAddress && app.ftpState === "available") ? "ftp" : ""
    }
    // The first start is over once a console is chosen, or this was closed.
    function firstRunOver() {
        if (!app.settingsMap().firstRunDone)
            app.applySettings({ "firstRunDone": true })
    }
    function choose(one) {
        const block = one.address === app.consoleAddress ? "" : app.consoleSwitchBlock()
        if (block.length > 0) {
            toast.show(block, true)
            return
        }
        if (one.saved)
            app.selectConsole(one.address)
        else
            app.addConsole(one.name, one.address, one.kind, true, "remoteplay")
        changing = false
        firstRunOver()
        keepKeys()
    }
    // What had the keyboard is gone with the list or a button: it goes on from that line's, or from the first one's.
    function keepKeys(index) {
        Qt.callLater(() => {
            const line = lineRepeater.itemAt(index || 0)
            const at = line && line.button.visible ? line : lineRepeater.itemAt(0)
            if (!opened || !at)
                return
            at.button.focus = false // the ring shows only for a focus that is new
            at.button.forceActiveFocus(Qt.TabFocusReason)
        })
    }

    // A button is off while NOVA works, and a button that is off loses the keyboard.
    readonly property bool working: hasNova && nova.busy
    onWorkingChanged: {
        const at = contentItem.Window.activeFocusItem
        if (!working && opened && (!at || typeof at.clicked !== "function")
                && ![pairDialog, connectDialog, registerDialog, byHandDialog, addDialog, allowQuestion, kindQuestion].some((one) => one.opened))
            keepKeys(5)
    }

    onClosed: {
        reconnecting = false
        firstRunOver()
    }

    function act(line) {
        const id = novaState.consoleId, address = novaState.address
        switch (line.action) {
        case "change":
            changing = true
            search()
            break
        case "kind":
            kindQuestion.opener = lineRepeater.itemAt(0).button // its own goes with the answer
            kindQuestion.open()
            break
        case "usual-port":
            app.useInstallerPort(prepare.installerPort())
            break
        case "connect":
        case "update":
        case "install":
            connectDialog.start("connect", id, address, novaState.type === "ps5", novaState.ftpPort, novaState.type === "ps5")
            break
        case "reconnect":
            reconnect()
            break
        case "pair":
            pairDialog.start(id, address, novaState.port, novaState.noticesOn, novaState.type === "ps5")
            break
        case "check":
            nova.refresh(id, address, novaState.port)
            break
        case "register":
            registerDialog.begin()
            break
        case "allow":
            allowQuestion.open()
            break
        case "by-hand":
            byHandDialog.open()
        }
    }

    // NOVA's settings are not the ones last saved: asked here for what was started here (NovaView.qml asks for its own).
    property bool reconnecting: false
    property bool allowing: false
    // Turned on, put to rest or turned off while this is open: the lines follow. Nothing asks once it is closed.
    Timer {
        running: dialog.opened && !dialog.choosing
        interval: 8000
        repeat: true
        triggeredOnStart: true
        onTriggered: {
            if (dialog.hasStream)
                stream.lookAgain()
            app.lookAgain()
        }
    }
    // What was pressed here failed, while NOVA itself goes on connected: its line has no room for it.
    property bool pressed: false
    readonly property string failure: pressed && novaState.failedMessage && (!lines[4] || lines[4].text !== novaState.message)
                                      ? novaState.message : ""
    onFailureChanged: if (failure.length > 0) body.contentY = 0
    // What takes packages works: what is left is to send one.
    readonly property bool installsNow: lines.length > 3 && lines.slice(0, 4).every((line) => line.state === "ready")
    function reconnect(settings) {
        reconnecting = true
        nova.reconnectNova(novaState.consoleId, novaState.address, novaState.ftpPort, settings || "")
    }
    function allow(settings) {
        allowing = true
        pressed = true
        nova.allowRegister(novaState.consoleId, novaState.address, novaState.ftpPort, settings || "")
    }
    Connections {
        target: dialog.hasNova && dialog.opened ? nova : null
        function onSettingsAsked(functions) {
            if (connectDialog.opened)
                return
            dialog.allowing = functions
            connectDialog.askSettings()
        }
    }

    contentItem: GlassDialog.Body {
        id: body
        spacing: Theme.space3

        // On top, seen whatever the height.
        Banner {
            visible: !dialog.choosing && dialog.failure.length > 0
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            tone: "error"
            text: dialog.failure
        }

        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            text: dialog.choosing
                  ? qsTr("Turn the console on, on the same network as this PC, and choose it here.")
                  : dialog.installsNow ? qsTr("Ready to install. Next: close this and drag .pkg files onto the window.")
                  : qsTr("The app looks at the console by itself. Nothing on it changes until you press a button.")
        }

        // ── Which console: the ones that answer on the network, and the saved ones.
        RowLayout {
            Layout.fillWidth: true
            visible: dialog.choosing
            spacing: Theme.space2
            Eyebrow {
                Layout.fillWidth: true
                text: qsTr("On the network")
            }
            StyledButton {
                visible: dialog.hasStream
                enabled: !dialog.searching
                chip: true
                subtle: true
                iconName: dialog.searching ? "loader" : "refresh"
                text: dialog.searching ? qsTr("Searching…") : qsTr("Search again")
                onClicked: dialog.search()
            }
        }
        Plate {
            Layout.fillWidth: true
            visible: dialog.choosing
            level: "sunken"
            implicitHeight: choiceColumn.implicitHeight + 2 * Theme.space1

            ColumnLayout {
                id: choiceColumn
                x: Theme.space1
                y: Theme.space1
                width: parent.width - 2 * Theme.space1
                spacing: 0

                Repeater {
                    model: dialog.searching && dialog.choices.length === 0 ? 2 : 0
                    SkeletonRow {
                        Layout.fillWidth: true
                        flat: true
                        delay: index * Theme.fast
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    Layout.margins: Theme.rowPadding
                    visible: !dialog.searching && dialog.choices.length === 0
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font: Theme.typeBody
                    text: !dialog.hasStream
                          ? qsTr("This version cannot search the network: type the console's address.")
                          : qsTr("No console answered. Check that it is on, not in rest mode, and on the same network. Remote "
                                 + "Play has to be on in its settings, or the jailbreak's FTP running.")
                }
                Repeater {
                    model: dialog.choosing ? dialog.choices : []
                    ListRow {
                        Layout.fillWidth: true
                        title: modelData.name.length > 0 ? modelData.name : modelData.address
                        meta: modelData.address + "  ·  "
                              + (modelData.state === "ftp" ? qsTr("its FTP server answered (Remote Play did not)")
                                 : modelData.state === "standby" ? qsTr("in rest mode")
                                 : modelData.state !== "" ? qsTr("ready")
                                 : dialog.searching ? qsTr("saved here") : qsTr("saved here, no answer now"))
                        leading: Tag {
                            mono: true
                            text: modelData.kind === "ps5" ? "PS5" : modelData.kind === "ps4" ? "PS4" : "FTP"
                        }
                        onActivated: dialog.choose(modelData)
                        StyledButton {
                            chip: true
                            text: qsTr("Use this one")
                            onClicked: dialog.choose(modelData)
                        }
                    }
                }
            }
        }

        // ── What was found about it.
        Plate {
            Layout.fillWidth: true
            visible: !dialog.choosing
            level: "sunken"
            implicitHeight: lineColumn.implicitHeight + 2 * Theme.space1

            ColumnLayout {
                id: lineColumn
                x: Theme.rowPadding
                y: Theme.space1
                width: parent.width - 2 * Theme.rowPadding
                spacing: 0

                Repeater {
                    id: lineRepeater
                    // Counted, not listed: a new list would delete the button that has the keyboard.
                    model: dialog.lines.length
                    ColumnLayout {
                        id: row
                        required property int index
                        readonly property var line: dialog.lines[index] || ({})
                        readonly property alias button: lineButton
                        Layout.fillWidth: true
                        spacing: 0
                        Accessible.role: Accessible.ListItem
                        Accessible.name: (line.title || "") + ", " + (line.stateText || "") + ". " + (line.text || "")

                        EngravedRule {
                            Layout.fillWidth: true
                            visible: row.index > 0
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: Theme.space2
                            Layout.bottomMargin: Theme.space2
                            spacing: Theme.space3
                            StateMark {
                                Layout.alignment: Qt.AlignTop
                                state_: row.line.state === "ready" ? "available" : row.line.state === "needs" ? "silent"
                                      : row.line.state === "checking" ? "checking" : "not-applicable"
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: Theme.space1
                                Row {
                                    id: head
                                    Layout.fillWidth: true
                                    spacing: Theme.space2
                                    ElideText {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: Math.min(implicitWidth, head.width - stateWord.implicitWidth - Theme.space2)
                                        text: row.line.title || ""
                                        color: Theme.textPrimary
                                        font: row.index === 0 ? Theme.typeLabelAsIs : Theme.typeLabel // the console's name, as it was given
                                    }
                                    Text {
                                        id: stateWord
                                        anchors.verticalCenter: parent.verticalCenter
                                        textFormat: Text.PlainText
                                        text: row.line.stateText || ""
                                        color: row.line.state === "ready" ? Theme.okText
                                             : row.line.state === "needs" ? Theme.warnText : Theme.textSecondary
                                        font: Theme.typeCaption
                                    }
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    color: Theme.textSecondary
                                    font: Theme.typeBody
                                    text: row.line.text || ""
                                }
                            }
                            StyledButton {
                                id: lineButton
                                Layout.alignment: Qt.AlignVCenter
                                objectName: "prepare-" + (row.line.id || "")
                                visible: (row.line.actionText || "").length > 0
                                chip: true
                                text: row.line.actionText || ""
                                // One thing at a time on the console.
                                enabled: ["change", "kind", "usual-port", "by-hand"].indexOf(row.line.action) >= 0
                                         || (dialog.hasNova && !nova.busy)
                                onClicked: dialog.act(row.line)
                            }
                        }
                    }
                }
            }
        }
    }

    footer: GlassDialog.Footer {
        leading: [
            StyledButton {
                subtle: true
                visible: dialog.choosing || (dialog.hasStream && dialog.playLine.action !== "by-hand")
                text: dialog.choosing ? qsTr("Type its address…") : qsTr("Register with a PIN…")
                onClicked: dialog.choosing ? addDialog.open() : byHandDialog.open()
            },
            // Somebody said which it is, and the console did not: a wrong answer is put right here.
            StyledButton {
                objectName: "prepareKindAgain"
                subtle: true
                visible: !dialog.choosing && (dialog.lines[0] || ({})).byPerson === true && (dialog.lines[2] || ({})).action !== "kind"
                text: qsTr("PS4 or PS5…")
                onClicked: kindQuestion.open()
            }
        ]
        StyledButton {
            visible: dialog.changing && dialog.hasConsole
            text: qsTr("Back")
            onClicked: {
                dialog.changing = false
                dialog.keepKeys()
            }
        }
        StyledButton {
            objectName: "prepareClose"
            text: dialog.hasConsole ? qsTr("Close") : qsTr("Not now")
            onClicked: dialog.close()
        }
    }

    AddConsoleDialog {
        id: addDialog
        onClosed: {
            if (!dialog.hasConsole)
                return
            dialog.changing = false
            dialog.firstRunOver()
        }
    }
    NovaRegisterDialog {
        id: registerDialog
        onByHand: byHandDialog.open()
        onProceed: (action) => dialog.act({ id: "remoteplay", action: action })
        onClosed: dialog.keepKeys(5)
    }
    StreamRegisterDialog { id: byHandDialog }
    Connections {
        target: dialog.hasStream ? stream : null
        function onRegistrationSucceeded() { byHandDialog.close() }
    }
    NovaPairDialog {
        id: pairDialog
        closesItself: true
        onClosed: dialog.keepKeys(5)
    }
    NovaConnectDialog {
        id: connectDialog
        onSettingsChosen: (settings) => dialog.allowing ? dialog.allow(settings) : dialog.reconnect(settings)
        onPairInstead: (port, forNotices) => pairDialog.start(consoleId, address, port, forNotices, novaState.type === "ps5")
    }
    ConfirmDialog {
        id: kindQuestion
        objectName: "prepareKind"
        heading: qsTr("Is it a PS4 or a PS5?")
        body: qsTr("%1 answers, but does not say which. Look at the console itself: the app goes by your answer, and you can change "
                   + "it on this screen.").arg(app.consoleName)
        otherText: "PS4"
        confirmText: "PS5"
        payload: app.consoleAddress
        onOtherChosen: (address) => app.setConsoleKind(address, false)
        onConfirmed: (address) => app.setConsoleKind(address, true)
    }
    ConfirmDialog {
        id: allowQuestion
        objectName: "prepareAllow"
        heading: qsTr("Let NOVA register this PC?")
        body: qsTr("The app changes two lines of NOVA's settings on the console: pairing by a code on the TV "
                   + "(screen_approval) and registering for Remote Play (remote_play). Everything else in that file stays, and "
                   + "a copy of it is kept beside it.")
              + "\n\n" + qsTr("NOVA reads its settings only when it starts. Afterwards: restart the console, run the jailbreak "
                              + "again and connect NOVA.")
        confirmText: qsTr("Change the two lines")
        harmless: true
        onConfirmed: dialog.allow()
    }
}
