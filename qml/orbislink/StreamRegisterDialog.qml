// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Registering this PC on the console. Without it there is no Remote Play:
// the console only accepts sessions from devices it has authorised itself.
// Each account registers by itself: this registration belongs to the
// account chosen here, and only that account's sessions use it.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog

    // See the note in StreamArea.qml: when closing the window the controller
    // goes away before the bindings.
    readonly property bool ready: typeof stream !== "undefined" && stream !== null
    readonly property bool busy: ready && stream.registering
    title: qsTr("Register this PC on the console")
    eyebrow: qsTr("Remote Play")

    // The account being registered starts as the one chosen to connect, with
    // the pairing PIN (eight digits) saved for this console — or, when the
    // console has none, the one saved for the account.
    function pinOf(accountId) {
        var consoles = app.consoles
        for (var c = 0; c < consoles.length; ++c)
            if (consoles[c].address === app.consoleAddress && consoles[c].remotePlayPin.length === 8)
                return consoles[c].remotePlayPin
        var accounts = app.accounts
        for (var i = 0; i < accounts.length; ++i)
            if (accounts[i].accountId === accountId)
                return accounts[i].remotePlayPin.length === 8 ? accounts[i].remotePlayPin : ""
        return ""
    }
    onOpened: {
        var chosen = ready ? stream.savedAccountId : ""
        savedBox.currentIndex = 0
        var accounts = app.accounts
        for (var i = 0; i < accounts.length; ++i)
            if (accounts[i].accountId === chosen)
                savedBox.currentIndex = i + 1
        accountField.text = chosen
        pinField.text = pinOf(chosen)
        accountField.expanded = false
        whereText.visible = false
        pinField.forceActiveFocus()
    }

    footer: GlassDialog.Footer {
        leading: Row {
            visible: dialog.busy
            spacing: Theme.space2
            Spinner {
                anchors.verticalCenter: parent.verticalCenter
                size: Theme.iconControl
            }
            Text {
                textFormat: Text.PlainText
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Talking to the console…")
                color: Theme.textSecondary
                font: Theme.typeCaption
            }
        }
        StyledButton {
            text: qsTr("Close")
            onClicked: dialog.close()
        }
        StyledButton {
            text: qsTr("Register")
            // Only enabled once the Account ID gives a valid value: a
            // button that can be pressed and fails on the console is worse
            // than a greyed-out button.
            enabled: pinField.text.length >= 8 && accountField.ok
                     && dialog.ready && !dialog.busy
            primary: true
            onClicked: if (dialog.ready) stream.registerConsole(pinField.text, accountField.base64)
        }
    }

    contentItem: GlassDialog.Body {
        spacing: Theme.space2

        // Step by step, because this always fails for the same reasons: an
        // expired PIN or a swapped Account ID.
        NumberedSteps {
            Layout.fillWidth: true
            Layout.bottomMargin: Theme.space2
            steps: [
                (dialog.ready && stream.consolePs5)
                    ? qsTr("On the PS5: Settings → System → Remote Play → Link Device, "
                           + "signed in with the account you will use.")
                    : qsTr("On the console: Settings → Remote Play Connection Settings → "
                           + "Add Device."),
                qsTr("The 8-digit PIN it shows lasts only a few minutes. If it fails, "
                     + "ask the console for another."),
                app.accounts.length > 1
                    ? qsTr("This registration belongs to the account below only; each account "
                           + "registers by itself.") : ""
            ]
        }

        // The fields, each under its label.
        Eyebrow { text: qsTr("PIN") }
        StyledField {
            id: pinField
            Layout.fillWidth: true
            placeholderText: "12345678"
            mono: true
            maximumLength: 8
            inputMethodHints: Qt.ImhDigitsOnly
            validator: RegularExpressionValidator { regularExpression: /[0-9]{0,8}/ }
        }

        // A saved Account ID fills the field below in one click.
        Eyebrow {
            visible: app.accounts.length > 0
            Layout.topMargin: Theme.space2
            text: qsTr("Saved Account ID")
        }
        StyledCombo {
            id: savedBox
            visible: app.accounts.length > 0
            Layout.fillWidth: true
            model: [qsTr("Choose…")].concat(app.accounts.map(function (a) { return a.label }))
            onActivated: function (index) {
                if (index > 0) {
                    accountField.text = app.accounts[index - 1].accountId
                    // That account's own PIN, never the previous one's.
                    pinField.text = dialog.pinOf(app.accounts[index - 1].accountId)
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: Theme.space2
            spacing: Theme.space2
            Eyebrow {
                Layout.fillWidth: true
                text: qsTr("Account ID (PSN)")
            }
            StyledButton {
                chip: true
                subtle: true
                iconName: "info"
                text: qsTr("Where do I find this?")
                onClicked: whereText.visible = !whereText.visible
            }
        }
        AccountIdField {
            id: accountField
            Layout.fillWidth: true
            foldable: true
            // Pre-filled with the last one the console accepted. The PIN
            // changes every time; the Account ID does not.
            //
            // The guard is not fussiness: in a build without Remote Play
            // "stream" does not exist and the binding would blow up with
            // "Cannot read property of null".
            text: (typeof stream !== "undefined" && stream) ? stream.savedAccountId : ""
        }

        Text {
            id: whereText
            textFormat: Text.PlainText
            visible: false
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeCaption
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineCaption
            text: qsTr("The Account ID is a 64-bit number belonging to the PSN account that uses "
                       + "the console — it is not the username. Paste it however you have it: "
                       + "hexadecimal, decimal or already in base64. The console only accepts the "
                       + "base64 form, and that conversion now happens here.")
        }
    }
}
