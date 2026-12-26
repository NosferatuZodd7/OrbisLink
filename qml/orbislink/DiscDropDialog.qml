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

Dialog {
    id: dialog

    // What games.findDiscs found in the dropped paths.
    property var discs: []
    readonly property int usable: {
        var n = 0
        for (var i = 0; i < discs.length; ++i)
            if (discs[i].problem.length === 0)
                n += discs[i].discs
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

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(560, parent.width - 32)
    modal: true
    padding: 0
    closePolicy: Popup.CloseOnEscape

    Overlay.modal: Rectangle { color: Theme.scrim }

    background: Plate {
        level: "secondary"
        radius: Theme.radiusDialog
        color: Theme.dialogFill
        border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
    }

    header: DialogHeader {
        eyebrow: qsTr("Install directly")
        title: dialog.usable > 0 ? qsTr("Convert and install %n disc(s)?", "", dialog.usable)
                                 : qsTr("No disc that can be converted")
        dialog: dialog
    }

    contentItem: ScrollView {
        id: scroll
        clip: true
        implicitHeight: Math.min(column.implicitHeight, 360)
        contentWidth: availableWidth
        // Plain positioners in the delegates (no Layouts inside a Repeater).
        Column {
            id: column
            width: scroll.availableWidth
            spacing: 8
            Text {
                textFormat: Text.PlainText
                x: Theme.dialogMargin
                width: parent.width - 2 * Theme.dialogMargin
                wrapMode: Text.WordWrap
                text: qsTr("Each game becomes a PS4 package with the emulator, is sent to the console and "
                           + "installed. It can take a while; the queue shows how far it is.")
                color: Theme.textSecondary
                font.pixelSize: 13
            }
            Repeater {
                model: dialog.discs
                Rectangle {
                    id: row
                    required property var modelData
                    x: Theme.dialogMargin
                    width: column.width - 2 * Theme.dialogMargin
                    height: rowText.implicitHeight + 20
                    radius: 12
                    color: Theme.panelAltFill
                    border.width: 1
                    border.color: Theme.glassEdge
                    opacity: modelData.problem.length === 0 ? 1.0 : 0.7
                    Column {
                        id: rowText
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: 14
                        anchors.rightMargin: 14
                        spacing: 2
                        Text {
                            textFormat: Text.PlainText
                            width: parent.width
                            elide: Text.ElideRight
                            text: row.modelData.problem.length === 0 ? row.modelData.title : row.modelData.fileName
                            color: Theme.text
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                        }
                        Text {
                            textFormat: Text.PlainText
                            width: parent.width
                            wrapMode: Text.WordWrap
                            text: row.modelData.problem.length === 0
                                  ? (row.modelData.platform === "ps2" ? "PS2" : "PS1") + " · " + row.modelData.titleId
                                    + " · " + row.modelData.fileName
                                    + (row.modelData.discs > 1 ? " · " + qsTr("%n discs", "", row.modelData.discs) : "")
                                  : row.modelData.problem
                            color: row.modelData.problem.length === 0 ? Theme.textSecondary : Theme.error
                            font.pixelSize: 12
                        }
                    }
                }
            }
            Item { width: 1; height: 4 }
        }
    }

    footer: Item {
        implicitHeight: Theme.dialogFooter
        RowLayout {
            anchors.fill: parent
            anchors.margins: Theme.dialogInner
            anchors.leftMargin: Theme.dialogMargin
            anchors.rightMargin: Theme.dialogMargin
            Item { Layout.fillWidth: true }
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
}
