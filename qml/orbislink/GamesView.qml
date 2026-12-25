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
// (eyebrow, bold title, the counts, the page's actions), then the two parts
// as a segmented row of tabs, then the part shown.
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
        anchors.leftMargin: root.framed ? Theme.gutter : 0
        anchors.rightMargin: root.framed ? Theme.gutter : 0
        anchors.topMargin: root.framed ? 22 : 0
        anchors.bottomMargin: root.framed ? 12 : 0
        spacing: 0

        // ── the page's head: what it is, the counts, and its actions
        // Over Remote Play the overlay has a page head of its own: this one
        // keeps only its row of actions there, without eyebrow, title or rule.
        PageHeader {
            eyebrow: root.framed ? qsTr("Library") : ""
            title: root.framed ? qsTr("Games") : ""
            rule: root.framed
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
            // The library's own: read again, organise, add a place, manage.
            StyledToolButton {
                visible: root.tab === 0
                iconName: shelf.loading ? "loader" : "refresh"
                spinning: shelf.loading
                enabled: !shelf.loading
                Accessible.name: ToolTip.text
                ToolTip.visible: hovered
                ToolTip.text: shelf.level === "home" ? qsTr("Read every place again") : qsTr("Read this folder again")
                onClicked: shelf.refresh()
            }
            // A folder of this PC: its packages renamed and put in order.
            StyledToolButton {
                visible: root.tab === 0 && shelf.canOrganize
                iconName: "list-ordered"
                Accessible.name: ToolTip.text
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Organise the packages in this folder")
                onClicked: shelfView.organize()
            }
            StyledToolButton {
                id: addPlaceButton
                visible: root.tab === 0
                iconName: "folder-plus"
                Accessible.name: ToolTip.text
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Add a place to the library")
                onClicked: shelfView.addPlace(addPlaceButton)
            }
            StyledButton {
                visible: root.tab === 0
                iconName: "sliders"
                text: qsTr("Places")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Manage the places")
                onClicked: shelfView.managePlaces()
            }

            // The converter's: the games folder, as a chip that changes it,
            // and a look again.
            StyledButton {
                visible: root.tab === 1 && games.gamesFolder.length > 0
                iconName: "folder-open"
                chip: true
                text: games.gamesFolder
                font.family: Theme.fontMono
                Layout.maximumWidth: 300
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Change the games folder")
                onClicked: gamesFolderDialog.open()
            }
            StyledToolButton {
                visible: root.tab === 1 && games.gamesFolder.length > 0
                iconName: games.scanning ? "loader" : "refresh"
                spinning: games.scanning
                enabled: !games.scanning
                Accessible.name: ToolTip.text
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Look again")
                onClicked: games.rescan()
            }
        }

        // ── all games | the PS1/PS2 converter, apart: converting is a
        // choice, not a step. A segmented row of tabs.
        TabBar {
            id: placeTabs
            Layout.fillWidth: false
            Layout.topMargin: root.framed ? 14 : 4
            currentIndex: root.tab
            onCurrentIndexChanged: root.tab = currentIndex
            padding: 3
            spacing: 2
            background: ShelfTile.TabTrack {}
            StyledTab {
                leftPadding: 20
                rightPadding: 20
                width: implicitWidth
                text: qsTr("All games")
            }
            StyledTab {
                visible: games.available
                leftPadding: 20
                rightPadding: 20
                width: games.available ? implicitWidth : 0
                text: qsTr("PS1/PS2 converter")
            }
            StyledTab {
                leftPadding: 20
                rightPadding: 20
                width: implicitWidth
                text: qsTr("Captures")
            }
        }

        // ── the emulator files: downloaded once, the first time they are
        // needed (as easy-ps2-fpkg does), and nothing else to provide
        Plate {
            id: assetsStrip
            readonly property string state_: games.assetsState
            readonly property bool busy: state_ === "downloading" || state_ === "unpacking"
            readonly property color tone: state_ === "error" ? Theme.error : Theme.accent
            Layout.fillWidth: true
            Layout.topMargin: 16
            visible: root.tab === 1 && games.gamesFolder.length > 0 && state_ !== "ready"
            radius: Theme.radiusSmall + 2
            color: Theme.alpha(tone, Theme.light ? 0.06 : 0.08)
            border.color: Theme.alpha(tone, 0.32)
            implicitHeight: assetsColumn.implicitHeight + 24
            ColumnLayout {
                id: assetsColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 16
                anchors.rightMargin: 12
                spacing: 10
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    Icon {
                        name: assetsStrip.state_ === "error" ? "warning" : assetsStrip.busy ? "loader" : "download"
                        spinning: assetsStrip.busy
                        size: 18
                        color: Theme.light ? Qt.darker(assetsStrip.tone, 1.3) : assetsStrip.tone
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.text
                        font.pixelSize: 12
                        text: assetsStrip.state_ === "downloading"
                              ? qsTr("Downloading the PS1/PS2 emulator files… %1%").arg(Math.floor(games.assetsPercent))
                              : assetsStrip.state_ === "unpacking"
                              ? qsTr("Unpacking the emulator files… %1%").arg(Math.floor(games.assetsPercent))
                              : assetsStrip.state_ === "error"
                              ? qsTr("The emulator files could not be downloaded: %1").arg(games.assetsMessage)
                              : qsTr("Nothing else is needed: the first conversion downloads the PS1/PS2 "
                                     + "emulator files once (about 109 MB), like easy-ps2-fpkg.")
                    }
                    StyledButton {
                        visible: !assetsStrip.busy
                        text: assetsStrip.state_ === "error" ? qsTr("Try again") : qsTr("Download now")
                        iconName: assetsStrip.state_ === "error" ? "refresh" : "download"
                        chip: true
                        onClicked: games.downloadAssets()
                    }
                }
                // How far along, as a hairline that fills.
                Rectangle {
                    visible: assetsStrip.busy
                    Layout.fillWidth: true
                    height: 3
                    radius: 1.5
                    color: Theme.alpha(assetsStrip.tone, 0.18)
                    Rectangle {
                        width: parent.width * Math.max(0, Math.min(1, games.assetsPercent / 100))
                        height: parent.height
                        radius: parent.radius
                        color: assetsStrip.tone
                        Behavior on width { NumberAnimation { duration: 250 } }
                    }
                }
            }
        }

        // ── the stages a disc goes through, and how many are at each: ready,
        // being converted, on the way to the console, installed
        Flow {
            id: stages
            visible: root.tab === 1 && games.gamesFolder.length > 0 && games.games.length > 0
            Layout.fillWidth: true
            Layout.topMargin: 14
            spacing: 8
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
                    { id: "ready", label: qsTr("Ready to convert"), tone: Theme.textSecondary },
                    { id: "converting", label: qsTr("Converting"), tone: Theme.accent },
                    { id: "sending", label: qsTr("On its way"), tone: Theme.accent },
                    { id: "done", label: qsTr("Installed"), tone: Theme.ok },
                    { id: "failed", label: qsTr("Failed"), tone: Theme.error }
                ]
                Rectangle {
                    id: stageChip
                    required property var modelData
                    required property int index
                    readonly property int n: stages.counts[modelData.id]
                    // Failures only when there are some.
                    visible: modelData.id !== "failed" || n > 0
                    implicitWidth: stageRow.implicitWidth + 26
                    implicitHeight: 32
                    radius: height / 2
                    color: n > 0 ? Theme.controlFill : "transparent"
                    border.width: 1
                    border.color: Theme.light ? Qt.rgba(1, 1, 1, n > 0 ? 0.9 : 0.5) : Theme.glassEdge
                    opacity: n > 0 ? 1 : 0.6
                    Row {
                        id: stageRow
                        anchors.centerIn: parent
                        spacing: 8
                        // The step's number, in a small disc of its colour.
                        Rectangle {
                            visible: stageChip.modelData.id !== "failed"
                            anchors.verticalCenter: parent.verticalCenter
                            width: 18
                            height: 18
                            radius: 9
                            color: Theme.alpha(stageChip.modelData.tone, stageChip.n > 0 ? 0.22 : 0.10)
                            border.width: 1
                            border.color: Theme.alpha(stageChip.modelData.tone, 0.6)
                            Text {
                                textFormat: Text.PlainText
                                anchors.centerIn: parent
                                text: stageChip.index + 1
                                color: Theme.light ? Qt.darker(stageChip.modelData.tone, 1.3) : stageChip.modelData.tone
                                font.family: Theme.fontMono
                                font.pixelSize: 10
                                font.weight: Font.Bold
                            }
                        }
                        Icon {
                            visible: stageChip.modelData.id === "failed"
                            anchors.verticalCenter: parent.verticalCenter
                            name: "warning"
                            size: 14
                            color: Theme.light ? Qt.darker(Theme.error, 1.3) : Theme.error
                        }
                        Text {
                            textFormat: Text.PlainText
                            anchors.verticalCenter: parent.verticalCenter
                            text: stageChip.modelData.label
                            color: stageChip.n > 0 ? Theme.ink : Theme.textSecondary
                            font.pixelSize: 12
                            font.weight: Font.Medium
                        }
                        Text {
                            textFormat: Text.PlainText
                            anchors.verticalCenter: parent.verticalCenter
                            text: stageChip.n
                            color: Theme.textSecondary
                            font.family: Theme.fontMono
                            font.pixelSize: 11
                        }
                    }
                }
            }
        }

        // ── nothing chosen yet: the faint orb, what this is, one action
        Item {
            visible: root.tab === 1 && games.gamesFolder.length === 0
            Layout.fillWidth: true
            Layout.fillHeight: true

            ShelfTile.EmptyState {
                anchors.centerIn: parent
                width: Math.min(500, parent.width - 32)
                heading: qsTr("Your PS1 and PS2 games, ready for the console")
                line: qsTr("Choose the folder with your disc images (.iso, .bin/.cue, .img). The app "
                           + "finds which are PS1 and PS2 games, converts them into PS4 packages, "
                           + "sends them to the console over FTP and installs them.")
                StyledButton {
                    text: qsTr("Choose games folder…")
                    iconName: "folder-open"
                    primary: true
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
            Layout.topMargin: 14
            onVisibleChanged: if (visible) forceActiveFocus()
        }
        Binding { target: shelf; property: "active"; value: root.visible && root.tab === 0 }

        // ── the console's screenshots and video clips
        CapturesView {
            visible: root.tab === 2
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 14
        }

        // ── the games: as many to a row as fit, as the library lays them out
        Item {
            visible: root.tab === 1 && games.gamesFolder.length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 6

            Flickable {
                id: gamesScroll
                anchors.fill: parent
                // Room for the cards' halo and lift on hover.
                anchors.leftMargin: -14
                anchors.rightMargin: -14
                clip: true
                contentWidth: width
                contentHeight: gamesFlow.height + gamesFlow.y + (root.selected.length > 0 ? 90 : 16)
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                // The same cards as the library's, in the same grid.
                Grid {
                    id: gamesFlow
                    // As many as fit, sharing out what is left over (no gap on the right).
                    readonly property int fits: Math.max(1, Math.floor((gamesScroll.width - 28)
                                                                       / (Theme.gameTile + Theme.gameTileGap)))
                    readonly property int cell: Math.floor((gamesScroll.width - 28) / fits)
                    x: 14
                    y: 16
                    columns: fits

                    Repeater {
                        model: games.games
                        Item {
                            required property var modelData
                            width: gamesFlow.cell
                            height: Theme.gameTile + Theme.gameTileNames
                            GameCard {
                                id: gameCard
                                anchors.horizontalCenter: parent.horizontalCenter
                                game: parent.modelData
                                checked: root.isSelected(parent.modelData.path)
                                progress: games.progress[parent.modelData.path] || null
                                onToggle: root.toggle(parent.modelData.path)
                                onOpen: gameDialog.begin([parent.modelData])
                            }
                        }
                    }
                }
            }

            // Looking: the shape of the cards about to come.
            Grid {
                id: discSkeletons
                visible: games.scanning && games.games.length === 0
                readonly property int fits: Math.max(1, Math.floor(parent.width / (Theme.gameTile + Theme.gameTileGap)))
                readonly property int cell: Math.floor(parent.width / fits)
                y: 16
                columns: fits
                Repeater {
                    model: discSkeletons.visible ? discSkeletons.fits * 2 : 0
                    Item {
                        required property int index
                        width: discSkeletons.cell
                        height: Theme.gameTile + Theme.gameTileNames
                        SkeletonTile {
                            anchors.horizontalCenter: parent.horizontalCenter
                            artSize: Theme.gameTile
                            delay: (parent.index % discSkeletons.fits) * 90
                        }
                    }
                }
            }

            // Found nothing.
            ShelfTile.EmptyState {
                anchors.centerIn: parent
                width: Math.min(440, parent.width - 32)
                visible: !games.scanning && games.games.length === 0
                heading: qsTr("No discs here")
                line: qsTr("No PS1 or PS2 discs in this folder.")
                StyledButton {
                    text: qsTr("Change the games folder")
                    iconName: "folder-open"
                    primary: true
                    onClicked: gamesFolderDialog.open()
                }
            }

            // ── with several selected, what to do with them: on glass
            // floating over the cards
            Plate {
                level: "secondary"
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: root.selected.length > 0 && root.tab === 1 ? 8 : -height - 16
                Behavior on anchors.bottomMargin { NumberAnimation { duration: Theme.normal; easing.type: Theme.easeOut } }
                visible: anchors.bottomMargin > -height - 12
                width: Math.min(parent.width - 16, bar.implicitWidth + 32)
                height: 60
                radius: 30
                RowLayout {
                    id: bar
                    anchors.fill: parent
                    anchors.leftMargin: 22
                    anchors.rightMargin: 12
                    spacing: 10
                    Text {
                        textFormat: Text.PlainText
                        text: qsTr("%n selected", "", root.selected.length)
                        color: Theme.ink
                        font.family: Theme.fontDisplay
                        font.pixelSize: 16
                        font.weight: Font.Bold
                    }
                    StyledToolButton {
                        iconName: "close"
                        iconSize: 14
                        Accessible.name: ToolTip.text
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Clear the selection")
                        onClicked: root.selected = []
                    }
                    Item { Layout.fillWidth: true; implicitWidth: 12 }
                    StyledButton {
                        text: qsTr("Continue…")
                        iconName: "package-plus"
                        primary: true
                        onClicked: gameDialog.begin(root.selectedGames())
                    }
                }
            }
        }
    }

    GameDialog {
        id: gameDialog
        onStarted: root.selected = []
    }

    FolderDialog {
        id: gamesFolderDialog
        title: qsTr("Folder with your PS1/PS2 disc images")
        currentFolder: games.folderUrl(games.gamesFolder)
        onAccepted: games.setGamesFolder(selectedFolder)
    }
}
