// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The saved PSN Account IDs, in the settings: each has a name of the user's
// choosing and its own Remote Play PIN, and registers on each console by
// itself. They can be added, renamed, corrected and removed here.
//
// The ID is stored in base64, the only form Remote Play accepts, but it is
// typed and shown in whatever form is at hand: AccountIdField converts it.
//
// The section's title and summary are the settings page's; here, the
// "Accounts" group: its label with Add, a card of rows (the name, the ID in
// the mono, where it is registered, the PIN's tag, Edit and Remove), the
// form that adds or edits one, and the PSID note under them.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: manager
    spacing: 0

    readonly property bool hasStream: typeof stream !== "undefined" && stream !== null
    readonly property var registrations: hasStream ? stream.registrations : []

    // The consoles an account is registered on, by name.
    function registeredOn(accountId) {
        var names = []
        for (var i = 0; i < registrations.length; ++i)
            if (registrations[i].accountId === accountId) {
                var name = registrations[i].name.length > 0 ? registrations[i].name
                                                             : (registrations[i].ps5 ? "PS5" : "PS4")
                if (names.indexOf(name) < 0)
                    names.push(name)
            }
        return names
    }

    // The ID being edited ("" when none; "+" for a new one), and the one
    // waiting for a second click to confirm its removal.
    property string editing: ""
    property string confirming: ""

    // How the ID is shown in the list: the decimal the PSN gives, when it
    // can be converted.
    function shown(accountId) {
        if (hasStream) {
            var forms = stream.accountIdForms(accountId)
            if (forms.valid)
                return forms.decimal
        }
        return accountId
    }

    // Here and not in the row: removing rebuilds the rows, and a handler
    // whose row has just been destroyed stops halfway.
    function confirmRemove(accountId) {
        if (confirming === accountId) {
            confirming = ""
            app.removeAccount(accountId)
        } else {
            confirming = accountId
            confirmTimer.restart()
        }
    }

    function startEdit(key, label, accountId, pin) {
        labelEdit.text = label
        idEdit.text = accountId
        pinEdit.text = pin
        editing = key
    }

    Timer {
        id: confirmTimer
        interval: 4000
        onTriggered: manager.confirming = ""
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: Theme.space6
        Layout.bottomMargin: Theme.space2
        spacing: Theme.space4
        Eyebrow {
            Layout.fillWidth: true
            text: qsTr("Accounts")
        }
        StyledButton {
            chip: true
            text: qsTr("Add Account ID…")
            iconName: "plus"
            enabled: manager.editing === ""
            onClicked: manager.startEdit("+", "", "", "")
        }
    }

    // Nothing saved yet: the empty state, with the one action it needs.
    Plate {
        visible: app.accounts.length === 0 && manager.editing === ""
        Layout.fillWidth: true
        implicitHeight: emptyView.implicitHeight + 2 * Theme.space6
        StateView {
            id: emptyView
            x: Theme.cardPadding
            y: Theme.space6
            width: parent.width - 2 * Theme.cardPadding
            iconName: "id-card"
            title: qsTr("No Account ID saved yet")
            text: qsTr("Remote Play needs one to register this PC on a console.")
        }
    }

    // The saved IDs, one row each on one card.
    Plate {
        // Hidden too while its only row is being edited below. Told from the
        // data, not from the rows' height: a hidden plate's rows count as
        // hidden too, and it would never show again.
        visible: app.accounts.length > 0
                 && !(app.accounts.length === 1 && manager.editing === app.accounts[0].accountId)
        Layout.fillWidth: true
        implicitHeight: accountColumn.implicitHeight

        Column {
            id: accountColumn
            x: Theme.cardPadding
            width: parent.width - 2 * Theme.cardPadding

            Repeater {
                model: app.accounts

                delegate: Item {
                    id: row
                    required property var modelData
                    required property int index
                    width: accountColumn.width
                    visible: manager.editing !== modelData.accountId
                    height: visible ? Math.max(Theme.rowHeightTwoLine, rowColumn.implicitHeight + 2 * Theme.space3) : 0
                    readonly property var registeredOn: manager.registeredOn(modelData.accountId)

                    Rectangle {
                        // Not over the first row in sight (the one being edited is hidden).
                        visible: row.index > 1 || (row.index === 1 && manager.editing !== app.accounts[0].accountId)
                        x: -Theme.cardPadding
                        width: row.width + 2 * Theme.cardPadding
                        height: Theme.hairline
                        color: Theme.divider
                    }

                    RowLayout {
                        anchors.fill: parent
                        spacing: Theme.space3

                        Icon {
                            name: "user"
                            size: Theme.iconNav
                            color: Theme.textSecondary
                        }
                        ColumnLayout {
                            id: rowColumn
                            Layout.fillWidth: true
                            spacing: 2
                            ElideText {
                                Layout.fillWidth: true
                                text: row.modelData.label
                                color: Theme.textPrimary
                                font: Theme.typeBodyStrong
                            }
                            ElideText {
                                Layout.fillWidth: true
                                text: manager.shown(row.modelData.accountId)
                                color: Theme.textPrimary
                                font: Theme.typeMonoSmall
                            }
                            // On a line of its own: whole in pt-PT and in a narrow window
                            // (a long list of consoles is cut, whole in its tooltip).
                            ElideText {
                                Layout.fillWidth: true
                                text: row.registeredOn.length > 0
                                      ? qsTr("registered on %1").arg(row.registeredOn.join(", "))
                                      : qsTr("not registered on any console yet")
                                color: Theme.textSecondary
                                font: Theme.typeCaption
                            }
                        }
                        Tag {
                            tone: row.modelData.remotePlayPin.length > 0 ? "ok" : "neutral"
                            text: row.modelData.remotePlayPin.length > 0 ? qsTr("PIN saved") : qsTr("no PIN saved")
                        }
                        StyledButton {
                            text: qsTr("Edit")
                            iconName: "pencil"
                            chip: true
                            enabled: manager.editing === ""
                            onClicked: manager.startEdit(row.modelData.accountId, row.modelData.label,
                                                         row.modelData.accountId, row.modelData.remotePlayPin)
                        }
                        StyledButton {
                            danger: true
                            chip: true
                            iconName: "trash"
                            text: manager.confirming === row.modelData.accountId ? qsTr("Confirm?") : qsTr("Remove")
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tooltipDelay
                            ToolTip.text: qsTr("Removes it from the list. Consoles that used it are left "
                                               + "without one; registrations already made stay.")
                            onClicked: manager.confirmRemove(row.modelData.accountId)
                        }
                    }
                }
            }
        }
    }

    // Adding or editing: a name and the ID in any form, the field names in
    // one column and the fields in the other.
    Plate {
        Layout.fillWidth: true
        Layout.topMargin: app.accounts.length > 0 ? Theme.space3 : 0
        visible: manager.editing !== ""
        selected: true
        implicitHeight: editForm.implicitHeight + 2 * Theme.cardPadding

        GridLayout {
            id: editForm
            x: Theme.cardPadding
            y: Theme.cardPadding
            width: parent.width - 2 * Theme.cardPadding
            columns: 2
            columnSpacing: Theme.space4
            rowSpacing: Theme.space2

            Eyebrow {
                Layout.columnSpan: 2
                Layout.bottomMargin: Theme.space1
                text: manager.editing === "+" ? qsTr("New Account ID") : qsTr("Edit Account ID")
            }

            // The username, so the ID can be told apart at a glance: the ID
            // itself is just a long number.
            FieldName { text: qsTr("Username") }
            StyledField {
                id: labelEdit
                Layout.fillWidth: true
                placeholderText: qsTr("PSN username, to tell it apart")
            }

            FieldName { text: qsTr("Account ID") }
            AccountIdField {
                id: idEdit
                Layout.fillWidth: true
            }

            // This account's own PIN: never used for another account.
            FieldName { text: qsTr("Remote Play PIN") }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.space1
                StyledField {
                    id: pinEdit
                    Layout.fillWidth: true
                    mono: true
                    placeholderText: qsTr("Optional — 4 or 8 digits")
                    maximumLength: 8
                    error: pinEdit.text.length > 0 && pinEdit.text.length !== 4 && pinEdit.text.length !== 8
                    echoMode: activeFocus ? TextInput.Normal : TextInput.Password
                    inputMethodHints: Qt.ImhDigitsOnly
                    validator: RegularExpressionValidator { regularExpression: /[0-9]{0,8}/ }
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: pinEdit.error ? Theme.errorText : Theme.textSecondary
                    font: Theme.typeCaption
                    text: qsTr("4 digits: the account's passcode, sent when the console asks for it "
                               + "while connecting — unless that console has its own PIN (Consoles → "
                               + "Edit). 8 digits: the pairing PIN, filled in when this account registers "
                               + "(the console shows a new one each time).")
                }
            }

            RowLayout {
                Layout.columnSpan: 2
                Layout.fillWidth: true
                Layout.topMargin: Theme.space2
                spacing: Theme.space2
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Cancel")
                    onClicked: manager.editing = ""
                }
                StyledButton {
                    text: qsTr("Save")
                    primary: true
                    enabled: idEdit.ok && (pinEdit.text.length === 0 || pinEdit.text.length === 4
                                           || pinEdit.text.length === 8)
                    onClicked: {
                        var old = manager.editing === "+" ? "" : manager.editing
                        if (app.saveAccount(old, labelEdit.text, idEdit.base64, pinEdit.text))
                            manager.editing = ""
                    }
                }
            }
        }
    }

    // Users mix the two up: the PSN account's ID is not the console's PSID.
    Text {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        Layout.topMargin: Theme.space3
        text: qsTr("An Account ID is the ID of your PSN account (PlayStation Network), the same on every "
                   + "console you sign in to. It is not the console's PSID, which identifies the console itself "
                   + "and is not used here.")
        color: Theme.textSecondary
        font: Theme.typeCaption
        wrapMode: Text.WordWrap
    }

    // A form's field name, in its column.
    component FieldName: Text {
        textFormat: Text.PlainText
        Layout.preferredWidth: Theme.fieldNameWidth
        Layout.alignment: Qt.AlignTop
        Layout.topMargin: Theme.space2
        color: Theme.textSecondary
        font: Theme.typeBody
        wrapMode: Text.WordWrap
    }
}
