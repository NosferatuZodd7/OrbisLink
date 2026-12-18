// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ShadowMountPlus's API did not answer the scan this app asked for: said
// here, with the one way to start it again. It is a click, never automatic:
// starting it sends a payload to the console's ELF loader.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Plate {
    id: row
    visible: app.shadowMountSilent
    radius: 16
    color: Theme.alpha(Theme.warn, Theme.light ? 0.12 : 0.10)
    border.color: Theme.alpha(Theme.warn, 0.40)
    implicitHeight: content.implicitHeight + 24

    RowLayout {
        id: content
        anchors.fill: parent
        anchors.margins: 12
        anchors.leftMargin: 14
        spacing: 10
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.text
            font.pixelSize: Theme.fontSmall
            text: qsTr("ShadowMountPlus did not answer this PC, so it was not asked to scan. Starting it again "
                       + "sends its file (the console's copy, else the payload library's) to the ELF loader.")
        }
        StyledButton {
            Layout.alignment: Qt.AlignVCenter
            chip: true
            iconName: "refresh"
            enabled: !app.shadowMountStarting
            text: app.shadowMountStarting ? qsTr("Starting…") : qsTr("Start ShadowMountPlus again")
            onClicked: app.startShadowMount()
        }
    }
}
