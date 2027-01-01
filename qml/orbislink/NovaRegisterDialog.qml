// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Registering this PC for Remote Play through NOVA, with no PIN typed
// (PrepareController): who is signed in on the console, what goes over the
// network, and one press. Neither the PIN nor an account id ever reaches
// this page. Closing it gives the PIN up.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog
    size: "small"
    eyebrow: qsTr("Remote Play")
    title: qsTr("Register this PC")

    // The PIN from the console's settings instead; and what has to be done first ("allow", "pair").
    signal byHand()
    signal proceed(string action)

    // Not read-only: the layout check fills them in.
    property string step: prepare.step
    property var users: prepare.users
    property int user: prepare.user
    property string message: prepare.message
    property string next: prepare.next
    readonly property bool failed: step === "failed"
    readonly property bool working: step === "asking" || step === "registering"

    function begin() {
        prepare.startRegistering()
        open()
    }
    onClosed: prepare.giveUp()

    // Another console was chosen: what was under way ended there.
    Connections {
        target: prepare
        function onStepChanged() {
            if (prepare.step.length === 0)
                dialog.close()
            else if (prepare.step === "confirm")
                registerButton.forceActiveFocus(Qt.TabFocusReason)
        }
    }

    contentItem: GlassDialog.Body {
        spacing: Theme.space3

        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: dialog.step === "confirm"
            wrapMode: Text.Wrap
            color: Theme.textPrimary
            font: Theme.typeBody
            text: dialog.users.length > 1 ? qsTr("Who will play from this PC? The console may take only the user in front on the TV.")
                : dialog.users.length === 1 ? qsTr("This PC is registered for %1.").arg(dialog.users[0].name) : ""
        }
        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.step === "confirm" && dialog.users.length > 1
            spacing: 0
            Repeater {
                model: dialog.users
                ListRow {
                    Layout.fillWidth: true
                    enabled: modelData.usable
                    selected: index === dialog.user
                    title: modelData.name
                    meta: !modelData.usable ? qsTr("no PSN account") : modelData.front ? qsTr("in front on the TV") : qsTr("signed in")
                    leading: Icon {
                        name: index === dialog.user ? "check" : "user"
                        size: Theme.iconControl
                        color: index === dialog.user ? Theme.ok : Theme.textSecondary
                    }
                    onActivated: prepare.chooseUser(index)
                }
            }
        }
        Banner {
            visible: dialog.step === "confirm"
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            tone: "warn"
            text: qsTr("For up to 2 minutes the PIN and the account id go over your home network without encryption.")
        }

        RowLayout {
            Layout.fillWidth: true
            visible: dialog.working
            spacing: Theme.space3
            Spinner { size: Theme.iconControl }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.textPrimary
                font: Theme.typeBody
                text: dialog.working ? dialog.message : ""
            }
        }
        Banner {
            visible: dialog.failed || dialog.step === "done"
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            tone: dialog.failed ? "error" : "ok"
            text: visible ? dialog.message : ""
        }
    }

    footer: GlassDialog.Footer {
        leading: StyledButton {
            subtle: true
            visible: dialog.step !== "done" && dialog.step !== "registering"
            text: qsTr("Use the PIN…")
            onClicked: {
                dialog.close()
                dialog.byHand()
            }
        }
        StyledButton {
            text: dialog.step === "done" || dialog.failed ? qsTr("Close") : qsTr("Cancel")
            onClicked: dialog.close()
        }
        StyledButton {
            id: registerButton
            objectName: "prepareRegister"
            visible: dialog.step === "confirm"
            primary: true
            text: qsTr("Register")
            onClicked: prepare.registerNow()
        }
        StyledButton {
            visible: dialog.failed && dialog.next.length > 0
            primary: true
            text: dialog.next === "allow" ? qsTr("Allow…") : dialog.next === "pair" ? qsTr("Pair…") : qsTr("Try again")
            onClicked: {
                const action = dialog.next
                if (action === "again") {
                    prepare.startRegistering()
                    return
                }
                dialog.close()
                dialog.proceed(action)
            }
        }
    }
}
