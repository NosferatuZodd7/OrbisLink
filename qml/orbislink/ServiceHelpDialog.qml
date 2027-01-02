// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A feature needs the console's installer or FTP, and it is not answering:
// what to do on that PS4 or PS5, step by step. Nothing is done for the user;
// for a PS5's installer, a button opens the Payloads page, where Run runs
// Prospero Manager.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog
    warns: true

    // "installer" (a PS5's), "rpi" (a PS4's Remote Package Installer) or "ftp".
    property string kind: ""
    property string heading: ""
    property string body: ""

    // The Payloads page, opened by the window.
    signal openPayloads()

    function begin(what, title, text) {
        kind = what
        heading = title
        body = text
        open()
    }

    // What is not answering: the console's installer, or its FTP.
    eyebrow: dialog.kind === "ftp" ? qsTr("FTP is not answering")
                                   : qsTr("The installer is not answering")
    title: dialog.heading

    contentItem: RowLayout {
        spacing: Theme.space4

        // The service, on a disc of the warning tone.
        Rectangle {
            Layout.alignment: Qt.AlignTop
            implicitWidth: Theme.space10
            implicitHeight: Theme.space10
            radius: Theme.corner(width)
            color: Theme.warnFill
            Icon {
                anchors.centerIn: parent
                name: dialog.kind === "ftp" ? "cloud-upload" : "package"
                size: Theme.iconNav
                color: Theme.warn
            }
        }
        // Its steps as a list: a bullet column, the text wrapping beside it.
        BulletText {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            // It follows the jailbreak, which may be found after it opens.
            text: dialog.kind === "ftp" ? dialog.body : app.installerHelpText
        }
    }

    footer: GlassDialog.Footer {
        // Nothing to try again here: the queue goes on by itself once
        // the service answers.
        StyledButton {
            text: qsTr("Close")
            // The only action unless Open Payloads is there.
            primary: dialog.kind !== "installer"
            onClicked: dialog.close()
        }
        StyledButton {
            visible: dialog.kind === "installer"
            text: qsTr("Open Payloads")
            iconName: "zap"
            primary: true
            onClicked: {
                dialog.close()
                dialog.openPayloads()
            }
        }
    }
}
