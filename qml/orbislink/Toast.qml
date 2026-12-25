// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A short note at the bottom centre of the page: a pill on the overlay
// surface with its shadow, the tone's icon, the notice (up to three lines,
// then a card's corners), one action (Undo,
// Try again, Show) and a close. It goes away by itself after `timeout` ms
// (5 s), not while the pointer is on it. It fades in `normal`.
//
//   Toast { id: toast; actionText: qsTr("Undo"); onAction: … }
//   toast.show(qsTr("Sala PS4 was forgotten."))
//   toast.show(message, error)   // error: true, false (done), or a tone
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Plate {
    id: toast

    // "info", "ok", "warn" or "error".
    property string tone: "info"
    property string text: ""
    property string actionText: ""
    property int timeout: 5000
    property bool shown: false
    signal showing() // each time, also when one was up
    signal action()
    signal dismissed()

    function show(message, error) {
        if (message !== undefined)
            text = message
        if (error !== undefined)
            tone = error === true ? "error" : error === false ? "ok" : error
        showing()
        shown = true
        if (timeout > 0)
            timer.restart()
        else
            timer.stop()
    }
    function hide() {
        shown = false
        timer.stop()
    }

    level: "overlay"
    radius: message.lineCount > 1 ? Theme.radiusCard : height / 2
    implicitHeight: Math.max(Theme.chipHeight, message.implicitHeight) + 2 * Theme.space2
    implicitWidth: row.implicitWidth + Theme.space4 + Theme.space2
    width: Math.min(implicitWidth, parent ? parent.width - 2 * Theme.space6 : implicitWidth)
    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: Theme.normal } }

    Accessible.role: Accessible.AlertMessage
    Accessible.name: text

    Timer {
        id: timer
        interval: toast.timeout
        running: false
        onTriggered: if (hover.hovered) restart(); else toast.hide()
    }
    HoverHandler { id: hover }

    RowLayout {
        id: row
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Theme.space4
        anchors.rightMargin: Theme.space2
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.space3

        Icon {
            Layout.alignment: Qt.AlignVCenter
            name: toast.tone === "ok" ? "check-circle" : toast.tone === "warn" ? "warning"
                : toast.tone === "error" ? "circle-x" : "info"
            size: Theme.iconControl
            color: toast.tone === "ok" ? Theme.ok : toast.tone === "warn" ? Theme.warn
                 : toast.tone === "error" ? Theme.error : Theme.info
        }
        ElideText {
            id: message
            // Read by the ShadowMountPlus self-test: notices carry console text, never markup.
            objectName: "toastText"
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            maximumLineCount: 3
            text: toast.text
        }
        StyledButton {
            objectName: "toastAction"
            Layout.alignment: Qt.AlignVCenter
            visible: toast.actionText.length > 0
            chip: true
            text: toast.actionText
            // The action before the hide: whoever listens to both knows which came first.
            onClicked: {
                toast.action()
                toast.hide()
            }
        }
        StyledToolButton {
            Layout.alignment: Qt.AlignVCenter
            chip: true
            iconName: "close"
            Accessible.name: qsTr("Close")
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Close")
            ToolTip.delay: Theme.tooltipDelay
            onClicked: {
                toast.hide()
                toast.dismissed()
            }
        }
    }
}
