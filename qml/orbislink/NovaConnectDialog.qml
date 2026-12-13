// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Connect NOVA (NovaController::connectNova, nova/nova_setup.h): the app
// sends NOVA-HEN's release, checked against the SHA-256 pinned in this build,
// to the jailbreak's ELF loader and pairs this PC through that loader's
// connection. LAN access is turned on in NOVA's settings on the console only
// once the warning below is accepted. The same dialog asks before "Remove
// NOVA and forget devices". Only in builds with NOVA (ORBISLINK_WITH_NOVA).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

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
    readonly property bool removing: mode === "remove"
    property bool started: false

    function start(which, id, consoleAddress, isPs5, port) {
        mode = which
        consoleId = id
        address = consoleAddress
        ps5 = isPs5
        ftpPort = port
        lanBox.checked = false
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
        eyebrow: qsTr("NOVA")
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
                  : qsTr("The jailbreak must be running on %1. The app sends NOVA, from NOVA-HEN's releases and checked "
                         + "against the checksum this app knows, to the jailbreak's ELF loader (port 9021), and "
                         + "pairs this PC through that loader's connection.").arg(dialog.address)
        }
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: !dialog.removing && !dialog.available
            wrapMode: Text.WordWrap
            color: Theme.warn
            font.pixelSize: 13
            text: qsTr("Not available yet: NOVA-HEN has not published a release that this app can check.")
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
                onClicked: {
                    dialog.started = true
                    nova.connectNova(dialog.consoleId, dialog.address, dialog.ps5, dialog.ftpPort, lanBox.checked)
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
}
