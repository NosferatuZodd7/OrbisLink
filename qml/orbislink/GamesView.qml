// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Games. All games: the library (ShelfView.qml), every place games can be —
// the console's folders and drives, this PC's — shown as their covers.
// Apart from it, the PS1/PS2 converter, for whoever wants it: the discs
// found in a folder on this PC, as cards; a click opens one, the box in a
// card's corner selects it, and with several selected a bar at the bottom
// does the same to all of them.
//
// The page follows the shell's contract: no panel of its own, a PageHeader
// (the title, the counts, the page's actions), then its views as tabs (the
// library's search and Select beside them), then the view shown.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: root

    signal back()

    // In the main area, on the sheet with the page's own margins; over
    // Remote Play (SectionOverlay) the overlay is the frame and the margins.
    property bool framed: true

    // The "path" of each selected game.
    property var selected: []
    // 0: all games, the console's library; 1: the PS1/PS2 converter (where
    // the demo discs are).
    property int tab: typeof demoGames !== "undefined" && demoGames ? 1 : 0

    // A path's own folder, the part a chip shows (the whole is in its tooltip).
    function leaf(path) { return path.replace(/[\\/]+$/, "").split(/[\\/]/).pop() || path }
    function isSelected(path) { return selected.indexOf(path) >= 0 }
    function toggle(path) {
        var copy = selected.slice()
        var at = copy.indexOf(path)
        if (at >= 0)
            copy.splice(at, 1)
        else
            copy.push(path)
        selected = copy
    }
    function selectedGames() {
        var out = []
        for (var i = 0; i < games.games.length; ++i)
            if (isSelected(games.games[i].path))
                out.push(games.games[i])
        return out
    }

    // A new scan forgets selections of discs that are gone.
    Connections {
        target: games
        function onScanChanged() {
            var keep = []
            for (var i = 0; i < games.games.length; ++i)
                if (root.isSelected(games.games[i].path))
                    keep.push(games.games[i].path)
            root.selected = keep
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: root.framed ? Theme.space6 : 0
        anchors.rightMargin: root.framed ? Theme.space6 : 0
        anchors.topMargin: root.framed ? Theme.space6 : 0
        anchors.bottomMargin: root.framed ? Theme.space3 : 0
        spacing: 0

        // ── the page's head: the title, the counts, and its actions (the
        // console the page reads, read again, install from this PC); the
        // places' own actions are in the library's place bar.
        // Over Remote Play the overlay has a page head of its own: this one
        // keeps only its row of actions there.
        PageHeader {
            title: root.framed ? qsTr("Games") : ""
            page: "games"
            rule: false
            // The counts first, then what the part shown is for.
            subtitle: !root.framed ? "" : root.tab === 0
                      ? (shelf.level === "home" ? qsTr("%n place(s)", "", shelf.count)
                         : shelf.loading ? qsTr("Reading…") : qsTr("%n item(s)", "", shelf.count))
                        + "  ·  " + qsTr("Your games on the console and on this PC, place by place")
                      : root.tab === 2 ? qsTr("The console's screenshots and video clips, to look at and copy to this PC")
                      : games.gamesFolder.length === 0 ? qsTr("Choose the folder where your disc images are.")
                      : games.scanStatus + "  ·  " + qsTr("Optional: PS1/PS2 discs on this PC made into PS4 packages")

            // The console the library and the captures read.
            ConsoleSwitch {
                Layout.alignment: Qt.AlignVCenter
            }
            StyledToolButton {
                visible: root.tab === 0
                iconName: shelf.loading ? "loader" : "refresh"
                spinning: shelf.loading
                enabled: !shelf.loading
                Accessible.name: ToolTip.text
                ToolTip.visible: hovered
                ToolTip.text: shelf.level === "home" ? qsTr("Read every place again") : qsTr("Read this folder again")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: shelf.refresh()
            }
            // Packages of this PC, chosen in the system's picker: installed
            // as when dropped on the window (directly, or else over FTP).
            StyledButton {
                visible: root.tab === 0
                iconName: "upload"
                text: qsTr("Install from this PC…")
                enabled: app.canInstallDirectly || app.canUseFtp
                ToolTip.visible: hovered
                ToolTip.text: app.canInstallDirectly || app.canUseFtp
                              ? qsTr("Packages of this PC, sent to the console and installed")
                              : qsTr("The console has no FTP right now")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: packagePicker.open()
            }

            // The converter's: a look again (where the library's read
            // again is), and the games folder, as a chip that changes it.
            StyledToolButton {
                visible: root.tab === 1 && games.gamesFolder.length > 0
                iconName: games.scanning ? "loader" : "refresh"
                spinning: games.scanning
                enabled: !games.scanning
                Accessible.name: ToolTip.text
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Look again")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: games.rescan()
            }
            StyledButton {
                visible: root.tab === 1 && games.gamesFolder.length > 0
                iconName: "folder-open"
                text: root.leaf(games.gamesFolder)
                font: Theme.typeMono
                elide: Text.ElideMiddle
                maximumWidth: Theme.placeCard
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Change the games folder") + "\n" + games.gamesFolder
                Accessible.name: qsTr("Change the games folder")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: gamesFolderDialog.open()
            }
            // The captures': read the console again (where the library's
            // read again is), and the folder on this PC they are copied to.
            // Off, not turning, while any job runs: the tab says which.
            StyledToolButton {
                visible: root.tab === 2
                iconName: "refresh"
                enabled: (!captures.busy || captures.thumbnailing) && app.canUseFtp
                Accessible.name: ToolTip.text
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Read the console again")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: captures.refresh()
            }
            StyledButton {
                visible: root.tab === 2
                iconName: "folder-open"
                text: root.leaf(captures.folder)
                font: Theme.typeMono
                elide: Text.ElideMiddle
                trailingIcon: "external-link"
                maximumWidth: Theme.placeCard
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Open the folder on this PC") + "\n" + captures.folder
                ToolTip.delay: Theme.tooltipDelay
                Accessible.name: qsTr("Open the folder on this PC")
                onClicked: captures.openFolder()
            }
        }

        // ── all games | the PS1/PS2 converter | captures: views of the
        // page, as tabs; beside them the library's search and Select. When
        // the two do not fit side by side, the search takes a line of its own.
        Item {
            id: tabRow
            Layout.fillWidth: true
            Layout.topMargin: root.framed ? Theme.space4 : Theme.space1
            readonly property bool stacked: tools.visible && width > 0
                                            && placeTabs.implicitWidth + Theme.space4 + tools.minimumWidth > width
            implicitHeight: placeTabs.implicitHeight + (stacked ? Theme.space3 + tools.implicitHeight : 0)

            // The hairline under the tabs runs the page's width.
            ShelfTile.TabTrack {
                width: tabRow.width
                height: placeTabs.height
            }
            TabBar {
                id: placeTabs
                width: Math.min(implicitWidth, tabRow.width)
                currentIndex: root.tab
                onCurrentIndexChanged: root.tab = currentIndex
                spacing: 0
                background: null
                StyledTab {
                    width: implicitWidth
                    text: qsTr("All games")
                }
                StyledTab {
                    visible: games.available
                    width: games.available ? implicitWidth : 0
                    text: qsTr("PS1/PS2 converter")
                }
                StyledTab {
                    width: implicitWidth
                    text: qsTr("Captures")
                }
            }
            RowLayout {
                id: tools
                visible: root.tab === 0
                readonly property real minimumWidth: implicitWidth - search.implicitWidth + search.Layout.minimumWidth
                x: tabRow.width - width
                y: tabRow.stacked ? placeTabs.implicitHeight + Theme.space3 : Math.round((placeTabs.height - height) / 2)
                width: tabRow.stacked ? tabRow.width
                                      : Math.min(implicitWidth, tabRow.width - placeTabs.implicitWidth - Theme.space4)
                spacing: Theme.space2
                StyledField {
                    id: search
                    Layout.fillWidth: true
                    Layout.preferredWidth: Theme.placeCard
                    Layout.minimumWidth: Theme.factLabelWidth + Theme.space10
                    search: true
                    placeholderText: shelf.level === "home" || shelf.level === "search" ? qsTr("Search every place")
                                                                                        : qsTr("Search here")
                    text: shelf.query
                    onTextEdited: shelf.query = text
                    Keys.onEscapePressed: shelfView.focusList()
                    Keys.onDownPressed: shelfView.focusList()
                }
                StyledButton {
                    visible: shelf.level !== "home"
                    iconName: shelfView.picking ? "close" : "square-check"
                    text: shelfView.picking ? qsTr("Done") : qsTr("Select")
                    ToolTip.visible: hovered && !shelfView.picking
                    ToolTip.text: qsTr("Pick several games and do one thing to all of them")
                    ToolTip.delay: Theme.tooltipDelay
                    onClicked: shelfView.picking ? shelfView.stopPicking() : (shelfView.picking = true)
                }
            }
        }

        // ── the emulator files: downloaded once, the first time they are
        // needed (as easy-ps2-fpkg does), and nothing else to provide
        Banner {
            id: assetsStrip
            readonly property string state_: games.assetsState
            readonly property bool busy: state_ === "downloading" || state_ === "unpacking"
            Layout.fillWidth: true
            Layout.topMargin: Theme.space4
            visible: root.tab === 1 && games.gamesFolder.length > 0 && state_ !== "ready"
            tone: state_ === "error" ? "error" : "info"
            iconName: state_ === "error" ? "warning" : busy ? "loader" : "download"
            text: state_ === "downloading"
                  ? qsTr("Downloading the PS1/PS2 emulator files… %1%").arg(Math.floor(games.assetsPercent))
                  : state_ === "unpacking"
                  ? qsTr("Unpacking the emulator files… %1%").arg(Math.floor(games.assetsPercent))
                  : state_ === "error"
                  ? qsTr("The emulator files could not be downloaded: %1").arg(games.assetsMessage)
                  : qsTr("Nothing else is needed: the first conversion downloads the PS1/PS2 "
                         + "emulator files once (about 109 MB), like easy-ps2-fpkg.")
            StyledButton {
                visible: !assetsStrip.busy
                text: assetsStrip.state_ === "error" ? qsTr("Try again") : qsTr("Download now")
                iconName: assetsStrip.state_ === "error" ? "refresh" : "download"
                chip: true
                onClicked: games.downloadAssets()
            }
        }
        // How far along.
        ProgressTrack {
            visible: root.tab === 1 && assetsStrip.visible && assetsStrip.busy
            Layout.fillWidth: true
            Layout.topMargin: Theme.space2
            value: Math.max(0, Math.min(1, games.assetsPercent / 100))
        }

        // ── the stages a disc goes through, and how many are at each: ready,
        // being converted, on the way to the console, installed
        Flow {
            id: stages
            visible: root.tab === 1 && games.gamesFolder.length > 0 && games.games.length > 0
            Layout.fillWidth: true
            Layout.topMargin: Theme.space4
            spacing: Theme.space2
            readonly property var counts: {
                var c = { ready: 0, converting: 0, sending: 0, done: 0, failed: 0 }
                for (var i = 0; i < games.games.length; ++i) {
                    var p = games.progress[games.games[i].path]
                    var st = p ? p.stage : ""
                    if (st === "") ++c.ready
                    else if (st === "waiting" || st === "converting") ++c.converting
                    else if (st === "converted" || st === "sending" || st === "sent" || st === "installing") ++c.sending
                    else if (st === "installed") ++c.done
                    else ++c.failed
                }
                return c
            }
            Repeater {
                model: [
                    { id: "ready", label: qsTr("Ready to convert"), tone: "neutral", icon: "" },
                    { id: "converting", label: qsTr("Converting"), tone: "info", icon: "loader" },
                    { id: "sending", label: qsTr("On its way"), tone: "info", icon: "upload" },
                    { id: "done", label: qsTr("Installed"), tone: "ok", icon: "check" },
                    { id: "failed", label: qsTr("Failed"), tone: "error", icon: "warning" }
                ]
                Tag {
                    required property var modelData
                    readonly property int n: stages.counts[modelData.id]
                    // Failures only when there are some.
                    visible: modelData.id !== "failed" || n > 0
                    tone: n > 0 ? modelData.tone : "neutral"
                    iconName: modelData.icon
                    text: modelData.label + " · " + n
                }
            }
        }

        // ── nothing chosen yet: the faint orb, what this is, one action
        Item {
            visible: root.tab === 1 && games.gamesFolder.length === 0
            Layout.fillWidth: true
            Layout.fillHeight: true

            StateView {
                anchors.centerIn: parent
                width: Math.min(Theme.stateViewWidth, parent.width - 2 * Theme.space4)
                title: qsTr("Your PS1 and PS2 games, ready for the console")
                text: qsTr("Choose the folder with your disc images (.iso, .bin/.cue, .img). The app "
                           + "finds which are PS1 and PS2 games, converts them into PS4 packages, "
                           + "sends them to the console over FTP and installs them.")
                StyledButton {
                    text: qsTr("Choose games folder…")
                    iconName: "folder-open"
                    primary: true
                    large: true
                    onClicked: gamesFolderDialog.open()
                }
            }
        }

        // ── the console's library
        ShelfView {
            id: shelfView
            visible: root.tab === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: Theme.space4
            searchField: search
            onVisibleChanged: if (visible) forceActiveFocus()
        }
        Binding { target: shelf; property: "active"; value: root.visible && root.tab === 0 }

        // ── the console's screenshots and video clips
        CapturesView {
            visible: root.tab === 2
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: Theme.space4
        }

        // ── the games: as many to a row as fit, as the library lays them out
        Item {
            id: discArea
            visible: root.tab === 1 && games.gamesFolder.length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: Theme.space4

            // The library's grid: tiles of one width, left on the page's edge.
            readonly property int tileWidth: Theme.gameTile + 2 * Theme.space2
            readonly property int fits: Math.max(1, Math.floor((width + Theme.gameTileGap) / (tileWidth + Theme.gameTileGap)))

            Flickable {
                id: gamesScroll
                anchors.fill: parent
                // Room for the focus ring around the tiles on the edge.
                anchors.leftMargin: -Theme.space1
                anchors.rightMargin: -Theme.space1
                // The bar of what to do with the ones picked has the foot to itself.
                anchors.bottomMargin: discBar.visible ? discBar.height + 2 * Theme.space4 : 0
                clip: true
                contentWidth: width
                contentHeight: gamesFlow.height
                bottomMargin: Theme.space4
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ThemedScrollBar { policy: ScrollBar.AsNeeded }

                // The same tiles as the library's, in the same grid.
                Grid {
                    id: gamesFlow
                    x: Theme.space1
                    columns: discArea.fits
                    columnSpacing: Theme.gameTileGap
                    rowSpacing: Theme.gameTileGap

                    Repeater {
                        model: games.games
                        GameCard {
                            required property var modelData
                            game: modelData
                            checked: root.isSelected(modelData.path)
                            progress: games.progress[modelData.path] || null
                            onToggle: root.toggle(modelData.path)
                            onOpen: gameDialog.begin([modelData])
                        }
                    }
                }
            }

            // Looking: the shape of the tiles about to come.
            Grid {
                id: discSkeletons
                visible: games.scanning && games.games.length === 0
                columns: discArea.fits
                columnSpacing: Theme.gameTileGap
                rowSpacing: Theme.gameTileGap
                Repeater {
                    model: discSkeletons.visible ? discSkeletons.columns * 2 : 0
                    SkeletonTile {
                        required property int index
                        delay: (index % discSkeletons.columns) * Theme.fast
                    }
                }
            }

            // Found nothing.
            StateView {
                anchors.centerIn: parent
                width: Math.min(Theme.stateViewWidth, parent.width - 2 * Theme.space4)
                visible: !games.scanning && games.games.length === 0
                title: qsTr("No discs here")
                text: qsTr("No PS1 or PS2 discs in this folder.")
                StyledButton {
                    text: qsTr("Change the games folder")
                    iconName: "folder-open"
                    primary: true
                    large: true
                    onClicked: gamesFolderDialog.open()
                }
            }

            // ── with several selected, what to do with them, on a pill
            // under the tiles
            ShelfTile.SelectionBar {
                id: discBar
                visible: root.selected.length > 0 && root.tab === 1
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Theme.space4
                text: qsTr("%n picked", "", root.selected.length)
                StyledButton {
                    chip: true
                    primary: true
                    text: qsTr("Continue…")
                    iconName: "package-plus"
                    onClicked: gameDialog.begin(root.selectedGames())
                }
                StyledToolButton {
                    chip: true
                    iconName: "close"
                    Accessible.name: ToolTip.text
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Pick none")
                    ToolTip.delay: Theme.tooltipDelay
                    onClicked: root.selected = []
                }
            }
        }
    }

    GameDialog {
        id: gameDialog
        onStarted: root.selected = []
    }

    // Packages of this PC to install, as a drop on the window's first target.
    FileDialog {
        id: packagePicker
        title: qsTr("Packages to install")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("Packages (*.pkg)"), qsTr("All files (*)")]
        onAccepted: app.dropUrls(selectedFiles, app.canInstallDirectly ? 0 : 1)
    }

    FolderDialog {
        id: gamesFolderDialog
        title: qsTr("Folder with your PS1/PS2 disc images")
        currentFolder: games.folderUrl(games.gamesFolder)
        onAccepted: games.setGamesFolder(selectedFolder)
    }
}
