// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Sending a Remote Play registration to OrbisLinkTV (orbislink-transfer/1,
// NOVA-SDK docs/REGISTRATION_TRANSFER.md): pick the console and account, pick
// a TV heard on the network or type the address it shows, type the code the
// TV shows, then confirm on the TV with the code shown here.
//
// The TV's name is never shown before the code matched: until then the TV is
// its address (the announced name is only a hint under it). The keys stay in
// the controller.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

Dialog {
    id: dialog
    readonly property bool ready: typeof transfer !== "undefined" && transfer !== null
    readonly property string phase: ready ? transfer.state : "idle"
    readonly property bool idle: phase === "idle" || phase === "done"
    // The experimental notice, until it was read once.
    readonly property bool noticing: ready && idle && !transfer.noticeSeen
    readonly property bool picking: idle && !noticing
    readonly property var registrations: ready ? transfer.registrations : []
    readonly property var current: registrationBox.currentIndex >= 0
                                   && registrationBox.currentIndex < registrations.length
                                   ? registrations[registrationBox.currentIndex] : null

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(520, parent.width - 32)
    modal: true
    padding: 0
    Overlay.modal: Rectangle { color: Theme.scrim }
    background: ShelfTile.DialogGlass {}

    onOpened: {
        // Off every time the dialog opens (spec 6.2): it is not remembered.
        passcodeBox.checked = false
        addressField.text = ""
        codeField.text = ""
        if (ready)
            transfer.open()
        registrationBox.currentIndex = registrations.length > 0 ? 0 : -1
    }
    onClosed: if (ready) transfer.close()

    Connections {
        target: dialog.ready ? transfer : null
        function onChanged() {
            if (transfer.state === "code") {
                codeField.text = ""
                codeField.forceActiveFocus()
            }
        }
    }

    function sendTo(address) {
        if (current !== null)
            transfer.send(registrationBox.currentIndex, address, passcodeBox.checked && current.passcode)
    }

    header: ShelfTile.DialogHead {
        eyebrow: qsTr("OrbisLinkTV · Experimental")
        title: qsTr("Send the registration to a TV")
        dialog: dialog
    }

    contentItem: ColumnLayout {
        spacing: 10

        // Shown until read once; the code is still never remembered (spec 6.2).
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.noticing
            wrapMode: Text.WordWrap
            color: Theme.text
            font.pixelSize: 13
            text: qsTr("Experimental: not yet tried with every TV and console.\n\n"
                       + "What is sent: the Remote Play registration of the console and account you choose "
                       + "(its passcode only if you tick it), encrypted for the TV that shows you a code.\n\n"
                       + "It goes only over your local network, and only after you type the code the TV shows "
                       + "and it matches. You can cancel until then, and decline on the TV after. "
                       + "No code is remembered.")
        }

        // ── Step 1: what, and to which TV.
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.picking && dialog.registrations.length === 0
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font.pixelSize: 13
            text: qsTr("No registration can be sent: it takes a Remote Play registration made with an Account ID.")
        }
        // Spec 10.3: the TV gets this PC's registration, not a new one of its own.
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.picking && dialog.registrations.length > 0
            wrapMode: Text.WordWrap
            color: Theme.warn
            font.pixelSize: 12
            text: qsTr("The TV will share this PC's registration: the console sees both as the same device. "
                       + "Removing that device on the console cuts off this PC and the TV alike. Send it only to "
                       + "your own TV.")
        }
        StyledCombo {
            id: registrationBox
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.picking && dialog.registrations.length > 0
            model: {
                var out = []
                for (var i = 0; i < dialog.registrations.length; ++i)
                    out.push(dialog.registrations[i].console + "  ·  " + dialog.registrations[i].account)
                return out
            }
        }
        StyledCheck {
            id: passcodeBox
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.picking && dialog.registrations.length > 0
            enabled: dialog.current !== null && dialog.current.passcode
            text: qsTr("Include the passcode")
            ToolTip.visible: hovered && !enabled
            ToolTip.text: qsTr("No 4-digit passcode is saved for this console or account.")
        }
        Eyebrow {
            Layout.leftMargin: Theme.dialogMargin
            visible: dialog.picking && dialog.registrations.length > 0
            text: qsTr("TVs on this network")
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.picking && dialog.registrations.length > 0 && dialog.ready && transfer.tvs.length === 0
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font.pixelSize: 12
            text: qsTr("Looking for TVs… Open the receiving screen on the TV, or type the address it shows below.")
        }
        // Each TV leads with its address; the name it announces is unverified.
        Column {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.picking && dialog.registrations.length > 0
            spacing: 4
            Repeater {
                model: dialog.ready ? transfer.tvs : []
                delegate: Rectangle {
                    required property var modelData
                    width: parent.width
                    height: 44
                    radius: Theme.radiusField
                    color: tvArea.containsMouse ? Theme.controlFill : "transparent"
                    border.width: 1
                    border.color: Theme.glassEdge
                    Text {
                        id: tvAddress
                        textFormat: Text.PlainText
                        x: 12
                        y: 5
                        width: parent.width - 24
                        text: modelData.address + ":" + modelData.port
                        color: Theme.ink
                        font.family: Theme.fontMono
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }
                    Text {
                        textFormat: Text.PlainText
                        x: 12
                        anchors.top: tvAddress.bottom
                        width: parent.width - 24
                        text: qsTr("announced as \"%1\"").arg(modelData.name)
                        color: Theme.textSecondary
                        font.pixelSize: 11
                        elide: Text.ElideRight
                        maximumLineCount: 1
                    }
                    MouseArea {
                        id: tvArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: dialog.sendTo(modelData.address + ":" + modelData.port)
                    }
                }
            }
        }
        StyledField {
            id: addressField
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.picking && dialog.registrations.length > 0
            placeholderText: qsTr("Or type the address the TV shows")
            font.family: Theme.fontMono
            inputMethodHints: Qt.ImhNoPredictiveText
            onAccepted: dialog.sendTo(text)
        }

        // ── Step 2: the code the TV shows.
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.phase === "connecting" || dialog.phase === "code"
            // The names in it come from the controller cut short and unbreakable.
            wrapMode: Text.WordWrap
            color: Theme.text
            font.pixelSize: 13
            text: dialog.ready ? (dialog.phase === "connecting" ? qsTr("Connecting…") : transfer.prompt) : ""
        }
        StyledField {
            id: codeField
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.phase === "code"
            maximumLength: 12
            validator: RegularExpressionValidator { regularExpression: /[0-9 ]{0,12}/ }
            inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
            placeholderText: qsTr("6-digit code")
            font.family: Theme.fontMono
            font.pixelSize: 18
            onAccepted: {
                transfer.submitCode(text)
                text = ""
            }
        }

        // ── Step 3: confirm on the TV.
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.phase === "confirming"
            // The names in it come from the controller cut short and unbreakable.
            wrapMode: Text.WordWrap
            color: Theme.text
            font.pixelSize: 13
            text: dialog.ready ? transfer.confirmText : ""
        }
        Text {
            textFormat: Text.PlainText
            Layout.alignment: Qt.AlignHCenter
            visible: dialog.phase === "confirming"
            text: dialog.ready ? transfer.confirmationCode : ""
            color: Theme.ink
            font.family: Theme.fontMono
            font.weight: Font.Bold
            font.pixelSize: 44
            font.letterSpacing: 6
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            visible: dialog.phase === "confirming" || dialog.phase === "cancelling"
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font.pixelSize: 12
            text: dialog.phase === "cancelling" ? qsTr("Cancelling…") : qsTr("Waiting for the TV's answer…")
        }

        // A rejected code, or the outcome.
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.dialogMargin
            Layout.rightMargin: Theme.dialogMargin
            Layout.bottomMargin: Theme.dialogInner
            visible: text.length > 0
            wrapMode: Text.WordWrap
            font.pixelSize: 13
            font.weight: dialog.phase === "done" ? Font.DemiBold : Font.Normal
            color: !dialog.ready ? Theme.text
                 : transfer.saved ? Theme.ok
                 : dialog.phase === "done" || dialog.phase === "code" ? Theme.error : Theme.text
            text: dialog.ready ? transfer.message : ""
        }
    }

    footer: Item {
        implicitHeight: Theme.dialogFooter
        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: Theme.dialogMargin
            anchors.rightMargin: Theme.dialogMargin
            height: 1
            color: Theme.glassEdge
        }
        RowLayout {
            anchors.fill: parent
            anchors.margins: Theme.dialogInner
            anchors.leftMargin: Theme.dialogMargin
            anchors.rightMargin: Theme.dialogMargin
            spacing: 8
            Item { Layout.fillWidth: true }
            StyledButton {
                text: dialog.idle ? qsTr("Close") : qsTr("Cancel")
                enabled: dialog.phase !== "cancelling"
                onClicked: dialog.idle ? dialog.close() : transfer.cancel()
            }
            StyledButton {
                visible: dialog.noticing
                text: qsTr("Continue")
                solid: true
                onClicked: transfer.acknowledgeNotice()
            }
            StyledButton {
                visible: dialog.picking
                text: qsTr("Send")
                iconName: "cast"
                solid: true
                enabled: dialog.current !== null && addressField.text.trim().length > 0
                onClicked: dialog.sendTo(addressField.text)
            }
            StyledButton {
                visible: dialog.phase === "code"
                text: qsTr("Check")
                solid: true
                onClicked: {
                    transfer.submitCode(codeField.text)
                    codeField.text = ""
                }
            }
        }
    }
}
