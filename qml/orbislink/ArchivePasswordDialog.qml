// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The password of an archive, asked for inside the app. It goes to 7-Zip
// through its standard input for that one job and is not kept anywhere:
// the field is emptied as soon as the dialog closes.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog
    property string name: ""
    // The password given before was wrong.
    property bool wrong: false
    property var onGiven: null

    // `given` gets the password typed.
    function ask(archiveName, wasWrong, given) {
        name = archiveName || ""
        wrong = !!wasWrong
        onGiven = given
        field.text = ""
        open()
    }
    function give() {
        if (field.text.length === 0)
            return
        var given = onGiven
        var password = field.text
        field.text = ""
        onGiven = null
        close()
        if (given)
            given(password)
    }

    size: "small"
    eyebrow: qsTr("Archive")
    title: qsTr("Password")
    // Typed into at once: a moment after it opens, since the game's details
    // closing behind it hand the focus back to the page first.
    onOpened: focusLater.restart()
    Timer {
        id: focusLater
        interval: 150
        onTriggered: if (dialog.opened) field.forceActiveFocus()
    }
    onClosed: {
        field.text = ""
        onGiven = null
    }

    contentItem: GlassDialog.Body {
        spacing: Theme.space3
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: dialog.wrong ? Theme.errorText : Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            text: dialog.wrong
                  ? qsTr("That password did not open %1. Type it again.").arg(dialog.name)
                  : qsTr("%1 is protected by a password (often on the page it was downloaded from).").arg(dialog.name)
        }
        StyledField {
            id: field
            Layout.fillWidth: true
            echoMode: reveal.checked ? TextInput.Normal : TextInput.Password
            placeholderText: qsTr("Password")
            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            onAccepted: dialog.give()
        }
        StyledCheck {
            id: reveal
            Layout.fillWidth: true
            text: qsTr("Show it")
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeCaption
            text: qsTr("Used for this extraction only: it is not saved or written to the log.")
        }
    }

    footer: GlassDialog.Footer {
        StyledButton {
            text: qsTr("Cancel")
            onClicked: dialog.close()
        }
        StyledButton {
            text: qsTr("Extract")
            iconName: "package"
            primary: true
            enabled: field.text.length > 0
            onClicked: dialog.give()
        }
    }
}
