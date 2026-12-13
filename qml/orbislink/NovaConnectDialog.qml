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

Dialog {
    id: dialog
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

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(500, parent.width - 32)
    modal: true
    padding: 0
    Overlay.modal: Rectangle { color: Theme.scrim }
    background: ShelfTile.DialogGlass {}

    header: ShelfTile.DialogHead {
        eyebrow: qsTr("NOVA") + "  ·  " + qsTr("Experimental")
        title: dialog.removing ? qsTr("Remove NOVA and forget devices") : qsTr("Connect NOVA")
        dialog: dialog
    }

    contentItem: ColumnLayout {
        spacing: 10
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font.pixelSize: 13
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
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: !dialog.removing && dialog.picksFile
            wrapMode: Text.WordWrap
            color: Theme.warn
            font.pixelSize: 13
            text: qsTr("Experimental. NOVA-HEN has not published a release yet, so there is no checksum this app "
                       + "knows: the file is sent as it is. Use only a NOVA ELF you built or trust.")
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: !dialog.removing && dialog.picksFile
            spacing: 8
            Text {
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                color: dialog.elfFile.length > 0 ? Theme.text : Theme.textSecondary
                font.pixelSize: 13
                text: dialog.elfFile.length > 0 ? dialog.elfName : qsTr("No file chosen")
            }
            StyledButton {
                text: qsTr("Choose the NOVA file…")
                iconName: "folder-open"
                enabled: dialog.ready && !nova.busy
                onClicked: elfDialog.open()
            }
        }
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: !dialog.removing
            wrapMode: Text.WordWrap
            color: Theme.warn
            font.pixelSize: 12
            text: qsTr("To reach NOVA from this PC, the app turns on its LAN access on the console. NOVA's traffic is "
                       + "not encrypted: anyone on the same network can watch it. Use it only on your home network.")
        }
        StyledCheck {
            id: lanBox
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: !dialog.removing
            enabled: dialog.available
            text: qsTr("I understand: the traffic is not encrypted, home network only")
        }
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            Layout.bottomMargin: Theme.dialogInner
            visible: dialog.started && text.length > 0
            wrapMode: Text.WordWrap
            font.pixelSize: 13
            color: dialog.ready && nova.messageIsError ? Theme.error : Theme.text
            text: dialog.ready ? nova.message : ""
        }
    }

    footer: Item {
        implicitHeight: Theme.dialogFooter
        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: Theme.dialogMargin
            anchors.rightMargin: Theme.dialogMargin
            height: 1
            color: Theme.glassEdge
        }
        RowLayout {
            anchors.fill: parent
            anchors.margins: Theme.dialogInner
            anchors.leftMargin: Theme.dialogMargin
            anchors.rightMargin: Theme.dialogMargin
            spacing: 8
            Item { Layout.fillWidth: true }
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
                solid: true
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
                enabled: dialog.ready && !nova.busy && !(dialog.started && !nova.messageIsError)
                onClicked: {
                    dialog.started = true
                    nova.removeNova(dialog.consoleId, dialog.address, dialog.ftpPort, true)
                }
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
