// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A save's details, read only: what it is, whose, how big and since when,
// where it is, which console's game it is a save of and why that is
// believed (the signs its files give, each one listed), and its sealed key's
// keyset with the oldest PS4 firmware that opens it.
//
// The rows are Items laid out by hand (Column, anchors): the dialog
// resizes with the window, and repeated nested layouts there are what
// Qt 6.4's grid layout has crashed on before.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic

Dialog {
    id: dialog
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(660, parent.width - 32)
    height: Math.min(implicitHeight, parent.height - 32)
    modal: true
    padding: 0

    readonly property var d: saves.details
    readonly property bool ready: d.ready === true && d.key === key
    property string key: ""
    property string fallbackTitle: ""

    function ask(save) {
        key = save.key
        fallbackTitle = save.saveTitle
        saves.showDetails(save.key)
        open()
        // Each save from its top.
        scroll.contentItem.contentY = 0
    }

    // The verdict, in words and in a tone.
    function verdictText(p) {
        switch (p) {
        case "ps4": return qsTr("PS4 save")
        case "ps5": return qsTr("PS5 save")
        case "ambiguous": return qsTr("Signs disagree")
        case "corrupted": return qsTr("Damaged")
        case "unsupported": return qsTr("Unknown format")
        }
        return qsTr("Not confirmed")
    }
    function verdictTone(p) {
        return p === "ps4" || p === "ps5" ? "ok" : p === "unknown" ? "neutral" : p === "corrupted" ? "error" : "warn"
    }
    function signText(says) {
        switch (says) {
        case "ps4": return "PS4"
        case "ps5": return "PS5"
        case "damaged": return qsTr("Damaged")
        case "unsupported": return qsTr("Unknown")
        }
        return qsTr("Neutral")
    }
    function signTone(says) {
        return says === "ps4" || says === "ps5" ? "accent" : says === "damaged" ? "error"
             : says === "unsupported" ? "warn" : "neutral"
    }
    function accountShown(accountId) {
        if (accountId.length > 0 && typeof stream !== "undefined" && stream) {
            var forms = stream.accountIdForms(accountId)
            if (forms.valid)
                return forms.decimal + "  ·  " + accountId
        }
        return accountId
    }

    // One fact: its name on the left, its value on the right (wrapped).
    component InfoRow: Item {
        id: info
        property string label: ""
        property string value: ""
        property bool mono: false
        property color tone: Theme.text
        width: parent ? parent.width : 0
        visible: value.length > 0
        implicitHeight: Math.max(infoLabel.implicitHeight, infoValue.implicitHeight) + 8
        Text {
            id: infoLabel
            textFormat: Text.PlainText
            y: 4
            width: Math.min(180, info.width * 0.36)
            wrapMode: Text.WordWrap
            text: info.label
            color: Theme.textSecondary
            font.pixelSize: 12
        }
        Text {
            id: infoValue
            textFormat: Text.PlainText
            y: 4
            x: infoLabel.width + 12
            width: info.width - x
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            text: info.value
            color: info.tone
            font.family: info.mono ? Theme.fontMono : Theme.fontSans
            font.pixelSize: info.mono ? 12 : 13
        }
    }

    // A group of facts under its name, on a quiet pane.
    component Section: Column {
        id: section
        property string title: ""
        default property alias rows: sectionBody.data
        width: parent ? parent.width : 0
        spacing: 6
        Eyebrow {
            text: section.title
        }
        Rectangle {
            width: section.width
            height: sectionBody.implicitHeight + 16
            radius: Theme.radiusSmall
            color: Theme.panelAltFill
            border.width: 1
            border.color: Theme.glassEdge
            Column {
                id: sectionBody
                x: 14
                y: 8
                width: parent.width - 28
                spacing: 0
            }
        }
    }

    Overlay.modal: Rectangle { color: Theme.scrim }
    background: ShelfTile.DialogGlass {}
    header: DialogHeader {
        eyebrow: dialog.ready ? dialog.d.titleId + "  ·  " + (dialog.d.platform === "ps5" ? qsTr("PS5 game") : qsTr("PS4 game"))
                              : qsTr("Details")
        title: dialog.ready ? dialog.d.saveTitle : dialog.fallbackTitle
        dialog: dialog
    }
    contentItem: ScrollView {
        id: scroll
        clip: true
        contentWidth: availableWidth
        implicitHeight: body.implicitHeight + 12

        Column {
            id: body
            x: Theme.dialogMargin
            width: scroll.availableWidth - Theme.dialogMargin * 2
            topPadding: 4
            spacing: 16

            Row {
                visible: !dialog.ready
                spacing: 10
                Spinner { size: 20 }
                Text {
                    textFormat: Text.PlainText
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Reading the save's files…")
                    color: Theme.textSecondary
                    font.pixelSize: 13
                }
            }
            Text {
                textFormat: Text.PlainText
                visible: dialog.ready && (dialog.d.error || "").length > 0
                width: body.width
                wrapMode: Text.WordWrap
                text: dialog.d.error || ""
                color: Theme.error
                font.pixelSize: 13
            }

            // ── which console's save, and why that is believed
            Section {
                visible: dialog.ready && dialog.d.detection !== undefined
                title: qsTr("Platform")
                Item {
                    width: parent.width
                    implicitHeight: verdict.implicitHeight + 12
                    Tag {
                        id: verdict
                        y: 6
                        text: dialog.ready && dialog.d.detection ? dialog.verdictText(dialog.d.detection.platform) : ""
                        tone: dialog.ready && dialog.d.detection ? dialog.verdictTone(dialog.d.detection.platform) : "neutral"
                    }
                    Text {
                        textFormat: Text.PlainText
                        anchors.left: verdict.right
                        anchors.leftMargin: 10
                        anchors.right: parent.right
                        anchors.verticalCenter: verdict.verticalCenter
                        elide: Text.ElideRight
                        text: dialog.ready && dialog.d.detection
                              ? qsTr("Confidence %1%").arg(dialog.d.detection.confidence) : ""
                        color: Theme.textSecondary
                        font.pixelSize: 12
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    bottomPadding: 6
                    wrapMode: Text.WordWrap
                    text: dialog.ready && dialog.d.detection ? dialog.d.detection.summary : ""
                    color: Theme.ink
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                }
                Text {
                    textFormat: Text.PlainText
                    visible: dialog.ready && dialog.d.readFrom === ""
                    width: parent.width
                    bottomPadding: 6
                    wrapMode: Text.WordWrap
                    text: qsTr("Only its title ID and folder could be looked at: back it up to the PC to read its "
                               + "image and key too.")
                    color: Theme.textSecondary
                    font.pixelSize: 12
                }
                Text {
                    textFormat: Text.PlainText
                    visible: dialog.ready && dialog.d.readFrom !== "" && dialog.d.hasParamSfo !== true
                    width: parent.width
                    bottomPadding: 6
                    wrapMode: Text.WordWrap
                    text: qsTr("No param.sfo was kept with this backup (the console did not let it be read), "
                               + "so its signs are left out.")
                    color: Theme.textSecondary
                    font.pixelSize: 12
                }
                // Each sign: what it says, how much it weighs, where from.
                Repeater {
                    model: dialog.ready && dialog.d.detection ? dialog.d.detection.indicators : []
                    Item {
                        required property var modelData
                        width: parent.width
                        implicitHeight: Math.max(signTag.implicitHeight, signWords.implicitHeight) + 10
                        Rectangle {
                            width: parent.width
                            height: 1
                            color: Theme.glassEdge
                        }
                        Tag {
                            id: signTag
                            y: 6
                            width: 78
                            text: dialog.signText(parent.modelData.says)
                            tone: dialog.signTone(parent.modelData.says)
                        }
                        Column {
                            id: signWords
                            x: 90
                            y: 6
                            width: parent.width - 90
                            spacing: 1
                            Text {
                                textFormat: Text.PlainText
                                width: parent.width
                                elide: Text.ElideRight
                                text: parent.parent.modelData.source + "  ·  "
                                      + (parent.parent.modelData.strong ? qsTr("strong sign") : qsTr("weak sign"))
                                color: Theme.text
                                font.pixelSize: 12
                                font.weight: Font.DemiBold
                            }
                            Text {
                                textFormat: Text.PlainText
                                width: parent.width
                                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                                text: parent.parent.modelData.detail
                                color: Theme.textSecondary
                                font.pixelSize: 12
                            }
                        }
                    }
                }
            }

            // ── the save
            Section {
                visible: dialog.ready && (dialog.d.error || "").length === 0
                title: qsTr("Save")
                InfoRow { label: qsTr("Game"); value: dialog.ready ? dialog.d.game || "" : "" }
                InfoRow { label: qsTr("Title ID"); value: dialog.ready ? dialog.d.titleId || "" : ""; mono: true }
                InfoRow { label: qsTr("Folder"); value: dialog.ready ? dialog.d.dir || "" : ""; mono: true }
                InfoRow { label: qsTr("What the game says"); value: dialog.ready ? dialog.d.detail || "" : "" }
                InfoRow {
                    label: qsTr("Platform")
                    value: dialog.ready ? (dialog.d.platform === "ps5" ? qsTr("PS5 game (its saves go only to a PS5, over the same save)")
                                                                       : qsTr("PS4 game (its saves go to a PS4 or a PS5)")) : ""
                }
            }

            // ── whose
            Section {
                visible: dialog.ready && (dialog.d.error || "").length === 0
                title: qsTr("Owner")
                InfoRow { label: qsTr("Account"); value: dialog.ready ? dialog.d.owner || "" : "" }
                InfoRow {
                    label: qsTr("Account ID")
                    value: dialog.ready ? dialog.accountShown(dialog.d.accountId || "") : ""
                    mono: true
                }
                InfoRow { label: qsTr("ACCOUNT_ID as stored"); value: dialog.ready ? dialog.d.accountIdHex || "" : ""; mono: true }
                InfoRow { label: qsTr("PSID (vault folder)"); value: dialog.ready ? dialog.d.psidFolder || "" : ""; mono: true }
                InfoRow { label: qsTr("Console user"); value: dialog.ready ? dialog.d.consoleUser || "" : ""; mono: true }
            }

            // ── sizes and dates
            Section {
                visible: dialog.ready && (dialog.d.error || "").length === 0
                title: qsTr("Sizes and dates")
                InfoRow {
                    label: qsTr("On the console")
                    value: dialog.ready && (dialog.d.consoleSize || "").length > 0
                           ? dialog.d.consoleSize + ((dialog.d.consoleModified || "").length > 0
                                                     ? "  ·  " + qsTr("changed %1").arg(dialog.d.consoleModified) : "")
                           : ""
                }
                InfoRow {
                    label: qsTr("In the vault")
                    value: dialog.ready && (dialog.d.vaultSize || "").length > 0
                           ? dialog.d.vaultSize + ((dialog.d.backedUpAt || "").length > 0
                                                   ? "  ·  " + qsTr("backed up %1").arg(dialog.d.backedUpAt) : "")
                           : ""
                }
                InfoRow { label: qsTr("On a USB drive"); value: dialog.ready ? dialog.d.usbSize || "" : "" }
                InfoRow { label: qsTr("Encrypted by"); value: dialog.ready ? dialog.d.encryptedBy || "" : "" }
                InfoRow {
                    label: qsTr("Backups kept")
                    value: dialog.ready && dialog.d.backups && dialog.d.backups.length > 0
                           ? qsTr("%n backup(s): %1", "", dialog.d.backups.length).arg(dialog.d.backups.join(", "))
                           : dialog.ready ? qsTr("None on this PC") : ""
                }
            }

            // ── the sealed key
            Section {
                visible: dialog.ready && dialog.d.sealedKey !== undefined && dialog.d.sealedKey.ok !== undefined
                title: qsTr("Sealed key")
                InfoRow { label: qsTr("Where"); value: dialog.ready && dialog.d.sealedKey ? dialog.d.sealedKey.where || "" : "" }
                InfoRow {
                    label: qsTr("Keyset")
                    value: dialog.ready && dialog.d.sealedKey && dialog.d.sealedKey.ok ? String(dialog.d.sealedKey.keyset) : ""
                    mono: true
                }
                InfoRow {
                    label: qsTr("Oldest PS4 firmware")
                    value: !(dialog.ready && dialog.d.sealedKey && dialog.d.sealedKey.ok) ? ""
                           : (dialog.d.sealedKey.minimumFirmware || "").length > 0
                             ? (dialog.d.platform === "ps5"
                                ? qsTr("%1 (a PS4 firmware table: a PS5 game's save does not open on a PS4)")
                                      .arg(dialog.d.sealedKey.minimumFirmware)
                                : dialog.d.sealedKey.minimumFirmware)
                             : qsTr("Not in the table of known keysets")
                }
                InfoRow {
                    label: qsTr("Note")
                    value: dialog.ready && dialog.d.sealedKey && dialog.d.sealedKey.reservedBytesSet
                           ? qsTr("Bytes after the keyset are not zero: unusual, though the key reads.") : ""
                    tone: Theme.warn
                }
                InfoRow {
                    label: qsTr("Not read")
                    value: dialog.ready && dialog.d.sealedKey ? dialog.d.sealedKey.error || "" : ""
                    tone: Theme.error
                }
            }

            // ── where it is
            Section {
                visible: dialog.ready && dialog.d.locations !== undefined && dialog.d.locations.length > 0
                title: qsTr("Where it is")
                Repeater {
                    model: dialog.ready && dialog.d.locations ? dialog.d.locations : []
                    InfoRow {
                        required property var modelData
                        label: modelData.label
                        value: modelData.path
                        mono: true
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
                text: qsTr("Close")
                onClicked: dialog.close()
            }
        }
    }
}
