// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Pairing this PC with the console's NOVA Bridge: the NOVA Runtime prints a
// 6-digit code in its output (that of the tool that loaded it, not on the TV),
// and the code is typed here. The console
// then trusts this PC for what it grants. What the pairing keeps (a device id
// and its secret) stays in the controller: nothing of it reaches this page.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog
    size: "small"
    eyebrow: qsTr("NOVA Bridge") + "  ·  " + qsTr("Experimental")
    title: qsTr("Pair this PC with the console")

    property string consoleId: ""
    property string address: ""
    property int port: 0
    readonly property bool ready: typeof nova !== "undefined" && nova !== null
    readonly property bool paired: ready && (nova.pairedConsoles, nova.pairedWith(consoleId, address))
                                   && !nova.waitingForCode
    readonly property bool canSend: ready && nova.waitingForCode && field.text.length === 6

    // `id`: the console's Remote Play host-id ("" while not known).
    function start(id, consoleAddress, bridgePort) {
        consoleId = id
        address = consoleAddress
        port = bridgePort
        field.text = ""
        open()
        nova.beginPairing(consoleId, address, port)
    }
    function send() {
        if (canSend)
            nova.completePairing(field.text)
    }

    onClosed: {
        field.text = ""
        if (ready && !paired)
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

    contentItem: ColumnLayout {
        spacing: Theme.space3
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            text: qsTr("Enter the 6-digit code printed by the NOVA Runtime on %1 (in the output of the tool you used to "
                       + "load it). After three wrong codes the pairing is cancelled.").arg(dialog.address)
        }
        StyledField {
            id: field
            Layout.fillWidth: true
            visible: !dialog.paired
            enabled: dialog.ready && nova.waitingForCode
            mono: true
            maximumLength: 6
            validator: RegularExpressionValidator { regularExpression: /[0-9]{0,6}/ }
            inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
            placeholderText: qsTr("6-digit code")
            Accessible.name: placeholderText
            onAccepted: dialog.send()
        }
        // What the console said last: a failure on its tone, progress as a line.
        Banner {
            visible: dialog.ready && nova.messageIsError && nova.message.length > 0
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            tone: "error"
            text: dialog.ready ? nova.message : ""
        }
        Text {
            Layout.fillWidth: true
            visible: dialog.ready && !nova.messageIsError && text.length > 0
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            color: Theme.textPrimary
            font: Theme.typeBody
            text: dialog.ready ? nova.message : ""
        }
        Text {
            Layout.fillWidth: true
            visible: dialog.paired && nova.sessionAddress === dialog.address
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            color: Theme.textPrimary
            font: Theme.typeBody
            text: visible ? qsTr("The console granted: %1").arg(nova.grantedScopes.join(", ")) : ""
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeCaption
            text: qsTr("The pairing is kept on this PC, readable by your user only, and never written to the log. "
                       + "Remove the device on the console to end it there too.")
        }
    }

    footer: GlassDialog.Footer {
        // The console gave up (wrong codes, time) or did not answer.
        leading: StyledButton {
            visible: dialog.ready && !dialog.paired && !nova.busy && !nova.waitingForCode
            subtle: true
            text: qsTr("Ask for a new code")
            onClicked: nova.beginPairing(dialog.consoleId, dialog.address, dialog.port)
        }
        StyledButton {
            text: dialog.paired ? qsTr("Close") : qsTr("Cancel")
            onClicked: dialog.close()
        }
        StyledButton {
            visible: !dialog.paired
            text: qsTr("Pair")
            iconName: "link"
            primary: true
            enabled: dialog.canSend && !nova.busy
            onClicked: dialog.send()
        }
    }
}
