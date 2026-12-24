// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Asks before something that cannot be undone on the console. It opens with
// the focus on Cancel; Esc cancels; Enter presses only the button that has
// the focus, so the destructive one is never the default. With `checkText`
// set, the confirm button stays off until that box is ticked.
// The C++ side still refuses the action without its own `confirmed` flag.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

Dialog {
    id: dialog
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(500, parent ? parent.width - 48 : 500)
    modal: true
    padding: 0
    closePolicy: Popup.CloseOnEscape

    property string heading: ""
    property string body: ""
    // Shown under the body in the warning colour, read out as an alert.
    property string warning: ""
    property string confirmText: qsTr("Confirm")
    property string checkText: ""
    // A second way to say yes, between Cancel and the confirm button; "" for none.
    property string otherText: ""
    // Whatever the caller wants back when it is confirmed.
    property var payload: undefined
    // Where the keyboard goes back to once it closes: what had it when it
    // opened, unless the caller names the control (a menu's button).
    property Item opener: null

    signal confirmed(var payload)
    signal otherChosen(var payload)

    onAboutToShow: if (!opener && parent && parent.Window.window) opener = parent.Window.window.activeFocusItem
    onOpened: {
        consent.checked = false
        // A reason a keyboard gives, so the ring shows on Cancel.
        cancelButton.forceActiveFocus(Qt.TabFocusReason)
    }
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

    Overlay.modal: Rectangle { color: Theme.scrim }
    background: ShelfTile.DialogGlass {}
    header: DialogHeader {
        title: dialog.heading
        dialog: dialog
    }
    contentItem: ColumnLayout {
        spacing: 10
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            Layout.topMargin: 6
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            color: Theme.textSecondary
            font.pixelSize: 13
            text: dialog.body
        }
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.warning.length > 0
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            color: Theme.light ? Qt.darker(Theme.warn, 1.3) : Theme.warn
            font.pixelSize: 12
            font.weight: Font.Medium
            text: dialog.warning
            Accessible.role: Accessible.AlertMessage
            Accessible.name: text
        }
        StyledCheck {
            id: consent
            objectName: "confirmConsent"
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.checkText.length > 0
            text: dialog.checkText
            KeyNavigation.tab: confirmButton
            KeyNavigation.backtab: cancelButton
        }
    }
    footer: Item {
        implicitHeight: Theme.dialogFooter
        RowLayout {
            anchors.fill: parent
            anchors.margins: Theme.dialogInner
            anchors.leftMargin: Theme.dialogMargin
            anchors.rightMargin: Theme.dialogMargin
            spacing: 8
            Item { Layout.fillWidth: true }
            StyledButton {
                id: cancelButton
                objectName: "confirmCancel"
                text: qsTr("Cancel")
                KeyNavigation.tab: consent.visible ? consent : otherButton.visible ? otherButton : confirmButton
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
                onClicked: dialog.close()
            }
            StyledButton {
                id: otherButton
                objectName: "confirmOther"
                visible: dialog.otherText.length > 0
                text: dialog.otherText
                KeyNavigation.tab: confirmButton
                KeyNavigation.backtab: cancelButton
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
                danger: true
                solid: true
                enabled: dialog.checkText.length === 0 || consent.checked
                KeyNavigation.tab: cancelButton
                KeyNavigation.backtab: otherButton.visible ? otherButton : consent.visible ? consent : cancelButton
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
}
