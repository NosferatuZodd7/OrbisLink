// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Registering this PC for Remote Play through NOVA, with no PIN typed
// (PrepareController): what goes over the network, one press, and who plays when
// several are signed in on the console. Neither the PIN nor an account id ever reaches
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
    onOpened: if (step === "warn") keysOnRegister()
    function keysOnRegister() {
        registerButton.focus = false // the ring shows only for a focus that is new
        registerButton.forceActiveFocus(Qt.TabFocusReason)
    }
    onClosed: prepare.giveUp()

    // Another console was chosen: what was under way ended there.
    Connections {
        target: prepare
        function onStepChanged() {
            if (prepare.step.length === 0)
                dialog.close()
            else if (dialog.opened && (prepare.step === "confirm" || prepare.step === "warn"))
                dialog.keysOnRegister()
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
            text: qsTr("Who will play from this PC? The console may take only the user in front on the TV.")
        }
        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.step === "confirm"
            spacing: 0
            Repeater {
                model: dialog.users
                ListRow {
                    Layout.fillWidth: true
                    enabled: modelData.usable
                    selected: index === dialog.user
                    title: modelData.name
                    meta: !modelData.usable ? (modelData.none ? qsTr("no PSN account") : qsTr("the console did not say its PSN account"))
                          : modelData.front ? qsTr("in front on the TV") : qsTr("signed in")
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
            visible: dialog.step === "warn"
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            tone: "warn"
            text: qsTr("For up to 2 minutes the PIN and the account ids of who is signed in on the console go over your home network without encryption.")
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
            visible: dialog.step === "warn" || dialog.step === "confirm"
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
