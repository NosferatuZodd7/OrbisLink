// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A folder of the console, picked like in a file explorer: quick access on
// the left, the folder tree on the right (each folder is listed when it is
// opened), the chosen path below, and a new folder made on the spot.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

GlassDialog {
    id: picker

    // Moving, or copying (the same tree; a copy may go into its own folder,
    // where it gets a new name).
    property bool copying: false
    // What is being moved: it and what is inside it cannot be the destination.
    property string movingPath: ""
    property string movingName: ""
    // Several at once (all from one folder): each of them is left out too.
    property var movingPaths: []
    property string selected: "/"
    // A path to open the tree down to, as its folders get listed.
    property string revealing: ""

    signal chosen(string path)

    function norm(p) {
        if (!p)
            return "/"
        p = p.replace(/\/+$/, "")
        return p.length > 0 ? p : "/"
    }
    function childPath(parent, name) { return parent === "/" ? "/" + name : parent + "/" + name }
    function parentOf(p) {
        p = norm(p)
        var cut = p.lastIndexOf("/")
        return cut <= 0 ? "/" : p.substring(0, cut)
    }
    function excluded(p) {
        var all = movingPaths.length > 0 ? movingPaths : [movingPath]
        for (var i = 0; i < all.length; ++i) {
            var m = norm(all[i])
            if (all[i].length > 0 && (p === m || p.indexOf(m + "/") === 0))
                return true
        }
        return false
    }
    readonly property bool canMove: !excluded(norm(selected)) && (copying || norm(selected) !== parentOf(movingPath))

    function indexOf(path) {
        for (var i = 0; i < rows.count; ++i)
            if (rows.get(i).path === path)
                return i
        return -1
    }
    function expand(i) {
        var r = rows.get(i)
        if (r.expanded)
            return
        rows.setProperty(i, "expanded", true)
        rows.setProperty(i, "loading", true)
        app.ftpListFolders(r.path)
    }
    function removeChildren(i) {
        var depth = rows.get(i).depth
        while (i + 1 < rows.count && rows.get(i + 1).depth > depth)
            rows.remove(i + 1)
    }
    function toggle(i) {
        if (rows.get(i).expanded) {
            removeChildren(i)
            rows.setProperty(i, "expanded", false)
        } else
            expand(i)
    }
    // Opens the tree folder by folder down to `revealing`.
    function continueReveal() {
        if (revealing.length === 0)
            return
        var parts = revealing.split("/").filter(function (s) { return s.length > 0 })
        var current = "/"
        for (var k = 0; k < parts.length; ++k) {
            var next = childPath(current, parts[k])
            if (indexOf(next) < 0) {
                var at = indexOf(current)
                if (at < 0)
                    return
                if (!rows.get(at).expanded)
                    expand(at)
                else if (!rows.get(at).loading)
                    revealing = "" // not there: stop at the closest folder
                return
            }
            current = next
        }
        revealing = ""
        var target = indexOf(current)
        if (target >= 0)
            tree.positionViewAtIndex(target, ListView.Contain)
    }
    function reveal(path) {
        selected = norm(path)
        revealing = selected
        continueReveal()
    }

    function openFor(path, name, startFolder, copy) {
        copying = copy === true
        movingPaths = []
        movingPath = path
        movingName = name
        rows.clear()
        rows.append({ path: "/", name: qsTr("Console"), depth: 0, expanded: false, loading: false,
                      empty: false, error: "" })
        open()
        expand(0)
        reveal(startFolder)
    }

    // Several paths; `label` names them in the title ("3 items").
    function openForMany(paths, label, startFolder, copy) {
        openFor(paths.length > 0 ? paths[0] : "", label, startFolder, copy)
        movingPaths = paths
    }

    ListModel { id: rows }

    Connections {
        target: app
        function onFtpFoldersListed(path, folders, error) {
            var i = picker.indexOf(picker.norm(path))
            if (i < 0 || !rows.get(i).expanded)
                return
            picker.removeChildren(i)
            rows.setProperty(i, "loading", false)
            rows.setProperty(i, "error", error)
            rows.setProperty(i, "empty", error.length === 0 && folders.length === 0)
            var sorted = folders.slice().sort(function (a, b) {
                return a.toLowerCase() < b.toLowerCase() ? -1 : a.toLowerCase() > b.toLowerCase() ? 1 : 0
            })
            var parent = rows.get(i)
            for (var k = 0; k < sorted.length; ++k)
                rows.insert(i + 1 + k, { path: picker.childPath(parent.path, sorted[k]), name: sorted[k],
                                         depth: parent.depth + 1, expanded: false, loading: false,
                                         empty: false, error: "" })
            picker.continueReveal()
        }
        function onFtpFolderCreated(path, error) {
            if (!picker.visible)
                return
            if (error.length > 0) {
                newFolderError.text = error
                return
            }
            newFolderPopup.close()
            // List the parent again and land on the new folder.
            var i = picker.indexOf(picker.parentOf(path))
            if (i >= 0) {
                picker.removeChildren(i)
                rows.setProperty(i, "expanded", false)
            }
            picker.reveal(path)
        }
    }

    size: "large"
    height: Math.min(Theme.dialogMaxHeight, parent ? parent.height - 2 * Theme.space6 : Theme.dialogMaxHeight)
    eyebrow: qsTr("Console files")
    title: picker.copying ? qsTr("Copy to…") : qsTr("Move to…")

    contentItem: ColumnLayout {
        spacing: Theme.space3

        ElideText {
            Layout.fillWidth: true
            text: qsTr("Where should %1 go?").arg(picker.movingName)
            color: Theme.textSecondary
            elide: Text.ElideMiddle
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: Theme.space4

            // ── quick access
            ColumnLayout {
                Layout.fillWidth: false
                Layout.preferredWidth: Theme.sideNavWidth - Theme.space8
                Layout.maximumWidth: Theme.sideNavWidth - Theme.space8
                Layout.fillHeight: true
                // Rows back to back, as in the tree, so the two columns' rows line up.
                spacing: 0
                Eyebrow {
                    id: quickLabel
                    text: qsTr("Quick access")
                    Layout.bottomMargin: Theme.space2
                }
                Repeater {
                    model: picker.visible ? app.ftpShortcuts : []
                    ItemDelegate {
                        id: shortcut
                        required property string modelData
                        readonly property string target: picker.norm(modelData)
                        readonly property bool chosen: picker.norm(picker.selected) === target
                        Layout.fillWidth: true
                        implicitHeight: Theme.rowHeight
                        padding: 0
                        leftPadding: Theme.space3
                        rightPadding: Theme.space2
                        background: Rectangle {
                            radius: Theme.radiusRow
                            color: shortcut.chosen ? Theme.selectionFill : shortcut.hovered ? Theme.hoverFill : "transparent"
                            Rectangle {
                                visible: shortcut.chosen
                                x: 0
                                y: Theme.space2
                                width: Theme.markWidth
                                height: parent.height - 2 * Theme.space2
                                radius: Theme.corner(width)
                                color: Theme.selectionEdge
                            }
                            FocusRing {
                                visible: shortcut.visualFocus
                                radius: Theme.around(Theme.radiusRow, gap)
                            }
                        }
                        contentItem: RowLayout {
                            spacing: Theme.space2
                            Icon {
                                name: shortcut.modelData.indexOf("/mnt/") === 0 ? "hard-drive" : "folder"
                                size: Theme.iconControl
                                color: shortcut.chosen ? Theme.accentText : Theme.textSecondary
                            }
                            ElideText {
                                Layout.fillWidth: true
                                text: shortcut.modelData
                                color: shortcut.chosen ? Theme.selectionText : Theme.textPrimary
                                font: Theme.typeMonoSmall
                            }
                        }
                        onClicked: picker.reveal(target)
                    }
                }
                Item { Layout.fillHeight: true }
            }

            // ── the tree, in a sunken well
            Plate {
                Layout.fillWidth: true
                Layout.fillHeight: true
                // Down by the label, so its rows (inside the well's space2
                // margin) are level with the quick-access rows.
                Layout.topMargin: quickLabel.height
                sunken: true
                clip: true

                ListView {
                    id: tree
                    anchors.fill: parent
                    anchors.margins: Theme.space2
                    model: rows
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ThemedScrollBar { }

                    delegate: ItemDelegate {
                        id: node
                        required property int index
                        required property string path
                        required property string name
                        required property int depth
                        required property bool expanded
                        required property bool loading
                        required property bool empty
                        required property string error
                        readonly property bool blocked: picker.excluded(path)
                        readonly property bool current: picker.norm(picker.selected) === path
                        width: tree.width
                        implicitHeight: Theme.rowHeight
                        padding: 0
                        enabled: !blocked
                        opacity: blocked ? Theme.disabledOpacity : 1.0
                        background: Rectangle {
                            radius: Theme.radiusRow
                            color: node.current ? Theme.selectionFill : node.hovered ? Theme.hoverFill : "transparent"
                            Rectangle {
                                visible: node.current
                                x: 0
                                y: Theme.space2
                                width: Theme.markWidth
                                height: parent.height - 2 * Theme.space2
                                radius: Theme.corner(width)
                                color: Theme.selectionEdge
                            }
                            FocusRing {
                                visible: node.visualFocus
                                radius: Theme.around(Theme.radiusRow, gap)
                            }
                        }
                        contentItem: RowLayout {
                            spacing: Theme.space2
                            Item { implicitWidth: Theme.space1 + node.depth * Theme.space4 }
                            // Opens / closes; turns while the folder is listed.
                            Item {
                                implicitWidth: Theme.iconNav
                                implicitHeight: Theme.iconNav
                                // The chevron turns here; the icon's own
                                // rotation is the spinner's.
                                Item {
                                    anchors.fill: parent
                                    rotation: node.expanded && !node.loading ? 90 : 0
                                    Behavior on rotation { NumberAnimation { duration: Theme.fast } }
                                    Icon {
                                        anchors.centerIn: parent
                                        visible: !node.empty
                                        name: node.loading ? "loader" : "chevron-right"
                                        spinning: node.loading
                                        size: Theme.iconInline
                                        color: Theme.textSecondary
                                    }
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    anchors.margins: -4
                                    enabled: !node.empty
                                    onClicked: picker.toggle(node.index)
                                }
                            }
                            Icon {
                                name: node.depth === 0 ? "hard-drive" : node.expanded ? "folder-open" : "folder"
                                size: Theme.iconControl
                                color: node.current ? Theme.accentText : Theme.textSecondary
                            }
                            ElideText {
                                Layout.fillWidth: true
                                text: node.error.length > 0 ? node.name + "  —  " + node.error : node.name
                                color: node.error.length > 0 ? Theme.errorText : node.current ? Theme.selectionText : Theme.textPrimary
                                font: node.current ? Theme.typeBodyStrong : Theme.typeBody
                            }
                        }
                        onClicked: picker.selected = path
                        onDoubleClicked: picker.toggle(index)
                    }
                }
            }
        }

        // ── where it goes: the path in mono, under its label
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space2
            Eyebrow {
                text: qsTr("Destination")
            }
            Icon { name: "folder-open"; size: Theme.iconControl; color: picker.canMove ? Theme.accentText : Theme.warnText }
            ElideText {
                Layout.fillWidth: true
                text: picker.canMove ? picker.selected
                    : picker.excluded(picker.norm(picker.selected))
                      ? qsTr("%1 — a folder cannot go inside itself").arg(picker.selected)
                      : qsTr("%1 — it is already here").arg(picker.selected)
                color: picker.canMove ? Theme.textPrimary : Theme.warnText
                font: Theme.typeMono
                elide: Text.ElideMiddle
            }
        }
    }

    footer: GlassDialog.Footer {
        leading: StyledButton {
            id: newFolderButton
            text: qsTr("New folder")
            iconName: "folder-plus"
            subtle: true
            enabled: !picker.excluded(picker.norm(picker.selected))
            onClicked: {
                newFolderName.text = ""
                newFolderError.text = ""
                newFolderPopup.open()
                newFolderName.forceActiveFocus()
            }
        }
        StyledButton {
            text: qsTr("Cancel")
            onClicked: picker.close()
        }
        StyledButton {
            text: picker.copying ? qsTr("Copy here") : qsTr("Move here")
            primary: true
            enabled: picker.canMove
            onClicked: {
                picker.chosen(picker.norm(picker.selected))
                picker.close()
            }
        }
    }

    // A new folder inside the selected one.
    Popup {
        id: newFolderPopup
        parent: picker.footer
        x: Theme.dialogPadding
        y: -height - Theme.space2
        width: Math.min(Theme.listRowWidth, picker.width - 2 * Theme.dialogPadding)
        padding: Theme.space4
        modal: false
        background: ShelfTile.MenuGlass {}
        function create() {
            var name = newFolderName.text.trim()
            if (name.length === 0 || name.indexOf("/") >= 0)
                return
            app.ftpCreateFolder(picker.childPath(picker.norm(picker.selected), name))
        }
        contentItem: ColumnLayout {
            spacing: Theme.space2
            ElideText {
                text: qsTr("New folder in %1").arg(picker.norm(picker.selected))
                color: Theme.textSecondary
                font: Theme.typeCaption
                elide: Text.ElideMiddle
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2
                StyledField {
                    id: newFolderName
                    Layout.fillWidth: true
                    placeholderText: qsTr("Folder name")
                    onAccepted: newFolderPopup.create()
                }
                StyledButton {
                    text: qsTr("Create")
                    primary: true
                    enabled: newFolderName.text.trim().length > 0 && newFolderName.text.indexOf("/") < 0
                    onClicked: newFolderPopup.create()
                }
            }
            Text {
                id: newFolderError
                textFormat: Text.PlainText
                visible: text.length > 0
                Layout.fillWidth: true
                color: Theme.errorText
                font: Theme.typeCaption
                wrapMode: Text.Wrap
            }
        }
    }
}
