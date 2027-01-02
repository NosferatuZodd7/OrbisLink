// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The console's files, in the transfers pane: an address pill (up, the
// path, refresh), the pinned folders as chips that wrap inside the pane,
// the filter, the folder's contents in a sunken well — each row the kind's
// icon, the name, the size, More and the bin, the selection fill when
// picked — then the folder's count and size, and the new folder's field
// and button inside the pane's padding. Picking rows swaps them for a bar
// of what can be done with them all. Its dialogs are on the one shell
// (GlassDialog), its menus on the overlay surface. In a short pane the
// pinned folders fold into a menu of the address pill, so the list keeps
// its rows.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: root

    // Too short for the pinned chips and a list of any use under them.
    readonly property bool tight: height < Theme.stateViewWidth
    // In the narrower pane a file's date is the day alone and the count of picks bare.
    readonly property bool narrow: width < Theme.inspectorCompact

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
            toast.show(qsTr("Path copied."))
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
        toast.show(qsTr("%n item(s) added to the queue.", "", rows.length))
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
        anchors.topMargin: root.tight ? 0 : Theme.space3
        spacing: root.tight ? Theme.space2 : Theme.space3

        // Where the list is: one address pill (a field's look), with up on
        // its left, the path in mono and refresh on its right.
        Rectangle {
            id: addressPill
            Layout.fillWidth: true
            // A 36 px pill with 28 px chips inside it, 4 px from its edge.
            implicitHeight: Theme.controlHeight
            radius: Theme.corner(height)
            color: Theme.surfaceSunken
            border.width: Theme.hairline
            border.color: pathField.activeFocus ? Theme.accent : Theme.strokeControl
            Behavior on border.color { ColorAnimation { duration: Theme.fast } }
            FocusRing {
                visible: pathField.keyboardFocus
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.space1
                anchors.rightMargin: Theme.space1
                spacing: Theme.space1

                StyledToolButton {
                    iconName: "arrow-up"
                    chip: true
                    onClicked: app.ftpUp()
                    enabled: !app.ftpBusy
                    Accessible.name: qsTr("Up one folder")
                    ToolTip.visible: hovered
                    ToolTip.delay: Theme.tooltipDelay
                    ToolTip.text: qsTr("Up one folder")
                }
                Rectangle {
                    implicitWidth: Theme.hairline
                    implicitHeight: Theme.iconNav
                    color: Theme.divider
                }
                StyledField {
                    id: pathField
                    Layout.fillWidth: true
                    implicitHeight: Theme.chipHeight
                    leftPadding: Theme.space2
                    rightPadding: Theme.space2
                    text: app.ftpPath
                    mono: true
                    // The pill is its frame.
                    background: Item { }
                    Accessible.name: qsTr("Folder on the console")
                    onAccepted: app.ftpNavigate(text)
                }
                // A short pane: the pinned folders, behind their pin.
                StyledToolButton {
                    id: pinsButton
                    visible: root.tight
                    iconName: "pin"
                    chip: true
                    active: root.pinnedHere
                    Accessible.name: qsTr("Pinned")
                    ToolTip.visible: hovered && !pinsMenu.visible
                    ToolTip.delay: Theme.tooltipDelay
                    ToolTip.text: qsTr("Pinned")
                    onClicked: pinsMenu.popup(pinsButton, pinsButton.width - pinsMenu.width, pinsButton.height + Theme.space1)
                }
                // While the folder is being read, its icon turns: the rows
                // stay where they are, with nothing over them.
                StyledToolButton {
                    iconName: "refresh"
                    chip: true
                    spinning: app.ftpBusy
                    onClicked: app.ftpRefresh()
                    enabled: !app.ftpBusy
                    Accessible.name: qsTr("Refresh")
                    ToolTip.visible: hovered
                    ToolTip.delay: Theme.tooltipDelay
                    ToolTip.text: qsTr("Refresh (F5)")
                }
                // The console's FTP server itself: only with Advanced mode on.
                StyledToolButton {
                    id: serverButton
                    visible: app.ftpAdvancedMode
                    iconName: "server"
                    chip: true
                    Accessible.name: qsTr("The console's FTP server")
                    ToolTip.visible: hovered
                    ToolTip.delay: Theme.tooltipDelay
                    ToolTip.text: qsTr("The console's FTP server")
                    onClicked: serverMenu.popup(serverButton, 0, serverButton.height + Theme.space1)
                }
            }
        }

        // Pinned folders, as chips under their label that wrap inside the
        // pane (a long path is cut in the middle, whole in its tooltip): a
        // click opens one (the folder open is on the selection fill), its ✕
        // unpins it; the last chip pins the folder that is open.
        Eyebrow {
            text: qsTr("Pinned")
            visible: app.ftpShortcuts.length > 0 && !root.tight
        }
        Flow {
            id: pins
            Layout.fillWidth: true
            visible: !root.tight
            spacing: Theme.space2
            Repeater {
                model: app.ftpShortcuts
                delegate: Rectangle {
                    id: tag
                    required property string modelData
                    readonly property bool here: root.samePath(modelData, app.ftpPath)
                    readonly property real need: Theme.space3 + Theme.iconInline + Theme.space1
                                                 + Math.ceil(tagName.implicitWidth) + Theme.space1 + Theme.space5 + Theme.space1
                    width: Math.min(need, pins.width)
                    height: Theme.chipHeight
                    radius: Theme.corner(height)
                    color: here ? Theme.selectionFill : tagHover.hovered ? Theme.hoverFill : Theme.buttonSecondaryFill
                    border.width: Theme.hairline
                    border.color: here ? Theme.selectionEdge : Theme.strokeSubtle
                    Behavior on color { ColorAnimation { duration: Theme.fast } }
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData
                    Accessible.onPressAction: app.ftpNavigate(tag.modelData)
                    // In the Tab order: Enter or Space opens it, Delete unpins it.
                    activeFocusOnTab: true
                    Keys.onReturnPressed: app.ftpNavigate(tag.modelData)
                    Keys.onEnterPressed: app.ftpNavigate(tag.modelData)
                    Keys.onSpacePressed: app.ftpNavigate(tag.modelData)
                    Keys.onDeletePressed: app.unpinFtpFolder(tag.modelData)

                    HoverHandler { id: tagHover; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: app.ftpNavigate(tag.modelData) }
                    FocusRing { visible: tag.activeFocus }

                    Icon {
                        id: tagIcon
                        x: Theme.space3
                        anchors.verticalCenter: parent.verticalCenter
                        name: tag.modelData.indexOf("/mnt/") === 0 ? "hard-drive" : "folder"
                        size: Theme.iconInline
                        color: tag.here ? Theme.accentText : Theme.textSecondary
                    }
                    ElideText {
                        id: tagName
                        anchors.left: tagIcon.right
                        anchors.leftMargin: Theme.space1
                        anchors.right: unpin.left
                        anchors.rightMargin: Theme.space1
                        anchors.verticalCenter: parent.verticalCenter
                        text: tag.modelData
                        elide: Text.ElideMiddle
                        color: tag.here ? Theme.selectionText : Theme.textPrimary
                        font: Theme.typeMonoSmall
                    }
                    // Unpin: a small round ✕, clearer once the chip is under the mouse.
                    Rectangle {
                        id: unpin
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.space1
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.space5
                        height: Theme.space5
                        radius: Theme.corner(width)
                        color: unpinHover.hovered ? Theme.errorFill : "transparent"
                        opacity: tagHover.hovered || tag.activeFocus ? 1.0 : 0.6
                        Behavior on opacity { NumberAnimation { duration: Theme.fast } }
                        Icon {
                            anchors.centerIn: parent
                            name: "close"
                            size: Theme.iconInline
                            color: unpinHover.hovered ? Theme.errorText : Theme.textSecondary
                        }
                        Accessible.role: Accessible.Button
                        Accessible.name: qsTr("Remove from the top")
                        Accessible.onPressAction: app.unpinFtpFolder(tag.modelData)
                        HoverHandler { id: unpinHover; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: app.unpinFtpFolder(tag.modelData) }
                        // With the keys: Delete on the focused chip.
                        ToolTip.visible: unpinHover.hovered || tag.activeFocus
                        ToolTip.delay: Theme.tooltipDelay
                        ToolTip.text: tag.activeFocus ? qsTr("Remove from the top (Delete)") : qsTr("Remove from the top")
                    }
                }
            }
            StyledButton {
                chip: true
                subtle: true
                iconName: "pin"
                text: qsTr("Pin this folder")
                maximumWidth: pins.width
                visible: app.ftpPath.length > 0 && !root.pinnedHere
                onClicked: app.pinFtpFolder(app.ftpPath)
            }
        }

        // Narrowing the folder to the names that hold some text (Ctrl+F),
        // and the order of the rows — folders always first.
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space2
            visible: app.files.total > 0 || filterField.text.length > 0
            StyledField {
                id: filterField
                Layout.fillWidth: true
                search: true
                placeholderText: qsTr("Filter this folder")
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
                id: sortButton
                iconName: "arrow-up-down"
                readonly property string keyName: app.files.sortKey === "size" ? qsTr("size")
                                                : app.files.sortKey === "date" ? qsTr("date") : qsTr("name")
                Accessible.name: qsTr("Order")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: app.files.sortAscending ? qsTr("By %1, ascending").arg(keyName)
                                                      : qsTr("By %1, descending").arg(keyName)
                onClicked: sortMenu.popup(sortButton, sortButton.width - sortMenu.width, sortButton.height + Theme.space1)
            }
        }

        // The folder's contents: a well one step below the pane.
        Plate {
            Layout.fillWidth: true
            Layout.fillHeight: true
            sunken: true

            ListView {
                id: files
                anchors.fill: parent
                anchors.margins: Theme.space1
                clip: true
                model: app.files
                ScrollBar.vertical: ThemedScrollBar { }
                // Reached by Tab or a click, not held from the start: the
                // pane may be hidden, and a dialog closing must not hand it the keys.
                activeFocusOnTab: true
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
                    height: Theme.rowHeight
                    // The current row holds the keys: without this, being a
                    // button, it would take Space for itself.
                    Keys.onPressed: (event) => root.listKey(event)
                    opacity: deleting ? Theme.disabledOpacity : 1.0
                    Behavior on opacity { NumberAnimation { duration: Theme.fast } }
                    // The Basic style pads 12px all round, which in a 34px row
                    // squeezes the content into a sliver and leaves it off the
                    // lit box. The row sets its own.
                    topPadding: 0
                    bottomPadding: 0
                    leftPadding: Theme.space2
                    rightPadding: Theme.space1

                    // Under the mouse the hover wash; picked, the selection
                    // fill and its bar; the keyboard's row, the focus ring
                    // inside it; an upload draws its progress along the bottom.
                    background: Rectangle {
                        radius: Theme.radiusRow
                        // The keyboard's row: a ring while the list has the keys.
                        readonly property bool keyed: row.ListView.isCurrentItem && files.activeFocus
                        color: row.picked ? Theme.selectionFill : row.hovered ? Theme.hoverFill : "transparent"
                        Behavior on color { ColorAnimation { duration: Theme.fast } }
                        Rectangle {
                            visible: row.picked
                            x: 0
                            y: Theme.space2
                            width: Theme.markWidth
                            height: parent.height - 2 * Theme.space2
                            radius: Theme.corner(width)
                            color: Theme.selectionEdge
                        }
                        Rectangle {
                            visible: parent.keyed
                            anchors.fill: parent
                            radius: parent.radius
                            color: "transparent"
                            border.width: Theme.focusWidth
                            border.color: Theme.focusRing
                        }
                        Rectangle {
                            visible: row.arriving
                            anchors.left: parent.left
                            anchors.bottom: parent.bottom
                            anchors.leftMargin: Theme.space2
                            anchors.bottomMargin: Theme.hairline
                            height: 2
                            radius: Theme.corner(height)
                            width: Math.round((parent.width - 2 * Theme.space2)
                                              * Math.max(0, Math.min(1, (row.upload ? row.upload.percent : 0) / 100)))
                            color: Theme.progressFill
                            Behavior on width { NumberAnimation { duration: Theme.normal } }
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
                        spacing: Theme.space2

                        Item {
                            Layout.fillWidth: true
                            Layout.fillHeight: true

                            RowLayout {
                                anchors.fill: parent
                                spacing: Theme.space2
                                // The kind of thing as its icon. Under the
                                // mouse, and on every row while some are
                                // picked, it turns into the round mark that
                                // picks the row (a click on it picks; see dragArea).
                                Item {
                                    id: kindTile
                                    readonly property bool marking: root.picking || row.hovered
                                    implicitWidth: Theme.space6
                                    implicitHeight: Theme.space6
                                    Icon {
                                        anchors.centerIn: parent
                                        opacity: kindTile.marking ? 0 : 1
                                        Behavior on opacity { NumberAnimation { duration: Theme.fast } }
                                        name: model.isDirectory ? "folder" : (row.localUrl.length > 0 ? "download" : "file")
                                        size: Theme.iconControl
                                        color: model.isDirectory ? Theme.accentText : Theme.textSecondary
                                    }
                                    Rectangle {
                                        anchors.centerIn: parent
                                        width: Theme.space5
                                        height: Theme.space5
                                        radius: Theme.corner(width)
                                        opacity: kindTile.marking ? 1 : 0
                                        Behavior on opacity { NumberAnimation { duration: Theme.fast } }
                                        color: row.picked ? Theme.accent : "transparent"
                                        border.width: Theme.focusWidth
                                        border.color: row.picked ? Theme.accent : Theme.strokeControl
                                        Icon {
                                            anchors.centerIn: parent
                                            visible: row.picked
                                            name: "check"
                                            size: Theme.iconInline
                                            color: Theme.onAccent
                                        }
                                    }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: Theme.space1
                                        ElideText {
                                            Layout.fillWidth: true
                                            text: model.name
                                            font: Theme.marks ? Theme.typeMono : model.isDirectory ? Theme.typeBodyStrong : Theme.typeBody
                                            elide: Text.ElideMiddle
                                        }
                                        // A symbolic link: where it leads is elsewhere.
                                        Icon {
                                            visible: model.isLink
                                            name: "link"
                                            size: Theme.iconInline
                                            color: Theme.textSecondary
                                        }
                                    }
                                    // Its size and when it last changed, as the console
                                    // says (its own clock), read into one form:
                                    // "2026-11-17 22:13".
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        visible: text.length > 0
                                        text: [model.isDirectory ? "" : model.sizeText,
                                               root.narrow ? (model.modified || "").split(" ")[0] : model.modified || ""]
                                              .filter(function (part) { return part.length > 0 }).join(" · ")
                                        color: Theme.textSecondary
                                        font: Theme.typeMonoSmall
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
                                    anchors.margins: -Theme.space1
                                    radius: Theme.radiusRow
                                    visible: parent.containsDrag
                                    color: Theme.selectionFill
                                    border.width: Theme.hairline
                                    border.color: Theme.selectionEdge
                                }
                            }
                        }

                        Text {
                            textFormat: Text.PlainText
                            visible: text.length > 0
                            text: row.deleting ? qsTr("deleting…")
                                : row.preparing ? qsTr("getting it…")
                                : row.arriving ? (row.upload.sending ? Math.floor(row.upload.percent) + "%" : qsTr("waiting"))
                                : ""
                            color: row.deleting ? Theme.errorText
                                 : row.preparing || row.arriving ? Theme.accentText : Theme.textSecondary
                            font: Theme.typeMonoSmall
                        }
                        StyledToolButton {
                            iconName: "more"
                            chip: true
                            enabled: !row.deleting
                            Accessible.name: qsTr("More")
                            ToolTip.visible: hovered
                            ToolTip.delay: Theme.tooltipDelay
                            ToolTip.text: qsTr("More")
                            onClicked: rowMenu.popupFor(model.path, model.name, model.isDirectory, model.size, model.sizeText, row)
                        }
                        // Deleting: the row's own wheel, where its bin was.
                        Item {
                            implicitWidth: Theme.chipHeight
                            implicitHeight: Theme.chipHeight
                            Spinner {
                                anchors.centerIn: parent
                                visible: row.deleting
                                size: Theme.iconInline
                                color: Theme.errorText
                            }
                            StyledToolButton {
                                anchors.fill: parent
                                visible: !row.deleting
                                iconName: "trash"
                                chip: true
                                danger: true
                                Accessible.name: qsTr("Delete on the console")
                                ToolTip.visible: hovered
                                ToolTip.delay: Theme.tooltipDelay
                                ToolTip.text: qsTr("Delete on the console")
                                onClicked: confirmDelete.openRows([{ path: model.path, name: model.name,
                                                                     isDirectory: model.isDirectory }])
                            }
                        }
                    }
                }

                // Nothing here: an empty folder, one quiet line — or, when the
                // folder could not be opened, why, and a way to try again.
                // The two are never the same message.
                StateRoom {
                    id: folderState
                    readonly property bool failed: app.ftpListError.length > 0
                    anchors.fill: parent
                    visible: files.count === 0 && !app.ftpBusy && !root.ftpChecking
                    kind: failed ? "error" : "empty"
                    iconName: failed ? "" : "folder-open"
                    title: failed ? qsTr("This folder could not be opened.")
                         : app.files.total > 0 ? qsTr("Nothing here has “%1” in its name.").arg(app.files.filter)
                         : qsTr("This folder is empty.")
                    details: failed ? app.ftpListError : ""
                    StyledButton {
                        visible: folderState.failed
                        text: qsTr("Try again")
                        iconName: "refresh"
                        onClicked: app.ftpRefresh()
                    }
                }

                Column {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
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

        }

        // What the folder holds, and the room left on its disk when the
        // console's server says.
        ElideText {
            Layout.fillWidth: true
            readonly property var space: app.ftpSpace
            // One line under the list: in a short pane, the download's while there is one.
            visible: files.count > 0 && !(root.tight && app.downloadActive)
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
            font: Theme.typeMonoSmall
        }

        // A move between two disks of the console (through this PC), or a
        // file brought here to be dragged out: one at a time, here.
        // Downloads go to the queue.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.maximumHeight: implicitHeight
            spacing: Theme.space1
            visible: app.downloadActive

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2

                ElideText {
                    Layout.maximumWidth: Theme.inspectorWidth / 3
                    text: app.downloadCopying ? qsTr("Copying %1").arg(app.downloadName)
                        : app.downloadMoving ? qsTr("Moving %1").arg(app.downloadName)
                        : qsTr("Downloading %1").arg(app.downloadName)
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                    elide: Text.ElideMiddle
                }
                ProgressTrack {
                    Layout.fillWidth: true
                    value: app.downloadProgress
                    valueText: qsTr("%1%").arg(Math.round(app.downloadProgress * 100))
                }
                StyledToolButton {
                    iconName: "close"
                    chip: true
                    Accessible.name: qsTr("Cancel")
                    ToolTip.visible: hovered
                    ToolTip.delay: Theme.tooltipDelay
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
                    spacing: Theme.space1
                    Repeater {
                        // Their number, not the list: told five times a second, that would scroll back each time.
                        model: app.downloadFiles.length
                        FileProgressLine { file: app.downloadFiles[index] || { name: "", percent: 0 } }
                    }
                }
            }
        }

        // What can be done with the rows picked, all at once: a bar of the
        // overlay surface in place of the new folder's field, so the rows
        // never move under the mouse.
        Plate {
            Layout.fillWidth: true
            visible: root.picking
            level: "overlay"
            implicitHeight: Theme.controlHeight
            radius: Theme.corner(height)
            Accessible.role: Accessible.ToolBar
            Accessible.name: qsTr("%n selected", "", root.pickedCount)

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.space4
                anchors.rightMargin: Theme.space1
                spacing: 0

                ElideText {
                    Layout.fillWidth: true
                    text: root.narrow ? root.pickedCount : qsTr("%n selected", "", root.pickedCount)
                    font: Theme.typeLabel
                }
                PickedButton {
                    readonly property bool all: root.pickedCount === app.files.count
                    // The box says what is picked: all of them, or some.
                    iconName: all ? "square-check" : "square-minus"
                    hint: all ? qsTr("Clear the selection") : qsTr("Select all")
                    onClicked: all ? root.clearPicks() : root.pickAll()
                }
                PickedButton {
                    iconName: "download"
                    hint: qsTr("Download to the desktop")
                    onClicked: {
                        root.download(root.pickedRows(), "")
                        root.clearPicks()
                    }
                }
                PickedButton {
                    iconName: "folder-open"
                    hint: qsTr("Move to…")
                    onClicked: {
                        var paths = root.pickedRows().map(function (row) { return row.path })
                        folderPicker.openForMany(paths, qsTr("%n item(s)", "", paths.length), app.ftpPath, false)
                    }
                }
                PickedButton {
                    iconName: "copy"
                    hint: qsTr("Copy to…")
                    onClicked: {
                        var paths = root.pickedRows().map(function (row) { return row.path })
                        folderPicker.openForMany(paths, qsTr("%n item(s)", "", paths.length), app.ftpPath, true)
                    }
                }
                PickedButton {
                    iconName: "trash"
                    danger: true
                    hint: qsTr("Delete on the console")
                    onClicked: confirmDelete.openRows(root.pickedRows())
                }
                PickedButton {
                    id: pickedMore
                    iconName: "more"
                    hint: qsTr("More")
                    onClicked: pickedMenu.popup(pickedMore, pickedMore.width - pickedMenu.width,
                                                -pickedMenu.implicitHeight - Theme.space1)
                }
                PickedButton {
                    iconName: "close"
                    hint: qsTr("Clear the selection")
                    onClicked: root.clearPicks()
                }
            }
        }

        // A new folder: its name and Create, inside the pane's padding.
        RowLayout {
            Layout.fillWidth: true
            visible: !root.picking
            spacing: Theme.space2
            StyledField {
                id: newFolderName
                Layout.fillWidth: true
                placeholderText: qsTr("New folder name")
                Accessible.name: qsTr("New folder name")
                onAccepted: if (text.trim().length > 0 && !app.ftpBusy) create()
                function create() {
                    app.ftpMakeDirectory(text.trim())
                    text = ""
                }
            }
            StyledButton {
                iconName: "folder-plus"
                text: qsTr("Create")
                enabled: newFolderName.text.trim().length > 0 && !app.ftpBusy
                onClicked: newFolderName.create()
            }
        }
    }

    // The picked rows' small round buttons, named by their tooltip.
    component PickedButton: StyledToolButton {
        property string hint: ""
        chip: true
        Accessible.name: hint
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tooltipDelay
        ToolTip.text: hint
    }

    // A menu's divider, inset from its edges.
    component MenuRule: MenuSeparator {
        topPadding: Theme.space1
        bottomPadding: Theme.space1
        leftPadding: Theme.space3
        rightPadding: Theme.space3
        contentItem: Rectangle { implicitHeight: Theme.hairline; color: Theme.divider }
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
        property string address: "" // the console it is on

        function popupFor(path, name, isDirectory, size, sizeText, rowItem) {
            targetPath = path
            targetName = name
            targetIsDirectory = isDirectory
            targetSize = size
            targetSizeText = sizeText
            targetRow = rowItem
            address = app.consoleAddress
            popup()
        }
        function targetRows() {
            return [{ path: targetPath, name: targetName, isDirectory: targetIsDirectory, size: targetSize }]
        }

        topPadding: Theme.space2
        bottomPadding: Theme.space2

        // Clear of the window frame (16) and inside the panes' edge (30), never flush with either.
        margins: Theme.space10
        // As wide as its widest shown item, so no item is cut (pt-PT).
        readonly property real widest: {
            var w = 0
            for (var i = 0; i < count; ++i) {
                var item = itemAt(i)
                if (item && item.visible && item.naturalWidth !== undefined)
                    w = Math.max(w, item.naturalWidth)
            }
            return w
        }

        background: ShelfTile.MenuGlass {
            implicitWidth: Math.min(Theme.listRowWidth + Theme.space12 * 3, Math.max(Theme.listRowWidth - Theme.space10 * 2, rowMenu.widest))
        }

        // The name and size on top, so there is no doubt about which file
        // the menu acts on.
        Item {
            implicitHeight: Theme.rowHeightTwoLine
            implicitWidth: rowMenu.width
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.space3
                anchors.rightMargin: Theme.space3
                spacing: Theme.space3
                Rectangle {
                    implicitWidth: Theme.space8
                    implicitHeight: Theme.space8
                    radius: Theme.radiusRow
                    color: Theme.surfaceSunken
                    Icon {
                        anchors.centerIn: parent
                        name: rowMenu.targetIsDirectory ? "folder" : "file"
                        size: Theme.iconControl
                        color: rowMenu.targetIsDirectory ? Theme.accentText : Theme.textSecondary
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    ElideText {
                        Layout.fillWidth: true
                        text: rowMenu.targetName
                        font: Theme.typeBodyStrong
                        elide: Text.ElideMiddle
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: rowMenu.targetIsDirectory ? qsTr("folder") : rowMenu.targetSizeText
                        color: Theme.textSecondary
                        font: rowMenu.targetIsDirectory ? Theme.typeCaption : Theme.typeMonoSmall
                    }
                }
            }
        }

        MenuRule { }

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

        MenuRule { }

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
            onTriggered: confirmDelete.openRows(rowMenu.targetRows(), rowMenu.address)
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

    GlassDialog {
        id: renameDialog
        property string targetPath: ""
        size: "small"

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

        eyebrow: qsTr("Console files")
        title: qsTr("Rename")

        contentItem: StyledField {
            id: nameInput
            mono: true
            Accessible.name: qsTr("Rename")
            onAccepted: renameDialog.confirm()
        }

        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Cancel")
                onClicked: renameDialog.close()
            }
            StyledButton {
                text: qsTr("Rename")
                primary: true
                enabled: nameInput.text.trim().length > 0
                onClicked: renameDialog.confirm()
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
    GlassDialog {
        id: confirmDelete
        warns: true
        // [{ path, name, isDirectory }], and the console they are on
        property var targets: []
        property string address: ""
        readonly property bool single: targets.length === 1
        readonly property bool anyFolder: {
            for (var i = 0; i < targets.length; ++i)
                if (targets[i].isDirectory)
                    return true
            return false
        }
        size: "small"

        function openRows(rows, console) {
            if (rows.length === 0)
                return
            targets = rows
            address = console || app.consoleAddress
            visible = true
        }

        eyebrow: qsTr("Console files")
        title: !confirmDelete.single ? qsTr("Delete %n item(s) on the console?", "", confirmDelete.targets.length)
             : confirmDelete.anyFolder ? qsTr("Delete the folder on the console?") : qsTr("Delete on the console?")

        contentItem: RowLayout {
            spacing: Theme.space4

            // The trash can on a disc of the error tone: what is about to happen.
            Rectangle {
                Layout.alignment: Qt.AlignTop
                implicitWidth: Theme.space10
                implicitHeight: Theme.space10
                radius: Theme.corner(width)
                color: Theme.errorFill
                Icon {
                    anchors.centerIn: parent
                    name: "trash"
                    size: Theme.iconNav
                    color: Theme.error
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignTop
                spacing: Theme.space1
                // One name, whole; or the first few, a line each.
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    visible: confirmDelete.single
                    text: confirmDelete.single ? confirmDelete.targets[0].name : ""
                    color: Theme.textPrimary
                    font: Theme.marks ? Theme.typeMono : Theme.typeBodyStrong
                    wrapMode: Text.WrapAnywhere
                }
                Repeater {
                    model: confirmDelete.single ? [] : confirmDelete.targets.slice(0, 4)
                    ElideText {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.name
                        font: Theme.marks ? Theme.typeMono : Theme.typeBodyStrong
                        elide: Text.ElideMiddle
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    visible: confirmDelete.targets.length > 4
                    text: qsTr("and %n more", "", confirmDelete.targets.length - 4)
                    color: Theme.textPrimary
                    font: Theme.typeBodyStrong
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
                    font: Theme.typeBody
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineBody
                    wrapMode: Text.WordWrap
                }
            }
        }

        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Cancel")
                onClicked: confirmDelete.close()
            }
            StyledButton {
                text: qsTr("Delete")
                iconName: "trash"
                danger: true
                solid: true
                onClicked: {
                    app.ftpDeleteMany(confirmDelete.targets, confirmDelete.address)
                    if (!confirmDelete.single)
                        root.clearPicks()
                    confirmDelete.close()
                }
            }
        }
    }

    // The pinned folders of a short pane: each opens; the last pins the
    // folder that is open, or takes it off.
    Menu {
        id: pinsMenu
        topPadding: Theme.space2
        bottomPadding: Theme.space2
        margins: Theme.space3
        background: ShelfTile.MenuGlass { implicitWidth: Theme.listRowWidth - Theme.space10 * 2 }
        Instantiator {
            model: app.ftpShortcuts
            delegate: StyledMenuItem {
                required property string modelData
                text: modelData
                iconName: root.samePath(modelData, app.ftpPath) ? "check"
                        : modelData.indexOf("/mnt/") === 0 ? "hard-drive" : "folder"
                onTriggered: app.ftpNavigate(modelData)
            }
            onObjectAdded: (index, object) => pinsMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => pinsMenu.removeItem(object)
        }
        MenuRule {
            visible: app.ftpShortcuts.length > 0
            height: visible ? implicitHeight : 0
        }
        StyledMenuItem {
            text: root.pinnedHere ? qsTr("Remove from the top") : qsTr("Pin this folder")
            iconName: root.pinnedHere ? "pin-off" : "pin"
            enabled: app.ftpPath.length > 0
            onTriggered: {
                if (!root.pinnedHere) {
                    app.pinFtpFolder(app.ftpPath)
                    return
                }
                // As it was pinned: with or without the trailing slash.
                for (var i = 0; i < app.ftpShortcuts.length; ++i)
                    if (root.samePath(app.ftpShortcuts[i], app.ftpPath)) {
                        app.unpinFtpFolder(app.ftpShortcuts[i])
                        return
                    }
            }
        }
    }

    // The order of the rows: name, size or date; the same one again turns it round.
    Menu {
        id: sortMenu
        topPadding: Theme.space2
        bottomPadding: Theme.space2
        margins: Theme.space3
        // The keys go back to the list, on the same row.
        onClosed: files.forceActiveFocus()
        background: ShelfTile.MenuGlass { implicitWidth: Theme.fieldNameWidth }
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
        topPadding: Theme.space2
        bottomPadding: Theme.space2
        margins: Theme.space3
        background: ShelfTile.MenuGlass { implicitWidth: Theme.fieldNameWidth + Theme.space10 }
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
        topPadding: Theme.space2
        bottomPadding: Theme.space2
        margins: Theme.space3
        background: ShelfTile.MenuGlass { implicitWidth: Theme.listRowWidth - Theme.space10 * 2 }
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
    GlassDialog {
        id: serverConfirm
        warns: true
        property string command: ""
        function ask(name) {
            command = name
            open()
        }
        size: "small"
        eyebrow: qsTr("The console's FTP server")
        title: serverConfirm.command === "KILL" ? qsTr("Stop the FTP server?") : qsTr("Make /system writable?")
        contentItem: Text {
            textFormat: Text.PlainText
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            text: serverConfirm.command === "KILL"
                  ? qsTr("ftpsrv stops itself: FTP is gone until the payload is loaded again on the console.")
                  : qsTr("ftpsrv remounts /system and /system_ex with writing allowed until the console restarts. "
                         + "A wrong change there can stop the console from starting: only for those who know what "
                         + "they change.")
        }
        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Cancel")
                onClicked: serverConfirm.close()
            }
            StyledButton {
                text: serverConfirm.command === "KILL" ? qsTr("Stop it") : qsTr("Make it writable")
                danger: true
                solid: true
                onClicked: {
                    app.ftpServerCommand(serverConfirm.command)
                    serverConfirm.close()
                }
            }
        }
    }

    // Permissions (SITE CHMOD): a mode in three digits, with the usual ones
    // a click away, and — for folders — everything inside them too.
    GlassDialog {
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
        size: "small"
        eyebrow: qsTr("Console files")
        title: qsTr("Permissions")
        contentItem: ColumnLayout {
            spacing: Theme.space3
            ElideText {
                Layout.fillWidth: true
                text: (permissionsDialog.targets.length === 1 ? permissionsDialog.targets[0].name
                                                              : qsTr("%n item(s)", "", permissionsDialog.targets.length))
                      + (permissionsDialog.current.length > 0 ? "  ·  " + permissionsDialog.current : "")
                font: Theme.typeMono
                elide: Text.ElideMiddle
            }
            Flow {
                Layout.fillWidth: true
                spacing: Theme.space2
                Repeater {
                    model: [{ mode: "755", hint: qsTr("everyone reads, the owner writes") },
                            { mode: "777", hint: qsTr("everyone reads and writes") },
                            { mode: "644", hint: qsTr("files: everyone reads, the owner writes") }]
                    delegate: StyledButton {
                        required property var modelData
                        chip: true
                        text: modelData.mode
                        chosen: modeField.text.trim() === modelData.mode
                        ToolTip.visible: hovered
                        ToolTip.delay: Theme.tooltipDelay
                        ToolTip.text: modelData.hint
                        onClicked: modeField.text = modelData.mode
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space3
                StyledField {
                    id: modeField
                    Layout.preferredWidth: Theme.space12 * 2
                    mono: true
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
                    font: Theme.typeMono
                }
            }
            StyledCheck {
                id: insideBox
                visible: permissionsDialog.anyFolder
                text: qsTr("Also everything inside the folders")
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeCaption
                text: qsTr("Sent as SITE CHMOD. Not every console's FTP server takes it; when one does not, nothing "
                           + "changes and the app says so.")
            }
        }
        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Cancel")
                onClicked: permissionsDialog.close()
            }
            StyledButton {
                id: applyButton
                text: qsTr("Apply")
                primary: true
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

    // A small text file of the console, to read and change in place.
    GlassDialog {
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
                    toast.show(qsTr("Could not open it: %1").arg(error), true)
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
        size: "large"
        height: Math.min(Theme.dialogMaxHeight, parent ? parent.height - 2 * Theme.space6 : Theme.dialogMaxHeight)
        // With changes not saved, a stray Esc or click outside does not
        // throw them away: only Cancel or the close button do.
        closePolicy: textArea.text !== original ? Popup.NoAutoClose : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)
        eyebrow: qsTr("Console files")
        title: textEditor.path
        contentItem: Item {
            ScrollView {
                anchors.fill: parent
                enabled: !textEditor.loading
                TextArea {
                    id: textArea
                    // Never read as HTML: an .xml or .html file stays as it is.
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.NoWrap
                    selectByMouse: true
                    color: Theme.textPrimary
                    selectionColor: Theme.selectionFill
                    selectedTextColor: Theme.selectionText
                    font: Theme.typeMono
                    placeholderText: textEditor.loading ? qsTr("Reading it from the console…") : ""
                    // Solid enough that nothing behind the dialog shows
                    // through the text.
                    background: Rectangle {
                        color: Theme.surfaceSunken
                        border.width: textArea.activeFocus ? 2 * Theme.hairline : Theme.hairline
                        border.color: textArea.activeFocus ? Theme.accent : Theme.strokeControl
                        radius: Theme.radiusRow
                    }
                }
            }
        }
        footer: GlassDialog.Footer {
            leading: ElideText {
                text: textEditor.saving ? qsTr("Saving on the console…")
                    : textArea.text !== textEditor.original ? qsTr("Changed — saving puts it on the console.") : ""
                color: Theme.textSecondary
                font: Theme.typeCaption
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
