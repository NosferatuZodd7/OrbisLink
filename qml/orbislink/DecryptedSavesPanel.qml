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

    // The scroll bar's lane on the right, as the vault's list keeps it.
    property int lane: Theme.space4
    // The page header's "Add a decrypted save folder…".
    function add() { addDialog.open() }

    // What these are, what can be done with them here, and what cannot.
    Banner {
        id: intro
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.rightMargin: panel.lane
        tone: "info"
        text: qsTr("An encrypted save (the vault's) cannot be decrypted or encrypted again on a PC: the "
                   + "keys are inside the console. Decrypted saves come from tools like Apollo Save Tool "
                   + "on a jailbroken console. Here they are kept, copied and their metadata re-signed for "
                   + "another account; to be used, a console has to encrypt them again: “Prepare for "
                   + "use…” has a jailbroken PS5 do it.")
              + " " + qsTr("For an encrypted save of the vault, use “Re-sign with a jailbroken PS5 (optional)” in "
                           + "the Vault tab.")
    }

    // ── the saves, one card each
    Item {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: intro.bottom
        anchors.topMargin: Theme.space4
        anchors.bottom: parent.bottom
        clip: true

        ListView {
            id: list
            anchors.fill: parent
            clip: true
            spacing: Theme.cardGap
            model: panel.items
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Plate {
                id: card
                required property var modelData
                required property int index
                readonly property var item: modelData
                // The actions under the words when they do not fit beside them.
                readonly property bool stacked: width - 2 * Theme.cardPadding - Theme.space10 - Theme.space3
                                                - actions.implicitWidth - Theme.space3 < 2 * Theme.fieldNameWidth
                width: list.width - panel.lane
                height: Math.max(cardIcon.height, words.implicitHeight)
                        + (stacked ? Theme.space3 + actions.implicitHeight : 0) + 2 * Theme.cardPadding

                Rectangle {
                    id: cardIcon
                    x: Theme.cardPadding
                    y: Theme.cardPadding
                    width: Theme.space10
                    height: Theme.space10
                    radius: Theme.radiusRow
                    color: Theme.surfaceSunken
                    border.width: Theme.hairline
                    border.color: Theme.strokeSubtle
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
                        size: Theme.iconNav
                        color: card.item.ok ? Theme.textSecondary : Theme.warn
                    }
                }

                // What it is: its name, the game's, whose, and what to know.
                Column {
                    id: words
                    x: cardIcon.x + cardIcon.width + Theme.space3
                    y: Theme.cardPadding
                    width: card.width - x - Theme.cardPadding
                           - (card.stacked ? 0 : actions.implicitWidth + Theme.space3)
                    spacing: Theme.space1
                    Row {
                        width: parent.width
                        height: Theme.tagHeight
                        spacing: Theme.space2
                        ElideText {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(Math.ceil(implicitWidth), parent.width
                                            - (platformBadge.visible ? platformBadge.width + Theme.space2 : 0)
                                            - (idTag.visible ? idTag.width + Theme.space2 : 0))
                            text: card.item.title.length > 0 ? card.item.title : card.item.name
                            font: Theme.typeBodyStrong
                        }
                        Tag {
                            id: platformBadge
                            visible: card.item.ok
                            anchors.verticalCenter: parent.verticalCenter
                            text: panel.platformTag(card.item)
                            tone: card.item.detection && (card.item.detection.platform === "ps4"
                                                          || card.item.detection.platform === "ps5") ? "accent" : "warn"
                            ToolTip.visible: badgeHover.hovered
                            ToolTip.text: card.item.detection ? card.item.detection.summary : ""
                            ToolTip.delay: Theme.tooltipDelay
                            HoverHandler { id: badgeHover }
                        }
                        Tag {
                            id: idTag
                            visible: (card.item.titleId || "").length > 0
                            anchors.verticalCenter: parent.verticalCenter
                            text: card.item.titleId || ""
                            mono: true
                        }
                    }
                    ElideText {
                        width: parent.width
                        elide: Text.ElideMiddle
                        text: [card.item.name, card.item.saveDirectory, card.item.size]
                              .filter(function (x) { return x && x.length > 0 }).join("  ·  ")
                        color: Theme.textSecondary
                        font: Theme.typeMonoSmall
                    }
                    Row {
                        visible: card.item.ok
                        width: parent.width
                        spacing: Theme.space1
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: "user"
                            size: Theme.iconInline
                            color: card.item.accountName.length > 0 ? Theme.accent : Theme.textSecondary
                        }
                        ElideText {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(Math.ceil(implicitWidth), parent.width - Theme.iconInline - Theme.space1)
                            text: panel.ownerText(card.item)
                                  + "  ·  " + (card.item.hasKeystone ? qsTr("keystone") : qsTr("no keystone"))
                                  + "  ·  " + (card.item.hasIcon ? qsTr("icon") : qsTr("no icon"))
                            color: Theme.textSecondary
                            font: Theme.typeCaption
                        }
                    }
                    // A folder that is not a decrypted save, or what to know.
                    Text {
                        visible: text.length > 0
                        width: parent.width
                        wrapMode: Text.WordWrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        text: !card.item.ok ? card.item.error
                              : card.item.notes.length > 0 ? card.item.notes.join("  ") : ""
                        color: card.item.ok ? Theme.warnText : Theme.errorText
                        font: Theme.typeCaption
                    }
                }

                // What can be done with it: beside the words, or under them.
                Row {
                    id: actions
                    x: card.stacked ? words.x : card.width - Theme.cardPadding - width
                    y: card.stacked ? words.y + Math.max(words.implicitHeight, cardIcon.height) + Theme.space3
                                    : Math.round((card.height - height) / 2)
                    spacing: Theme.space2
                    StyledButton {
                        visible: card.item.ok
                        anchors.verticalCenter: parent.verticalCenter
                        chip: true
                        primary: true
                        iconName: "lock"
                        text: qsTr("Prepare for use…")
                        enabled: !saves.decryptedBusy && !saves.busy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Encrypted by a jailbroken PS5 for an account, kept in the vault, and "
                                           + "sent to a console if you like")
                        ToolTip.delay: Theme.tooltipDelay
                        onClicked: prepareDialog.ask(card.item)
                    }
                    StyledButton {
                        visible: card.item.ok
                        anchors.verticalCenter: parent.verticalCenter
                        chip: true
                        iconName: "id-card"
                        text: qsTr("Re-sign for…")
                        enabled: !saves.decryptedBusy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("A copy whose metadata names another account (offline)")
                        ToolTip.delay: Theme.tooltipDelay
                        onClicked: resignDialog.ask(card.item)
                    }
                    StyledToolButton {
                        visible: card.item.ok
                        anchors.verticalCenter: parent.verticalCenter
                        chip: true
                        iconName: "copy"
                        enabled: !saves.decryptedBusy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Duplicate…")
                        ToolTip.delay: Theme.tooltipDelay
                        Accessible.name: ToolTip.text
                        onClicked: nameDialog.ask("duplicate", card.item)
                    }
                    StyledToolButton {
                        anchors.verticalCenter: parent.verticalCenter
                        chip: true
                        iconName: "pencil"
                        enabled: !saves.decryptedBusy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Rename…")
                        ToolTip.delay: Theme.tooltipDelay
                        Accessible.name: ToolTip.text
                        onClicked: nameDialog.ask("rename", card.item)
                    }
                    StyledToolButton {
                        visible: card.item.ok
                        anchors.verticalCenter: parent.verticalCenter
                        chip: true
                        iconName: "external-link"
                        enabled: !saves.decryptedBusy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Export a copy to another folder…")
                        ToolTip.delay: Theme.tooltipDelay
                        Accessible.name: ToolTip.text
                        onClicked: {
                            exportDialog.folder = card.item.folder
                            exportDialog.open()
                        }
                    }
                    StyledToolButton {
                        anchors.verticalCenter: parent.verticalCenter
                        chip: true
                        iconName: "folder-open"
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Open the folder")
                        ToolTip.delay: Theme.tooltipDelay
                        Accessible.name: ToolTip.text
                        onClicked: saves.openDecrypted(card.item.folder)
                    }
                    StyledToolButton {
                        anchors.verticalCenter: parent.verticalCenter
                        chip: true
                        danger: true
                        iconName: "trash"
                        enabled: !saves.decryptedBusy
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Delete…")
                        ToolTip.delay: Theme.tooltipDelay
                        Accessible.name: ToolTip.text
                        onClicked: deleteDialog.ask(card.item)
                    }
                }
            }
        }

        // None yet: what goes here, and the way to add one.
        StateView {
            anchors.centerIn: parent
            anchors.horizontalCenterOffset: -panel.lane / 2
            width: Math.min(parent.width - panel.lane - 2 * Theme.space4, Theme.stateViewWidth)
            visible: panel.items.length === 0 && !saves.decryptedBusy && parent.height > Theme.space10 * 2
            kind: "empty"
            title: qsTr("No decrypted saves yet")
            text: qsTr("Export a save decrypted with Apollo Save Tool to a folder (it holds sce_sys/param.sfo), "
                       + "then add that folder here.")
            StyledButton {
                primary: true
                iconName: "folder-plus"
                text: qsTr("Add a decrypted save folder…")
                enabled: !saves.decryptedBusy
                onClicked: addDialog.open()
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
    GlassDialog {
        id: nameDialog
        size: "small"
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

        title: nameDialog.mode === "rename" ? qsTr("Rename") : qsTr("Duplicate")
        contentItem: Column {
            spacing: Theme.space2
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeBody
                text: nameDialog.mode === "rename"
                      ? qsTr("The folder's new name. Nothing inside it changes.")
                      : qsTr("A copy of every file, under a new name. The original is not touched.")
            }
            StyledField {
                id: nameField
                width: parent.width
                error: text.length > 0 && nameDialog.problem.length > 0
                Accessible.name: qsTr("Folder name")
                Keys.onReturnPressed: nameDialog.accept()
                Keys.onEnterPressed: nameDialog.accept()
            }
            // Its room is kept, so the dialog does not jump as one types.
            Text {
                width: parent.width
                height: Math.max(implicitHeight, Theme.lineCaption)
                wrapMode: Text.WordWrap
                color: Theme.warnText
                font: Theme.typeCaption
                text: nameField.text.length > 0 ? nameDialog.problem : ""
            }
        }
        footer: GlassDialog.Footer {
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

    GlassDialog {
        id: deleteDialog
        size: "small"
        property var item: null
        function ask(it) {
            item = it
            open()
        }
        title: deleteDialog.item !== null ? qsTr("Delete “%1”?").arg(deleteDialog.item.name) : ""
        contentItem: Text {
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            text: qsTr("The folder and every file in it are deleted from this PC. Saves on a console and the "
                       + "vault's encrypted saves are not touched.")
        }
        footer: GlassDialog.Footer {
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

    // Re-signing a decrypted save's metadata, offline, into a new copy.
    GlassDialog {
        id: resignDialog
        height: Math.min(implicitHeight, parent ? parent.height - 2 * Theme.space6 : implicitHeight)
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

        eyebrow: qsTr("Offline · metadata only")
        title: resignDialog.item !== null
               ? qsTr("Re-sign “%1” for…").arg(resignDialog.item.title.length > 0 ? resignDialog.item.title
                                                                                  : resignDialog.item.name)
               : ""
        contentItem: ScrollView {
            id: resignScroll
            clip: true
            contentWidth: availableWidth
            implicitHeight: resignBody.implicitHeight
            Column {
                id: resignBody
                width: resignScroll.availableWidth
                spacing: Theme.space2
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font: Theme.typeBody
                    text: qsTr("A new copy is made and its param.sfo rewritten for the account chosen; the original "
                               + "folder is not touched. Only the metadata changes: the copy still has to be "
                               + "encrypted by a console (with Apollo Save Tool, for example) before a game can load it.")
                }

                Eyebrow {
                    topPadding: Theme.space2
                    text: qsTr("For the account")
                }
                Repeater {
                    model: app.accounts
                    ListRow {
                        required property var modelData
                        width: resignBody.width
                        title: modelData.label
                        trailing: panel.accountShown(modelData.accountId)
                        selected: resignDialog.account === modelData.accountId
                        leading: Icon {
                            name: "user"
                            size: Theme.iconControl
                            color: Theme.textSecondary
                        }
                        onActivated: resignDialog.account = modelData.accountId
                    }
                }
                ListRow {
                    width: resignBody.width
                    title: qsTr("Another Account ID")
                    selected: resignDialog.account === "typed"
                    leading: Icon {
                        name: "pencil"
                        size: Theme.iconControl
                        color: Theme.textSecondary
                    }
                    onActivated: resignDialog.account = "typed"
                }
                AccountIdField {
                    id: typedAccount
                    visible: resignDialog.account === "typed"
                    width: resignBody.width
                }

                Eyebrow {
                    topPadding: Theme.space2
                    text: qsTr("New folder")
                }
                StyledField {
                    id: newName
                    width: resignBody.width
                    error: resignDialog.problem.length > 0
                    Accessible.name: qsTr("New folder")
                }
                Text {
                    visible: text.length > 0
                    width: resignBody.width
                    wrapMode: Text.WordWrap
                    color: Theme.warnText
                    font: Theme.typeCaption
                    text: resignDialog.problem
                }

                Eyebrow {
                    topPadding: Theme.space2
                    text: qsTr("Options")
                }
                Text {
                    visible: !resignDialog.hasParams
                    width: resignBody.width
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font: Theme.typeCaption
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
                    spacing: Theme.space1
                    StyledField {
                        id: userField
                        width: parent.width
                        mono: true
                        placeholderText: qsTr("8 hexadecimal digits, as 1a2b3c4d")
                        Accessible.name: qsTr("Console user id")
                    }
                    Text {
                        width: parent.width
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font: Theme.typeCaption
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
                    spacing: Theme.space2
                    StyledField {
                        id: psidField
                        width: parent.width
                        mono: true
                        placeholderText: qsTr("Console ID (OpenPSID), 32 hexadecimal digits; empty: unchanged")
                        Accessible.name: qsTr("Console ID (OpenPSID)")
                    }
                    StyledCheck {
                        id: titleCopy
                        width: parent.width
                        text: qsTr("Copy the title ID inside PARAMS over its second copy")
                    }
                    Text {
                        width: parent.width
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                        text: qsTr("What Apollo Save Tool also rewrites when it re-signs a PS4 save. Leave these "
                                   + "alone unless a console refused the save.")
                    }
                }
            }
        }
        footer: GlassDialog.Footer {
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

    // What the offline re-sign did, exactly: never "re-signed" alone.
    GlassDialog {
        id: resultDialog
        property var outcome: ({})
        readonly property bool ok: outcome.ok === true

        eyebrow: qsTr("Offline · metadata only")
        title: resultDialog.ok ? qsTr("A re-signed copy was made") : qsTr("No copy was made")
        contentItem: Column {
            spacing: Theme.space3
            // The notice, word for word.
            Banner {
                visible: resultDialog.ok
                width: parent.width
                tone: "warn"
                text: resultDialog.outcome.message || ""
            }
            Banner {
                visible: !resultDialog.ok
                width: parent.width
                tone: "error"
                text: resultDialog.outcome.error || ""
            }
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeBody
                text: resultDialog.ok
                      ? qsTr("New copy: “%1”. The original, “%2”, was not touched.")
                            .arg(resultDialog.outcome.name || "").arg(resultDialog.outcome.source || "")
                      : qsTr("The original, “%1”, was not touched, and nothing was left behind.")
                            .arg(resultDialog.outcome.source || "")
            }
            Text {
                visible: resultDialog.ok
                width: parent.width
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                color: Theme.textSecondary
                font: Theme.typeMonoSmall
                text: "ACCOUNT_ID  " + (resultDialog.outcome.accountBefore || "—") + "  →  "
                      + (resultDialog.outcome.accountAfter || "—")
                      + (resultDialog.outcome.changed && resultDialog.outcome.changed.length > 0
                         ? "\n" + qsTr("Changed: %1").arg(resultDialog.outcome.changed.join(", ")) : "")
            }
        }
        footer: GlassDialog.Footer {
            leading: StyledButton {
                visible: resultDialog.ok
                subtle: true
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

    Connections {
        target: saves
        function onDecryptedResigned(result) {
            resultDialog.outcome = result
            resultDialog.open()
        }
    }
}
