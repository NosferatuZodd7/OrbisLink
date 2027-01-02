// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Asks before something that cannot be undone on the console. It opens with
// the focus on Cancel, or on the corner when there are two answers and no
// Cancel; Esc cancels; Enter presses only the button that has the focus, so
// what changes something is never the default. With `checkText`
// set, the confirm button stays off until that box is ticked; with
// `confirmEnabled` false, until the caller can act.
// The C++ side still refuses the action without its own `confirmed` flag.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog
    warns: true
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
    // The other of two answers, in the place of Cancel (the corner and Esc still cancel); "" for none.
    property string otherText: ""
    // What is confirmed takes nothing away (it can be undone): not in red.
    property bool harmless: false
    // Whatever the caller wants back when it is confirmed.
    property var payload: undefined
    // Where the keyboard goes back to once it closes: what had it when it
    // opened, unless the caller names the control (a menu's button).
    property Item opener: null
    readonly property Item firstButton: otherText.length > 0 ? header.closeButton : cancelButton

    signal confirmed(var payload)
    signal otherChosen(var payload)

    title: heading
    onAboutToShow: {
        if (!opener && parent && parent.Window.window)
            opener = parent.Window.window.activeFocusItem
        consent.checked = false
        // The first button has the keys from the start, while the dialog fades in.
        firstButton.forceActiveFocus(Qt.TabFocusReason)
    }
    // Again once it is in: a reason a keyboard gives, so the ring shows.
    onOpened: firstButton.forceActiveFocus(Qt.TabFocusReason)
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

    contentItem: GlassDialog.Body {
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
            KeyNavigation.backtab: dialog.firstButton
        }
    }
    footer: GlassDialog.Footer {
        StyledButton {
            id: cancelButton
            objectName: "confirmCancel"
            visible: dialog.otherText.length === 0
            text: qsTr("Cancel")
            KeyNavigation.tab: consent.visible ? consent : confirmButton
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
            onClicked: dialog.close()
        }
        StyledButton {
            id: otherButton
            objectName: "confirmOther"
            visible: dialog.otherText.length > 0
            text: dialog.otherText
            KeyNavigation.tab: consent.visible ? consent : confirmButton
            KeyNavigation.backtab: dialog.firstButton
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
            onClicked: {
                const value = dialog.payload
                dialog.close()
                dialog.otherChosen(value)
            }
        }
        StyledButton {
            id: confirmButton
            objectName: "confirmAccept"
            text: dialog.confirmText
            iconName: dialog.confirmIcon
            danger: dialog.otherText.length === 0 && !dialog.harmless // of two answers, neither is the dangerous one
            primary: dialog.harmless
            solid: danger
            enabled: dialog.confirmEnabled && (dialog.checkText.length === 0 || consent.checked)
            KeyNavigation.tab: dialog.firstButton
            KeyNavigation.backtab: consent.visible ? consent : dialog.firstButton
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
