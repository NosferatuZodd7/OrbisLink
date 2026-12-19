// SPDX-License-Identifier: AGPL-3.0-or-later
//
// PS1/PS2 disc images dropped on "Install directly": what each one was read
// as (title, serial, console), and whether to convert them to packages and
// install them. Images that are not a disc the converter takes are listed
// with why, and left out.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: dialog

    // What games.discsIn found in the dropped paths.
    property var discs: []
    readonly property int usable: {
        var n = 0
        for (var i = 0; i < discs.length; ++i)
            if (discs[i].problem.length === 0)
                ++n
        return n
    }

    function begin(list) {
        discs = list
        open()
    }

    function convertAll() {
        for (var i = 0; i < discs.length; ++i)
            if (discs[i].problem.length === 0)
                games.convertFile(discs[i].path, true)
        close()
    }

    size: "medium"
    closePolicy: Popup.CloseOnEscape
    eyebrow: qsTr("Install directly")
    title: dialog.usable > 0 ? qsTr("Convert and install %n disc(s)?", "", dialog.usable)
                             : qsTr("No disc that can be converted")

    contentItem: ScrollView {
        id: scroll
        clip: true
        implicitHeight: Math.min(column.implicitHeight, Theme.dialogListMaxHeight)
        contentWidth: availableWidth
        // Plain positioners in the delegates (no Layouts inside a Repeater).
        Column {
            id: column
            width: scroll.availableWidth
            spacing: Theme.space2
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                text: qsTr("Each disc becomes a PS4 package with the emulator, is sent to the console and "
                           + "installed. It can take a while; the queue shows how far it is.")
                color: Theme.textSecondary
                font: Theme.typeBody
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineBody
            }
            Repeater {
                model: dialog.discs
                Rectangle {
                    id: row
                    required property var modelData
                    readonly property bool usable: modelData.problem.length === 0
                    width: column.width
                    height: Math.max(Theme.rowHeightTwoLine, rowText.implicitHeight + 2 * Theme.space2)
                    radius: Theme.radiusRow
                    color: Theme.surfaceRaised
                    border.width: Theme.hairline
                    border.color: Theme.strokeSubtle
                    Column {
                        id: rowText
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: Theme.rowPadding
                        anchors.rightMargin: Theme.rowPadding
                        ElideText {
                            width: parent.width
                            text: row.usable ? row.modelData.title : row.modelData.fileName
                            color: row.usable ? Theme.textPrimary : Theme.textSecondary
                            font: Theme.typeBodyStrong
                        }
                        Text {
                            width: parent.width
                            wrapMode: Text.WordWrap
                            text: row.usable
                                  ? (row.modelData.platform === "ps2" ? "PS2" : "PS1") + " · " + row.modelData.titleId
                                    + " · " + row.modelData.fileName
                                  : row.modelData.problem
                            color: row.usable ? Theme.textSecondary : Theme.errorText
                            font: Theme.typeCaption
                        }
                    }
                }
            }
        }
    }

    footer: GlassDialog.Footer {
        StyledButton {
            text: dialog.usable > 0 ? qsTr("Cancel") : qsTr("Close")
            onClicked: dialog.close()
        }
        StyledButton {
            visible: dialog.usable > 0
            primary: true
            text: qsTr("Convert and install")
            onClicked: dialog.convertAll()
        }
    }
}
