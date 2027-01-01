// SPDX-License-Identifier: AGPL-3.0-or-later
//
// With two or more saved accounts, connecting first asks which one: the
// session then uses that account's own registration on the console and its
// own PIN, never another account's. A click on an account (or Enter on it)
// connects with it: Play, then the account.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog

    // The account chosen, in base64.
    signal chosen(string accountId)

    readonly property bool ready: typeof stream !== "undefined" && stream !== null
    // The one this console used last (else the first saved): marked, and
    // where the keyboard starts.
    property string selected: ""

    title: qsTr("Which account?")
    eyebrow: qsTr("Remote Play")

    function ask() {
        var accounts = app.accounts
        var last = ready ? stream.savedAccountId : ""
        selected = accounts.length > 0 ? accounts[0].accountId : ""
        for (var i = 0; i < accounts.length; ++i)
            if (accounts[i].accountId === last)
                selected = last
        open()
    }
    onOpened: {
        for (var i = 0; i < rows.count; ++i)
            if (rows.itemAt(i).selected)
                rows.itemAt(i).forceActiveFocus(Qt.TabFocusReason)
    }

    function pick(accountId) {
        dialog.selected = accountId
        dialog.close()
        dialog.chosen(accountId)
    }

    function shown(accountId) {
        if (ready) {
            var forms = stream.accountIdForms(accountId)
            if (forms.valid)
                return forms.decimal
        }
        return accountId
    }

    footer: GlassDialog.Footer {
        StyledButton {
            text: qsTr("Cancel")
            onClicked: dialog.close()
        }
    }

    contentItem: GlassDialog.Body {
        spacing: Theme.space1

        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.bottomMargin: Theme.space2
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            text: qsTr("Remote Play uses this account's own registration on the console and its own PIN.")
        }

        Repeater {
            id: rows
            model: app.accounts
            delegate: ListRow {
                id: row
                required property var modelData
                readonly property bool registeredHere: dialog.ready
                    && stream.registeredAccounts.indexOf(modelData.accountId) >= 0
                Layout.fillWidth: true
                title: modelData.label
                metaMono: Theme.marks
                meta: dialog.shown(modelData.accountId) + "  ·  "
                      + (modelData.remotePlayPin.length > 0 ? qsTr("PIN saved") : qsTr("no PIN saved"))
                selected: dialog.selected === modelData.accountId
                leading: Icon {
                    name: "user"
                    size: Theme.iconControl
                    color: Theme.textSecondary
                }
                onActivated: dialog.pick(modelData.accountId)
                // Registered here, or registration comes first.
                Tag {
                    text: row.registeredHere ? qsTr("Registered here") : qsTr("Needs registering")
                    tone: row.registeredHere ? "ok" : "warn"
                    iconName: row.registeredHere ? "check" : "link"
                }
            }
        }

        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.topMargin: Theme.space2
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeCaption
            text: qsTr("An account not registered on this console yet is registered first, with the "
                       + "PIN the console shows in Remote Play Connection Settings → Add Device.")
        }
    }
}
