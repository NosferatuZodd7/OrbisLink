// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Pairing this PC with the console's NOVA Bridge: NOVA shows a 6-digit code on
// the console's screen, or prints it in the output of the tool that loaded it
// while that tool still listens, and the code is typed here. The console
// then trusts this PC for what it grants. What the pairing keeps (a device id
// and its secret) stays in the controller: nothing of it reaches this page.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

Dialog {
    id: dialog
    property string consoleId: ""
    property string address: ""
    property int port: 0
    readonly property bool ready: typeof nova !== "undefined" && nova !== null
    // Pairing again for the notices permission (NovaFunctions.qml): why first,
    // and nothing is asked of the console before "Pair again".
    property bool notices: false
    property bool asked: true
    readonly property bool explaining: notices && !asked
    readonly property bool paired: ready && !nova.waitingForCode
                                   && (notices ? asked && (nova.pairedConsoles, nova.noticesOn(consoleId, address))
                                               : (nova.pairedConsoles, nova.pairedWith(consoleId, address)))
    readonly property bool canSend: ready && nova.waitingForCode && field.text.length === 6

    // `id`: the console's Remote Play host-id ("" while not known). Asks at once: `forNotices` was explained before.
    function start(id, consoleAddress, bridgePort, forNotices = false) {
        prepare(id, consoleAddress, bridgePort, forNotices)
        ask()
    }
    function startForNotices(id, consoleAddress, bridgePort) {
        prepare(id, consoleAddress, bridgePort, true)
    }
    function prepare(id, consoleAddress, bridgePort, forNotices) {
        consoleId = id
        address = consoleAddress
        port = bridgePort
        notices = forNotices
        asked = false
        field.text = ""
        open()
    }
    function ask() {
        asked = true
        nova.beginPairing(consoleId, address, port, notices)
    }
    function send() {
        if (canSend)
            nova.completePairing(field.text)
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(460, parent.width - 32)
    modal: true
    padding: 0
    Overlay.modal: Rectangle { color: Theme.scrim }
    background: ShelfTile.DialogGlass {}
    onClosed: {
        field.text = ""
        if (ready && asked && !paired)
            nova.cancelPairing()
    }

    // The field is emptied after each wrong code, and focused when the
    // console waits for one.
    Connections {
        target: dialog.ready ? nova : null
        function onChanged() {
            if (nova.messageIsError)
                field.text = ""
            if (nova.waitingForCode && dialog.opened)
                field.forceActiveFocus()
        }
    }

    header: ShelfTile.DialogHead {
        eyebrow: qsTr("NOVA Bridge")
        title: dialog.notices ? qsTr("Pair again for the notices") : qsTr("Pair this PC with the console")
        dialog: dialog
    }

    contentItem: ColumnLayout {
        spacing: 10
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font.pixelSize: 13
            text: dialog.explaining
                  ? qsTr("This PC was paired without the permission to show notices (NOTIFY_CONSOLE), and a pairing's "
                         + "permissions cannot be changed: it has to pair again, asking for that one and the ones it "
                         + "has now. The current pairing goes on working until the new one is complete, and stays if "
                         + "you cancel.")
                  : qsTr("Enter the 6-digit code that NOVA shows for %1. After three wrong codes the pairing is "
                         + "cancelled.").arg(dialog.address)
        }
        StyledField {
            id: field
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: !dialog.paired && !dialog.explaining
            enabled: dialog.ready && nova.waitingForCode
            maximumLength: 6
            validator: RegularExpressionValidator { regularExpression: /[0-9]{0,6}/ }
            inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
            placeholderText: qsTr("6-digit code")
            font.family: Theme.fontMono
            font.pixelSize: 18
            onAccepted: dialog.send()
        }
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: !dialog.explaining && text.length > 0
            wrapMode: Text.Wrap
            // Can carry the Bridge's own words.
            textFormat: Text.PlainText
            font.pixelSize: 13
            color: dialog.ready && nova.messageIsError ? Theme.error : Theme.text
            text: dialog.ready ? nova.message : ""
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.paired && nova.sessionAddress === dialog.address
            wrapMode: Text.WordWrap
            font.pixelSize: 13
            color: Theme.text
            text: visible ? qsTr("The console granted: %1").arg(nova.grantedScopes.join(", ")) : ""
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            Layout.bottomMargin: Theme.dialogInner
            wrapMode: Text.WordWrap
            color: Theme.alpha(Theme.textSecondary, 0.8)
            font.pixelSize: 11
            text: qsTr("The pairing is kept on this PC, readable by your user only, and never written to the log. "
                       + "Remove the device on the console to end it there too.")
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
                text: dialog.paired ? qsTr("Close") : qsTr("Cancel")
                onClicked: dialog.close()
            }
            // The console gave up (wrong codes, time) or did not answer.
            StyledButton {
                visible: dialog.ready && !dialog.explaining && !dialog.paired && !nova.busy && !nova.waitingForCode
                text: qsTr("Ask for a new code")
                onClicked: dialog.ask()
            }
            StyledButton {
                objectName: "novaPairAgain"
                visible: dialog.explaining
                text: qsTr("Pair again")
                iconName: "link"
                solid: true
                enabled: dialog.ready && !nova.busy
                onClicked: dialog.ask()
            }
            StyledButton {
                visible: !dialog.paired && !dialog.explaining
                text: qsTr("Pair")
                iconName: "link"
                solid: true
                enabled: dialog.canSend && !nova.busy
                onClicked: dialog.send()
            }
        }
    }
}
