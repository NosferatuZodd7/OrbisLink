// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ShadowMountPlus's API did not answer the scan this app asked for: said
// here, with the one way to start it again. It is a click, never automatic:
// starting it sends a payload to the console's ELF loader. A download, when
// the console has no copy, is a second click once its source is named.
import QtQuick

Banner {
    visible: app.shadowMountSilent
    tone: "warn"
    // Where a download would come from is said before it can happen.
    text: app.shadowMountDownloadFrom.length > 0
          ? qsTr("ShadowMountPlus's file is not on the console. This app can download it from the payload "
                 + "list (%1), check it against the SHA-256 that list gives, and send it to the ELF loader.")
            .arg(app.shadowMountDownloadFrom)
          : qsTr("ShadowMountPlus did not answer this PC, so it was not asked to scan. Starting it again "
                 + "sends the console's own copy of its file to the ELF loader.")

    StyledButton {
        chip: true
        iconName: app.shadowMountDownloadFrom.length > 0 ? "download" : "refresh"
        enabled: !app.shadowMountStarting
        text: app.shadowMountStarting ? qsTr("Starting…")
              : app.shadowMountDownloadFrom.length > 0 ? qsTr("Download and start")
              : qsTr("Start ShadowMountPlus again")
        onClicked: app.startShadowMount(app.shadowMountDownloadFrom.length > 0)
    }
}
