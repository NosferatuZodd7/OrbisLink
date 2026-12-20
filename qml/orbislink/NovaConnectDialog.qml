// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Connect NOVA (NovaController::connectNova, nova/nova_setup.h), experimental:
// the app sends NOVA-HEN's release, checked against the SHA-256 pinned in this
// build, or, while no release is pinned, a NOVA ELF the user picks on this PC,
// to the jailbreak's ELF loader and pairs this PC through that loader's
// connection. LAN access is turned on in NOVA's settings on the console only
// once the warning below is accepted. The same dialog asks before "Remove
// NOVA and forget devices". Only in builds with NOVA (ORBISLINK_WITH_NOVA).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs

GlassDialog {
    id: dialog
    size: "medium"
    eyebrow: qsTr("NOVA") + "  ·  " + qsTr("Experimental")
    title: removing ? qsTr("Remove NOVA and forget devices") : qsTr("Connect NOVA")

    property string consoleId: ""
    property string address: ""
    property bool ps5: false
    property int ftpPort: 0
    // "connect" or "remove"
    property string mode: "connect"
    readonly property bool ready: typeof nova !== "undefined" && nova !== null && nova.built
    readonly property bool available: ready && nova.setupAvailable(ps5)
    // No NOVA-HEN release pinned in this build: the user picks the ELF.
    readonly property bool picksFile: ready && !nova.releasePinned(ps5)
    property string elfFile: ""
    readonly property string elfName: elfFile.length > 0 ? decodeURIComponent(elfFile.split("/").pop()) : ""
    readonly property bool removing: mode === "remove"
    property bool started: false

    function start(which, id, consoleAddress, isPs5, port) {
        mode = which
        consoleId = id
        address = consoleAddress
        ps5 = isPs5
        ftpPort = port
        lanBox.checked = false
        elfFile = ""
        started = false
        open()
    }

    contentItem: ColumnLayout {
        spacing: Theme.space3
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            text: dialog.removing
                  ? qsTr("This deletes the list of paired devices on %1 (this PC, and any phone or TV), turns NOVA's "
                         + "LAN access off and forgets the pairing here. Every device will have to pair again. "
                         + "Restart the console afterwards.").arg(dialog.address)
                  : dialog.picksFile
                  ? qsTr("The jailbreak must be running on %1. The app sends the NOVA file you choose to the "
                         + "jailbreak's ELF loader (port 9021), and pairs this PC through that loader's "
                         + "connection.").arg(dialog.address)
                  : qsTr("The jailbreak must be running on %1. The app sends NOVA, from NOVA-HEN's releases and checked "
                         + "against the checksum this app knows, to the jailbreak's ELF loader (port 9021), and "
                         + "pairs this PC through that loader's connection.").arg(dialog.address)
        }
        Banner {
            visible: !dialog.removing && dialog.picksFile
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            tone: "warn"
            text: qsTr("Experimental. NOVA-HEN has not published a release yet, so there is no checksum this app "
                       + "knows: the file is sent as it is. Use only a NOVA ELF you built or trust.")
        }
        // The file to send: its name (cut in the middle, whole in a tooltip) and the way to choose it.
        RowLayout {
            Layout.fillWidth: true
            visible: !dialog.removing && dialog.picksFile
            spacing: Theme.space3
            ElideText {
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                textFormat: Text.PlainText
                color: dialog.elfFile.length > 0 ? Theme.textPrimary : Theme.textSecondary
                font: dialog.elfFile.length > 0 ? Theme.typeMono : Theme.typeBody
                text: dialog.elfFile.length > 0 ? dialog.elfName : qsTr("No file chosen")
            }
            StyledButton {
                text: qsTr("Choose the NOVA file…")
                iconName: "folder-open"
                maximumWidth: dialog.availableWidth / 2
                enabled: dialog.ready && !nova.busy
                onClicked: elfDialog.open()
            }
        }
        EngravedRule {
            Layout.fillWidth: true
            visible: !dialog.removing
        }
        // The consent: what it means, then the switch that gives it.
        Text {
            Layout.fillWidth: true
            visible: !dialog.removing
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            text: qsTr("To reach NOVA from this PC, the app turns on its LAN access on the console. NOVA's traffic is "
                       + "not encrypted: anyone on the same network can watch it. Use it only on your home network.")
        }
        StyledCheck {
            id: lanBox
            Layout.fillWidth: true
            visible: !dialog.removing
            enabled: dialog.available
            text: qsTr("I understand: the traffic is not encrypted, home network only")
        }
        // How it went: a failure on its tone, progress as a line.
        Banner {
            visible: dialog.started && dialog.ready && nova.messageIsError && nova.message.length > 0
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            tone: "error"
            text: dialog.ready ? nova.message : ""
        }
        Text {
            Layout.fillWidth: true
            visible: dialog.started && dialog.ready && !nova.messageIsError && text.length > 0
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            color: Theme.textPrimary
            font: Theme.typeBody
            text: dialog.ready ? nova.message : ""
        }
    }

    footer: GlassDialog.Footer {
        StyledButton {
            id: closeButton
            text: dialog.started && dialog.ready && !nova.busy ? qsTr("Close") : qsTr("Cancel")
            focus: dialog.removing
            onClicked: dialog.close()
        }
        StyledButton {
            visible: !dialog.removing
            text: qsTr("Connect NOVA")
            iconName: "link"
            primary: true
            enabled: dialog.available && lanBox.checked && !nova.busy
                     && (!dialog.picksFile || dialog.elfFile.length > 0)
            onClicked: {
                dialog.started = true
                nova.connectNova(dialog.consoleId, dialog.address, dialog.ps5, dialog.ftpPort, lanBox.checked,
                                 dialog.picksFile ? dialog.elfFile : "")
            }
        }
        StyledButton {
            visible: dialog.removing
            text: qsTr("Remove")
            danger: true
            solid: true
            enabled: dialog.ready && !nova.busy && !(dialog.started && !nova.messageIsError)
            onClicked: {
                dialog.started = true
                nova.removeNova(dialog.consoleId, dialog.address, dialog.ftpPort, true)
            }
        }
    }

    FileDialog {
        id: elfDialog
        title: qsTr("The NOVA file to send")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("NOVA (*.elf)"), qsTr("All files (*)")]
        onAccepted: dialog.elfFile = selectedFile.toString()
    }
}
