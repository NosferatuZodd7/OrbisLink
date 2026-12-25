// SPDX-License-Identifier: AGPL-3.0-or-later
//
// "There is a new version." Shows which, what changed, and gives a button
// to install. Nothing happens by itself: the download only starts on
// request, and the installer only opens after the SHA-256 matches.
//
// On the dialog shell: the two versions side by side (the new one on the
// selection fill), the download's progress track, the notes in a sunken well
// (the body scrolls when they are long), and the footer: the release page on the left, Later and Install.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog
    size: "medium"
    eyebrow: qsTr("Update")
    title: qsTr("Version %1 available").arg(app.updateVersion)

    readonly property bool downloading: app.updateState === "downloading"
    readonly property bool isReady: app.updateState === "ready"

    footer: GlassDialog.Footer {
        leading: StyledButton {
            subtle: true
            text: qsTr("View on GitHub")
            iconName: "external-link"
            enabled: app.updatePageUrl.length > 0
            onClicked: app.openUpdatePage()
        }
        StyledButton {
            text: qsTr("Later")
            enabled: !dialog.downloading && !dialog.isReady
            onClicked: { app.dismissUpdate(); dialog.close() }
        }
        StyledButton {
            text: app.updateCanInstall ? qsTr("Install now") : qsTr("Open the page")
            iconName: app.updateCanInstall ? "download" : "external-link"
            primary: true
            enabled: !dialog.downloading && !dialog.isReady
            onClicked: app.installUpdate()
        }
    }

    // One version on a card: what it is, then the number in the mono. The
    // new one on the selection fill.
    component VersionTile: Plate {
        id: tile
        property string label: ""
        property string version: ""
        property bool fresh: false
        selected: fresh
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        Layout.preferredHeight: Theme.rowHeightTwoLine + Theme.space2
        Column {
            x: Theme.cardPadding
            width: parent.width - 2 * Theme.cardPadding
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Text {
                textFormat: Text.PlainText
                width: parent.width
                text: tile.label
                color: Theme.textSecondary
                font: Theme.typeCaption
                elide: Text.ElideRight
            }
            ElideText {
                width: parent.width
                text: "v" + tile.version
                color: tile.fresh ? Theme.selectionText : Theme.textPrimary
                font.family: Theme.fontMono
                font.pixelSize: Theme.typeCardTitle.pixelSize
                font.weight: Font.DemiBold
            }
        }
    }

    contentItem: GlassDialog.Body {
        spacing: Theme.space3

        // From which version to which: the logo, then the one in use and the new one.
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space3
            Image {
                Layout.preferredWidth: Theme.space12
                Layout.preferredHeight: Theme.space12
                source: "qrc:/icons/app/128.png"
                sourceSize.width: 128
                sourceSize.height: 128
                smooth: true
                mipmap: true
            }
            VersionTile { label: qsTr("In use"); version: app.version }
            Icon {
                name: "chevron-right"
                size: Theme.iconControl
                color: Theme.textSecondary
            }
            VersionTile { label: qsTr("New"); version: app.updateVersion; fresh: true }
        }

        // The download's progress.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.space2
            visible: dialog.downloading || dialog.isReady || app.updateState === "error"

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: app.updateMessage
                color: app.updateState === "error" ? Theme.errorText : Theme.textSecondary
                font: Theme.typeCaption
                wrapMode: Text.WordWrap
            }
            ProgressTrack {
                Layout.fillWidth: true
                visible: dialog.downloading
                value: app.updateProgress
                valueText: Math.round(app.updateProgress * 100) + " %"
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: app.updateCanInstall
            spacing: Theme.space2
            Icon {
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: 1
                name: "shield-check"
                size: Theme.iconControl
                color: Theme.okText
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeCaption
                text: qsTr("The installer opens and the app closes. Windows will ask for permission "
                           + "— the installer writes to Program Files.")
            }
        }

        // What changed. The release body comes in markdown; it is shown as
        // text, which is honest and does not fake formatting that is not there.
        Eyebrow {
            Layout.fillWidth: true
            Layout.topMargin: Theme.space2
            text: qsTr("What changed")
        }
        Plate {
            Layout.fillWidth: true
            implicitHeight: notes.implicitHeight + 2 * Theme.space3
            sunken: true

            // Whole: the dialog's body is what scrolls.
            TextArea {
                id: notes
                x: Theme.space3
                y: Theme.space3
                width: parent.width - 2 * Theme.space3
                text: app.updateNotes.length > 0 ? app.updateNotes
                                                 : qsTr("This release came with no notes.")
                readOnly: true
                wrapMode: Text.WordWrap
                color: Theme.textPrimary
                font: Theme.typeBody
                padding: 0
                background: null
                selectByMouse: true
                selectionColor: Theme.selectionFill
                selectedTextColor: Theme.selectionText
            }
        }
    }
}
