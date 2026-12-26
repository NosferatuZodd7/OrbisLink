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

GlassDialog {
    id: dialog
    size: "small"
    eyebrow: qsTr("NOVA") + "  ·  " + qsTr("Experimental")
    title: again ? qsTr("Pair again for the notices") : qsTr("Pair this PC with the console")

    property string consoleId: ""
    property string address: ""
    property int port: 0
    readonly property bool ready: typeof nova !== "undefined" && nova !== null
    // Asking for the notices' permission too. `again`: this PC is paired without
    // it: why first, and nothing is asked of the console before "Pair again".
    property bool notices: false
    property bool again: false
    // Paired already, and the console does not take it any more: only a login says that the new pairing is there.
    property bool replaces: false
    property bool loggedIn: false
    property bool asked: true
    readonly property bool explaining: again && !asked
    readonly property bool paired: ready && !nova.waitingForCode
                                   && (replaces ? loggedIn : notices ? asked && (nova.pairedConsoles, nova.noticesOn(consoleId, address))
                                               : (nova.pairedConsoles, nova.pairedWith(consoleId, address)))
    readonly property bool canSend: ready && nova.waitingForCode && field.text.length === 6

    // `id`: the console's Remote Play host-id ("" while not known). Asks at once: `withNotices` was explained before.
    function start(id, consoleAddress, bridgePort, withNotices) {
        prepare(id, consoleAddress, bridgePort, withNotices === true, false)
        ask()
    }
    function startForNotices(id, consoleAddress, bridgePort) {
        prepare(id, consoleAddress, bridgePort, true, true)
    }
    function prepare(id, consoleAddress, bridgePort, forNotices, explained) {
        consoleId = id
        address = consoleAddress
        port = bridgePort
        notices = forNotices
        again = explained
        replaces = !explained && nova.pairedWith(id, consoleAddress)
        loggedIn = false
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
        function onLoggedIn() { dialog.loggedIn = true }
    }

    contentItem: GlassDialog.Body {
        spacing: Theme.space3
        Text {
            textFormat: Text.PlainText
            objectName: "novaPairAsk"
            Layout.fillWidth: true
            // Paired, there is no code to enter any more.
            visible: !dialog.paired
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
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
            visible: !dialog.paired && !dialog.explaining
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
            visible: dialog.ready && !dialog.explaining && nova.messageIsError && nova.message.length > 0
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            tone: "error"
            text: dialog.ready ? nova.message : ""
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: dialog.ready && !dialog.explaining && !nova.messageIsError && text.length > 0
            wrapMode: Text.Wrap
            // Can carry the Bridge's own words.
            color: Theme.textPrimary
            font: Theme.typeBody
            text: dialog.ready ? nova.message : ""
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: dialog.paired && nova.sessionAddress === dialog.address
            wrapMode: Text.WordWrap
            color: Theme.textPrimary
            font: Theme.typeBody
            text: visible ? qsTr("The console granted: %1").arg(nova.grantedScopes.join(", ")) : ""
        }
        Text {
            textFormat: Text.PlainText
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
            visible: dialog.ready && !dialog.explaining && !dialog.paired && !nova.busy && !nova.waitingForCode
            subtle: true
            text: qsTr("Ask for a new code")
            onClicked: dialog.ask()
        }
        StyledButton {
            text: dialog.paired ? qsTr("Close") : qsTr("Cancel")
            onClicked: dialog.close()
        }
        StyledButton {
            objectName: "novaPairAgain"
            visible: dialog.explaining
            text: qsTr("Pair again")
            iconName: "link"
            primary: true
            enabled: dialog.ready && !nova.busy
            onClicked: dialog.ask()
        }
        StyledButton {
            visible: !dialog.paired && !dialog.explaining
            text: qsTr("Pair")
            iconName: "link"
            primary: true
            enabled: dialog.canSend && !nova.busy
            onClicked: dialog.send()
        }
    }
}
