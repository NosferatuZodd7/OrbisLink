// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ShadowMountPlus's API did not answer the scan this app asked for: said
// here, with the one way to start it again. It is a click, never automatic:
// starting it sends a payload to the console's ELF loader. A download, when
// the console has no copy, is a second click once its source is named.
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
            textFormat: Text.PlainText
            color: Theme.text
            font.pixelSize: Theme.fontSmall
            // Where a download would come from is said before it can happen.
            text: app.shadowMountDownloadFrom.length > 0
                  ? qsTr("ShadowMountPlus's file is not on the console. This app can download it from the payload "
                         + "list (%1), check it against the SHA-256 that list gives, and send it to the ELF loader.")
                    .arg(app.shadowMountDownloadFrom)
                  : qsTr("ShadowMountPlus did not answer this PC, so it was not asked to scan. Starting it again "
                         + "sends the console's own copy of its file to the ELF loader.")
        }
        StyledButton {
            Layout.alignment: Qt.AlignVCenter
            chip: true
            iconName: app.shadowMountDownloadFrom.length > 0 ? "download" : "refresh"
            enabled: !app.shadowMountStarting
            text: app.shadowMountStarting ? qsTr("Starting…")
                  : app.shadowMountDownloadFrom.length > 0 ? qsTr("Download and start")
                  : qsTr("Start ShadowMountPlus again")
            onClicked: app.startShadowMount(app.shadowMountDownloadFrom.length > 0)
        }
    }
}
