// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Connect NOVA (NovaController::connectNova, nova/nova_setup.h), experimental:
// the app sends NOVA-HEN's newest release for this console, downloaded and
// checked once the user agrees to it (the question below), or a NOVA ELF the
// user picks on this PC, to the jailbreak's ELF loader and pairs this PC
// through that loader's connection. LAN access is turned on in NOVA's settings
// on the console only once the warning below is accepted. The same dialog asks
// before "Remove NOVA and forget devices". Only in builds with NOVA
// (ORBISLINK_WITH_NOVA).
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
    // "connect", "remove", or "notices": connect, and pair this PC again with the notices permission
    property string mode: "connect"
    readonly property bool ready: typeof nova !== "undefined" && nova !== null && nova.built
    readonly property bool available: ready && nova.setupAvailable(ps5)
    // A file of the user's, sent instead of the release; "" for the release.
    property string elfFile: ""
    readonly property string elfName: elfFile.length > 0 ? decodeURIComponent(elfFile.split("/").pop()) : ""
    readonly property bool removing: mode === "remove"
    readonly property bool notices: mode === "notices"
    // Once it runs, how it goes takes the place of the explanations: both do not fit a small window.
    readonly property bool explains: removing || !started || !ready || nova.message.length === 0
    property bool started: false
    // NOVA runs already: this window has closed, and the code on the console's screen pairs this PC.
    signal pairInstead(int port)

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

    // Closed in any way: what has not touched the console yet stops, the rest goes on (its text says so).
    onClosed: {
        if (ready)
            nova.cancelSetup()
    }

    // `settings`: which of NOVA's settings stay, once asked ("keep", "saved").
    function send(settings) {
        started = true
        if (removing)
            nova.removeNova(consoleId, address, ftpPort, true, settings || "")
        else
            nova.connectNova(consoleId, address, ftpPort, lanBox.checked, elfFile, notices, settings || "")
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
        title: dialog.removing ? qsTr("Remove NOVA and forget devices")
             : dialog.notices ? qsTr("Pair again for the notices") : qsTr("Connect NOVA")
        dialog: dialog
    }

    contentItem: ColumnLayout {
        spacing: 10
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.explains
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font.pixelSize: 13
            text: dialog.removing
                  ? qsTr("This deletes the list of paired devices on %1 (this PC, and any phone or TV), turns NOVA's "
                         + "LAN access off and forgets the pairing here. Every device will have to pair again. "
                         + "Restart the console afterwards.").arg(dialog.address)
                  : dialog.elfFile.length > 0
                  ? qsTr("The jailbreak must be running on %1. The app sends the NOVA file you choose to the "
                         + "jailbreak's ELF loader (port 9021), and pairs this PC through that loader's "
                         + "connection.").arg(dialog.address)
                  : qsTr("The jailbreak must be running on %1. The app downloads NOVA-HEN's newest release for this "
                         + "console, checks it, sends it to the jailbreak's ELF loader (port 9021), and pairs this "
                         + "PC through that loader's connection.").arg(dialog.address)
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.notices && dialog.explains
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font.pixelSize: 13
            text: qsTr("The notices need a permission this PC was paired without (NOTIFY_CONSOLE), so it pairs "
                       + "again. The current pairing stays until the new one is complete.")
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: !dialog.removing && dialog.elfFile.length > 0
            wrapMode: Text.WordWrap
            color: Theme.warn
            font.pixelSize: 13
            // An account activator by its name says so here: this window is its question.
            readonly property string activator: typeof payloads !== "undefined" && payloads.kindOf(dialog.address) !== "ps4"
                                                ? payloads.activatorNote(dialog.elfName) : ""
            text: qsTr("There is no checksum this app knows for a file you choose: it is sent as it is. Use only a "
                       + "NOVA ELF you built or trust.") + (activator.length > 0 ? "\n\n" + activator : "")
        }
        // What is sent: the release, or the chosen file's name.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: !dialog.removing
            spacing: 8
            Text {
                Layout.fillWidth: true
                // Only a chosen file's name is cut.
                elide: dialog.elfFile.length > 0 ? Text.ElideMiddle : Text.ElideNone
                wrapMode: dialog.elfFile.length > 0 ? Text.NoWrap : Text.WordWrap
                textFormat: Text.PlainText
                color: dialog.elfFile.length > 0 ? Theme.text : Theme.textSecondary
                font.pixelSize: 13
                text: dialog.elfFile.length > 0 ? dialog.elfName : qsTr("NOVA-HEN's newest release")
            }
            StyledButton {
                text: qsTr("Choose a file from this PC…")
                iconName: "folder-open"
                enabled: dialog.ready && !nova.busy
                onClicked: elfDialog.open()
            }
        }
        // Once a release was agreed to: whether newer ones ask again (the payload library's rule).
        StyledCheck {
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: !dialog.removing && dialog.elfFile.length === 0 && dialog.ready && nova.agreed
            text: qsTr("Download newer versions without asking again")
            checked: dialog.ready && nova.autoUpdate
            onToggled: nova.setAutoUpdate(checked)
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: !dialog.removing && dialog.explains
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
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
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
                objectName: "novaClose"
                text: dialog.started && dialog.ready && !nova.cancellable ? qsTr("Close") : qsTr("Cancel")
                focus: dialog.removing
                onClicked: dialog.close()
            }
            StyledButton {
                visible: !dialog.removing
                text: qsTr("Connect NOVA")
                iconName: "link"
                solid: true
                enabled: dialog.available && lanBox.checked && !nova.busy
                onClicked: dialog.send()
            }
            StyledButton {
                visible: dialog.removing
                text: qsTr("Remove")
                danger: true
                enabled: dialog.ready && !nova.busy && !(dialog.started && !nova.messageIsError)
                onClicked: dialog.send()
            }
        }
    }

    // Before a release is first downloaded, as for the payload library's tools
    // (PayloadsView.qml). The C++ side downloads none until agreed.
    Connections {
        target: dialog.ready ? nova : null
        function onReleaseAsked(tag, origin, licence) {
            if (!dialog.opened)
                return
            fetchConsent.payload = tag
            fetchConsent.heading = qsTr("Download NOVA-HEN %1?").arg(tag)
            fetchConsent.body = qsTr("OrbisLink downloads it now from its author's own release on GitHub and uses it only if "
                                     + "its SHA-256 matches the one the release gives. It is not part of OrbisLink.")
                                + "\n\n" + qsTr("Origin: %1").arg(origin) + "\n" + qsTr("Licence: %1").arg(licence)
                                + "\n\n" + qsTr("Click Download to agree. Later versions ask again, unless you turn on "
                                                + "\"Download newer versions without asking again\".")
            fetchConsent.open()
        }
        function onSettingsAsked() {
            if (dialog.opened)
                settingsQuestion.open()
        }
        function onRunsAlready(port) {
            if (!dialog.opened)
                return
            dialog.close()
            dialog.pairInstead(port)
        }
    }
    ConfirmDialog {
        id: fetchConsent
        confirmText: qsTr("Download")
        onConfirmed: (tag) => {
            nova.agreeToFetch(tag)
            dialog.send()
        }
    }

    ConfirmDialog {
        id: settingsQuestion
        objectName: "novaSettingsQuestion"
        heading: qsTr("NOVA's settings changed")
        body: qsTr("NOVA's settings are not the ones last saved. Keep the ones there now, or bring the saved ones back?")
        otherText: qsTr("Bring back the saved ones")
        confirmText: qsTr("Keep these")
        onConfirmed: dialog.send("keep")
        onOtherChosen: dialog.send("saved")
    }

    FileDialog {
        id: elfDialog
        title: qsTr("The NOVA file to send")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("NOVA (*.elf)"), qsTr("All files (*)")]
        onAccepted: dialog.elfFile = selectedFile.toString()
    }
}
