// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The console's files, in the transfers pane: a glass address pill (up, the
// path, refresh), the pinned folders as glass chips, the folder's contents
// in a well of glass — each row an icon tile, the name, the size, More and
// the bin, a brighter glass pill when picked — then the folder's count and
// size, and a composer pill to make a new folder. Picking rows swaps the
// composer for a floating glass bar of what can be done with them all.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: root

    // The uploads going into the folder on screen: they show in the list
    // right away, with how far they are (a percentage and a thin bar), and
    // become normal rows once they arrive (the list refreshes itself then).
    readonly property string shownDirectory: {
        var path = app.ftpPath
        while (path.length > 1 && path.charAt(path.length - 1) === "/")
            path = path.substring(0, path.length - 1)
        return path
    }
    readonly property var uploadsHere: app.ftpUploads.filter(function (upload) {
        return upload.directory === root.shownDirectory
    })
    // The same folder, with or without the trailing slash.
    function samePath(a, b) {
        var strip = function (p) { return p.length > 1 && p.endsWith("/") ? p.slice(0, -1) : p }
        return strip(a) === strip(b)
    }
    // Re-read whenever the pinned list changes (isFtpPinned is a call).
    readonly property int pinnedVersion: app.ftpShortcuts.length
    readonly property bool pinnedHere: {
        for (var i = 0; i < app.ftpShortcuts.length; ++i)
            if (samePath(app.ftpShortcuts[i], app.ftpPath))
                return true
        return false
    }

    // The upload of a file of this folder still on its way, or null.
    function uploadOf(name) {
        for (var i = 0; i < uploadsHere.length; ++i)
            if (uploadsHere[i].name === name)
                return uploadsHere[i]
        return null
    }

    // Several rows picked — with their round mark, Ctrl+click or Shift+click
    // — to download, move or delete together: path → true. Another folder
    // starts with none.
    property var picked: ({})
    readonly property int pickedCount: Object.keys(picked).length
    readonly property bool picking: pickedCount > 0
    property int pickAnchor: -1
    function togglePick(index, path) {
        var next = Object.assign({}, picked)
        if (next[path])
            delete next[path]
        else
            next[path] = true
        picked = next
        pickAnchor = index
    }
    function pickRange(index) {
        var from = pickAnchor < 0 ? index : Math.min(pickAnchor, index)
        var to = pickAnchor < 0 ? index : Math.max(pickAnchor, index)
        var next = Object.assign({}, picked)
        for (var i = from; i <= to; ++i) {
            var row = app.files.get(i)
            if (row.path)
                next[row.path] = true
        }
        picked = next
        pickAnchor = index
    }
    function pickAll() {
        var next = {}
        for (var i = 0; i < app.files.count; ++i) {
            var row = app.files.get(i)
            if (row.path)
                next[row.path] = true
        }
        picked = next
    }
    function clearPicks() {
        picked = ({})
        pickAnchor = -1
    }
    // The rows picked, as the list has them now.
    function pickedRows() {
        var rows = []
        for (var i = 0; i < app.files.count; ++i) {
            var row = app.files.get(i)
            if (picked[row.path] === true)
                rows.push(row)
        }
        return rows
    }
    Connections {
        target: app
        function onFtpPathChanged() {
            root.clearPicks()
            filterField.text = ""
            files.currentIndex = -1
        }
    }

    // The console's FTP is still being checked (just after starting, or
    // after switching consoles): the list waits, and is read once it answers.
    readonly property bool ftpChecking: app.ftpState === "checking" || app.ftpState === "unknown"

    // Files that open as text to edit here (small ones: up to 1 MB).
    readonly property var textSuffixes: ["txt", "ini", "cfg", "conf", "json", "xml", "yml", "yaml", "toml",
        "log", "lua", "js", "md", "sh", "csv", "properties", "list"]
    function isTextFile(name, size) {
        var dot = name.lastIndexOf(".")
        var suffix = dot > 0 ? name.substring(dot + 1).toLowerCase() : ""
        return size <= 1024 * 1024 && textSuffixes.indexOf(suffix) >= 0
    }

    // The keyboard, on the list: arrows move, Enter opens, Backspace goes
    // up, Delete deletes (what is picked, or the row), F2 renames, Space
    // picks, Ctrl+A picks all, Ctrl+F filters, Ctrl+C copies the path, F5
    // lists again, Esc lets go of the picks, then of the filter.
    function currentRow() {
        return files.currentIndex >= 0 && files.currentIndex < app.files.count ? app.files.get(files.currentIndex) : null
    }
    function listKey(event) {
        var ctrl = (event.modifiers & Qt.ControlModifier) !== 0
        var row = currentRow()
        if (event.key === Qt.Key_F5) {
            app.ftpRefresh()
        } else if (ctrl && event.key === Qt.Key_F) {
            filterField.forceActiveFocus()
        } else if (ctrl && event.key === Qt.Key_A) {
            pickAll()
        } else if (event.key === Qt.Key_Backspace) {
            app.ftpUp()
        } else if (event.key === Qt.Key_Escape) {
            if (picking)
                clearPicks()
            else if (filterField.text.length > 0)
                filterField.text = ""
            else
                return
        } else if (!row) {
            return
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            if (row.isDirectory) {
                app.ftpNavigate(row.path)
            } else {
                var item = files.itemAtIndex(files.currentIndex)
                rowMenu.popupFor(row.path, row.name, false, row.size, item ? item.rowSizeText : "", item)
            }
        } else if (event.key === Qt.Key_Delete) {
            confirmDelete.openRows(picking ? pickedRows() : [row])
        } else if (event.key === Qt.Key_F2) {
            renameDialog.open(row.path, row.name)
        } else if (event.key === Qt.Key_Space) {
            togglePick(files.currentIndex, row.path)
        } else if (ctrl && event.key === Qt.Key_C) {
            app.copyToClipboard(row.path)
            notice.show(qsTr("Path copied."))
        } else {
            return
        }
        event.accepted = true
    }
    // The keyboard's row stays on the same file when the list is redone
    // (sorted, filtered, listed again), not on the same place.
    property string keyedPath: ""
    property bool listResetting: false
    function restoreKeyed() {
        listResetting = false
        files.currentIndex = keyedPath.length > 0 ? app.files.indexOfPath(keyedPath) : -1
    }
    // What left the list (deleted, moved) is not picked any more.
    Connections {
        target: app.files
        function onModelAboutToBeReset() {
            root.listResetting = true
        }
        function onModelReset() {
            Qt.callLater(root.restoreKeyed)
            if (!root.picking)
                return
            var still = {}
            for (var i = 0; i < app.files.count; ++i) {
                var path = app.files.get(i).path
                if (root.picked[path] === true)
                    still[path] = true
            }
            root.picked = still
        }
    }

    // Files and folders to the PC: each one a card in the queue, where it
    // can be followed, stopped and taken up again (empty destination: the
    // desktop).
    function download(rows, destination) {
        if (rows.length === 0)
            return
        consoleLibrary.download(rows, destination)
        notice.show(qsTr("%n item(s) added to the queue.", "", rows.length))
    }

    property url lastDestination

    // Lists when the tab appears for the first time.
    onVisibleChanged: if (visible && app.files.count === 0 && !app.ftpBusy) app.ftpRefresh()
    Component.onCompleted: if (visible && app.files.count === 0) app.ftpRefresh()

    // Screenshots only: opens the menu on the first row.
    Timer {
        running: typeof demoMenu !== "undefined" && demoMenu
        interval: 2200
        onTriggered: {
            var item = files.itemAtIndex(files.count - 1)
            if (!item)
                return
            rowMenu.popupFor(item.rowPath, item.rowName, item.rowIsDirectory, item.rowSize,
                item.rowSizeText, item)
            rowMenu.x = 120
            rowMenu.y = 240
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: 12
        spacing: 10

        // Where the list is: one glass address pill, with up on its left,
        // the path in mono and refresh on its right.
        Rectangle {
            id: addressPill
            Layout.fillWidth: true
            implicitHeight: 40
            radius: height / 2
            color: Theme.light ? (pathField.activeFocus ? Qt.rgba(1, 1, 1, 0.95) : Theme.lightWell)
                               : Qt.rgba(0, 0, 0, pathField.activeFocus ? 0.30 : 0.20)
            border.width: 1
            border.color: pathField.activeFocus ? Theme.accent
                        : Theme.light ? Theme.lightHairline : Theme.glassEdge
            Behavior on border.color { ColorAnimation { duration: Theme.fast } }
            // The focus glow, around it.
            Rectangle {
                anchors.fill: parent
                anchors.margins: -3
                radius: height / 2
                z: -1
                visible: pathField.activeFocus
                color: "transparent"
                border.width: 3
                border.color: Theme.alpha(Theme.accent, 0.20)
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 4
                anchors.rightMargin: 4
                spacing: 2

                StyledToolButton {
                    iconName: "arrow-up"
                    iconSize: 16
                    implicitWidth: 32
                    implicitHeight: 32
                    onClicked: app.ftpUp()
                    enabled: !app.ftpBusy
                    Accessible.name: qsTr("Up one folder")
                    ToolTip.visible: hovered
                    ToolTip.delay: 400
                    ToolTip.text: qsTr("Up one folder")
                }
                Rectangle {
                    implicitWidth: 1
                    implicitHeight: 18
                    color: Theme.rule
                }
                StyledField {
                    id: pathField
                    Layout.fillWidth: true
                    implicitHeight: 34
                    leftPadding: 10
                    rightPadding: 8
                    text: app.ftpPath
                    font.family: Theme.fontMono
                    font.pixelSize: Theme.fontSmall
                    // The pill is its frame.
                    background: Item { }
                    Accessible.name: qsTr("Folder on the console")
                    onAccepted: app.ftpNavigate(text)
                }
                // While the folder is being read, its icon turns: the rows
                // stay where they are, with nothing over them.
                StyledToolButton {
                    iconName: "refresh"
                    iconSize: 16
                    implicitWidth: 32
                    implicitHeight: 32
                    spinning: app.ftpBusy
                    onClicked: app.ftpRefresh()
                    enabled: !app.ftpBusy
                    Accessible.name: qsTr("Refresh")
                    ToolTip.visible: hovered
                    ToolTip.delay: 400
                    ToolTip.text: qsTr("Refresh (F5)")
                }
                // The console's FTP server itself: only with Advanced mode on.
                StyledToolButton {
                    id: serverButton
                    visible: app.ftpAdvancedMode
                    iconName: "server"
                    iconSize: 15
                    implicitWidth: 32
                    implicitHeight: 32
                    Accessible.name: qsTr("The console's FTP server")
                    ToolTip.visible: hovered
                    ToolTip.delay: 400
                    ToolTip.text: qsTr("The console's FTP server")
                    onClicked: serverMenu.popup(serverButton, 0, serverButton.height + 4)
                }
            }
        }

        // Pinned folders, as glass chips under their label: a click opens
        // one (the folder open is the brighter chip), its ✕ unpins it; the
        // last chip pins the folder that is open.
        Eyebrow {
            Layout.topMargin: 2
            text: qsTr("Pinned")
            visible: app.ftpShortcuts.length > 0
        }
        Flow {
            Layout.fillWidth: true
            spacing: 6
            Repeater {
                model: app.ftpShortcuts
                delegate: Rectangle {
                    id: tag
                    required property string modelData
                    readonly property bool here: root.samePath(modelData, app.ftpPath)
                    implicitWidth: tagRow.implicitWidth + 18
                    implicitHeight: 28
                    radius: height / 2
                    color: here ? (Theme.light ? Qt.rgba(1, 1, 1, 0.92) : Qt.rgba(1, 1, 1, 0.14))
                         : tagHover.hovered ? Theme.controlHover : Theme.controlFill
                    border.width: 1
                    border.color: here ? Theme.alpha(Theme.accent, 0.55)
                                : Theme.light ? Qt.rgba(1, 1, 1, tagHover.hovered ? 1 : 0.85)
                                : Qt.rgba(1, 1, 1, Theme.glassBorder + (tagHover.hovered ? 0.12 : 0))
                    Behavior on color { ColorAnimation { duration: Theme.fast } }

                    HoverHandler { id: tagHover; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: app.ftpNavigate(tag.modelData) }

                    Row {
                        id: tagRow
                        anchors.verticalCenter: parent.verticalCenter
                        x: 10
                        spacing: 5
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: tag.modelData.indexOf("/mnt/") === 0 ? "hard-drive" : "folder"
                            size: 12
                            color: tag.here ? (Theme.light ? Qt.darker(Theme.accent, 1.3) : Theme.accent)
                                            : Theme.textSecondary
                        }
                        Text {
                            textFormat: Text.PlainText
                            anchors.verticalCenter: parent.verticalCenter
                            text: tag.modelData
                            color: tag.here ? Theme.ink : Theme.text
                            font.family: Theme.fontMono
                            font.pixelSize: Theme.fontCaption
                            font.weight: tag.here ? Font.DemiBold : Font.Normal
                        }
                        // Unpin: a small round ✕, clearer once the tag is under the mouse.
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 16
                            height: 16
                            radius: 8
                            color: unpinHover.hovered ? Theme.alpha(Theme.error, 0.22) : "transparent"
                            opacity: tagHover.hovered ? 1.0 : 0.4
                            Behavior on opacity { NumberAnimation { duration: Theme.fast } }
                            Icon {
                                anchors.centerIn: parent
                                name: "close"
                                size: 10
                                color: unpinHover.hovered ? Theme.error : Theme.textSecondary
                            }
                            HoverHandler { id: unpinHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler { onTapped: app.unpinFtpFolder(tag.modelData) }
                            ToolTip.visible: unpinHover.hovered
                            ToolTip.delay: 400
                            ToolTip.text: qsTr("Remove from the top")
                        }
                    }
                }
            }
            StyledButton {
                chip: true
                iconName: "pin"
                text: qsTr("Pin this folder")
                visible: app.ftpPath.length > 0 && !root.pinnedHere
                onClicked: app.pinFtpFolder(app.ftpPath)
            }
        }

        // Narrowing the folder to the names that hold some text (Ctrl+F),
        // and the order of the rows — folders always first.
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            visible: app.files.total > 0 || filterField.text.length > 0
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 32
                radius: height / 2
                color: Theme.light ? (filterField.activeFocus ? Qt.rgba(1, 1, 1, 0.95) : Theme.lightWell)
                                   : Qt.rgba(0, 0, 0, filterField.activeFocus ? 0.30 : 0.20)
                border.width: 1
                border.color: filterField.activeFocus ? Theme.accent
                            : Theme.light ? Theme.lightHairline : Theme.glassEdge
                Behavior on border.color { ColorAnimation { duration: Theme.fast } }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 11
                    anchors.rightMargin: 3
                    spacing: 2
                    Icon {
                        name: "search"
                        size: 13
                        color: Theme.textSecondary
                    }
                    StyledField {
                        id: filterField
                        Layout.fillWidth: true
                        implicitHeight: 30
                        leftPadding: 6
                        rightPadding: 4
                        font.pixelSize: Theme.fontSmall
                        placeholderText: qsTr("Filter this folder")
                        background: Item { }
                        Accessible.name: qsTr("Filter this folder")
                        onTextChanged: app.files.setFilter(text)
                        Keys.onEscapePressed: {
                            text = ""
                            files.forceActiveFocus()
                        }
                        Keys.onDownPressed: {
                            files.forceActiveFocus()
                            if (files.currentIndex < 0 && files.count > 0)
                                files.currentIndex = 0
                        }
                    }
                    StyledToolButton {
                        visible: filterField.text.length > 0
                        iconName: "close"
                        iconSize: 12
                        implicitWidth: 26
                        implicitHeight: 26
                        Accessible.name: qsTr("Clear the filter")
                        onClicked: filterField.text = ""
                    }
                }
            }
            StyledToolButton {
                id: sortButton
                iconName: "arrow-up-down"
                iconSize: 15
                implicitWidth: 32
                implicitHeight: 32
                readonly property string keyName: app.files.sortKey === "size" ? qsTr("size")
                                                : app.files.sortKey === "date" ? qsTr("date") : qsTr("name")
                Accessible.name: qsTr("Order")
                ToolTip.visible: hovered
                ToolTip.delay: 400
                ToolTip.text: app.files.sortAscending ? qsTr("By %1, ascending").arg(keyName)
                                                      : qsTr("By %1, descending").arg(keyName)
                onClicked: sortMenu.popup(sortButton, sortButton.width - 200, sortButton.height + 4)
            }
        }

        // The folder's contents: a well of glass one step below the pane,
        // its rows between hairlines.
        Plate {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 2
            sunken: true
            radius: Theme.radius

            ListView {
                id: files
                anchors.fill: parent
                anchors.margins: 6
                clip: true
                model: app.files
                ScrollBar.vertical: ScrollBar { }
                focus: true
                keyNavigationEnabled: true
                currentIndex: -1
                Keys.onPressed: (event) => root.listKey(event)
                onCurrentIndexChanged: {
                    if (!root.listResetting)
                        root.keyedPath = currentIndex >= 0 ? (app.files.get(currentIndex).path || "") : ""
                }

                delegate: ItemDelegate {
                    id: row
                    width: files.width
                    // A file still on its way here: how far it is.
                    readonly property var upload: root.uploadOf(model.name)
                    readonly property bool arriving: upload !== null
                    // Being deleted: the row says so where it is.
                    readonly property bool deleting: app.ftpDeleting.indexOf(model.path) >= 0
                    readonly property bool picked: root.picked[model.path] === true
                    height: 40
                    // The current row holds the keys: without this, being a
                    // button, it would take Space for itself.
                    Keys.onPressed: (event) => root.listKey(event)
                    opacity: deleting ? 0.55 : 1.0
                    Behavior on opacity { NumberAnimation { duration: Theme.fast } }
                    // The Basic style pads 12px all round, which in a 34px row
                    // squeezes the content into a sliver and leaves it off the
                    // lit box. The row sets its own.
                    topPadding: 0
                    bottomPadding: 0
                    leftPadding: 8
                    rightPadding: 6

                    // The row under the mouse becomes a glass pill, a picked one
                    // a brighter pill; an upload draws its progress along the
                    // bottom.
                    background: Rectangle {
                        radius: 12
                        // The keyboard's row: a ring while the list has the keys.
                        readonly property bool keyed: row.ListView.isCurrentItem && files.activeFocus
                        color: row.picked ? (Theme.light ? Qt.rgba(1, 1, 1, 0.92) : Qt.rgba(1, 1, 1, 0.14))
                             : row.hovered || keyed ? Theme.controlFill : "transparent"
                        border.width: row.picked || keyed ? 1 : 0
                        border.color: Theme.alpha(Theme.accent, keyed ? 0.75 : 0.45)
                        Behavior on color { ColorAnimation { duration: Theme.fast } }
                        // The hairline under each row but the last.
                        Rectangle {
                            visible: index < files.count - 1 && !row.picked
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.leftMargin: 12
                            anchors.rightMargin: 12
                            height: 1
                            color: Theme.rule
                            opacity: row.hovered ? 0 : 0.6
                        }
                        Rectangle {
                            visible: row.arriving
                            anchors.left: parent.left
                            anchors.bottom: parent.bottom
                            anchors.leftMargin: 8
                            anchors.bottomMargin: 2
                            height: 2
                            radius: 1
                            width: (parent.width - 16) * Math.max(0, Math.min(1, (row.upload ? row.upload.percent : 0) / 100))
                            color: Theme.accent
                            Behavior on width { NumberAnimation { duration: 250; easing.type: Easing.OutCubic } }
                        }
                    }
                    HoverHandler {
                        cursorShape: model.isDirectory ? Qt.PointingHandCursor : Qt.ArrowCursor
                    }

                    // Filled in as soon as the file is in the local cache:
                    // that is what allows dragging it out of the window.
                    property string localUrl: model.isDirectory
                        ? "" : app.cachedFileUrl(model.path, model.size)
                    property bool preparing: false
                    // Exposed for the screenshots' demo mode.
                    readonly property string rowPath: model.path
                    readonly property string rowName: model.name
                    readonly property bool rowIsDirectory: model.isDirectory
                    readonly property real rowSize: model.size
                    readonly property string rowSizeText: model.sizeText

                    Connections {
                        target: app
                        function onDragFileReady(remotePath, localUrl) {
                            if (remotePath !== model.path)
                                return
                            row.localUrl = localUrl
                            row.preparing = false
                            // Still holding the button: the drag goes on.
                            if (dragArea.pressed && dragArea.dragged)
                                app.startFtpDrag(model.path, localUrl)
                        }
                        function onDownloadChanged() {
                            if (row.preparing && !app.downloadActive)
                                row.preparing = false
                        }
                    }

                    contentItem: RowLayout {
                        spacing: 8

                        Item {
                            Layout.fillWidth: true
                            Layout.fillHeight: true

                            RowLayout {
                                anchors.fill: parent
                                spacing: 10
                                // The kind of thing on a small glass tile. Under the
                                // mouse, and on every row while some are picked,
                                // the tile turns into the round mark that picks
                                // the row (a click on it picks; see dragArea).
                                Item {
                                    id: kindTile
                                    readonly property bool marking: root.picking || row.hovered
                                    implicitWidth: 26
                                    implicitHeight: 26
                                    Rectangle {
                                        anchors.fill: parent
                                        radius: 8
                                        color: model.isDirectory ? Theme.accentFill : Theme.controlFill
                                        border.width: 1
                                        border.color: model.isDirectory ? Theme.alpha(Theme.accent, 0.35)
                                                    : Theme.light ? Qt.rgba(1, 1, 1, 0.95) : Theme.glassEdge
                                        opacity: kindTile.marking ? 0 : 1
                                        Behavior on opacity { NumberAnimation { duration: Theme.fast } }
                                        Icon {
                                            anchors.centerIn: parent
                                            name: model.isDirectory ? "folder" : (row.localUrl.length > 0 ? "download" : "file")
                                            size: 14
                                            color: model.isDirectory ? (Theme.light ? Qt.darker(Theme.accent, 1.3) : Theme.accent)
                                                                     : Theme.textSecondary
                                        }
                                    }
                                    Rectangle {
                                        anchors.centerIn: parent
                                        width: 20
                                        height: 20
                                        radius: 10
                                        opacity: kindTile.marking ? 1 : 0
                                        Behavior on opacity { NumberAnimation { duration: Theme.fast } }
                                        color: row.picked ? Theme.accent : (Theme.light ? Qt.rgba(1, 1, 1, 0.9) : Qt.rgba(1, 1, 1, 0.06))
                                        border.width: 1.5
                                        border.color: row.picked ? Theme.accent : Theme.alpha(Theme.textSecondary, 0.7)
                                        Icon {
                                            anchors.centerIn: parent
                                            visible: row.picked
                                            name: "check"
                                            size: 11
                                            strokeWidth: 3
                                            color: "#FFFFFF"
                                        }
                                    }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 5
                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: model.name
                                            color: model.isDirectory ? Theme.ink : Theme.text
                                            font.pixelSize: Theme.fontSmall + 1
                                            font.weight: model.isDirectory ? Font.DemiBold : Font.Medium
                                            elide: Text.ElideMiddle
                                        }
                                        // A symbolic link: where it leads is elsewhere.
                                        Icon {
                                            visible: model.isLink
                                            name: "link"
                                            size: 11
                                            color: Theme.textSecondary
                                        }
                                    }
                                    // When it last changed, as the console says (its
                                    // own clock), read into one form: "2026-11-17 22:13".
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        visible: (model.modified || "").length > 0
                                        text: model.modified || ""
                                        color: Theme.textSecondary
                                        font.pixelSize: Theme.fontEyebrow
                                        font.family: Theme.fontMono
                                        elide: Text.ElideRight
                                    }
                                }
                            }

                            MouseArea {
                                id: dragArea
                                anchors.fill: parent
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                cursorShape: model.isDirectory ? Qt.PointingHandCursor
                                           : row.localUrl.length > 0 ? Qt.OpenHandCursor : Qt.ArrowCursor
                                // Otherwise the list steals the gesture and treats
                                // it as scrolling instead of dragging the file.
                                preventStealing: true
                                property point pressedAt
                                property bool dragged: false

                                onPressed: (mouse) => {
                                    pressedAt = Qt.point(mouse.x, mouse.y)
                                    dragged = false
                                }
                                // One click opens a folder; on a file it shows
                                // what can be done with it. With Ctrl it picks
                                // the row, with Shift every row up to it; while
                                // some are picked, a click picks too.
                                onClicked: (mouse) => {
                                    if (dragged)
                                        return
                                    files.currentIndex = index
                                    files.forceActiveFocus()
                                    if (mouse.button === Qt.LeftButton) {
                                        // On the round mark: pick the row.
                                        if (mouse.x <= 30 && (row.hovered || root.picking)) {
                                            root.togglePick(index, model.path)
                                            return
                                        }
                                        if (mouse.modifiers & Qt.ShiftModifier) {
                                            root.pickRange(index)
                                            return
                                        }
                                        if ((mouse.modifiers & Qt.ControlModifier) || root.picking) {
                                            root.togglePick(index, model.path)
                                            return
                                        }
                                    }
                                    if (mouse.button === Qt.LeftButton && model.isDirectory)
                                        app.ftpNavigate(model.path)
                                    else
                                        rowMenu.popupFor(model.path, model.name, model.isDirectory, model.size, model.sizeText, row)
                                }
                                onPressAndHold: {
                                    if (!dragged)
                                        rowMenu.popupFor(model.path, model.name, model.isDirectory, model.size, model.sizeText, row)
                                }
                                // Dragging: onto a folder of the list it moves
                                // there; out of the window it needs the file on
                                // the PC, so a small file not fetched yet is
                                // fetched first and the drag goes on when it
                                // arrives. A big one is dragged at once, for
                                // the folders of the list ("Get it ready to
                                // drag" brings it to the PC first).
                                onPositionChanged: (mouse) => {
                                    if (!pressed || dragged || !(mouse.buttons & Qt.LeftButton))
                                        return
                                    if (Math.abs(mouse.x - pressedAt.x) + Math.abs(mouse.y - pressedAt.y) < 10)
                                        return
                                    dragged = true
                                    if (model.isDirectory || row.localUrl.length > 0
                                            || model.size > 64 * 1024 * 1024) {
                                        app.startFtpDrag(model.path, row.localUrl)
                                        return
                                    }
                                    if (row.preparing || app.downloadActive)
                                        return
                                    row.preparing = true
                                    app.ftpPrepareForDrag(model.path, model.name, model.size)
                                }
                            }

                            // A folder takes what is dropped on it from the list.
                            DropArea {
                                anchors.fill: parent
                                enabled: model.isDirectory
                                keys: ["application/x-orbislink-ftp-path"]
                                onEntered: (drag) => {
                                    const from = drag.getDataAsString("application/x-orbislink-ftp-path")
                                    if (from === model.path)
                                        drag.accepted = false
                                }
                                onDropped: (drop) => {
                                    const from = drop.getDataAsString("application/x-orbislink-ftp-path")
                                    if (from.length > 0 && from !== model.path) {
                                        app.ftpMove(from, model.path)
                                        drop.accept(Qt.MoveAction)
                                    }
                                }
                                Rectangle {
                                    anchors.fill: parent
                                    anchors.margins: -4
                                    radius: 12
                                    visible: parent.containsDrag
                                    color: Theme.alpha(Theme.accent, 0.12)
                                    border.width: 1
                                    border.color: Theme.accent
                                }
                            }
                        }

                        Text {
                            textFormat: Text.PlainText
                            text: row.deleting ? qsTr("deleting…")
                                : row.preparing ? qsTr("getting it…")
                                : row.arriving ? (row.upload.sending ? Math.floor(row.upload.percent) + "%" : qsTr("waiting"))
                                : model.sizeText
                            color: row.deleting ? (Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error)
                                 : row.preparing || row.arriving ? Theme.accent : Theme.textSecondary
                            font.pixelSize: Theme.fontCaption
                            font.family: Theme.fontMono
                            font.weight: row.arriving ? Font.DemiBold : Font.Normal
                        }
                        StyledToolButton {
                            iconName: "more"
                            iconSize: 15
                            implicitWidth: 28; implicitHeight: 28
                            enabled: !row.deleting
                            Accessible.name: qsTr("More")
                            ToolTip.visible: hovered
                            ToolTip.delay: 500
                            ToolTip.text: qsTr("More")
                            onClicked: rowMenu.popupFor(model.path, model.name, model.isDirectory, model.size, model.sizeText, row)
                        }
                        // Deleting: the row's own wheel, where its bin was.
                        Item {
                            implicitWidth: 28
                            implicitHeight: 28
                            Spinner {
                                anchors.centerIn: parent
                                visible: row.deleting
                                size: 14
                                color: Theme.error
                            }
                            StyledToolButton {
                                anchors.fill: parent
                                visible: !row.deleting
                                iconName: "trash"
                                iconSize: 15
                                danger: true
                                Accessible.name: qsTr("Delete on the console")
                                ToolTip.visible: hovered
                                ToolTip.delay: 500
                                ToolTip.text: qsTr("Delete on the console")
                                onClicked: confirmDelete.openRows([{ path: model.path, name: model.name,
                                                                     isDirectory: model.isDirectory }])
                            }
                        }
                    }
                }

                // Nothing here: an empty folder on a glass disc, one quiet line —
                // or, when the folder could not be opened, why, and a way to
                // try again. The two are never the same message.
                Column {
                    readonly property bool failed: app.ftpListError.length > 0
                    anchors.centerIn: parent
                    width: parent.width - 32
                    visible: files.count === 0 && !app.ftpBusy && !root.ftpChecking
                    spacing: 12
                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 52
                        height: 52
                        radius: 26
                        color: Theme.controlFill
                        border.width: 1
                        border.color: Theme.light ? Theme.lightHairline : Qt.rgba(1, 1, 1, Theme.glassBorder + 0.04)
                        Icon {
                            anchors.centerIn: parent
                            name: parent.parent.failed ? "alert" : "folder-open"
                            size: 22
                            color: parent.parent.failed ? (Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error)
                                                        : Theme.textSecondary
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        text: parent.failed ? qsTr("This folder could not be opened.")
                            : app.files.total > 0 ? qsTr("Nothing here has “%1” in its name.").arg(app.files.filter)
                            : qsTr("This folder is empty.")
                        color: parent.failed ? Theme.text : Theme.textSecondary
                        font.pixelSize: Theme.fontSmall
                        font.weight: parent.failed ? Font.DemiBold : Font.Normal
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: parent.failed
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        text: app.ftpListError
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontCaption
                    }
                    StyledButton {
                        visible: parent.failed
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: qsTr("Try again")
                        iconName: "refresh"
                        chip: true
                        onClicked: app.ftpRefresh()
                    }
                }

                Column {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.topMargin: 6
                    visible: (app.ftpBusy || root.ftpChecking) && files.count === 0
                    Repeater {
                        model: parent.visible ? 8 : 0
                        SkeletonRow {
                            required property int index
                            width: parent.width
                            compact: true
                            delay: index * 60
                        }
                    }
                }
            }

            // A word that something went to the queue, for a moment: a small
            // pill of floating glass.
            Plate {
                id: notice
                level: "secondary"
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 12
                width: Math.min(parent.width - 24, noticeText.implicitWidth + 32)
                height: 32
                radius: 16
                color: Theme.menuFill
                opacity: 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: Theme.normal } }
                function show(text) {
                    noticeText.text = text
                    opacity = 1
                    noticeTimer.restart()
                }
                Text {
                    id: noticeText
                    textFormat: Text.PlainText
                    anchors.centerIn: parent
                    width: parent.width - 20
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    color: Theme.text
                    font.pixelSize: 12
                }
                Timer {
                    id: noticeTimer
                    interval: 2600
                    onTriggered: notice.opacity = 0
                }
            }
        }

        // What the folder holds, and the room left on its disk when the
        // console's server says.
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            readonly property var space: app.ftpSpace
            visible: files.count > 0
            text: {
                var parts = []
                if (app.files.filter.length > 0) {
                    parts.push(qsTr("%1 of %2 shown").arg(app.files.count).arg(app.files.total))
                } else {
                    if ((space.folders || 0) > 0)
                        parts.push(qsTr("%n folder(s)", "", space.folders))
                    if ((space.files || 0) > 0)
                        parts.push(qsTr("%n file(s)", "", space.files) + " · " + app.queue.bytesText(space.bytes || 0))
                }
                if (space.free !== undefined && space.free >= 0)
                    parts.push(qsTr("%1 free on this disk").arg(app.queue.bytesText(space.free)))
                return parts.join(" · ")
            }
            color: Theme.textSecondary
            font.family: Theme.fontMono
            font.pixelSize: Theme.fontCaption
            elide: Text.ElideRight
        }

        // A move between two disks of the console (through this PC), or a
        // file brought here to be dragged out: one at a time, here.
        // Downloads go to the queue.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.maximumHeight: implicitHeight
            spacing: 0
            visible: app.downloadActive
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Text {
                    textFormat: Text.PlainText
                    text: app.downloadCopying ? qsTr("Copying %1").arg(app.downloadName)
                        : app.downloadMoving ? qsTr("Moving %1").arg(app.downloadName)
                        : qsTr("Downloading %1").arg(app.downloadName)
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontCaption
                    elide: Text.ElideMiddle
                    Layout.maximumWidth: 150
                }
                // The same thin bar as the queue's.
                Rectangle {
                    Layout.fillWidth: true
                    height: 3
                    radius: 1.5
                    color: Theme.light ? Qt.rgba(0, 0, 0, 0.08) : Qt.rgba(1, 1, 1, 0.09)
                    Rectangle {
                        width: parent.width * Math.max(0, Math.min(1, app.downloadProgress))
                        height: parent.height
                        radius: parent.radius
                        color: Theme.accent
                        Behavior on width { NumberAnimation { duration: 250; easing.type: Easing.OutCubic } }
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    text: Math.round(app.downloadProgress * 100) + "%"
                    color: Theme.ink
                    font.family: Theme.fontMono
                    font.pixelSize: Theme.fontCaption
                }
                StyledToolButton {
                    iconName: "close"
                    iconSize: 14
                    implicitWidth: 28; implicitHeight: 28
                    danger: true
                    Accessible.name: qsTr("Cancel")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Cancel")
                    onClicked: app.cancelDownload()
                }
            }
            // Several files on their way: how far each is. Four are seen, or as many as a low window leaves room for.
            Flickable {
                id: eachFile
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 0
                Layout.preferredHeight: Math.min(contentHeight, 68)
                Layout.maximumHeight: Layout.preferredHeight
                visible: app.downloadFiles.length > 1
                contentHeight: lines.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                ColumnLayout {
                    id: lines
                    width: eachFile.width - 10
                    spacing: 2
                    Repeater {
                        // Their number, not the list: told five times a second, that would scroll back each time.
                        model: app.downloadFiles.length
                        FileProgressLine { file: app.downloadFiles[index] || { name: "", percent: 0 } }
                    }
                }
            }
        }

        // What can be done with the rows picked, all at once: a floating
        // glass bar in place of the new folder's composer, so the rows never
        // move under the mouse.
        Plate {
            Layout.fillWidth: true
            visible: root.picking
            level: "secondary"
            implicitHeight: 42
            radius: height / 2
            color: Theme.menuFill
            border.color: Theme.alpha(Theme.accent, 0.45)

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 4
                spacing: 0

                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: qsTr("%n selected", "", root.pickedCount)
                    color: Theme.ink
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                StyledToolButton {
                    readonly property bool all: root.pickedCount === app.files.count
                    // The box says what is picked: all of them, or some.
                    iconName: all ? "square-check" : "square-minus"
                    iconSize: 15
                    implicitWidth: 32; implicitHeight: 32
                    ToolTip.visible: hovered
                    ToolTip.text: all ? qsTr("Clear the selection") : qsTr("Select all")
                    onClicked: all ? root.clearPicks() : root.pickAll()
                }
                StyledToolButton {
                    iconName: "download"
                    iconSize: 15
                    implicitWidth: 32; implicitHeight: 32
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Download to the desktop")
                    onClicked: {
                        root.download(root.pickedRows(), "")
                        root.clearPicks()
                    }
                }
                StyledToolButton {
                    iconName: "folder-open"
                    iconSize: 15
                    implicitWidth: 32; implicitHeight: 32
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Move to…")
                    onClicked: {
                        var paths = root.pickedRows().map(function (row) { return row.path })
                        folderPicker.openForMany(paths, qsTr("%n item(s)", "", paths.length), app.ftpPath, false)
                    }
                }
                StyledToolButton {
                    iconName: "copy"
                    iconSize: 15
                    implicitWidth: 32; implicitHeight: 32
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Copy to…")
                    onClicked: {
                        var paths = root.pickedRows().map(function (row) { return row.path })
                        folderPicker.openForMany(paths, qsTr("%n item(s)", "", paths.length), app.ftpPath, true)
                    }
                }
                StyledToolButton {
                    iconName: "trash"
                    iconSize: 15
                    danger: true
                    implicitWidth: 32; implicitHeight: 32
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Delete on the console")
                    onClicked: confirmDelete.openRows(root.pickedRows())
                }
                StyledToolButton {
                    id: pickedMore
                    iconName: "more"
                    iconSize: 15
                    implicitWidth: 32; implicitHeight: 32
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("More")
                    onClicked: pickedMenu.popup(pickedMore, pickedMore.width - 240, -pickedMenu.implicitHeight - 6)
                }
                StyledToolButton {
                    iconName: "close"
                    iconSize: 15
                    implicitWidth: 32; implicitHeight: 32
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Clear the selection")
                    onClicked: root.clearPicks()
                }
            }
        }

        // A new folder: one glass composer pill — the name on the left,
        // Create on the right, which becomes the solid button once there is
        // a name to make.
        Rectangle {
            Layout.fillWidth: true
            visible: !root.picking
            implicitHeight: 42
            radius: height / 2
            color: Theme.light ? (newFolderName.activeFocus ? Qt.rgba(1, 1, 1, 0.95) : Theme.lightWell)
                               : Qt.rgba(0, 0, 0, newFolderName.activeFocus ? 0.30 : 0.20)
            border.width: 1
            border.color: newFolderName.activeFocus ? Theme.accent
                        : Theme.light ? Theme.lightHairline : Theme.glassEdge
            Behavior on border.color { ColorAnimation { duration: Theme.fast } }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 4
                spacing: 6
                Icon {
                    name: "folder-plus"
                    size: 15
                    color: Theme.textSecondary
                }
                StyledField {
                    id: newFolderName
                    Layout.fillWidth: true
                    implicitHeight: 34
                    leftPadding: 4
                    font.pixelSize: Theme.fontSmall
                    placeholderText: qsTr("New folder name")
                    background: Item { }
                    onAccepted: if (text.trim().length > 0 && !app.ftpBusy) create()
                    function create() {
                        app.ftpMakeDirectory(text.trim())
                        text = ""
                    }
                }
                StyledButton {
                    implicitHeight: 34
                    text: qsTr("Create")
                    primary: enabled
                    enabled: newFolderName.text.trim().length > 0 && !app.ftpBusy
                    onClicked: newFolderName.create()
                }
            }
        }
    }

    // What can be done with what is under the cursor.
    Menu {
        id: rowMenu
        property string targetPath: ""
        property string targetName: ""
        property bool targetIsDirectory: false
        property real targetSize: 0
        property string targetSizeText: ""
        property var targetRow: null

        function popupFor(path, name, isDirectory, size, sizeText, rowItem) {
            targetPath = path
            targetName = name
            targetIsDirectory = isDirectory
            targetSize = size
            targetSizeText = sizeText
            targetRow = rowItem
            popup()
        }
        function targetRows() {
            return [{ path: targetPath, name: targetName, isDirectory: targetIsDirectory, size: targetSize }]
        }

        // Room above and below so the highlight of the first and last
        // rows never reaches the rounded corners.
        topPadding: 8
        bottomPadding: 8

        // Floating glass, with its soft shadow and lit upper edge.
        background: Plate {
            implicitWidth: 300
            level: "secondary"
            radius: 16
            color: Theme.menuFill
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
        }

        // Header with the name and size, so there is no doubt about which
        // file the menu is acting on.
        Rectangle {
            implicitHeight: 60
            implicitWidth: rowMenu.width
            color: "transparent"
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                anchors.topMargin: 6
                anchors.bottomMargin: 6
                spacing: 12
                // The kind of thing on a small glass tile.
                Rectangle {
                    implicitWidth: 36
                    implicitHeight: 36
                    radius: 11
                    color: rowMenu.targetIsDirectory ? Theme.accentFill : Theme.controlFill
                    border.color: Theme.light ? Theme.lightHairline : Theme.glassEdge
                    Icon {
                        anchors.centerIn: parent
                        name: rowMenu.targetIsDirectory ? "folder" : "file"
                        size: 17
                        color: rowMenu.targetIsDirectory ? Theme.accent : Theme.textSecondary
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: rowMenu.targetName
                        color: Theme.ink
                        font.family: Theme.fontDisplay
                        font.pixelSize: 15
                        font.weight: Font.Bold
                        elide: Text.ElideMiddle
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: rowMenu.targetIsDirectory ? qsTr("folder") : rowMenu.targetSizeText
                        color: Theme.textSecondary
                        font.family: rowMenu.targetIsDirectory ? Theme.fontSans : Theme.fontMono
                        font.pixelSize: Theme.fontCaption
                    }
                }
            }
        }

        MenuSeparator {
            // The separator breathes too: without margins it would run edge
            // to edge and cut the menu in half.
            padding: 6
            leftPadding: 16
            rightPadding: 16
            contentItem: Rectangle { implicitHeight: 1; color: Theme.rule }
        }

        StyledMenuItem {
            text: qsTr("Open")
            iconName: "folder"
            visible: rowMenu.targetIsDirectory
            height: visible ? implicitHeight : 0
            onTriggered: app.ftpNavigate(rowMenu.targetPath)
        }
        StyledMenuItem {
            readonly property bool pinned: rowMenu.targetIsDirectory && root.pinnedVersion >= 0
                                            && app.isFtpPinned(rowMenu.targetPath)
            text: pinned ? qsTr("Remove from the top") : qsTr("Pin to the top")
            iconName: pinned ? "pin-off" : "pin"
            visible: rowMenu.targetIsDirectory
            height: visible ? implicitHeight : 0
            onTriggered: pinned ? app.unpinFtpFolder(rowMenu.targetPath) : app.pinFtpFolder(rowMenu.targetPath)
        }
        StyledMenuItem {
            text: qsTr("Use as the upload folder")
            iconName: "upload"
            visible: rowMenu.targetIsDirectory
            height: visible ? implicitHeight : 0
            onTriggered: app.setFtpUploadDirectory(rowMenu.targetPath)
        }
        StyledMenuItem {
            // A package already on a PS5 installs from there, as it is.
            text: qsTr("Install on the console")
            iconName: "package"
            visible: app.installsFromConsole && !rowMenu.targetIsDirectory
                     && rowMenu.targetName.toLowerCase().endsWith(".pkg")
            height: visible ? implicitHeight : 0
            onTriggered: app.installFromConsole(rowMenu.targetPath)
        }
        StyledMenuItem {
            text: qsTr("Download to the desktop")
            iconName: "download"
            onTriggered: root.download(rowMenu.targetRows(), "")
        }
        StyledMenuItem {
            text: qsTr("Download to…")
            iconName: "save"
            onTriggered: {
                destinationDialog.rows = rowMenu.targetRows()
                destinationDialog.open()
            }
        }
        StyledMenuItem {
            text: qsTr("Get it ready to drag")
            iconName: "hard-drive"
            visible: !rowMenu.targetIsDirectory && (rowMenu.targetRow ? rowMenu.targetRow.localUrl.length === 0 : false)
            height: visible ? implicitHeight : 0
            enabled: !app.downloadActive
            onTriggered: {
                if (rowMenu.targetRow)
                    rowMenu.targetRow.preparing = true
                app.ftpPrepareForDrag(rowMenu.targetPath, rowMenu.targetName, rowMenu.targetSize)
            }
        }
        StyledMenuItem {
            text: qsTr("Show the local copy")
            iconName: "external-link"
            visible: rowMenu.targetRow ? rowMenu.targetRow.localUrl.length > 0 : false
            height: visible ? implicitHeight : 0
            onTriggered: app.openLocalFolder(rowMenu.targetRow.localUrl)
        }

        MenuSeparator {
            // The separator breathes too: without margins it would run edge
            // to edge and cut the menu in half.
            padding: 6
            leftPadding: 16
            rightPadding: 16
            contentItem: Rectangle { implicitHeight: 1; color: Theme.rule }
        }

        StyledMenuItem {
            text: qsTr("Select")
            iconName: "square-check"
            onTriggered: {
                for (var i = 0; i < app.files.count; ++i)
                    if (app.files.get(i).path === rowMenu.targetPath) {
                        root.togglePick(i, rowMenu.targetPath)
                        break
                    }
            }
        }
        StyledMenuItem {
            text: qsTr("Copy the path")
            iconName: "copy"
            onTriggered: app.copyToClipboard(rowMenu.targetPath)
        }
        StyledMenuItem {
            text: qsTr("Rename…")
            iconName: "pencil"
            onTriggered: renameDialog.open(rowMenu.targetPath, rowMenu.targetName)
        }
        StyledMenuItem {
            text: qsTr("Move to…")
            iconName: "folder-open"
            onTriggered: folderPicker.openFor(rowMenu.targetPath, rowMenu.targetName, app.ftpPath, false)
        }
        StyledMenuItem {
            text: qsTr("Copy to…")
            iconName: "copy"
            onTriggered: folderPicker.openFor(rowMenu.targetPath, rowMenu.targetName, app.ftpPath, true)
        }
        StyledMenuItem {
            text: qsTr("Edit as text…")
            iconName: "file"
            visible: !rowMenu.targetIsDirectory && root.isTextFile(rowMenu.targetName, rowMenu.targetSize)
            height: visible ? implicitHeight : 0
            onTriggered: textEditor.load(rowMenu.targetPath)
        }
        StyledMenuItem {
            text: qsTr("Permissions…")
            iconName: "unlock"
            onTriggered: {
                var at = app.files.indexOfPath(rowMenu.targetPath)
                permissionsDialog.openFor(rowMenu.targetRows(), at >= 0 ? app.files.get(at).permissions : "")
            }
        }
        StyledMenuItem {
            text: qsTr("Delete on the console")
            iconName: "trash"
            danger: true
            onTriggered: confirmDelete.openRows(rowMenu.targetRows())
        }
    }

    FolderDialog {
        id: destinationDialog
        // What goes there: the rows of the menu, or those picked.
        property var rows: []
        title: qsTr("Where to save")
        currentFolder: root.lastDestination.length > 0
            ? root.lastDestination
            : "file://" + app.defaultDownloadDirectory()
        onAccepted: {
            root.lastDestination = selectedFolder
            root.download(rows, selectedFolder)
            if (rows.length > 1)
                root.clearPicks()
        }
    }

    Dialog {
        id: renameDialog
        property string targetPath: ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 440
        modal: true
        padding: 0

        function open(path, name) {
            targetPath = path
            nameInput.text = name
            visible = true
            nameInput.forceActiveFocus()
            nameInput.selectAll()
        }

        function confirm() {
            if (nameInput.text.trim().length === 0)
                return
            app.ftpRename(targetPath, nameInput.text.trim())
            close()
        }

        Overlay.modal: Rectangle { color: Theme.scrim }

        // A sheet of glass floating over the window, lit along its upper edge;
        // it fades in and settles, without bouncing.
        background: Plate {
            level: "secondary"
            radius: Theme.radiusDialog
            color: Theme.dialogFill
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
        }
        enter: Transition {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.normal; easing.type: Theme.easeOut }
            NumberAnimation { property: "scale"; from: 0.98; to: 1; duration: Theme.normal; easing.type: Theme.easeOut }
        }
        exit: Transition {
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.fast; easing.type: Theme.easeOut }
        }

        header: DialogHeader {
            eyebrow: qsTr("Console files")
            title: qsTr("Rename")
            dialog: renameDialog
        }

        contentItem: StyledField {
            id: nameInput
            font.family: Theme.fontMono
            leftInset: Theme.dialogMargin
            rightInset: Theme.dialogMargin
            leftPadding: Theme.dialogMargin + 14
            rightPadding: Theme.dialogMargin + 14
            onAccepted: renameDialog.confirm()
        }

        footer: Item {
            implicitHeight: Theme.dialogFooter
            RowLayout {
                anchors.fill: parent
                anchors.margins: Theme.dialogInner
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                spacing: 10
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Cancel")
                    minimumWidth: 100
                    onClicked: renameDialog.close()
                }
                StyledButton {
                    text: qsTr("Rename")
                    primary: true
                    minimumWidth: 110
                    enabled: nameInput.text.trim().length > 0
                    onClicked: renameDialog.confirm()
                }
            }
        }
    }

    // "Move to…": the console's folders as a tree.
    FtpFolderPicker {
        id: folderPicker
        onChosen: (path) => {
            var paths = movingPaths.length > 0 ? movingPaths : [movingPath]
            if (copying)
                app.ftpCopyMany(paths, path)
            else if (movingPaths.length > 0)
                app.ftpMoveMany(movingPaths, path)
            else
                app.ftpMove(movingPath, path)
            if (movingPaths.length > 0)
                root.clearPicks()
        }
    }

    // Deleting on the console always asks first.
    Dialog {
        id: confirmDelete
        // [{ path, name, isDirectory }]
        property var targets: []
        readonly property bool single: targets.length === 1
        readonly property bool anyFolder: {
            for (var i = 0; i < targets.length; ++i)
                if (targets[i].isDirectory)
                    return true
            return false
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        // Fixed width: without it the dialog sizes itself by the text and the
        // text by the dialog, and Qt warns about the loop.
        width: 460
        modal: true
        padding: 0

        function openRows(rows) {
            if (rows.length === 0)
                return
            targets = rows
            visible = true
        }

        // Without this the dialog would use the Basic style: white background
        // with the theme's text on top — on the dark theme, light on white, unreadable.
        Overlay.modal: Rectangle { color: Theme.scrim }

        // A sheet of glass floating over the window, lit along its upper edge;
        // it fades in and settles, without bouncing.
        background: Plate {
            level: "secondary"
            radius: Theme.radiusDialog
            color: Theme.dialogFill
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
        }
        enter: Transition {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.normal; easing.type: Theme.easeOut }
            NumberAnimation { property: "scale"; from: 0.98; to: 1; duration: Theme.normal; easing.type: Theme.easeOut }
        }
        exit: Transition {
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.fast; easing.type: Theme.easeOut }
        }

        header: DialogHeader {
            eyebrow: qsTr("Console files")
            title: !confirmDelete.single ? qsTr("Delete %n item(s) on the console?", "", confirmDelete.targets.length)
                 : confirmDelete.anyFolder ? qsTr("Delete the folder on the console?") : qsTr("Delete on the console?")
            dialog: confirmDelete
        }

        contentItem: RowLayout {
            spacing: 16

            // The trash can in a soft red circle: what is about to happen.
            Rectangle {
                Layout.leftMargin: Theme.dialogMargin
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: 10
                implicitWidth: 44
                implicitHeight: 44
                radius: 22
                color: Theme.alpha(Theme.error, 0.14)
                Icon {
                    anchors.centerIn: parent
                    name: "trash"
                    size: 20
                    color: Theme.error
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.rightMargin: Theme.dialogMargin
                Layout.topMargin: 8
                Layout.bottomMargin: 8
                spacing: 6
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    // One name, or the first few.
                    text: {
                        var names = confirmDelete.targets.slice(0, 4).map(function (t) { return t.name })
                        var more = confirmDelete.targets.length - names.length
                        return names.join(", ") + (more > 0 ? " " + qsTr("and %n more", "", more) : "")
                    }
                    color: Theme.text
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    wrapMode: Text.WrapAnywhere
                    maximumLineCount: 3
                    elide: Text.ElideMiddle
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: confirmDelete.anyFolder
                        ? (confirmDelete.single
                           ? qsTr("The folder and everything inside it are deleted from the console. "
                                  + "This cannot be undone.")
                           : qsTr("They are deleted from the console, folders with everything inside them. "
                                  + "This cannot be undone."))
                        : confirmDelete.single ? qsTr("The file is deleted from the console. This cannot be undone.")
                        : qsTr("The files are deleted from the console. This cannot be undone.")
                    color: Theme.textSecondary
                    font.pixelSize: 13
                    wrapMode: Text.WordWrap
                }
            }
        }

        footer: Item {
            implicitHeight: Theme.dialogFooter
            RowLayout {
                anchors.fill: parent
                anchors.margins: Theme.dialogInner
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                spacing: 10
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Cancel")
                    minimumWidth: 100
                    onClicked: confirmDelete.close()
                }
                StyledButton {
                    text: qsTr("Delete")
                    iconName: "trash"
                    danger: true
                    solid: true
                    minimumWidth: 110
                    onClicked: {
                        app.ftpDeleteMany(confirmDelete.targets)
                        if (!confirmDelete.single)
                            root.clearPicks()
                        confirmDelete.close()
                    }
                }
            }
        }
    }

    // The order of the rows: name, size or date; the same one again turns it round.
    Menu {
        id: sortMenu
        topPadding: 6
        bottomPadding: 6
        // The keys go back to the list, on the same row.
        onClosed: files.forceActiveFocus()
        background: Plate {
            implicitWidth: 200
            level: "secondary"
            radius: 16
            color: Theme.menuFill
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
        }
        Repeater {
            model: [{ key: "name", label: qsTr("Name") }, { key: "size", label: qsTr("Size") },
                    { key: "date", label: qsTr("Date") }]
            delegate: StyledMenuItem {
                required property var modelData
                text: modelData.label
                iconName: app.files.sortKey === modelData.key ? (app.files.sortAscending ? "arrow-up" : "arrow-down") : ""
                onTriggered: app.files.sortBy(modelData.key)
            }
        }
    }

    // What else can be done with the rows picked.
    Menu {
        id: pickedMenu
        topPadding: 6
        bottomPadding: 6
        background: Plate {
            implicitWidth: 240
            level: "secondary"
            radius: 16
            color: Theme.menuFill
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
        }
        StyledMenuItem {
            text: qsTr("Download to…")
            iconName: "save"
            onTriggered: {
                destinationDialog.rows = root.pickedRows()
                destinationDialog.open()
            }
        }
        StyledMenuItem {
            text: qsTr("Permissions…")
            iconName: "unlock"
            onTriggered: permissionsDialog.openFor(root.pickedRows(), "")
        }
    }

    // The console's FTP server itself (Advanced mode): ftpsrv, on a PS5, has
    // commands of its own. Other servers say they do not know them.
    Menu {
        id: serverMenu
        topPadding: 6
        bottomPadding: 6
        background: Plate {
            implicitWidth: 300
            level: "secondary"
            radius: 16
            color: Theme.menuFill
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
        }
        StyledMenuItem {
            text: qsTr("Make /system writable (ftpsrv)")
            iconName: "unlock"
            onTriggered: serverConfirm.ask("MTRW")
        }
        StyledMenuItem {
            text: qsTr("Stop the FTP server (ftpsrv)")
            iconName: "power"
            danger: true
            onTriggered: serverConfirm.ask("KILL")
        }
    }

    // A server command always asks first: both act on the console itself.
    Dialog {
        id: serverConfirm
        property string command: ""
        function ask(name) {
            command = name
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 460
        modal: true
        padding: 0
        Overlay.modal: Rectangle { color: Theme.scrim }
        background: Plate {
            level: "secondary"
            radius: Theme.radiusDialog
            color: Theme.dialogFill
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
        }
        header: DialogHeader {
            eyebrow: qsTr("The console's FTP server")
            title: serverConfirm.command === "KILL" ? qsTr("Stop the FTP server?") : qsTr("Make /system writable?")
            dialog: serverConfirm
        }
        contentItem: Text {
            textFormat: Text.PlainText
            leftPadding: Theme.dialogMargin
            rightPadding: Theme.dialogMargin
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
            text: serverConfirm.command === "KILL"
                  ? qsTr("ftpsrv stops itself: FTP is gone until the payload is loaded again on the console.")
                  : qsTr("ftpsrv remounts /system and /system_ex with writing allowed until the console restarts. "
                         + "A wrong change there can stop the console from starting: only for those who know what "
                         + "they change.")
        }
        footer: Item {
            implicitHeight: Theme.dialogFooter
            RowLayout {
                anchors.fill: parent
                anchors.margins: Theme.dialogInner
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                spacing: 10
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Cancel")
                    minimumWidth: 100
                    onClicked: serverConfirm.close()
                }
                StyledButton {
                    text: serverConfirm.command === "KILL" ? qsTr("Stop it") : qsTr("Make it writable")
                    danger: true
                    solid: true
                    minimumWidth: 130
                    onClicked: {
                        app.ftpServerCommand(serverConfirm.command)
                        serverConfirm.close()
                    }
                }
            }
        }
    }

    // Permissions (SITE CHMOD): a mode in three digits, with the usual ones
    // a click away, and — for folders — everything inside them too.
    Dialog {
        id: permissionsDialog
        // [{ path, name, isDirectory }]
        property var targets: []
        property string current: ""
        readonly property bool anyFolder: {
            for (var i = 0; i < targets.length; ++i)
                if (targets[i].isDirectory)
                    return true
            return false
        }
        readonly property bool valid: /^[0-7]{3,4}$/.test(modeField.text.trim())
        // "drwxr-xr-x" → "755".
        function octalOf(text) {
            if (!text || text.length < 10)
                return ""
            var out = ""
            for (var g = 0; g < 3; ++g) {
                var part = text.substr(1 + g * 3, 3)
                var v = 0
                if (part.charAt(0) === "r") v += 4
                if (part.charAt(1) === "w") v += 2
                if ("xst".indexOf(part.charAt(2)) >= 0) v += 1
                out += v
            }
            return out
        }
        // "755" → "rwxr-xr-x".
        function lettersOf(mode) {
            var digits = mode.length > 3 ? mode.substring(mode.length - 3) : mode
            if (!/^[0-7]{3}$/.test(digits))
                return ""
            var out = ""
            for (var i = 0; i < 3; ++i) {
                var v = parseInt(digits.charAt(i))
                out += (v & 4 ? "r" : "-") + (v & 2 ? "w" : "-") + (v & 1 ? "x" : "-")
            }
            return out
        }
        function openFor(rows, permissions) {
            targets = rows
            current = permissions || ""
            modeField.text = octalOf(current) || "755"
            insideBox.checked = false
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 480
        modal: true
        padding: 0
        Overlay.modal: Rectangle { color: Theme.scrim }
        background: Plate {
            level: "secondary"
            radius: Theme.radiusDialog
            color: Theme.dialogFill
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
        }
        header: DialogHeader {
            eyebrow: qsTr("Console files")
            title: qsTr("Permissions")
            dialog: permissionsDialog
        }
        contentItem: ColumnLayout {
            spacing: 12
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                text: (permissionsDialog.targets.length === 1 ? permissionsDialog.targets[0].name
                                                              : qsTr("%n item(s)", "", permissionsDialog.targets.length))
                      + (permissionsDialog.current.length > 0 ? "  ·  " + permissionsDialog.current : "")
                color: Theme.ink
                font.family: Theme.fontMono
                font.pixelSize: Theme.fontSmall
                elide: Text.ElideMiddle
            }
            Flow {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                spacing: 6
                Repeater {
                    model: [{ mode: "755", hint: qsTr("everyone reads, the owner writes") },
                            { mode: "777", hint: qsTr("everyone reads and writes") },
                            { mode: "644", hint: qsTr("files: everyone reads, the owner writes") }]
                    delegate: StyledButton {
                        required property var modelData
                        chip: true
                        text: modelData.mode
                        primary: modeField.text.trim() === modelData.mode
                        ToolTip.visible: hovered
                        ToolTip.text: modelData.hint
                        onClicked: modeField.text = modelData.mode
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                spacing: 10
                StyledField {
                    id: modeField
                    Layout.preferredWidth: 110
                    font.family: Theme.fontMono
                    maximumLength: 4
                    inputMethodHints: Qt.ImhDigitsOnly
                    validator: RegularExpressionValidator { regularExpression: /[0-7]{0,4}/ }
                    Accessible.name: qsTr("Permissions")
                    onAccepted: if (permissionsDialog.valid) applyButton.clicked()
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: permissionsDialog.lettersOf(modeField.text.trim())
                    color: Theme.textSecondary
                    font.family: Theme.fontMono
                    font.pixelSize: Theme.fontSmall
                }
            }
            StyledCheck {
                id: insideBox
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                visible: permissionsDialog.anyFolder
                text: qsTr("Also everything inside the folders")
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                Layout.bottomMargin: Theme.dialogInner
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: Theme.fontCaption
                text: qsTr("Sent as SITE CHMOD. Not every console's FTP server takes it; when one does not, nothing "
                           + "changes and the app says so.")
            }
        }
        footer: Item {
            implicitHeight: Theme.dialogFooter
            RowLayout {
                anchors.fill: parent
                anchors.margins: Theme.dialogInner
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                spacing: 10
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Cancel")
                    minimumWidth: 100
                    onClicked: permissionsDialog.close()
                }
                StyledButton {
                    id: applyButton
                    text: qsTr("Apply")
                    primary: true
                    minimumWidth: 110
                    enabled: permissionsDialog.valid
                    onClicked: {
                        app.ftpChmod(permissionsDialog.targets, modeField.text.trim(), insideBox.checked)
                        if (permissionsDialog.targets.length > 1)
                            root.clearPicks()
                        permissionsDialog.close()
                    }
                }
            }
        }
    }

    // A small text file of the console, to read and change in place.
    Dialog {
        id: textEditor
        property string path: ""
        property string original: ""
        property bool loading: false
        property bool saving: false
        // A file with Windows line ends (\r\n) is edited with plain ones
        // and saved with its own again.
        property bool windowsLines: false
        function load(p) {
            path = p
            original = ""
            windowsLines = false
            textArea.text = ""
            loading = true
            saving = false
            open()
            app.ftpLoadText(p)
        }
        Connections {
            target: app
            function onFtpTextLoaded(path, text, error) {
                if (path !== textEditor.path || !textEditor.loading)
                    return
                textEditor.loading = false
                if (error.length > 0) {
                    textEditor.close()
                    notice.show(qsTr("Could not open it: %1").arg(error))
                    return
                }
                textEditor.windowsLines = text.indexOf("\r\n") >= 0
                var plain = text.replace(/\r\n/g, "\n")
                textEditor.original = plain
                textArea.text = plain
                textArea.forceActiveFocus()
            }
            function onFtpTextSaved(path, error) {
                if (path !== textEditor.path || !textEditor.saving)
                    return
                textEditor.saving = false
                if (error.length === 0)
                    textEditor.close()
            }
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(760, parent.width - 48)
        height: Math.min(620, parent.height - 48)
        modal: true
        padding: 0
        // With changes not saved, a stray Esc or click outside does not
        // throw them away: only Cancel or the close button do.
        closePolicy: textArea.text !== original ? Popup.NoAutoClose : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)
        Overlay.modal: Rectangle { color: Theme.scrim }
        background: Plate {
            level: "secondary"
            radius: Theme.radiusDialog
            color: Theme.dialogFill
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
        }
        header: DialogHeader {
            eyebrow: qsTr("Console files")
            title: textEditor.path
            dialog: textEditor
        }
        contentItem: Item {
            ScrollView {
                anchors.fill: parent
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                anchors.topMargin: 4
                enabled: !textEditor.loading
                TextArea {
                    id: textArea
                    // Never read as HTML: an .xml or .html file stays as it is.
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.NoWrap
                    selectByMouse: true
                    color: Theme.text
                    selectionColor: Theme.alpha(Theme.accent, 0.4)
                    font.family: Theme.fontMono
                    font.pixelSize: 13
                    placeholderText: textEditor.loading ? qsTr("Reading it from the console…") : ""
                    // Solid enough that nothing behind the dialog shows
                    // through the text.
                    background: Rectangle {
                        color: Theme.light ? Qt.rgba(1, 1, 1, 0.94) : Qt.rgba(0, 0, 0, 0.30)
                        border.color: Theme.light ? Theme.lightHairline : Theme.glassEdge
                        radius: Theme.radiusField
                    }
                }
            }
        }
        footer: Item {
            implicitHeight: Theme.dialogFooter
            RowLayout {
                anchors.fill: parent
                anchors.margins: Theme.dialogInner
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                spacing: 8
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: textEditor.saving ? qsTr("Saving on the console…")
                        : textArea.text !== textEditor.original ? qsTr("Changed — saving puts it on the console.") : ""
                    color: Theme.textSecondary
                    font.pixelSize: 12
                }
                StyledButton {
                    text: qsTr("Cancel")
                    onClicked: textEditor.close()
                }
                StyledButton {
                    text: qsTr("Save on the console")
                    iconName: "save"
                    primary: true
                    enabled: !textEditor.loading && !textEditor.saving && textArea.text !== textEditor.original
                    onClicked: {
                        textEditor.saving = true
                        app.ftpSaveText(textEditor.path, textEditor.windowsLines
                                        ? textArea.text.replace(/\r?\n/g, "\r\n") : textArea.text)
                    }
                }
            }
        }
    }
}
