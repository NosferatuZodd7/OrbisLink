// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The decrypted saves kept in the vault (its Decrypted folder): the game's
// own files and sce_sys/param.sfo, as Apollo Save Tool exports them on a
// console. Here they are kept, copied, renamed, exported, and their
// metadata re-signed for another account into a new copy. None of that
// makes one usable by a game: only a console can encrypt a save again, and
// every result here says so.
//
// The rows are Items laid out by hand (anchors, Row, Column): the panel
// resizes with the window, and repeated nested layouts there are what
// Qt 6.4's grid layout has crashed on before.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Dialogs

Item {
    id: panel

    readonly property var items: saves.decryptedSaves

    // The PSID folder (16 hex digits) of an Account ID in base64: its 8
    // bytes the other way round.
    function psidOf(accountId) {
        var raw = ""
        try {
            raw = Qt.atob(accountId)
        } catch (e) {
            return ""
        }
        if (raw.length !== 8)
            return ""
        var hex = ""
        for (var i = 7; i >= 0; --i)
            hex += ("0" + raw.charCodeAt(i).toString(16)).slice(-2)
        return hex
    }
    function accountShown(accountId) {
        if (accountId.length > 0 && typeof stream !== "undefined" && stream) {
            var forms = stream.accountIdForms(accountId)
            if (forms.valid)
                return forms.decimal
        }
        return accountId
    }
    function ownerText(item) {
        if (item.accountName.length > 0)
            return item.accountName
        if (item.psidFolder.length > 0)
            return qsTr("PSID %1").arg(item.psidFolder)
        return qsTr("No owner in param.sfo")
    }
    function platformTag(item) {
        var p = item.detection ? item.detection.platform : "unknown"
        if (p === "ps4") return "PS4"
        if (p === "ps5") return "PS5"
        if (item.detection && item.detection.lean === "ps4") return qsTr("PS4?")
        if (item.detection && item.detection.lean === "ps5") return qsTr("PS5?")
        return qsTr("PS4 or PS5?")
    }

    Column {
        id: top
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 12

        // What these are, what can be done with them here, and what cannot.
        Plate {
            width: top.width
            implicitHeight: intro.implicitHeight + 28
            Column {
                id: intro
                x: 20
                y: 14
                width: parent.width - 40
                spacing: 8
                Eyebrow {
                    text: qsTr("Decrypted saves")
                }
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: Theme.text
                    font.pixelSize: 13
                    text: qsTr("An encrypted save (the vault's) cannot be decrypted or encrypted again on a PC: the "
                               + "keys are inside the console. Decrypted saves come from tools like Apollo Save Tool "
                               + "on a jailbroken console. Here they are kept, copied and their metadata re-signed for "
                               + "another account; to be used, a console has to encrypt them again: “Prepare for "
                               + "use…” has a jailbroken PS5 do it.")
                }
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font.pixelSize: 12
                    text: qsTr("For an encrypted save of the vault, use “Re-sign with a jailbroken PS5 (optional)” in "
                               + "the Vault tab.")
                }
                Flow {
                    width: parent.width
                    spacing: 8
                    StyledButton {
                        primary: true
                        iconName: "folder-plus"
                        text: qsTr("Add a decrypted save folder…")
                        enabled: !saves.decryptedBusy
                        onClicked: addDialog.open()
                    }
                    StyledButton {
                        chip: true
                        iconName: "folder-open"
                        text: qsTr("Open the folder")
                        ToolTip.visible: hovered
                        ToolTip.text: saves.decryptedFolder
                        onClicked: saves.openDecrypted("")
                    }
                    StyledToolButton {
                        iconName: saves.decryptedBusy ? "loader" : "refresh"
                        spinning: saves.decryptedBusy
                        enabled: !saves.decryptedBusy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Read the folder again")
                        Accessible.name: ToolTip.text
                        onClicked: saves.refreshDecrypted()
                    }
                }
            }
        }
    }

    // ── the saves, one card each
    Item {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: top.bottom
        anchors.topMargin: 12
        anchors.bottom: parent.bottom
        clip: true

        ListView {
            id: list
            anchors.fill: parent
            clip: true
            spacing: 8
            model: panel.items
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: list.contentHeight > list.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded }

            delegate: Rectangle {
                id: card
                required property var modelData
                required property int index
                readonly property var item: modelData
                width: list.width - 14
                height: Math.max(cardIcon.height, words.implicitHeight) + 24
                radius: Theme.radius
                color: Qt.rgba(1, 1, 1, Theme.glassSubtle)
                border.width: 1
                border.color: Theme.light ? Qt.rgba(1, 1, 1, 0.80) : Theme.glassEdge

                Rectangle {
                    id: cardIcon
                    x: 14
                    y: 12
                    width: 48
                    height: 48
                    radius: 10
                    color: Theme.controlFill
                    border.width: 1
                    border.color: Theme.glassEdge
                    CoverArt {
                        id: cardArt
                        anchors.fill: parent
                        visible: ready
                        crop: true
                        edge: false
                        radius: parent.radius
                        picture: card.item.icon ? card.item.icon.toString() : ""
                    }
                    Icon {
                        anchors.centerIn: parent
                        visible: !cardArt.ready
                        name: card.item.ok ? "save" : "warning"
                        size: 20
                        color: card.item.ok ? Theme.textSecondary : Theme.warn
                    }
                }

                // What it is: its name, the game's, whose, and what to know.
                Column {
                    id: words
                    anchors.left: cardIcon.right
                    anchors.leftMargin: 14
                    anchors.right: actions.left
                    anchors.rightMargin: 12
                    y: 12
                    spacing: 3
                    Row {
                        width: parent.width
                        spacing: 8
                        Text {
                            id: cardTitle
                            textFormat: Text.PlainText
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(implicitWidth, parent.width - platformBadge.width - 8)
                            elide: Text.ElideRight
                            text: card.item.title.length > 0 ? card.item.title : card.item.name
                            color: Theme.ink
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                        }
                        Tag {
                            id: platformBadge
                            visible: card.item.ok
                            anchors.verticalCenter: parent.verticalCenter
                            text: panel.platformTag(card.item)
                            tone: card.item.detection && (card.item.detection.platform === "ps4"
                                                          || card.item.detection.platform === "ps5") ? "accent" : "warn"
                            HoverHandler { id: badgeHover }
                            ToolTip.visible: badgeHover.hovered
                            ToolTip.text: card.item.detection ? card.item.detection.summary : ""
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        elide: Text.ElideMiddle
                        text: [card.item.name, card.item.titleId, card.item.saveDirectory, card.item.size]
                              .filter(function (x) { return x && x.length > 0 }).join("  ·  ")
                        color: Theme.textSecondary
                        font.family: Theme.fontMono
                        font.pixelSize: 11
                    }
                    Row {
                        visible: card.item.ok
                        width: parent.width
                        spacing: 6
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: "user"
                            size: 11
                            color: card.item.accountName.length > 0 ? Theme.accent : Theme.textSecondary
                        }
                        Text {
                            textFormat: Text.PlainText
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(implicitWidth, parent.width - 17)
                            elide: Text.ElideRight
                            text: panel.ownerText(card.item)
                                  + "  ·  " + (card.item.hasKeystone ? qsTr("keystone") : qsTr("no keystone"))
                                  + "  ·  " + (card.item.hasIcon ? qsTr("icon") : qsTr("no icon"))
                            color: Theme.textSecondary
                            font.pixelSize: 11
                        }
                    }
                    // A folder that is not a decrypted save, or what to know.
                    Text {
                        textFormat: Text.PlainText
                        visible: text.length > 0
                        width: parent.width
                        wrapMode: Text.WordWrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        text: !card.item.ok ? card.item.error
                              : card.item.notes.length > 0 ? card.item.notes.join("  ") : ""
                        color: card.item.ok ? (Theme.light ? Qt.darker(Theme.warn, 1.3) : Theme.warn) : Theme.error
                        font.pixelSize: 11
                    }
                }

                // What can be done with it.
                Row {
                    id: actions
                    anchors.right: parent.right
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    StyledButton {
                        visible: card.item.ok
                        anchors.verticalCenter: parent.verticalCenter
                        primary: true
                        iconName: "lock"
                        text: qsTr("Prepare for use…")
                        enabled: !saves.decryptedBusy && !saves.busy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Encrypted by a jailbroken PS5 for an account, kept in the vault, and "
                                           + "sent to a console if you like")
                        onClicked: prepareDialog.ask(card.item)
                    }
                    Item { width: 4; height: 1 }
                    StyledButton {
                        visible: card.item.ok
                        anchors.verticalCenter: parent.verticalCenter
                        chip: true
                        iconName: "id-card"
                        text: qsTr("Re-sign for…")
                        enabled: !saves.decryptedBusy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("A copy whose metadata names another account (offline)")
                        onClicked: resignDialog.ask(card.item)
                    }
                    StyledToolButton {
                        visible: card.item.ok
                        anchors.verticalCenter: parent.verticalCenter
                        iconName: "copy"
                        enabled: !saves.decryptedBusy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Duplicate…")
                        Accessible.name: ToolTip.text
                        onClicked: nameDialog.ask("duplicate", card.item)
                    }
                    StyledToolButton {
                        anchors.verticalCenter: parent.verticalCenter
                        iconName: "pencil"
                        enabled: !saves.decryptedBusy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Rename…")
                        Accessible.name: ToolTip.text
                        onClicked: nameDialog.ask("rename", card.item)
                    }
                    StyledToolButton {
                        visible: card.item.ok
                        anchors.verticalCenter: parent.verticalCenter
                        iconName: "external-link"
                        enabled: !saves.decryptedBusy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Export a copy to another folder…")
                        Accessible.name: ToolTip.text
                        onClicked: {
                            exportDialog.folder = card.item.folder
                            exportDialog.open()
                        }
                    }
                    StyledToolButton {
                        anchors.verticalCenter: parent.verticalCenter
                        iconName: "folder-open"
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Open the folder")
                        Accessible.name: ToolTip.text
                        onClicked: saves.openDecrypted(card.item.folder)
                    }
                    StyledToolButton {
                        anchors.verticalCenter: parent.verticalCenter
                        danger: true
                        iconName: "trash"
                        enabled: !saves.decryptedBusy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Delete…")
                        Accessible.name: ToolTip.text
                        onClicked: deleteDialog.ask(card.item)
                    }
                }
            }
        }

        // None yet: what goes here, and the way to add one.
        Column {
            anchors.centerIn: parent
            width: Math.min(parent.width - 32, 440)
            visible: panel.items.length === 0 && !saves.decryptedBusy && parent.height > 90
            spacing: 8
            Text {
                textFormat: Text.PlainText
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: qsTr("No decrypted saves yet")
                color: Theme.ink
                font.family: Theme.fontDisplay
                font.pixelSize: Theme.fontHeading
                font.weight: Font.Bold
            }
            Text {
                textFormat: Text.PlainText
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                visible: parent.parent.height > 150
                text: qsTr("Export a save decrypted with Apollo Save Tool to a folder (it holds sce_sys/param.sfo), "
                           + "then add that folder here.")
                color: Theme.textSecondary
                font.pixelSize: 13
            }
        }
    }

    PrepareSaveDialog {
        id: prepareDialog
    }

    FolderDialog {
        id: addDialog
        title: qsTr("A decrypted save folder (with sce_sys/param.sfo)")
        onAccepted: saves.addDecrypted(selectedFolder)
    }
    FolderDialog {
        id: exportDialog
        property string folder: ""
        title: qsTr("Folder to export the copy to")
        onAccepted: saves.exportDecrypted(folder, selectedFolder)
    }

    // A name for a new copy (Duplicate) or for the folder itself (Rename).
    Dialog {
        id: nameDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(480, parent.width - 32)
        modal: true
        padding: 0
        property string mode: "duplicate"
        property var item: null
        readonly property string problem: item === null ? "" : nameField.text.trim() === item.name && mode === "rename"
                                                                ? qsTr("That is its name already.")
                                                                : saves.decryptedNameProblem(nameField.text)
        function ask(m, it) {
            mode = m
            item = it
            nameField.text = m === "rename" ? it.name : saves.freeDecryptedName(it.name + " " + qsTr("copy"))
            open()
            nameField.forceActiveFocus()
            nameField.selectAll()
        }
        function accept() {
            if (problem.length > 0)
                return
            if (mode === "rename")
                saves.renameDecrypted(item.folder, nameField.text)
            else
                saves.duplicateDecrypted(item.folder, nameField.text)
            close()
        }

        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            title: nameDialog.mode === "rename" ? qsTr("Rename") : qsTr("Duplicate")
            dialog: nameDialog
        }
        contentItem: Column {
            spacing: 8
            leftPadding: Theme.dialogMargin
            rightPadding: Theme.dialogMargin
            topPadding: 4
            Text {
                textFormat: Text.PlainText
                width: nameDialog.width - Theme.dialogMargin * 2
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: 13
                text: nameDialog.mode === "rename"
                      ? qsTr("The folder's new name. Nothing inside it changes.")
                      : qsTr("A copy of every file, under a new name. The original is not touched.")
            }
            StyledField {
                id: nameField
                width: nameDialog.width - Theme.dialogMargin * 2
                Accessible.name: qsTr("Folder name")
                Keys.onReturnPressed: nameDialog.accept()
                Keys.onEnterPressed: nameDialog.accept()
            }
            Text {
                textFormat: Text.PlainText
                width: nameDialog.width - Theme.dialogMargin * 2
                height: Math.max(implicitHeight, 16)
                wrapMode: Text.WordWrap
                color: Theme.warn
                font.pixelSize: 12
                text: nameField.text.length > 0 ? nameDialog.problem : ""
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
                    onClicked: nameDialog.close()
                }
                StyledButton {
                    primary: true
                    iconName: nameDialog.mode === "rename" ? "pencil" : "copy"
                    text: nameDialog.mode === "rename" ? qsTr("Rename") : qsTr("Duplicate")
                    enabled: nameDialog.problem.length === 0 && !saves.decryptedBusy
                    onClicked: nameDialog.accept()
                }
            }
        }
    }

    Dialog {
        id: deleteDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(480, parent.width - 32)
        modal: true
        padding: 0
        property var item: null
        function ask(it) {
            item = it
            open()
        }
        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            title: deleteDialog.item !== null ? qsTr("Delete “%1”?").arg(deleteDialog.item.name) : ""
            dialog: deleteDialog
        }
        contentItem: Column {
            leftPadding: Theme.dialogMargin
            rightPadding: Theme.dialogMargin
            topPadding: 4
            Text {
                textFormat: Text.PlainText
                width: deleteDialog.width - Theme.dialogMargin * 2
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: 13
                text: qsTr("The folder and every file in it are deleted from this PC. Saves on a console and the "
                           + "vault's encrypted saves are not touched.")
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
                    onClicked: deleteDialog.close()
                }
                StyledButton {
                    danger: true
                    solid: true
                    iconName: "trash"
                    text: qsTr("Delete from the PC")
                    enabled: !saves.decryptedBusy
                    onClicked: {
                        saves.deleteDecrypted(deleteDialog.item.folder)
                        deleteDialog.close()
                    }
                }
            }
        }
    }

    // Re-signing a decrypted save's metadata, offline, into a new copy.
    Dialog {
        id: resignDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(600, parent.width - 32)
        height: Math.min(implicitHeight, parent.height - 32)
        modal: true
        padding: 0
        property var item: null
        // The account chosen (base64), or "typed" for the field below.
        property string account: ""
        readonly property string chosenAccount: account === "typed" ? typedAccount.base64 : account
        readonly property string chosenLabel: {
            if (account === "typed")
                return ""
            for (var i = 0; i < app.accounts.length; ++i)
                if (app.accounts[i].accountId === account)
                    return app.accounts[i].label
            return ""
        }
        readonly property bool hasParams: item !== null && item.hasParams === true
        readonly property string problem: saves.decryptedNameProblem(newName.text)
        readonly property bool canStart: item !== null && chosenAccount.length > 0 && problem.length === 0
                                         && (!patchUser.checked || /^[0-9a-fA-F]{1,8}$/.test(userField.text.trim()))
                                         && (!advanced.checked || psidField.text.trim().length === 0
                                             || /^[0-9a-fA-F]{32}$/.test(psidField.text.trim()))

        function ask(it) {
            item = it
            account = app.accounts.length > 0 ? app.accounts[0].accountId : "typed"
            patchUser.checked = false
            advanced.checked = false
            psidField.text = ""
            titleCopy.checked = false
            suggest()
            open()
        }
        // The new folder's name and the console user, from the account chosen.
        function suggest() {
            if (item === null)
                return
            var who = chosenLabel.length > 0 ? chosenLabel : panel.psidOf(chosenAccount)
            newName.text = saves.freeDecryptedName(item.name + (who.length > 0 ? " - " + who : " - " + qsTr("re-signed")))
            var psid = panel.psidOf(chosenAccount)
            var user = ""
            for (var i = 0; i < saves.users.length; ++i)
                if (psid.length > 0 && saves.users[i].psidFolder === psid)
                    user = saves.users[i].user
            userField.text = user.length > 0 ? user : (item.userId || "")
        }
        // Later, once the bindings that read the account have settled.
        onChosenAccountChanged: if (visible) Qt.callLater(suggest)

        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            eyebrow: qsTr("Offline · metadata only")
            title: resignDialog.item !== null
                   ? qsTr("Re-sign “%1” for…").arg(resignDialog.item.title.length > 0 ? resignDialog.item.title
                                                                                      : resignDialog.item.name)
                   : ""
            dialog: resignDialog
        }
        contentItem: ScrollView {
            id: resignScroll
            clip: true
            contentWidth: availableWidth
            implicitHeight: resignBody.implicitHeight + 8
            Column {
                id: resignBody
                x: Theme.dialogMargin
                width: resignScroll.availableWidth - Theme.dialogMargin * 2
                topPadding: 4
                spacing: 8
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font.pixelSize: 13
                    text: qsTr("A new copy is made and its param.sfo rewritten for the account chosen; the original "
                               + "folder is not touched. Only the metadata changes: the copy still has to be "
                               + "encrypted by a console (with Apollo Save Tool, for example) before a game can load it.")
                }

                Eyebrow {
                    topPadding: 6
                    text: qsTr("For the account")
                }
                Repeater {
                    model: app.accounts
                    Rectangle {
                        required property var modelData
                        readonly property bool current: resignDialog.account === modelData.accountId
                        width: resignBody.width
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
                            text: panel.accountShown(parent.modelData.accountId)
                            color: Theme.textSecondary
                            font.family: Theme.fontMono
                            font.pixelSize: 12
                        }
                        MouseArea {
                            id: accountPick
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: resignDialog.account = parent.modelData.accountId
                        }
                    }
                }
                Rectangle {
                    readonly property bool current: resignDialog.account === "typed"
                    width: resignBody.width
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
                        onClicked: resignDialog.account = "typed"
                    }
                }
                AccountIdField {
                    id: typedAccount
                    visible: resignDialog.account === "typed"
                    width: resignBody.width
                }

                Eyebrow {
                    topPadding: 6
                    text: qsTr("New folder")
                }
                StyledField {
                    id: newName
                    width: resignBody.width
                    Accessible.name: qsTr("New folder")
                }
                Text {
                    textFormat: Text.PlainText
                    visible: text.length > 0
                    width: resignBody.width
                    wrapMode: Text.WordWrap
                    color: Theme.warn
                    font.pixelSize: 12
                    text: resignDialog.problem
                }

                Eyebrow {
                    topPadding: 6
                    text: qsTr("Options")
                }
                Text {
                    textFormat: Text.PlainText
                    visible: !resignDialog.hasParams
                    width: resignBody.width
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font.pixelSize: 12
                    text: qsTr("This save's param.sfo has no PARAMS block (as on PS5 saves): only its ACCOUNT_ID is "
                               + "changed.")
                }
                StyledCheck {
                    id: patchUser
                    width: resignBody.width
                    visible: resignDialog.hasParams
                    text: qsTr("Also set the console user id it belongs to")
                }
                Column {
                    visible: patchUser.checked
                    width: resignBody.width
                    spacing: 4
                    StyledField {
                        id: userField
                        width: parent.width
                        font.family: Theme.fontMono
                        placeholderText: qsTr("8 hexadecimal digits, as 1a2b3c4d")
                        Accessible.name: qsTr("Console user id")
                    }
                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font.pixelSize: 11
                        text: qsTr("The folder name of the user under /user/home on the console. Filled in when a "
                                   + "user of the console shown has this account.")
                    }
                }
                StyledCheck {
                    id: advanced
                    width: resignBody.width
                    visible: resignDialog.hasParams
                    text: qsTr("Advanced: console ID and title fix")
                }
                Column {
                    visible: advanced.checked
                    width: resignBody.width
                    spacing: 6
                    StyledField {
                        id: psidField
                        width: parent.width
                        font.family: Theme.fontMono
                        placeholderText: qsTr("Console ID (OpenPSID), 32 hexadecimal digits; empty: unchanged")
                        Accessible.name: qsTr("Console ID (OpenPSID)")
                    }
                    StyledCheck {
                        id: titleCopy
                        width: parent.width
                        text: qsTr("Copy the title ID inside PARAMS over its second copy")
                    }
                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font.pixelSize: 11
                        text: qsTr("What Apollo Save Tool also rewrites when it re-signs a PS4 save. Leave these "
                                   + "alone unless a console refused the save.")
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
                    onClicked: resignDialog.close()
                }
                StyledButton {
                    primary: true
                    iconName: "id-card"
                    text: qsTr("Make a re-signed copy")
                    enabled: resignDialog.canStart && !saves.decryptedBusy
                    onClicked: {
                        saves.resignDecrypted(resignDialog.item.folder, resignDialog.chosenAccount, newName.text, {
                            userId: patchUser.checked ? userField.text.trim() : "",
                            psid: advanced.checked ? psidField.text.trim() : "",
                            copyTitleId: advanced.checked && titleCopy.checked
                        })
                        resignDialog.close()
                    }
                }
            }
        }
    }

    // What the offline re-sign did, exactly: never "re-signed" alone.
    Dialog {
        id: resultDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(560, parent.width - 32)
        modal: true
        padding: 0
        property var outcome: ({})
        readonly property bool ok: outcome.ok === true

        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            eyebrow: qsTr("Offline · metadata only")
            title: resultDialog.ok ? qsTr("A re-signed copy was made") : qsTr("No copy was made")
            dialog: resultDialog
        }
        contentItem: Column {
            leftPadding: Theme.dialogMargin
            rightPadding: Theme.dialogMargin
            topPadding: 4
            spacing: 10
            // The notice, word for word.
            Rectangle {
                visible: resultDialog.ok
                width: resultDialog.width - Theme.dialogMargin * 2
                height: notice.implicitHeight + 24
                radius: Theme.radiusSmall
                color: Theme.alpha(Theme.warn, Theme.light ? 0.12 : 0.14)
                border.width: 1
                border.color: Theme.alpha(Theme.warn, 0.45)
                Icon {
                    x: 12
                    y: 13
                    name: "warning"
                    size: 15
                    color: Theme.warn
                }
                Text {
                    id: notice
                    textFormat: Text.PlainText
                    x: 36
                    y: 12
                    width: parent.width - 48
                    wrapMode: Text.WordWrap
                    text: resultDialog.outcome.message || ""
                    color: Theme.text
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                }
            }
            Text {
                textFormat: Text.PlainText
                visible: !resultDialog.ok
                width: resultDialog.width - Theme.dialogMargin * 2
                wrapMode: Text.WordWrap
                text: resultDialog.outcome.error || ""
                color: Theme.error
                font.pixelSize: 13
            }
            Text {
                textFormat: Text.PlainText
                width: resultDialog.width - Theme.dialogMargin * 2
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: 12
                text: resultDialog.ok
                      ? qsTr("New copy: “%1”. The original, “%2”, was not touched.")
                            .arg(resultDialog.outcome.name || "").arg(resultDialog.outcome.source || "")
                      : qsTr("The original, “%1”, was not touched, and nothing was left behind.")
                            .arg(resultDialog.outcome.source || "")
            }
            Text {
                textFormat: Text.PlainText
                visible: resultDialog.ok
                width: resultDialog.width - Theme.dialogMargin * 2
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                color: Theme.textSecondary
                font.family: Theme.fontMono
                font.pixelSize: 11
                text: "ACCOUNT_ID  " + (resultDialog.outcome.accountBefore || "—") + "  →  "
                      + (resultDialog.outcome.accountAfter || "—")
                      + (resultDialog.outcome.changed && resultDialog.outcome.changed.length > 0
                         ? "\n" + qsTr("Changed: %1").arg(resultDialog.outcome.changed.join(", ")) : "")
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
                    visible: resultDialog.ok
                    chip: true
                    iconName: "folder-open"
                    text: qsTr("Open the copy")
                    onClicked: saves.openDecrypted(resultDialog.outcome.folder)
                }
                StyledButton {
                    text: qsTr("Close")
                    onClicked: resultDialog.close()
                }
            }
        }
    }

    Connections {
        target: saves
        function onDecryptedResigned(result) {
            resultDialog.outcome = result
            resultDialog.open()
        }
    }
}
