// SPDX-License-Identifier: AGPL-3.0-or-later
//
// "Prepare for use…" on a decrypted save: the account it is for, the PS5
// that encrypts it (a PC cannot), and optionally a console to send it to
// afterwards. Then the steps as they go, in plain words; the technical
// log goes to the app's log only (Ctrl+L). The outcome never says the app
// encrypted the save: the PS5 did, and the notice names it.
//
// Laid out with positioners (Column, Row) and anchors: the dialogs resize
// with the window, and repeated nested layouts are what Qt 6.4's layouts
// have crashed on before.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic

Item {
    id: prep

    // The decrypted save it is for (an entry of saves.decryptedSaves).
    property var item: null

    function ask(it) {
        item = it
        setup.account = app.accounts.length > 0 ? app.accounts[0].accountId : "typed"
        setup.address = setup.consoles.length > 0 ? setup.consoles[0].address : ""
        agree.checked = false
        sendAfter.checked = false
        setup.sendAddress = setup.sendTargets.length > 0 ? setup.sendTargets[0].address : ""
        setup.open()
    }

    function titleOf(it) {
        if (it === null)
            return ""
        return it.title.length > 0 ? it.title : it.name
    }
    function typeLabel(c) {
        if (c.type === "ps5")
            return "PS5"
        if (c.type === "ps4")
            return "PS4"
        return ""
    }
    function accountShown(accountId) {
        if (typeof stream !== "undefined" && stream) {
            var forms = stream.accountIdForms(accountId)
            if (forms.valid)
                return forms.decimal
        }
        return accountId
    }

    // ── what, for whom, by which PS5, and where to afterwards
    Dialog {
        id: setup
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(600, parent.width - 32)
        height: Math.min(implicitHeight, parent.height - 32)
        modal: true
        padding: 0

        // The account chosen (base64), or "typed" for the field below.
        property string account: ""
        property string address: ""
        property string sendAddress: ""
        readonly property var helper: saves.resignHelper
        readonly property var consoles: saves.resignConsoles
        readonly property string chosenAccount: account === "typed" ? typedAccount.base64 : account
        // Which console's game the save is of, as its files say (or lean).
        readonly property string platform: {
            if (prep.item === null || !prep.item.detection)
                return ""
            var d = prep.item.detection
            if (d.platform === "ps4" || d.platform === "ps5")
                return d.platform
            if (d.lean === "ps4" || d.lean === "ps5")
                return d.lean
            return ""
        }
        // Where it can go afterwards: a PS4 game's save to a PS4 or a PS5,
        // a PS5 game's save to a PS5 only.
        readonly property var sendTargets: {
            var list = []
            var all = saves.consoles
            for (var i = 0; i < all.length; ++i)
                if (all[i].type === "ps5" || (all[i].type === "ps4" && platform !== "ps5"))
                    list.push(all[i])
            return list
        }
        readonly property var sendConsole: {
            for (var i = 0; i < sendTargets.length; ++i)
                if (sendTargets[i].address === sendAddress)
                    return sendTargets[i]
            return null
        }
        readonly property bool sending: sendAfter.checked && sendConsole !== null
        readonly property bool canStart: prep.item !== null && chosenAccount.length > 0 && address.length > 0
                                         && (helper.ready === true || agree.checked)
                                         && (!sendAfter.checked || sendConsole !== null)

        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            eyebrow: qsTr("Needs a jailbroken PS5")
            title: qsTr("Prepare “%1” for use").arg(prep.titleOf(prep.item))
            dialog: setup
        }
        contentItem: ScrollView {
            id: setupScroll
            clip: true
            contentWidth: availableWidth
            implicitHeight: setupBody.implicitHeight + 8
            Column {
                id: setupBody
                x: Theme.dialogMargin
                width: setupScroll.availableWidth - Theme.dialogMargin * 2
                topPadding: 4
                spacing: 8

                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font.pixelSize: 13
                    text: qsTr("A game only loads a save once a console has encrypted it. A copy of this folder is "
                               + "made for the account chosen, the PS5 chosen encrypts it, and the result is kept in "
                               + "the vault as that account's save. This folder is not changed.")
                }

                Eyebrow {
                    topPadding: 6
                    text: qsTr("For the account")
                }
                Repeater {
                    model: app.accounts
                    Rectangle {
                        required property var modelData
                        readonly property bool current: setup.account === modelData.accountId
                        width: setupBody.width
                        height: 44
                        radius: 10
                        color: current ? Theme.accentFill : accountPick.containsMouse ? Theme.controlHover : Theme.panelAltFill
                        border.width: 1
                        border.color: current ? Theme.alpha(Theme.accent, 0.6) : Theme.glassEdge
                        Icon {
                            x: 12
                            anchors.verticalCenter: parent.verticalCenter
                            name: parent.current ? "check" : "user"
                            size: 15
                            color: parent.current ? Theme.accent : Theme.textSecondary
                        }
                        Text {
                            textFormat: Text.PlainText
                            x: 37
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - 37 - accountNumber.width - 24
                            elide: Text.ElideRight
                            text: parent.modelData.label
                            color: Theme.text
                            font.pixelSize: 13
                            font.weight: Font.Medium
                        }
                        Text {
                            id: accountNumber
                            textFormat: Text.PlainText
                            anchors.right: parent.right
                            anchors.rightMargin: 12
                            anchors.verticalCenter: parent.verticalCenter
                            text: prep.accountShown(parent.modelData.accountId)
                            color: Theme.textSecondary
                            font.family: Theme.fontMono
                            font.pixelSize: 12
                        }
                        MouseArea {
                            id: accountPick
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: setup.account = parent.modelData.accountId
                        }
                    }
                }
                Rectangle {
                    readonly property bool current: setup.account === "typed"
                    width: setupBody.width
                    height: 44
                    radius: 10
                    color: current ? Theme.accentFill : typedPick.containsMouse ? Theme.controlHover : Theme.panelAltFill
                    border.width: 1
                    border.color: current ? Theme.alpha(Theme.accent, 0.6) : Theme.glassEdge
                    Icon {
                        x: 12
                        anchors.verticalCenter: parent.verticalCenter
                        name: parent.current ? "check" : "pencil"
                        size: 15
                        color: parent.current ? Theme.accent : Theme.textSecondary
                    }
                    Text {
                        textFormat: Text.PlainText
                        x: 37
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 49
                        elide: Text.ElideRight
                        text: qsTr("Another Account ID")
                        color: Theme.text
                        font.pixelSize: 13
                        font.weight: Font.Medium
                    }
                    MouseArea {
                        id: typedPick
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: setup.account = "typed"
                    }
                }
                AccountIdField {
                    id: typedAccount
                    visible: setup.account === "typed"
                    width: setupBody.width
                }

                Eyebrow {
                    topPadding: 6
                    text: qsTr("Encrypted by")
                }
                // No PS5: said now, not halfway through.
                Text {
                    textFormat: Text.PlainText
                    visible: setup.consoles.length === 0
                    width: setupBody.width
                    wrapMode: Text.WordWrap
                    color: Theme.warn
                    font.pixelSize: 12
                    text: qsTr("No PS5 in the app's list of consoles. Only a console can encrypt a save, and here "
                               + "that takes a jailbroken PS5 with an ELF loader (port 9021): add one in Consoles "
                               + "first. A PS4 alone cannot do it here.")
                }
                StyledCombo {
                    visible: setup.consoles.length > 0
                    width: setupBody.width
                    model: setup.consoles.map(function (c) {
                        return c.active ? qsTr("%1 (in use)").arg(c.name) : c.name
                    })
                    currentIndex: {
                        for (var i = 0; i < setup.consoles.length; ++i)
                            if (setup.consoles[i].address === setup.address)
                                return i
                        return 0
                    }
                    onActivated: (index) => setup.address = setup.consoles[index].address
                }
                Text {
                    textFormat: Text.PlainText
                    visible: setup.consoles.length > 0
                    width: setupBody.width
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font.pixelSize: 11
                    text: qsTr("Jailbroken, with an ELF loader on port 9021. It works for a PS4 game's save as for a "
                               + "PS5 one.")
                }

                // The first time: what is downloaded, from where, under which licence.
                Rectangle {
                    visible: setup.helper.ready !== true && setup.consoles.length > 0
                    width: setupBody.width
                    height: helperColumn.implicitHeight + 24
                    radius: 10
                    color: Theme.panelAltFill
                    border.width: 1
                    border.color: Theme.glassEdge
                    Column {
                        id: helperColumn
                        x: 12
                        y: 12
                        width: parent.width - 24
                        spacing: 6
                        Text {
                            textFormat: Text.PlainText
                            width: parent.width
                            wrapMode: Text.WordWrap
                            color: Theme.text
                            font.pixelSize: 12
                            text: qsTr("This needs GarlicTransfer's save helper, %1 (%2), by earthonion. It is not "
                                       + "part of OrbisLink: it is downloaded once, from %3 (commit %4), kept on this "
                                       + "PC, and only used if its SHA-256 is %5. It is then sent to the PS5's ELF "
                                       + "loader, where it runs until the console restarts.")
                                  .arg(setup.helper.name).arg(setup.helper.license)
                                  .arg(setup.helper.source).arg(String(setup.helper.commit).substring(0, 12))
                                  .arg(setup.helper.sha256)
                        }
                        StyledCheck {
                            id: agree
                            text: qsTr("Download it (%1)").arg(setup.helper.size)
                        }
                    }
                }

                Eyebrow {
                    topPadding: 6
                    text: qsTr("Afterwards")
                }
                StyledCheck {
                    id: sendAfter
                    width: setupBody.width
                    enabled: setup.sendTargets.length > 0
                    text: setup.sendConsole !== null ? qsTr("Send to %1 afterwards").arg(setup.sendConsole.name)
                                                     : qsTr("Send to a console afterwards")
                }
                Text {
                    textFormat: Text.PlainText
                    visible: setup.sendTargets.length === 0
                    width: setupBody.width
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font.pixelSize: 11
                    text: setup.platform === "ps5"
                          ? qsTr("No PS5 to send it to in the app's list: it stays in the vault, to send later.")
                          : qsTr("No console to send it to in the app's list: it stays in the vault, to send later.")
                }
                Column {
                    visible: sendAfter.checked
                    width: setupBody.width
                    spacing: 6
                    StyledCombo {
                        width: parent.width
                        model: setup.sendTargets.map(function (c) {
                            var kind = prep.typeLabel(c)
                            return (kind.length > 0 ? c.name + "  ·  " + kind : c.name)
                                   + (c.ftp ? "" : "  ·  " + qsTr("no FTP"))
                        })
                        currentIndex: {
                            for (var i = 0; i < setup.sendTargets.length; ++i)
                                if (setup.sendTargets[i].address === setup.sendAddress)
                                    return i
                            return 0
                        }
                        onActivated: (index) => setup.sendAddress = setup.sendTargets[index].address
                    }
                    // The warnings of "Send to", as they are there.
                    Repeater {
                        model: [
                            { icon: "info", text: qsTr("The game must be closed (the console on its home screen): a save written while "
                                                       + "its game runs comes out corrupted.") },
                            { icon: "info", text: qsTr("Each goes to the user with its PSID there, replacing that console's copy with the "
                                                       + "latest backup, and is checked to have arrived whole.") },
                            { icon: "warning", show: setup.platform === "ps5",
                              text: qsTr("%n PS5 game save(s): close the game first. A PS5 save only goes back where that "
                                         + "same save (same user, game and name) already exists on the console; one the "
                                         + "console does not have is refused.", "", 1) },
                            { icon: "info", show: setup.platform !== "ps5" && setup.sendConsole !== null
                                                  && setup.sendConsole.type === "ps5",
                              text: qsTr("On a PS5 these are saves of the PS4 version of each game (CUSA). A game's PS5 "
                                         + "version keeps saves of its own.") },
                            { icon: "archive", show: setup.platform !== "ps5",
                              text: qsTr("Any of them the console does not list are added to its list of saves too, so "
                                         + "it shows them. A copy of that list stays on this PC first.") }
                        ]
                        Item {
                            required property var modelData
                            visible: modelData.show !== false
                            width: setupBody.width
                            height: visible ? warningText.implicitHeight + 2 : 0
                            Icon {
                                y: 2
                                name: parent.modelData.icon
                                size: 14
                                color: parent.modelData.icon === "warning" ? Theme.warn : Theme.textSecondary
                            }
                            Text {
                                id: warningText
                                textFormat: Text.PlainText
                                x: 24
                                width: parent.width - 24
                                wrapMode: Text.WordWrap
                                color: Theme.textSecondary
                                font.pixelSize: 12
                                text: parent.modelData.text
                            }
                        }
                    }
                }
                Item { width: 1; height: 4 }
            }
        }
        footer: Item {
            implicitHeight: Theme.dialogFooter
            Row {
                anchors.right: parent.right
                anchors.rightMargin: Theme.dialogMargin
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                StyledButton {
                    text: qsTr("Cancel")
                    onClicked: setup.close()
                }
                StyledButton {
                    primary: true
                    iconName: setup.sending ? "upload" : "lock"
                    text: setup.sending ? qsTr("Prepare and send") : qsTr("Prepare")
                    enabled: setup.canStart && !saves.busy && !saves.decryptedBusy
                    onClicked: {
                        progress.outcome = null
                        progress.sending = setup.sending
                        progress.saveTitle = prep.titleOf(prep.item)
                        saves.prepareDecrypted(prep.item.folder, setup.chosenAccount, setup.address, agree.checked,
                                               setup.sending ? setup.sendAddress : "")
                        setup.close()
                        progress.open()
                    }
                }
            }
        }
    }

    // ── the steps as they go, then how it went
    Dialog {
        id: progress
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(520, parent.width - 32)
        modal: true
        padding: 0
        closePolicy: saves.preparing ? Popup.NoAutoClose : Popup.CloseOnEscape

        property var outcome: null
        property bool sending: false
        property string saveTitle: ""
        readonly property bool done: outcome !== null && !saves.preparing
        readonly property bool ok: done && outcome.ok === true
        readonly property var steps: sending
                                     ? [qsTr("Preparing…"), qsTr("Encrypting…"), qsTr("Keeping it in the vault…"), qsTr("Sending…")]
                                     : [qsTr("Preparing…"), qsTr("Encrypting…"), qsTr("Keeping it in the vault…")]

        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            title: !progress.done ? qsTr("Preparing “%1” for use").arg(progress.saveTitle)
                                  : progress.ok ? qsTr("“%1” is ready").arg(progress.saveTitle)
                                                : qsTr("“%1” was not prepared").arg(progress.saveTitle)
            dialog: progress
        }
        contentItem: Column {
            leftPadding: Theme.dialogMargin
            rightPadding: Theme.dialogMargin
            topPadding: 6
            spacing: 10

            // The steps: done, under way, to come.
            Repeater {
                model: progress.steps
                Item {
                    required property string modelData
                    required property int index
                    readonly property bool past: progress.ok || saves.prepareStep > index
                    readonly property bool now: !progress.done && saves.prepareStep === index
                    readonly property bool failed: progress.done && !progress.ok && saves.prepareStep === index
                    width: progress.width - Theme.dialogMargin * 2
                    height: 22
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: !parent.now
                        name: parent.failed ? "warning" : parent.past ? "check" : "minus"
                        size: 15
                        color: parent.failed ? Theme.error : parent.past ? Theme.accent : Theme.textSecondary
                    }
                    Spinner {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: parent.now
                        size: 15
                    }
                    Text {
                        textFormat: Text.PlainText
                        x: 26
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 26
                        elide: Text.ElideRight
                        text: parent.modelData
                        color: parent.now || parent.past ? Theme.text : Theme.textSecondary
                        font.pixelSize: 13
                        font.weight: parent.now ? Font.DemiBold : Font.Normal
                    }
                }
            }
            Rectangle {
                visible: !progress.done
                width: progress.width - Theme.dialogMargin * 2
                height: 4
                radius: 2
                color: Theme.panelAltFill
                Rectangle {
                    width: parent.width * Math.max(0.03, Math.min(1, saves.progress))
                    height: parent.height
                    radius: 2
                    color: Theme.accent
                }
            }

            // How it went, in plain words; who encrypted it, quietly.
            Text {
                textFormat: Text.PlainText
                visible: progress.done
                width: progress.width - Theme.dialogMargin * 2
                wrapMode: Text.WordWrap
                color: progress.ok ? Theme.text : Theme.error
                font.pixelSize: 13
                text: !progress.done ? ""
                      : progress.ok ? qsTr("It is ready to use: it is in the vault as %1's save, to send to a console "
                                           + "of that account.").arg(progress.outcome.who)
                                    : (progress.outcome.error || qsTr("It stopped."))
            }
            Text {
                textFormat: Text.PlainText
                visible: progress.ok && progress.sending && (progress.outcome.sendMessage || "").length > 0
                width: progress.width - Theme.dialogMargin * 2
                wrapMode: Text.WordWrap
                color: progress.ok && progress.outcome.sent === true ? Theme.text : Theme.warn
                font.pixelSize: 13
                text: progress.ok ? progress.outcome.sendMessage || "" : ""
            }
            Text {
                textFormat: Text.PlainText
                visible: progress.ok
                width: progress.width - Theme.dialogMargin * 2
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: 12
                text: progress.ok ? qsTr("Encrypted by the PS5 %1").arg(progress.outcome.encryptedBy) : ""
            }
            Text {
                textFormat: Text.PlainText
                width: progress.width - Theme.dialogMargin * 2
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: 11
                bottomPadding: 4
                text: qsTr("The details of each step are in the app's log (Ctrl+L).")
            }
        }
        footer: Item {
            implicitHeight: Theme.dialogFooter
            Row {
                anchors.right: parent.right
                anchors.rightMargin: Theme.dialogMargin
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                StyledButton {
                    visible: saves.preparing
                    text: qsTr("Stop")
                    onClicked: saves.cancelResign()
                }
                StyledButton {
                    visible: !saves.preparing
                    text: qsTr("Close")
                    onClicked: progress.close()
                }
            }
        }
    }

    Connections {
        target: saves
        function onPrepared(result) {
            progress.outcome = result
        }
    }
}
