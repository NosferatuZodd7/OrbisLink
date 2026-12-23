// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Asks before something that cannot be undone on the console. It opens with
// the focus on Cancel; Esc cancels; Enter presses only the button that has
// the focus, so the destructive one is never the default. With `checkText`
// set, the confirm button stays off until that box is ticked; with
// `confirmEnabled` false, until the caller can act.
// The C++ side still refuses the action without its own `confirmed` flag.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog
    size: "small"
    closePolicy: Popup.CloseOnEscape

    property string heading: ""
    property string body: ""
    // Shown under the body in the warning colour, read out as an alert.
    property string warning: ""
    property string confirmText: qsTr("Confirm")
    // An icon before the confirm button's words.
    property string confirmIcon: ""
    property string checkText: ""
    // Off while the caller cannot act yet (a job under way): it stays open.
    property bool confirmEnabled: true
    // Whatever the caller wants back when it is confirmed.
    property var payload: undefined
    // Where the keyboard goes back to once it closes: what had it when it
    // opened, unless the caller names the control (a menu's button).
    property Item opener: null

    signal confirmed(var payload)

    title: heading
    onAboutToShow: {
        if (!opener && parent && parent.Window.window)
            opener = parent.Window.window.activeFocusItem
        consent.checked = false
        // Cancel has the keys from the start, while the dialog fades in.
        cancelButton.forceActiveFocus(Qt.TabFocusReason)
    }
    // Again once it is in: a reason a keyboard gives, so the ring shows on Cancel.
    onOpened: cancelButton.forceActiveFocus(Qt.TabFocusReason)
    onClosed: {
        const back = opener
        opener = null
        // After the popup's own focus restore, which gives no ring: a
        // keyboard reason again, so the ring shows where the user was.
        if (back)
            Qt.callLater(function() {
                back.focus = false
                back.forceActiveFocus(Qt.TabFocusReason)
            })
    }

    contentItem: ColumnLayout {
        spacing: Theme.space3
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap // a file's name may be one long word
            textFormat: Text.PlainText
            color: Theme.textSecondary
            font: Theme.typeBody
            text: dialog.body
        }
        Row {
            Layout.fillWidth: true
            visible: dialog.warning.length > 0
            spacing: Theme.space2
            Icon {
                name: "warning"
                size: Theme.iconInline
                color: Theme.warn
                y: Math.round((Theme.lineBody - height) / 2)
            }
            Text {
                width: parent.width - Theme.iconInline - Theme.space2
                wrapMode: Text.WordWrap
                textFormat: Text.PlainText
                color: Theme.warnText
                font: Theme.typeBody
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineBody
                text: dialog.warning
                Accessible.role: Accessible.AlertMessage
                Accessible.name: text
            }
        }
        StyledCheck {
            id: consent
            objectName: "confirmConsent"
            Layout.fillWidth: true
            visible: dialog.checkText.length > 0
            text: dialog.checkText
            KeyNavigation.tab: confirmButton
            KeyNavigation.backtab: cancelButton
        }
    }
    footer: GlassDialog.Footer {
        StyledButton {
            id: cancelButton
            objectName: "confirmCancel"
            text: qsTr("Cancel")
            KeyNavigation.tab: consent.visible ? consent : confirmButton
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
            onClicked: dialog.close()
        }
        StyledButton {
            id: confirmButton
            objectName: "confirmAccept"
            text: dialog.confirmText
            iconName: dialog.confirmIcon
            danger: true
            solid: true
            enabled: dialog.confirmEnabled && (dialog.checkText.length === 0 || consent.checked)
            KeyNavigation.tab: cancelButton
            KeyNavigation.backtab: consent.visible ? consent : cancelButton
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
            onClicked: {
                var value = dialog.payload
                dialog.close()
                dialog.confirmed(value)
            }
        }
    }
}
