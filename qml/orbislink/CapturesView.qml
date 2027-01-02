// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The console's captures: its screenshots and video clips, read over FTP
// from where the console keeps them, newest first. A photo shows a small
// picture made on this PC; a clip shows its icon. Clicking one shows it
// whole, with a button to copy it; its corner's circle picks it (and, with
// some picked, a click picks too). The picked ones (or all, with none
// picked) are copied to this PC, each
// into its game's folder, or deleted from the console after asking. On a PS5
// what can be read are the console's own previews (it keeps the originals
// encrypted), so the page says so and offers no delete.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
    id: root

    // The path of each capture picked.
    property var picked: ({})
    readonly property var pickedPaths: Object.keys(picked)
    readonly property int photos: captures.captures.filter(function (c) { return c.kind === "photo" }).length

    function toggle(path) {
        var next = Object.assign({}, picked)
        if (next[path])
            delete next[path]
        else
            next[path] = true
        picked = next
    }

    // The one shown whole, by its place in the list.
    function show(index) {
        if (index < 0 || index >= captures.captures.length)
            return
        viewer.index = index
        viewer.full = ""
        viewer.failed = false
        if (!viewer.opened)
            viewer.open()
        if (captures.captures[index].kind === "photo")
            captures.preview(captures.captures[index].path)
    }

    // A first look the first time it shows (and the console answers).
    onVisibleChanged: if (visible && !captures.scanned && !captures.busy && app.canUseFtp) captures.refresh()
    Connections {
        target: captures
        function onFinished(message, error) { toast.show(message, error) }
        function onPreviewReady(path, url) {
            if (viewer.opened && viewer.capture.path === path) {
                viewer.full = url
                viewer.failed = url.length === 0
            }
        }
        function onCapturesChanged() {
            // What was picked and is gone stops being picked.
            var still = {}
            for (var i = 0; i < captures.captures.length; ++i)
                if (root.picked[captures.captures[i].path])
                    still[captures.captures[i].path] = true
            root.picked = still
        }
    }

    // Nothing listed and nothing under way: the state view takes the place.
    readonly property bool nothing: !captures.busy && captures.captures.length === 0
    readonly property bool canAct: (!captures.busy || captures.thumbnailing) && app.canUseFtp
    readonly property string copyTip: qsTr("Into %1, a folder per game; one already there is skipped").arg(captures.folder)
                                      + (captures.ps5 ? "\n" + qsTr("From a PS5 these are its previews, smaller than the "
                                                                   + "originals.") : "")

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.space3

        // What there is, and copying it all, on one control height (reading
        // again and the folder are in the page's header; what to do with the
        // picked ones is on the library's bar over the grid).
        RowLayout {
            Layout.fillWidth: true
            visible: !root.nothing
            Layout.preferredHeight: Theme.controlHeight
            spacing: Theme.space2
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                elide: Text.ElideRight
                color: Theme.textSecondary
                font: Theme.typeCaption
                text: captures.busy ? captures.status
                    : qsTr("%n photo(s)", "", root.photos) + " · "
                      + qsTr("%n clip(s)", "", captures.captures.length - root.photos) + " · " + qsTr("newest first")
            }
            StyledButton {
                visible: captures.captures.length > 0 && root.pickedPaths.length === 0
                primary: true
                iconName: "laptop"
                enabled: root.canAct
                text: qsTr("Copy all to this PC")
                ToolTip.visible: hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: root.copyTip
                onClicked: captures.download([])
            }
        }
        // A PS5's are previews: where the full-size ones and deleting are.
        Banner {
            Layout.fillWidth: true
            visible: captures.ps5 && captures.captures.length > 0
            tone: "info"
            text: qsTr("A PS5 keeps its originals encrypted: these are its own previews, smaller pictures. For "
                       + "full-size copies, or to delete, use its Media Gallery (it copies to a USB drive).")
        }
        // How far an action is.
        ProgressTrack {
            Layout.fillWidth: true
            visible: captures.busy
            value: captures.progress
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            // Nothing to show: why, in the place of the grid.
            StateRoom {
                anchors.fill: parent
                visible: root.nothing
                // A failed read is an error, with what went wrong under Details.
                kind: !app.canUseFtp ? "offline" : captures.readError.length > 0 ? "error" : "empty"
                iconName: kind === "empty" ? "image" : ""
                details: app.canUseFtp ? captures.readError : ""
                title: !app.canUseFtp ? qsTr("The console's FTP is not answering")
                       : captures.readError.length > 0 ? qsTr("Could not read the captures")
                       : captures.scanned ? qsTr("No captures on the console") : qsTr("The console's captures")
                text: !app.canUseFtp ? qsTr("Its captures are read over FTP: once it answers, they show here.")
                    : captures.readError.length > 0
                    ? qsTr("%1 could not be read on the console. Check that its FTP server is running, then try again.")
                      .arg(captures.where)
                    : captures.scanned && captures.ps5
                    ? qsTr("Looked in %1 for the previews a PS5 makes of its captures (it keeps the originals "
                           + "encrypted). Full-size copies come from its Media Gallery: copy them to a USB drive.")
                      .arg(captures.where)
                    : captures.scanned
                    ? qsTr("Looked in %1, where a PS4 keeps its screenshots and clips (a folder per game). On a PS5 "
                           + "they may be elsewhere: the Files (FTP) tab in Transfers shows the console's folders.").arg(captures.where)
                    : qsTr("Its screenshots and video clips, to look at and copy to this PC.")
                StyledButton {
                    visible: app.canUseFtp && (!captures.scanned || captures.readError.length > 0)
                    primary: true
                    large: true
                    iconName: captures.readError.length > 0 ? "refresh" : "image"
                    text: captures.readError.length > 0 ? qsTr("Try again") : qsTr("Read the console")
                    onClicked: captures.refresh()
                }
                // Read failed, or the hint names the tab: one click opens it.
                StyledButton {
                    visible: app.canUseFtp && captures.scanned && (captures.readError.length > 0 || !captures.ps5)
                    large: true
                    iconName: "folder"
                    text: qsTr("Open the Files (FTP) tab")
                    onClicked: app.openFiles()
                }
            }

            // The library's tiles: one size, left on the page's edge.
            GridView {
                id: grid
                anchors.fill: parent
                // Room for the selection's edge on the tiles at the edge.
                anchors.leftMargin: -Theme.space1
                anchors.rightMargin: -Theme.space1
                // The bar of what to do with the ones picked has the foot to itself.
                anchors.bottomMargin: pickBar.visible ? pickBar.height + 2 * Theme.space4 : 0
                visible: captures.captures.length > 0
                clip: true
                cellWidth: Theme.gameTile + 2 * Theme.space2 + Theme.gameTileGap
                cellHeight: Math.round(Theme.gameTile * 9 / 16) + 3 * Theme.space2 + Theme.gameTileNames + Theme.gameTileGap
                model: captures.captures
                ScrollBar.vertical: ThemedScrollBar { policy: ScrollBar.AsNeeded }
                boundsBehavior: Flickable.StopAtBounds

                delegate: Item {
                    id: cell
                    required property var modelData
                    required property int index
                    width: grid.cellWidth
                    height: grid.cellHeight

                    ShelfTile {
                        id: tile
                        x: Theme.space1
                        readonly property bool isPicked: root.picked[cell.modelData.path] === true
                        readonly property bool video: cell.modelData.kind === "video"
                        title: cell.modelData.game || cell.modelData.name
                        // When it was taken; then its size and file in mono.
                        meta: cell.modelData.dateText || ""
                        subtitle: [cell.modelData.sizeText || "", cell.modelData.game ? cell.modelData.name : ""]
                                  .filter(function (p) { return p.length > 0 }).join(" · ")
                        Accessible.checkable: true
                        Accessible.checked: isPicked
                        // Shown whole; on the round mark, with some picked, or
                        // with Ctrl held, picked.
                        function onMark(point) {
                            return point.x >= mark.x - Theme.space1 && point.x <= mark.x + mark.width + Theme.space1
                                && point.y >= mark.y - Theme.space1 && point.y <= mark.y + mark.height + Theme.space1
                        }
                        onActivated: (modifiers) => {
                            if (root.pickedPaths.length > 0 || onMark(clickPoint) || (modifiers & Qt.ControlModifier))
                                root.toggle(cell.modelData.path)
                            else
                                root.show(cell.index)
                        }

                        CoverArt {
                            anchors.fill: parent
                            crop: true
                            radius: tile.artRadius
                            picture: captures.thumbs[cell.modelData.path] || ""
                            placeholder: tile.video ? "video" : "image"
                        }
                        // Picked: the selection's edge around the picture.
                        Rectangle {
                            anchors.fill: parent
                            visible: tile.isPicked
                            radius: tile.artRadius
                            color: "transparent"
                            border.width: 2 * Theme.hairline
                            border.color: Theme.selectionEdge
                        }
                        // A clip says so in its corner.
                        ShelfTile.CoverTag {
                            visible: tile.video
                            anchors.left: parent.left
                            anchors.bottom: parent.bottom
                            anchors.margins: Theme.space2
                            text: qsTr("Clip")
                            iconName: "play"
                        }
                        // The round mark that picks it: under the mouse, while
                        // picking, or filled once picked.
                        Rectangle {
                            id: mark
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: Theme.space2
                            width: Theme.tagHeight
                            height: Theme.tagHeight
                            radius: Theme.corner(height)
                            visible: tile.isPicked || tile.hover || root.pickedPaths.length > 0
                            readonly property bool over: tile.hover && tile.onMark(tile.pointer)
                            color: tile.isPicked ? Theme.buttonPrimaryFill
                                 : over ? Theme.over(Theme.hoverFill, Theme.surfaceOverlay) : Theme.surfaceOverlay
                            border.width: tile.isPicked ? 0 : 2 * Theme.hairline
                            border.color: Theme.strokeControl
                            Icon {
                                anchors.centerIn: parent
                                visible: tile.isPicked
                                name: "check"
                                size: Theme.iconInline
                                color: Theme.buttonPrimaryText
                            }
                            ToolTip.visible: over
                            ToolTip.delay: Theme.tooltipDelay
                            ToolTip.text: tile.isPicked ? qsTr("Leave out") : qsTr("Pick, to do several at once")
                        }
                    }
                }
            }

            // ── what to do with the ones picked, on the library's pill
            // under the tiles
            ShelfTile.SelectionBar {
                id: pickBar
                visible: root.pickedPaths.length > 0 && captures.captures.length > 0
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Theme.space4
                z: 5
                text: qsTr("%n picked", "", root.pickedPaths.length)
                // Not on a PS5: deleting its preview would leave the original.
                StyledButton {
                    visible: !captures.ps5
                    chip: true
                    text: qsTr("Delete from the console…")
                    iconName: "trash"
                    danger: true
                    enabled: root.canAct
                    onClicked: confirmDelete.open()
                }
                StyledButton {
                    chip: true
                    primary: true
                    iconName: "laptop"
                    enabled: root.canAct
                    text: qsTr("Copy %n to this PC", "", root.pickedPaths.length)
                    ToolTip.visible: hovered
                    ToolTip.delay: Theme.tooltipDelay
                    ToolTip.text: root.copyTip
                    onClicked: captures.download(root.pickedPaths)
                }
                StyledToolButton {
                    chip: true
                    iconName: "close"
                    Accessible.name: ToolTip.text
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Pick none")
                    ToolTip.delay: Theme.tooltipDelay
                    onClicked: root.picked = ({})
                }
            }
        }
    }

    // One capture shown whole: its small picture at once, the whole one once
    // fetched; ← and → go to the one before and after.
    GlassDialog {
        id: viewer
        size: "xl"
        property int index: -1
        property string full: ""
        property bool failed: false
        readonly property var capture: index >= 0 && index < captures.captures.length ? captures.captures[index] : ({})
        readonly property string thumb: capture.path ? (captures.thumbs[capture.path] || "") : ""
        height: Math.min(parent.height - 2 * Theme.space6, Math.round(width * 9 / 16) + 2 * Theme.controlHeightLarge
                         + 2 * Theme.space12)
        focus: true
        onClosed: { full = ""; index = -1 }
        eyebrow: viewer.capture.game || qsTr("Capture")
        eyebrowAsIs: !!viewer.capture.game
        title: [viewer.capture.name || "", viewer.capture.dateText || ""].filter(function (p) {
            return p.length > 0 }).join(" · ")
        contentItem: Item {
            focus: true
            Keys.onLeftPressed: root.show(viewer.index - 1)
            Keys.onRightPressed: root.show(viewer.index + 1)
            Rectangle {
                anchors.fill: parent
                radius: Theme.radiusRow
                color: Theme.surfaceSunken
                border.width: Theme.hairline
                border.color: Theme.strokeSubtle
                clip: true
                Image {
                    id: small
                    anchors.fill: parent
                    anchors.margins: Theme.hairline
                    visible: !whole.visible && status === Image.Ready
                    source: viewer.thumb
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                }
                Image {
                    id: whole
                    anchors.fill: parent
                    anchors.margins: Theme.hairline
                    visible: status === Image.Ready
                    source: viewer.full
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    mipmap: true
                }
                Icon {
                    anchors.centerIn: parent
                    visible: !whole.visible && !small.visible
                    name: viewer.capture.kind === "video" ? "play" : "image"
                    size: Theme.iconHero
                    color: Theme.textTertiary
                }
                Spinner {
                    anchors.centerIn: parent
                    visible: viewer.capture.kind === "photo" && !whole.visible && !viewer.failed
                    running: visible
                }
                // A clip is copied, not played here.
                Tag {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: Theme.space3
                    visible: viewer.capture.kind === "video" || viewer.failed
                    tone: viewer.failed ? "warn" : "neutral"
                    maximumWidth: parent.width - 2 * Theme.space3
                    asIs: true
                    text: viewer.failed ? qsTr("The whole picture could not be fetched now: this is its small one.")
                                        : qsTr("A clip: copy it to this PC to play it.")
                }
                // The one before and after, on a disc of their own: they lie on the picture.
                component Arrow: StyledToolButton {
                    Rectangle {
                        z: -2
                        anchors.fill: parent
                        radius: Theme.corner(height)
                        color: Theme.surfaceOverlay
                        border.width: Theme.hairline
                        border.color: Theme.strokeControl
                    }
                }
                Arrow {
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.space2
                    anchors.verticalCenter: parent.verticalCenter
                    visible: viewer.index > 0
                    iconName: "chevron-left"
                    Accessible.name: qsTr("Previous")
                    onClicked: root.show(viewer.index - 1)
                }
                Arrow {
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.space2
                    anchors.verticalCenter: parent.verticalCenter
                    visible: viewer.index < captures.captures.length - 1
                    iconName: "chevron-right"
                    Accessible.name: qsTr("Next")
                    onClicked: root.show(viewer.index + 1)
                }
            }
        }
        footer: GlassDialog.Footer {
            leading: Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                elide: Text.ElideRight
                color: Theme.textSecondary
                font: Theme.typeMonoSmall
                text: viewer.capture.sizeText || ""
            }
            StyledButton {
                text: root.picked[viewer.capture.path] === true ? qsTr("Picked") : qsTr("Pick")
                iconName: root.picked[viewer.capture.path] === true ? "check" : ""
                onClicked: root.toggle(viewer.capture.path)
            }
            StyledButton {
                text: qsTr("Copy to this PC")
                iconName: "download"
                primary: true
                enabled: !captures.busy || captures.thumbnailing
                onClicked: captures.download([viewer.capture.path])
            }
        }
    }

    // Deleting from the console asks first: the console keeps no other copy.
    ConfirmDialog {
        id: confirmDelete
        heading: qsTr("Delete %n capture(s) from the console?", "", root.pickedPaths.length)
        body: qsTr("They are deleted from the console for good. Copy them to this PC first to keep them.")
        confirmText: qsTr("Delete from the console")
        confirmIcon: "trash"
        confirmEnabled: root.canAct
        onConfirmed: { captures.remove(root.pickedPaths); root.picked = ({}) }
    }
}
