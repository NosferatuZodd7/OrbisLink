// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Drag-and-drop overlay: two zones, one per mode, on a dialog sheet over
// the scrim.
// The stream keeps running underneath — nothing is paused.
//
// There is no DropArea here. One DropArea per zone does not work: the
// window's one keeps hold of the drag and never lets go, and the zones never
// learn the cursor is over them. There is a single DropArea, on the window,
// which says where the cursor is; the zone pointed at is worked out here.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
    id: root
    property bool active: false

    // Cursor position inside the window, in window coordinates.
    property real pointerX: -1
    property real pointerY: -1

    // 0 = direct install, 1 = FTP upload, -1 = outside both.
    readonly property int zoneUnderPointer: {
        if (!active || pointerX < 0)
            return -1
        if (containsPoint(installZone))
            return 0
        if (containsPoint(ftpZone))
            return 1
        return -1
    }

    function containsPoint(item) {
        var p = item.mapFromItem(null, pointerX, pointerY)
        return p.x >= 0 && p.y >= 0 && p.x <= item.width && p.y <= item.height
    }

    function show(x, y) {
        pointerX = x === undefined ? pointerX : x
        pointerY = y === undefined ? pointerY : y
        active = true
    }

    function movePointer(x, y) {
        pointerX = x
        pointerY = y
    }

    function hide() {
        active = false
        pointerX = -1
        pointerY = -1
    }

    // Called by the window's DropArea: returns true if the file was accepted.
    function dropAt(x, y, urls) {
        movePointer(x, y)
        var zoneName = zoneUnderPointer
        hide()
        if (zoneName === 0 && app.canInstallDirectly) {
            app.dropUrls(urls, 0)
            return true
        }
        if (zoneName === 1 && app.canUseFtp) {
            app.dropUrls(urls, 1)
            return true
        }
        return false
    }

    anchors.fill: parent
    visible: opacity > 0
    opacity: active ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.fast } }

    // The whole window under the scrim; the picture keeps going underneath.
    Rectangle {
        anchors.fill: parent
        color: Theme.scrim
    }

    // The sheet, as a dialog's, holding the two targets.
    Plate {
        id: sheet
        level: "dialog"
        anchors.centerIn: parent
        width: Math.min(parent.width - 2 * Theme.space10, 760)
        // As tall as what the zones say needs, in a low window with less room around it.
        height: Math.min(parent.height - 2 * Theme.space6,
                         Math.max(Math.min(parent.height - 2 * Theme.space10, 440), sheetColumn.implicitHeight + 2 * Theme.dialogPadding))

        ColumnLayout {
            id: sheetColumn
            anchors.fill: parent
            anchors.margins: Theme.dialogPadding
            spacing: Theme.space1

            Eyebrow {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Files to the console")
                color: Theme.textSecondary // as over any window's title
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Drop to…")
                color: Theme.titleText
                font: Theme.typeTitle
            }

            Item { Layout.preferredHeight: Theme.space4 }

            RowLayout {
                id: zones
                readonly property real contentHeight: Math.max(ftpZone.contentHeight, installZone.contentHeight)
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: Theme.cardGap

                DropZone {
                    id: ftpZone
                    objectName: "ftpZone"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    rowContentHeight: zones.contentHeight
                    title: qsTr("Send over FTP")
                    subtitle: qsTr("Copies to %1").arg(app.ftpPath)
                    glyph: "cloud-upload"
                    enabledZone: app.canUseFtp
                    low: root.height < 600
                    // Only what is wrong: the ways to put it right do not fit here.
                    disabledReason: app.ftpHint.split("\n")[0]
                    highlighted: root.zoneUnderPointer === 1
                }

                DropZone {
                    id: installZone
                    objectName: "installZone"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    rowContentHeight: zones.contentHeight
                    title: qsTr("Install directly")
                    subtitle: qsTr("The console downloads from this PC and installs")
                    glyph: "download"
                    enabledZone: app.canInstallDirectly
                    low: root.height < 600
                    // The ways to start one are a list, for its own window (InstallerHelp): here only that none runs.
                    disabledReason: app.installerHint.indexOf("\n") < 0 ? app.installerHint : app.installerHelpTitle
                    highlighted: root.zoneUnderPointer === 0
                }
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.topMargin: Theme.space3
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: qsTr("Takes several files and folders (it looks for .pkg inside)")
                color: Theme.textSecondary
                font: Theme.typeCaption
            }
        }
    }
}
