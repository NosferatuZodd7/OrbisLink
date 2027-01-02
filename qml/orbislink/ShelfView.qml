// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The games page's library (`shelf`): every place games can be, as the
// console shows its library and folders. Home has the places — the console's
// library, data/pkg and USB drives, this PC's USB drives, Desktop, Downloads,
// drives and folders added by hand — as cards of a row. Opening one shows
// its folders and its games as 16:9 tiles, the same look all the way down;
// the place bar above leads back (Library › Console library) and holds the
// places' own actions and the filters. A game picked shows its details and
// what can be done with it in the inspector beside the grid, or in a dialog
// when the page is narrow. Arrow keys move, Enter opens, Escape or
// Backspace go back.
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

FocusScope {
    id: view

    // The card picked (by the keys, or the last one clicked).
    property int current: 0
    // Coming back out of a folder, it is picked again.
    property var trail: []
    property string restoreKey: ""

    readonly property bool home: shelf.level === "home"
    // The search field and the Select button live in the page's tab row
    // (GamesView), beside the tabs: the page tells the library which.
    property Item searchField: null
    // The grid: places as cards of the row at home, as many as fit at
    // their least width; games and folders as tiles of one width, left on
    // the page's edge (the converter's grid is the same).
    readonly property real gridWidth: Math.max(0, list.width - 2 * Theme.space1)
    readonly property int homeColumns: Math.max(1, Math.floor((gridWidth + Theme.cardGap) / (Theme.placeCard + Theme.cardGap)))
    readonly property int placeWidth: Math.floor((gridWidth - (homeColumns - 1) * Theme.cardGap) / homeColumns)
    readonly property int tileWidth: Theme.gameTile + 2 * Theme.space2
    readonly property int tileHeight: Math.round(Theme.gameTile * 9 / 16) + Theme.gameTileNames + 4 * Theme.space2
    readonly property int tileColumns: Math.max(1, Math.floor((gridWidth + Theme.gameTileGap) / (tileWidth + Theme.gameTileGap)))
    readonly property int cellWidth: home ? placeWidth + Theme.cardGap : tileWidth + Theme.gameTileGap
    readonly property int cellHeight: home ? Theme.placeCardHeight + Theme.cardGap : tileHeight + Theme.gameTileGap
    // The inspector beside the grid, from a page wide enough for both;
    // narrower, a game's details open in a dialog.
    readonly property bool wide: width >= Theme.gamesInspectorFrom
    readonly property bool inspecting: wide && !home && shelf.count > 0
    onInspectingChanged: {
        follow()
        if (inspecting)
            detailsDialog.close()
    }
    onCurrentChanged: follow()
    // The card a person chose: the list comes in pieces, sorted, and another one would take its place.
    property string chosenKey: ""
    // Not in the list yet, as it is read again: no other card is the one picked until it is read.
    property bool awaited: false
    property string searched: ""
    function keepChosen() {
        var at = chosenKey.length > 0 ? shelf.indexOf(chosenKey) : -1
        if (searched !== shelf.query) { // other words leave it out: it is not waited for
            searched = shelf.query
            if (at < 0 && chosenKey.length > 0) {
                at = Math.min(current, shelf.count - 1)
                chosenKey = at >= 0 ? shelf.card(at).key || "" : ""
            }
        }
        awaited = at < 0 && chosenKey.length > 0 && shelf.loading
        if (at >= 0)
            current = at
        else if (!awaited && shelf.count > 0) {
            current = Math.min(current, shelf.count - 1)
            if (chosenKey.length > 0 && !shelf.loading && !shelf.gone) // it is gone: the one in its place
                chosenKey = shelf.card(current).key || ""
        }
    }
    // The inspector shows the card picked.
    function follow() {
        if (inspecting && shelf.count > 0 && !awaited) {
            details.card = shelf.card(Math.min(current, shelf.count - 1))
        }
    }
    // The console's places, while its FTP does not answer: one banner over
    // them instead of a row of faded cards (This PC's places still work).
    property bool consoleDown: false
    function readConsoleDown() {
        var down = false
        if (home)
            for (var i = 0; i < shelf.count; ++i) {
                var card = shelf.card(i)
                if (card.kind === "console" && card.available === false)
                    down = true
            }
        consoleDown = down
    }
    function hiddenRow(cards) {
        if (!consoleDown || cards.length === 0)
            return false
        for (var i = 0; i < cards.length; ++i)
            if (cards[i].kind !== "console" || cards[i].available !== false)
                return false
        return true
    }
    // Several picked at once, by their cards' keys, to do one thing to all.
    property bool picking: false
    property var picked: ({})
    readonly property var pickedKeys: Object.keys(picked)
    readonly property var batch: pickedKeys.length > 0 ? shelf.batchActions(pickedKeys) : ({})
    function pickable(card) {
        var actions = card.actions || []
        return card.card === "title" && ["convert", "pack", "joinParts", "extract", "packPs5", "sendImage", "install",
                                         "installPending", "convertOnly", "packOnly", "joinPartsOnly", "extractOnly",
                                         "packPs5Only", "copyToPc", "delete"]
            .some(function (a) { return actions.indexOf(a) >= 0 })
    }
    // The last one picked or left, where a Shift+click run starts from.
    property int pickAnchor: -1
    function togglePick(card) {
        var next = Object.assign({}, picked)
        if (next[card.key])
            delete next[card.key]
        else
            next[card.key] = true
        picked = next
    }
    // Every game from the anchor to this one, picked.
    function pickRun(index) {
        if (pickAnchor < 0 || pickAnchor >= shelf.count) {
            togglePick(shelf.card(index))
            return
        }
        var next = Object.assign({}, picked)
        for (var i = Math.min(pickAnchor, index); i <= Math.max(pickAnchor, index); ++i) {
            var card = shelf.card(i)
            if (pickable(card))
                next[card.key] = true
        }
        picked = next
    }
    function pickAll() {
        var next = ({})
        for (var i = 0; i < shelf.count; ++i) {
            var card = shelf.card(i)
            if (pickable(card))
                next[card.key] = true
        }
        picked = next
    }
    function stopPicking() {
        picking = false
        picked = ({})
        pickAnchor = -1
    }
    readonly property string consoleAddress: app.consoleAddress
    onConsoleAddressChanged: stopPicking()
    // The cards for some keys, as they are shown.
    function cardsFor(keys) {
        var out = []
        for (var i = 0; i < shelf.count; ++i) {
            var card = shelf.card(i)
            if (keys.indexOf(card.key) >= 0)
                out.push(card)
        }
        return out
    }
    // A button's action on the card it was shown for, never on a place in the
    // list, which may be read again meanwhile: the copy, a payload and a
    // removal ask first; the rest go at once.
    function run(action, card) {
        if (action === "copyToPc") {
            copyDialog.ask([card.key])
            return
        }
        if (action === "uninstall" || action === "uninstallUpdate") {
            uninstallDialog.ask(card, action)
            return
        }
        if (action === "runPayload") {
            runPayloadDialog.ask(card)
            return
        }
        if (action === "cheats") {
            cheatsDialog.begin(card, function () { details.show(card) })
            return
        }
        // An archive with a password: asked for here first.
        if ((action === "extract" || action === "extractOnly") && card.archiveLocked) {
            archivePassword.ask(card.name, false, function (password) {
                shelf.extractWithPassword(card.key, action === "extract", password)
            })
            return
        }
        shelf.act(card.key, action)
    }

    // A folder that holds things, none of them games, with "Only games" on.
    readonly property bool noGamesHere: !home && shelf.level !== "search" && shelf.onlyGames
                                        && shelf.total > 0 && shelf.query.length === 0 && shelf.filter === "all"

    function sectionLabel(section) {
        switch (section) {
        case "favorites": return qsTr("Favourites")
        case "console": return qsTr("Console")
        case "usb": return qsTr("USB drives")
        case "pc": return qsTr("This PC")
        case "custom": return qsTr("Your folders")
        case "places": return qsTr("Places")
        case "folders": return qsTr("Folders")
        case "games": return qsTr("Games and apps")
        case "extras": return qsTr("Updates and add-ons")
        case "payloads": return qsTr("Payloads")
        }
        return qsTr("Other files")
    }
    // The name of a console of the list, by its address.
    function consoleName(address) {
        for (var i = 0; i < app.consoles.length; ++i)
            if (app.consoles[i].address === address)
                return app.consoles[i].name || address
        return address
    }
    function actionLabel(action, card) {
        if (action.indexOf("copyTo:") === 0)
            return qsTr("Copy to %1").arg(consoleName(action.substring(7)))
        switch (action) {
        case "open": return qsTr("Open")
        case "install": return card.where === "console" ? qsTr("Install") : qsTr("Install on the console")
        case "send": return qsTr("Send to the console")
        case "sendFile": return qsTr("Send the disc file")
        case "convert": return qsTr("Convert and install")
        case "convertOnly": return card.where === "console" ? qsTr("Only convert (the package stays in this folder)")
                                                            : qsTr("Only convert")
        case "pack": return qsTr("Pack and install")
        case "packOnly": return qsTr("Only pack")
        case "joinParts": return qsTr("Join the parts and install")
        case "joinPartsOnly": return qsTr("Only join the parts")
        case "extract": return qsTr("Extract and install")
        case "extractOnly": return qsTr("Only extract")
        case "packPs5": return qsTr("Make a PS5 package and install")
        case "packPs5Only": return qsTr("Only make the PS5 package")
        case "installPending": return qsTr("Install from this PC")
        case "imagePs5": return qsTr("Make an image and mount it")
        case "imagePs5Only": return qsTr("Only make the image")
        case "sendImage": return qsTr("Send for ShadowMountPlus")
        case "mount": return qsTr("Put on the home screen")
        case "run": return qsTr("Run")
        case "runPayload": return qsTr("Run on the console")
        case "reveal": return qsTr("Show in its folder")
        case "delete": return qsTr("Delete from the console…")
        case "copyToPc": return qsTr("Copy to this PC")
        case "uninstall": return qsTr("Uninstall…")
        case "uninstallUpdate": return qsTr("Uninstall the update…")
        case "cheats": return app.installsFromConsole ? qsTr("Cheats") : qsTr("Cheats and patches")
        }
        return action
    }
    function actionHint(action, card) {
        if (action.indexOf("copyTo:") === 0)
            return qsTr("Copied to this PC (the game, its update and add-ons), then installed on %1, which becomes "
                        + "the console in use. A game from the store or a disc stays tied to its licence.")
                   .arg(consoleName(action.substring(7)))
        switch (action) {
        case "install": return card.where === "console" ? qsTr("The console installs it from where it is")
                                                        : qsTr("The console downloads it from this PC and installs it")
        case "send": return qsTr("Copied over FTP to the console's upload folder")
        case "sendFile": return qsTr("The disc image itself, copied over FTP")
        case "convert": return qsTr("Made into a PS4 package on this PC, sent and installed")
        case "convertOnly": return card.where === "console"
                                   ? qsTr("Made into a PS4 package on this PC and put back beside the disc")
                                   : qsTr("Made into a PS4 package, kept in the output folder")
        case "pack": return qsTr("Made into a .pkg on this PC (as its .gp4 says, when it has one), sent and installed")
        case "packOnly": return qsTr("Made into a .pkg, kept in the output folder")
        case "joinParts": return qsTr("Its %n part(s) checked against its header and joined into one package on "
                                      + "this PC, then sent and installed; the parts stay as they are", "", card.parts || 0)
        case "joinPartsOnly": return qsTr("Its parts joined into one package, kept in the output folder; the parts "
                                          + "stay as they are")
        case "extract": return card.archiveLocked
                               ? qsTr("Its password asked for, then extracted on this PC by 7-Zip (its parts joined "
                                      + "when it is in parts), sent and installed; the archive stays as it is")
                               : qsTr("Extracted on this PC by 7-Zip (its parts joined when it is in parts), sent and "
                                      + "installed; the archive stays as it is")
        case "extractOnly": return qsTr("Extracted by 7-Zip into the output folder; the archive stays as it is")
        case "packPs5": return qsTr("Made into a PS5 fake package on this PC by Packwright, sent and installed")
        case "packPs5Only": return qsTr("Made into a PS5 fake package by Packwright, kept in the output folder")
        case "installPending": return qsTr("The update and add-ons in this PC's places that the console does not have: %1")
                                      .arg(card.pendingText || "")
        case "imagePs5": return qsTr("Made into one .ffpkg image on this PC by Packwright, copied to /data/homebrew and "
                                     + "mounted by ShadowMountPlus: nothing is installed")
        case "imagePs5Only": return qsTr("Made into a .ffpkg image by Packwright, kept in the output folder")
        case "sendImage": return qsTr("Copied to /data/homebrew on the PS5; ShadowMountPlus mounts it and puts it on "
                                      + "the home screen")
        case "mount": return qsTr("Moved into the folder ShadowMountPlus mounts from, on the same drive")
        case "run": return qsTr("Sent to the console's loader now")
        case "runPayload": return qsTr("Sent from this PC to the console's loader now")
        case "copyToPc": return qsTr("The package the console installed it from, with its update and add-ons, copied over FTP")
        case "cheats": return app.installsFromConsole
                              ? qsTr("Cheat files from GoldHEN's and etaHEN's lists, for this PS5")
                              : qsTr("Cheat files and game patches for GoldHEN")
        }
        return ""
    }
    function actionIcon(action) {
        if (action.indexOf("copyTo:") === 0)
            return "copy"
        switch (action) {
        case "open": return "folder-open"
        case "install": return "download"
        case "send": case "sendFile": return "upload"
        case "convert": return "disc"
        case "convertOnly": return "package"
        case "pack": return "package-plus"
        case "packOnly": return "package"
        case "joinParts": return "package-plus"
        case "joinPartsOnly": return "package"
        case "extract": return "package-plus"
        case "extractOnly": return "package"
        case "packPs5": return "package-plus"
        case "packPs5Only": return "package"
        case "imagePs5": case "sendImage": return "home"
        case "installPending": return "download"
        case "imagePs5Only": return "disc"
        case "mount": return "home"
        case "run": case "runPayload": return "play"
        case "reveal": return "external-link"
        case "delete": return "trash"
        case "copyToPc": return "laptop"
        case "uninstall": case "uninstallUpdate": return "trash"
        case "cheats": return "sparkles"
        }
        return ""
    }
    function needsConsole(action, card) {
        if (card.where === "console")
            return action !== "reveal"
        return action === "install" || action === "send" || action === "sendFile"
               || action === "convert" || action === "pack" || action === "packPs5" || action === "imagePs5"
               || action === "sendImage" || action === "runPayload"
    }
    function kindText(card) {
        if (card.app) return card.platform === "ps4" ? qsTr("PS4 app or game folder") : qsTr("PS5 app or game folder")
        if (card.kind === "game" || (card.pieces || []).length > 0) return card.platform === "ps5" ? qsTr("PS5 game") : qsTr("PS4 game")
        if (card.kind === "installed") return card.platform === "ps5" ? qsTr("Installed PS5 game or app")
                                                                     : qsTr("Installed PS4 game or app")
        switch (card.kind) {
        case "package": if (card.platform === "ps5")
                            return card.category === "gp" || card.category === "gpd" ? qsTr("PS5 update")
                                 : card.category === "ac" ? qsTr("PS5 add-on") : qsTr("PS5 package")
                        return card.category === "gp" || card.category === "gpd" ? qsTr("PS4 update")
                             : card.category === "ac" ? qsTr("PS4 add-on")
                             : card.category === "gdt" ? qsTr("PS4 theme") : qsTr("PS4 package")
        case "disc": return card.platform === "ps2" ? qsTr("PS2 disc") : card.platform === "ps1" ? qsTr("PS1 disc")
                                                                                                : qsTr("Disc image")
        case "image": return qsTr("PS5 game image")
        case "payload": return qsTr("Payload")
        case "archive": return qsTr("Archive")
        case "folder": return qsTr("Folder")
        }
        return qsTr("File")
    }
    // Why what stands by itself does not go to the console (a game's own packages say it in its panel).
    function whyText(why) {
        switch (why) {
        case "installed": return qsTr("Installed")
        case "queued": return qsTr("In the queue")
        case "old": return qsTr("The console has a newer one")
        case "nogame": return qsTr("Needs the game")
        case "type": return qsTr("Only for PS5")
        }
        return ""
    }

    function select(index) {
        if (shelf.count === 0) {
            current = 0
            return
        }
        restoreKey = "" // chosen by hand while the way back was still read
        awaited = false
        current = Math.max(0, Math.min(shelf.count - 1, index))
        chosenKey = shelf.card(current).key || ""
        follow()
        list.positionViewAtIndex(shelf.rowOf(current), ListView.Contain)
    }
    function selectKey(key) {
        var at = shelf.indexOf(key)
        if (at >= 0)
            select(at)
        return at >= 0
    }
    function activate(index, modifiers) {
        var card = shelf.card(index)
        if (!card.card)
            return
        select(index)
        list.forceActiveFocus()
        if (picking && pickable(card)) {
            if ((modifiers || 0) & Qt.ShiftModifier)
                pickRun(index)
            else
                togglePick(card)
            pickAnchor = index
            return
        }
        if (card.card === "source" || card.card === "folder") {
            var keys = trail.slice()
            keys.push(card.key)
            trail = keys
            shelf.openCard(index)
        } else if (!inspecting) {
            // Beside the grid it shows by itself; narrower, in a dialog.
            details.show(card)
        }
    }
    function goBack() {
        if (home)
            return false
        var keys = trail.slice()
        restoreKey = keys.length > 0 ? keys.pop() : ""
        trail = keys
        shelf.back()
        return true
    }

    Binding { target: shelf; property: "columns"; value: view.home ? view.homeColumns : view.tileColumns }

    Connections {
        target: shelf
        function onPlaceOpened() {
            view.stopPicking()
            view.current = 0
            view.chosenKey = ""
            view.awaited = false
            list.positionViewAtBeginning()
            enter.restart()
            if (shelf.level === "home" && view.restoreKey.length === 0)
                view.trail = []
        }
        function onViewChanged() {
            if (view.restoreKey.length > 0 && view.selectKey(view.restoreKey))
                view.restoreKey = ""
            else
                view.keepChosen()
            view.readConsoleDown()
            view.follow()
        }
        function onStateChanged() {
            view.keepChosen()
            view.follow()
        }
        function onNotice(message, error) { toast.show(message, error) }
    }

    // What the page's head asks of the library (its actions live there).
    function organize() { organizeDialog.begin(shelf.title) }
    function addPlace(from) { addMenu.openFrom(from) }
    function managePlaces() { places.open() }
    function focusList() { list.forceActiveFocus() }
    // The first action the inspector offers (Esc comes back to the grid).
    function focusInspector() {
        var targets = [gameParts.button, mainAction, secondChip, dangerChip, gameMore, moreButton]
        for (var i = 0; i < targets.length; ++i)
            if (targets[i].visible && targets[i].enabled) {
                targets[i].forceActiveFocus(Qt.TabFocusReason)
                return
            }
    }
    // Keep what has the keyboard in the inspector's sight.
    Connections {
        target: view.Window.window
        function onActiveFocusItemChanged() {
            var item = view.Window.activeFocusItem
            var up = item
            while (up && up !== detailsBody)
                up = up.parent
            if (!view.inspecting || !up)
                return
            var top = item.mapToItem(detailsBody, 0, 0).y
            var room = inspectorSlot.height
            if (top < inspectorSlot.contentY)
                inspectorSlot.contentY = top
            else if (top + item.height > inspectorSlot.contentY + room)
                inspectorSlot.contentY = Math.min(top + item.height - room, inspectorSlot.contentHeight - room)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.space4

        // ── the place bar: the way back and where it is (Library › Console
        // library), the places' own actions, then what is shown — only
        // games or everything, the filter, the order. When the two halves do
        // not fit side by side, the filters take a line of their own.
        Item {
            id: placeBar
            Layout.fillWidth: true
            readonly property real lastNeed: Math.min(Math.ceil(lastCrumb.implicitWidth), Theme.footerStatusMin)
            readonly property real leftNeed: whereRow.implicitWidth - lastCrumb.implicitWidth + lastNeed
            readonly property bool stacked: width > 0 && filterRow.visible
                                            && leftNeed + Theme.space4 + filterRow.implicitWidth > width
            implicitHeight: stacked ? whereRow.implicitHeight + Theme.space2 + filterRow.implicitHeight
                                    : Math.max(whereRow.implicitHeight, filterRow.implicitHeight)

            RowLayout {
                id: whereRow
                y: placeBar.stacked ? 0 : Math.round((placeBar.height - height) / 2)
                width: placeBar.stacked || !filterRow.visible ? placeBar.width
                                                               : placeBar.width - filterRow.implicitWidth - Theme.space4
                spacing: Theme.space2
                StyledToolButton {
                    visible: !view.home
                    chip: true
                    iconName: "arrow-left"
                    Accessible.name: ToolTip.text
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Back (Esc)")
                    ToolTip.delay: Theme.tooltipDelay
                    onClicked: view.goBack()
                }
                // The path that leads back: the places above as links, the
                // one shown in bold.
                Repeater {
                    model: shelf.crumbs.length > 1 ? shelf.crumbs.slice(0, shelf.crumbs.length - 1) : []
                    RowLayout {
                        id: crumbRow
                        required property var modelData
                        required property int index
                        // The link's own padding takes the row's gap: every
                        // step of the path is as far from the next.
                        Layout.leftMargin: -Theme.space2
                        spacing: 0
                        StyledButton {
                            subtle: true
                            chip: true
                            leftPadding: Theme.space2
                            rightPadding: Theme.space2
                            asIs: true
                            text: crumbRow.modelData.title
                            maximumWidth: Theme.footerStatusMin
                            onClicked: {
                                view.trail = view.trail.slice(0, Math.max(0, crumbRow.index))
                                shelf.goTo(crumbRow.index)
                            }
                        }
                        Icon {
                            Layout.alignment: Qt.AlignVCenter
                            name: "chevron-right"
                            size: Theme.iconInline
                            color: Theme.textSecondary
                        }
                    }
                }
                ElideText {
                    id: lastCrumb
                    // Whole when there is room (a fractional width would cut it).
                    Layout.preferredWidth: Math.ceil(implicitWidth)
                    Layout.alignment: Qt.AlignVCenter
                    Layout.rightMargin: Theme.space1
                    text: shelf.crumbs.length > 0 ? shelf.crumbs[shelf.crumbs.length - 1].title : shelf.title
                    color: Theme.textPrimary
                    font: Theme.typeBodyStrong
                    Accessible.role: Accessible.Heading
                }
                StyledButton {
                    chip: true
                    iconName: "folder"
                    text: qsTr("Places")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Manage the places")
                    ToolTip.delay: Theme.tooltipDelay
                    onClicked: view.managePlaces()
                }
                StyledToolButton {
                    id: addPlaceButton
                    chip: true
                    iconName: "plus"
                    Accessible.name: ToolTip.text
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Add a place to the library")
                    ToolTip.delay: Theme.tooltipDelay
                    onClicked: view.addPlace(addPlaceButton)
                }
                // A folder of this PC: its packages renamed and put in order.
                StyledToolButton {
                    visible: shelf.canOrganize
                    chip: true
                    iconName: "list-ordered"
                    Accessible.name: ToolTip.text
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Organise the packages in this folder")
                    ToolTip.delay: Theme.tooltipDelay
                    onClicked: view.organize()
                }
                Item { Layout.fillWidth: true }
            }

            RowLayout {
                id: filterRow
                x: placeBar.stacked ? 0 : placeBar.width - width
                y: placeBar.stacked ? whereRow.implicitHeight + Theme.space2 : Math.round((placeBar.height - height) / 2)
                width: Math.min(implicitWidth, placeBar.width)
                spacing: Theme.space2
                // Only what holds games (and the folders on the way to
                // them), or everything the places hold.
                SegmentedControl {
                    slim: true
                    model: [qsTr("Only games"), qsTr("Everything")]
                    currentIndex: shelf.onlyGames ? 0 : 1
                    Accessible.name: qsTr("What the places show")
                    onActivated: (index) => shelf.onlyGames = index === 0
                }
                StyledButton {
                    id: filterButton
                    visible: !view.home
                    chip: true
                    iconName: "filter"
                    opensMenu: true
                    text: shelf.filter === "pending" ? qsTr("New on this PC")
                        : shelf.filter === "games" ? qsTr("Games") : shelf.filter === "pkg" ? qsTr("PKG files")
                        : shelf.filter === "folders" ? qsTr("Folders") : shelf.filter === "other" ? qsTr("Other")
                        : qsTr("Filter")
                    onClicked: filterMenu.openFrom(filterButton)
                }
                StyledButton {
                    id: sortButton
                    visible: !view.home
                    chip: true
                    iconName: "arrow-up-down"
                    opensMenu: true
                    text: shelf.sort === "name" ? qsTr("Name") : shelf.sort === "date" ? qsTr("Date") : qsTr("Type")
                    onClicked: sortMenu.openFrom(sortButton)
                }
            }
        }

        // ── the grid, and beside it the inspector
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: Theme.space6

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                ListView {
                    id: list
                    anchors.fill: parent
                    // Room for the focus ring around the tiles on the edge.
                    anchors.leftMargin: -Theme.space1
                    anchors.rightMargin: -Theme.space1
                    // The bar of what to do with the games picked has the foot to itself.
                    anchors.bottomMargin: pickBar.visible ? pickBar.height + 2 * Theme.space4 : 0
                    bottomMargin: Theme.space4
                    clip: true
                    focus: true
                    model: shelf.rows
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ThemedScrollBar { policy: ScrollBar.AsNeeded }
                    activeFocusOnTab: true
                    Accessible.role: Accessible.List
                    Accessible.name: shelf.title

                    // A new place comes in with a fade (Motion Full and Reduced).
                    NumberAnimation {
                        id: enter
                        target: list
                        property: "opacity"
                        from: 0
                        to: 1
                        duration: Theme.normal
                        easing.type: Easing.BezierSpline
                        easing.bezierCurve: Theme.ease
                    }

                    Keys.onPressed: (event) => {
                        var handled = true
                        switch (event.key) {
                        case Qt.Key_Left: view.select(view.current - 1); break
                        case Qt.Key_Right: view.select(view.current + 1); break
                        case Qt.Key_Up: view.select(shelf.neighbour(view.current, -1)); break
                        case Qt.Key_Down: view.select(shelf.neighbour(view.current, 1)); break
                        case Qt.Key_Home: view.select(0); break
                        case Qt.Key_End: view.select(shelf.count - 1); break
                        case Qt.Key_Return:
                        case Qt.Key_Enter:
                        case Qt.Key_Space: {
                            if (view.awaited)
                                break
                            var kind = shelf.card(view.current).card
                            view.activate(view.current, event.modifiers)
                            // Beside the grid, Enter goes on to the game's actions.
                            if (view.inspecting && !view.picking && kind !== "source" && kind !== "folder")
                                view.focusInspector()
                            break
                        }
                        case Qt.Key_Escape:
                            if (view.picking) {
                                view.stopPicking()
                                break
                            }
                            handled = view.goBack()
                            break
                        case Qt.Key_Backspace: handled = view.goBack(); break
                        default:
                            if (view.picking && event.matches(StandardKey.SelectAll)) {
                                view.pickAll()
                            } else if (event.matches(StandardKey.Find) && view.searchField) {
                                view.searchField.forceActiveFocus()
                                view.searchField.selectAll()
                            } else
                                handled = false
                        }
                        event.accepted = handled
                    }

                    delegate: Item {
                        id: row
                        required property string header
                        required property int count
                        required property var cards
                        readonly property bool hidden: row.header.length === 0 && view.hiddenRow(row.cards)
                        readonly property bool banner: row.header === "console" && view.consoleDown
                        width: list.width
                        height: hidden ? 0 : row.header.length > 0
                                ? Theme.space10 + (banner ? consoleBanner.height + Theme.space3 : 0)
                                : view.cellHeight
                        visible: !hidden

                        // A section's heading: its name and how many, as a
                        // group label and a count tag.
                        RowLayout {
                            visible: row.header.length > 0
                            x: Theme.space1
                            // The tag's height with or without it: one baseline for every heading.
                            height: Theme.tagHeight
                            y: Theme.space10 - Theme.space3 - height
                            spacing: Theme.space2
                            Text {
                                textFormat: Text.PlainText
                                text: view.sectionLabel(row.header)
                                color: Theme.accentLabels ? Theme.groupLabelText : Theme.textPrimary
                                font: Theme.typeGroupLabel
                                Accessible.role: Accessible.Heading
                            }
                            Tag {
                                visible: !row.banner
                                text: row.count
                                mono: true
                            }
                        }
                        // The console does not answer: said once, over its places.
                        Banner {
                            id: consoleBanner
                            visible: row.banner
                            x: Theme.space1
                            y: Theme.space10
                            width: list.width - 2 * Theme.space1
                            tone: "error"
                            text: qsTr("%1 is not answering: its places come back when it answers. Check that it is "
                                       + "on, on this network, and that its FTP is running.").arg(app.consoleName)
                            StyledButton {
                                chip: true
                                primary: true
                                iconName: "refresh"
                                text: qsTr("Try again")
                                onClicked: {
                                    app.checkServicesNow()
                                    shelf.refresh()
                                }
                            }
                            StyledButton {
                                chip: true
                                text: qsTr("Console settings")
                                onClicked: window.openSettings(0)
                            }
                        }

                        Row {
                            visible: row.header.length === 0
                            x: Theme.space1
                            spacing: 0
                            Repeater {
                                model: row.header.length === 0 && !row.hidden ? row.cards : []
                                delegate: Item {
                                    id: cell
                                    required property var modelData
                                    width: view.cellWidth
                                    height: view.cellHeight
                                    readonly property bool picked: !view.awaited && view.current === modelData.index

                                    SourceCard {
                                        visible: cell.modelData.card === "source"
                                        width: view.placeWidth
                                        height: Theme.placeCardHeight
                                        info: visible ? cell.modelData : ({})
                                        selected: cell.picked
                                        focused: list.activeFocus
                                        onActivated: (modifiers) => view.activate(cell.modelData.index, modifiers)
                                    }
                                    FolderCard {
                                        visible: cell.modelData.card === "folder"
                                        info: visible ? cell.modelData : ({})
                                        selected: cell.picked
                                        focused: list.activeFocus
                                        onActivated: (modifiers) => view.activate(cell.modelData.index, modifiers)
                                    }
                                    TitleCard {
                                        visible: cell.modelData.card === "title"
                                        info: visible ? cell.modelData : ({})
                                        whyText: view.whyText(info.why || "")
                                        selected: cell.picked
                                        focused: list.activeFocus
                                        picking: view.picking && view.pickable(cell.modelData)
                                        checked: view.picked[cell.modelData.key] === true
                                        onActivated: (modifiers) => view.activate(cell.modelData.index, modifiers)
                                    }
                                }
                            }
                        }
                    }
                }

                // ── what to do with the games picked, on a pill under
                // the grid
                ShelfTile.SelectionBar {
                    id: pickBar
                    visible: view.picking
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: Theme.space4
                    z: 5
                    readonly property int count: view.pickedKeys.length
                    hint: count === 0
                    text: count === 0 ? qsTr("Click the games to pick them; Shift+click picks a run")
                                      : qsTr("%n picked", "", count)
                    StyledButton {
                        chip: true
                        subtle: true
                        text: qsTr("Pick all")
                        onClicked: view.pickAll()
                    }
                    StyledButton {
                        visible: (view.batch.copyToPc || 0) > 0
                        chip: true
                        text: qsTr("Copy to this PC (%1)").arg(view.batch.copyToPc || 0)
                        iconName: "laptop"
                        primary: (view.batch.install || 0) === 0
                        enabled: app.canUseFtp
                        onClicked: copyDialog.ask(view.pickedKeys)
                    }
                    StyledButton {
                        visible: (view.batch["delete"] || 0) > 0
                        chip: true
                        text: qsTr("Delete (%1)").arg(view.batch["delete"] || 0)
                        iconName: "trash"
                        danger: true
                        enabled: app.canUseFtp
                        onClicked: bulkRemoval.ask(view.pickedKeys)
                    }
                    StyledButton {
                        visible: (view.batch.convertOnly || 0) > 0
                        chip: true
                        text: qsTr("Only convert (%1)").arg(view.batch.convertOnly || 0)
                        iconName: "package"
                        onClicked: {
                            shelf.actMany(view.pickedKeys, "convertOnly")
                            view.stopPicking()
                        }
                    }
                    StyledButton {
                        visible: (view.batch.install || 0) > 0
                        chip: true
                        primary: true
                        text: (view.batch.converts || 0) > 0
                              ? qsTr("Convert and install (%1)").arg(view.batch.install || 0)
                              : qsTr("Install (%1)").arg(view.batch.install || 0)
                        iconName: (view.batch.converts || 0) > 0 ? "disc" : "download"
                        enabled: app.canUseFtp || app.canInstallDirectly
                        ToolTip.visible: hovered
                        ToolTip.delay: Theme.tooltipDelay
                        ToolTip.text: qsTr("Discs are converted and app folders packed first, one after the other; "
                                           + "then each goes to the console and is installed")
                        onClicked: {
                            shelf.actMany(view.pickedKeys, "install")
                            view.stopPicking()
                        }
                    }
                    StyledToolButton {
                        chip: true
                        iconName: "close"
                        Accessible.name: ToolTip.text
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Pick none")
                        ToolTip.delay: Theme.tooltipDelay
                        onClicked: view.stopPicking()
                    }
                }

                // ── being read: the shape of the tiles about to come, as
                // many as the first rows hold
                Grid {
                    id: skeletons
                    x: list.x + Theme.space1
                    y: list.y + Theme.space10
                    visible: shelf.loading && shelf.count === 0 && !view.home
                    columns: view.tileColumns
                    columnSpacing: Theme.gameTileGap
                    rowSpacing: Theme.gameTileGap
                    readonly property int rows: Math.max(1, Math.min(3, Math.ceil((parent.height - y) / view.cellHeight)))
                    Repeater {
                        model: skeletons.visible ? skeletons.columns * skeletons.rows : 0
                        SkeletonTile {
                            required property int index
                            delay: (index % skeletons.columns) * Theme.fast
                        }
                    }
                }

                // ── nothing to show, and why
                StateView {
                    anchors.centerIn: parent
                    width: Math.min(Theme.stateViewWidth, parent.width - 2 * Theme.space4)
                    visible: shelf.count === 0 && !shelf.loading
                    kind: shelf.gone || shelf.message.length > 0 ? "error" : "empty"
                    title: shelf.gone || shelf.message.length > 0 ? qsTr("This place cannot be read")
                           : shelf.level === "search" ? qsTr("Nothing found")
                           : view.home ? qsTr("No places yet")
                           : view.noGamesHere ? qsTr("No games here")
                           : qsTr("Nothing to show")
                    text: shelf.message.length > 0 ? shelf.message
                        : shelf.level === "search" ? qsTr("Nothing found for “%1” in the places searched.").arg(shelf.query)
                        : view.home ? qsTr("No places yet: add a folder of this PC, a drive or a folder of the console.")
                        : view.noGamesHere ? qsTr("No games here. Everything shows all this folder holds.")
                        : shelf.total > 0 ? qsTr("Nothing here with this filter or search.")
                        : qsTr("Nothing here the library shows: no games, apps, folders or payloads.")
                    StyledButton {
                        id: emptyAdd
                        visible: view.home && shelf.level !== "search" && !shelf.gone
                        text: qsTr("Add a place")
                        iconName: "plus"
                        primary: true
                        large: true
                        onClicked: view.addPlace(emptyAdd)
                    }
                    StyledButton {
                        visible: view.noGamesHere && !shelf.loading
                        text: qsTr("Show everything")
                        iconName: "folder-open"
                        primary: true
                        large: true
                        onClicked: shelf.onlyGames = false
                    }
                    StyledButton {
                        visible: shelf.gone || shelf.message.length > 0
                        text: qsTr("Try again")
                        iconName: "refresh"
                        primary: !shelf.gone
                        large: true
                        onClicked: shelf.refresh()
                    }
                    StyledButton {
                        visible: shelf.gone
                        text: qsTr("Back to the library")
                        iconName: "home"
                        primary: true
                        large: true
                        onClicked: {
                            view.trail = []
                            shelf.home()
                        }
                    }
                }
            }

            // The inspector: the game picked, beside the grid, as high as
            // what it holds (it scrolls in a short window).
            Plate {
                id: inspector
                visible: view.inspecting
                Layout.preferredWidth: Theme.gamesInspector
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: Theme.space10 - Theme.space3 - Theme.tagHeight
                Layout.preferredHeight: Math.min(inspectorSlot.contentHeight + 2 * Theme.cardPadding,
                                                 parent.height - Layout.topMargin)
                Accessible.role: Accessible.Pane
                Accessible.name: details.card.title || ""
                Flickable {
                    id: inspectorSlot
                    anchors.fill: parent
                    anchors.margins: Theme.cardPadding
                    clip: true
                    contentWidth: width
                    contentHeight: detailsBody.implicitHeight
                    boundsBehavior: Flickable.StopAtBounds
                    // In the card's padding, and always in sight when there
                    // is more than shows.
                    ScrollBar.vertical: ThemedScrollBar {
                        parent: inspector
                        x: inspector.width - width - Theme.space1
                        y: Theme.cardPadding
                        height: inspectorSlot.height
                        policy: inspectorSlot.contentHeight > inspectorSlot.height ? ScrollBar.AlwaysOn
                                                                                   : ScrollBar.AlwaysOff
                    }
                }
            }
        }
    }

    // ── a game's details and what can be done with it: in the inspector
    // beside the grid, or in a dialog on a narrow page (one body, moved
    // between the two). Its picture, what it is, its facts in two columns,
    // where it is, one line about it (the rest under Learn more), the main
    // action at the full width, then the second, the destructive one in
    // the danger colour and the rest under "⋯".
    QtObject {
        id: details
        property var card: ({})
        function show(c) {
            card = c
            noteOpen = false
            if (!view.inspecting)
                detailsDialog.open()
        }
        function close() { detailsDialog.close() }
        property bool noteOpen: false
        onCardChanged: noteOpen = false
        readonly property bool isTitle: card.card === "title"
        // A game with its packages listed one by one: they say what is there and what goes.
        readonly property bool isGame: (card.pieces || []).length > 0
        // What can be done now: what needs the console waits for it.
        readonly property var usable: (card.actions || []).filter(function (a) {
            return !view.needsConsole(a, card) || app.canUseFtp
                   || (a === "install" && card.where !== "console" && app.canInstallDirectly)
        })
        readonly property var secondary: ["reveal", "sendFile", "delete", "uninstall", "uninstallUpdate"]
        readonly property var mainActions: {
            if (isGame)
                return []
            var main = usable.filter(function (a) { return secondary.indexOf(a) < 0 }).slice(0, 2)
            if (main.length === 0) {
                var shown = usable.filter(function (a) { return a !== "delete" && a !== "uninstall" })
                if (shown.length > 0)
                    main = [shown[0]]
            }
            return main
        }
        // The destructive one, in sight: uninstall, or else delete.
        readonly property string dangerAction: isGame ? "" : usable.indexOf("uninstall") >= 0 ? "uninstall"
                                             : usable.indexOf("delete") >= 0 ? "delete" : ""
        readonly property var moreActions: usable.filter(function (a) {
            return mainActions.indexOf(a) < 0 && a !== dangerAction
                   && !(isGame && (a === "install" || a === "installPending"))
        })
        readonly property bool isPackage: (card.ext || "") === ".pkg" && card.readable !== false
        // An official package, or a firmware above the PS4's: before it goes.
        readonly property string packageWarning: isPackage
            ? app.packageWarning(card.official === true, card.firmwareValue || 0, card.category || "",
                                 card.platform === "ps5")
            : ""
        readonly property var facts: isGame ? [] : [
            [qsTr("Title ID"), card.titleId || "", true],
            [qsTr("Serial"), card.serial || "", true],
            [qsTr("Version"), card.version || "", true],
            [qsTr("Firmware"), card.firmware ? qsTr("%1 or newer").arg(card.firmware) : "", true],
            [qsTr("Size"), card.sizeText || "", true],
            [qsTr("On the console"), card.partsText || ""],
            [qsTr("New on this PC"), card.pendingText || ""],
            [qsTr("Changed"), card.dateText || "", true],
            [qsTr("Where"), card.sourceName || ""],
            [qsTr("File"), card.name || "", true]
        ].filter(function (pair) { return pair[1].length > 0 })
        // The note's first sentence; the rest under Learn more.
        readonly property string note: card.note || ""
        readonly property string noteShort: {
            var m = note.match(/^(.+?[.!?])\s/)
            return m ? m[1] : note
        }
        function act(action) {
            if (action === "delete") {
                removal.ask(card)
                return
            }
            if (action === "open") {
                if (view.selectKey(card.key))
                    view.activate(view.current, 0) // it keeps the way back
            } else {
                view.run(action, card)
            }
            if (action !== "uninstall" && action !== "uninstallUpdate")
                close()
        }
    }

    ColumnLayout {
        id: detailsBody
        enabled: !view.awaited // nothing can be done with what is not in the list yet
        parent: view.inspecting ? inspectorSlot.contentItem : dialogSlot
        width: parent ? parent.width : 0
        spacing: Theme.space3
        Keys.onEscapePressed: (event) => {
            if (view.inspecting)
                view.focusList()
            else
                event.accepted = false
        }

        // What it is: the picture, the kind over the name, its state (in
        // the dialog its header says the kind and the name).
        RowLayout {
            visible: view.inspecting || details.card.installed === true || details.isPackage || details.isGame
            Layout.fillWidth: true
            spacing: Theme.space3
            CoverArt {
                Layout.alignment: Qt.AlignTop
                implicitWidth: Theme.gameArt
                implicitHeight: Theme.gameArt
                crop: true
                radius: Theme.radiusRow
                picture: details.card.picture || ""
                placeholder: details.card.card === "folder" ? "folder" : (details.card.placeholder || "bd")
                label: ""
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                spacing: Theme.space1
                // In the dialog its header says these.
                ElideText {
                    visible: view.inspecting && !details.isGame
                    Layout.fillWidth: true
                    text: details.card.card === "folder" ? qsTr("Folder") : view.kindText(details.card)
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                }
                ElideText {
                    visible: view.inspecting
                    Layout.fillWidth: true
                    text: details.card.title || details.card.name || ""
                    color: Theme.textPrimary
                    font: Theme.typeCardTitle
                    Accessible.role: Accessible.Heading
                }
                ElideText {
                    visible: details.isGame
                    Layout.fillWidth: true
                    text: view.kindText(details.card) + " · " + (details.card.titleId || "")
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                }
                Tag {
                    visible: details.isGame
                    text: gameParts.stateTag.text
                    tone: gameParts.stateTag.tone
                    iconName: gameParts.stateTag.icon
                    maximumWidth: parent.width
                }
                // Its state, as tags: installed, or why it does not go, and for
                // a package whether it is from the store or a fake one.
                Flow {
                    Layout.fillWidth: true
                    visible: !details.isGame && (details.card.installed === true || details.isPackage || (details.card.why || "").length > 0)
                    spacing: Theme.space1
                    Tag {
                        visible: text.length > 0 && details.card.installed !== true
                        text: view.whyText(details.card.why || "")
                        tone: details.card.why === "installed" ? "ok" : details.card.why === "queued" ? "info" : "warn"
                        iconName: details.card.why === "installed" ? "check" : details.card.why === "queued" ? "arrow-up-down" : "warning"
                        maximumWidth: parent.width
                    }
                    Tag {
                        visible: details.card.installed === true
                        text: qsTr("Installed")
                        tone: "ok"
                        iconName: "check"
                    }
                    Tag {
                        visible: details.isPackage
                        text: details.card.official === true ? qsTr("Official (store)") : qsTr("Fake (fpkg)")
                        tone: details.card.official === true ? "warn" : "neutral"
                    }
                }
            }
            StyledToolButton {
                id: gameMore
                Layout.alignment: Qt.AlignTop
                visible: details.isGame && details.moreActions.length > 0
                chip: true
                iconName: "more"
                Accessible.name: ToolTip.text
                ToolTip.visible: hovered
                ToolTip.text: details.moreActions.map(function (a) { return view.actionLabel(a, details.card) }).join(", ")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: moreMenu.openFrom(gameMore)
            }
        }

        GameParts {
            id: gameParts
            visible: details.isGame
            Layout.fillWidth: true
            card: details.isGame ? details.card : ({})
            onInstall: (paths) => {
                shelf.installPieces(details.card.key, paths)
                details.close()
            }
            onConsoles: consolesDialog.ask(details.card)
        }

        // What it is, as a ledger: the names in one column, the values in
        // the next (mono where they are technical).
        Column {
            Layout.fillWidth: true
            visible: details.facts.length > 0
            Repeater {
                model: details.facts
                delegate: ShelfTile.FactRow {
                    required property var modelData
                    width: parent.width
                    label: modelData[0]
                    value: modelData[1]
                    mono: modelData[2] === true
                }
            }
        }

        // Where it is, whole in its tooltip.
        Rectangle {
            visible: !details.isGame && (details.card.path || "").length > 0
            Layout.fillWidth: true
            implicitHeight: Theme.controlHeight
            radius: Theme.radiusRow
            color: Theme.surfaceSunken
            border.width: Theme.hairline
            border.color: Theme.strokeSubtle
            ElideText {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: Theme.space3
                anchors.rightMargin: Theme.space3
                anchors.verticalCenter: parent.verticalCenter
                text: details.card.path || ""
                color: Theme.textSecondary
                font: Theme.typeMonoSmall
                elide: Text.ElideMiddle
            }
        }

        // One line about it; the rest when asked.
        ColumnLayout {
            visible: details.note.length > 0
            Layout.fillWidth: true
            spacing: 0
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: details.noteOpen ? details.note : details.noteShort
                color: Theme.textSecondary
                font: Theme.typeCaption
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineCaption
                wrapMode: Text.WordWrap
            }
            StyledButton {
                visible: details.noteShort !== details.note
                subtle: true
                link: true
                chip: true
                text: details.noteOpen ? qsTr("Show less") : qsTr("Learn more")
                onClicked: details.noteOpen = !details.noteOpen
            }
        }

        // A PS5 game made into a package: Packwright, found or not, and
        // where it is.
        RowLayout {
            visible: (details.card.actions || []).indexOf("packPs5Only") >= 0
            Layout.fillWidth: true
            spacing: Theme.space2
            Icon {
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: Math.round((Theme.lineCaption - height) / 2)
                name: games.packwright.length > 0 ? "check" : "info"
                size: Theme.iconInline
                color: games.packwright.length > 0 ? Theme.ok : Theme.textSecondary
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: games.packwright.length > 0 ? qsTr("Packwright: %1").arg(games.packwright)
                                                  : qsTr("Packwright is not installed: it makes the PS5 packages "
                                                         + "and images (free, from github.com/itsmemac/Packwright).")
                color: Theme.textSecondary
                font: Theme.typeCaption
                // Words whole; a long path breaks where it must.
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            }
            StyledButton {
                Layout.alignment: Qt.AlignTop
                text: qsTr("Choose…")
                chip: true
                onClicked: packwrightDialog.open()
            }
        }
        RowLayout {
            visible: details.packageWarning.length > 0
            Layout.fillWidth: true
            spacing: Theme.space2
            Icon {
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: Math.round((Theme.lineCaption - height) / 2)
                name: "warning"
                size: Theme.iconInline
                color: Theme.warn
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: details.packageWarning
                color: Theme.warnText
                font: Theme.typeCaption
                wrapMode: Text.WordWrap
            }
        }

        // The main action, at the full width.
        StyledButton {
            id: mainAction
            visible: details.mainActions.length > 0
            Layout.fillWidth: true
            Layout.topMargin: Theme.space1
            readonly property string what: details.mainActions.length > 0 ? details.mainActions[0] : ""
            text: view.actionLabel(what, details.card)
            iconName: view.actionIcon(what)
            primary: what !== "reveal"
            ToolTip.visible: hovered && view.actionHint(what, details.card).length > 0
            ToolTip.text: view.actionHint(what, details.card)
            ToolTip.delay: Theme.tooltipDelay
            onClicked: details.act(what)
        }
        // The second, the destructive one, and the rest under "⋯" at the
        // row's end, on one line; when the second does not fit beside them it
        // takes a line of its own above them, whole. Placed by hand: a
        // GridLayout squeezed the chips when the second moved to its own line.
        Item {
            id: chipRow
            Layout.fillWidth: true
            visible: !details.isGame && (details.mainActions.length > 1 || details.dangerAction.length > 0 || details.moreActions.length > 0)
            implicitHeight: split ? secondChip.height + Theme.space2 + Theme.chipHeight : Theme.chipHeight
            readonly property real tailWidth: (dangerChip.visible ? dangerChip.naturalWidth + Theme.space2 : 0)
                                              + (moreButton.visible ? moreButton.implicitWidth + Theme.space2 : 0)
            readonly property bool split: secondChip.visible && tailWidth > 0
                                          && secondChip.naturalWidth + tailWidth > width
            // The line the danger chip and "⋯" sit on.
            readonly property real tailY: split ? secondChip.height + Theme.space2 : 0
            StyledButton {
                id: secondChip
                visible: details.mainActions.length > 1
                readonly property string what: details.mainActions.length > 1 ? details.mainActions[1] : ""
                chip: true
                maximumWidth: chipRow.width
                text: view.actionLabel(what, details.card)
                iconName: view.actionIcon(what)
                ToolTip.visible: hovered && view.actionHint(what, details.card).length > 0
                ToolTip.text: view.actionHint(what, details.card)
                ToolTip.delay: Theme.tooltipDelay
                onClicked: details.act(what)
            }
            StyledButton {
                id: dangerChip
                x: secondChip.visible && !chipRow.split ? secondChip.width + Theme.space2 : 0
                y: chipRow.tailY
                visible: details.dangerAction.length > 0
                chip: true
                danger: true
                maximumWidth: chipRow.width - x - (moreButton.visible ? moreButton.width + Theme.space2 : 0)
                text: view.actionLabel(details.dangerAction, details.card)
                iconName: view.actionIcon(details.dangerAction)
                onClicked: details.act(details.dangerAction)
            }
            StyledToolButton {
                id: moreButton
                x: chipRow.width - width
                y: chipRow.tailY
                visible: details.moreActions.length > 0
                chip: true
                iconName: "more"
                Accessible.name: ToolTip.text
                ToolTip.visible: hovered
                ToolTip.text: details.moreActions.map(function (a) { return view.actionLabel(a, details.card) }).join(", ")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: moreMenu.openFrom(moreButton)
            }
        }
        RowLayout {
            visible: !details.isGame && details.usable.length < (details.card.actions || []).length
            Layout.fillWidth: true
            spacing: Theme.space2
            Icon {
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: Math.round((Theme.lineCaption - height) / 2)
                name: "plug"
                size: Theme.iconInline
                color: Theme.textSecondary
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: qsTr("More can be done with it once a console's FTP answers.")
                color: Theme.textSecondary
                font: Theme.typeCaption
                wrapMode: Text.WordWrap
            }
        }
    }

    StyledMenu {
        id: moreMenu
        background: Plate {
            implicitWidth: Theme.listRowWidth
            level: "overlay"
        }
        Instantiator {
            model: details.moreActions
            delegate: StyledMenuItem {
                required property string modelData
                enabled: !view.awaited
                text: view.actionLabel(modelData, details.card)
                iconName: view.actionIcon(modelData)
                danger: modelData === "delete" || modelData === "uninstall" || modelData === "uninstallUpdate"
                onTriggered: details.act(modelData)
            }
            onObjectAdded: (index, object) => moreMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => moreMenu.removeItem(object)
        }
    }

    // A narrow page: the same details in a dialog.
    GlassDialog {
        id: detailsDialog
        size: "small"
        eyebrow: details.card.card === "folder" ? qsTr("Folder") : view.kindText(details.card)
        title: details.card.title || details.card.name || ""
        contentItem: GlassDialog.Body {
            Item {
                id: dialogSlot
                Layout.fillWidth: true
                implicitHeight: detailsBody.implicitHeight
            }
        }
        onClosed: list.forceActiveFocus()
    }

    // ── menus
    StyledMenu {
        id: filterMenu
        Instantiator {
            model: [["all", qsTr("All")], ["games", qsTr("Games found")], ["pkg", qsTr("PKG files")],
                    ["folders", qsTr("Folders")], ["other", qsTr("Other supported files")],
                    ["pending", qsTr("Updates and add-ons on this PC")]]
            delegate: StyledMenuItem {
                required property var modelData
                text: modelData[1]
                iconName: shelf.filter === modelData[0] ? "check" : ""
                onTriggered: shelf.filter = modelData[0]
            }
            onObjectAdded: (index, object) => filterMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => filterMenu.removeItem(object)
        }
    }
    StyledMenu {
        id: sortMenu
        Instantiator {
            model: [["type", qsTr("By type (in sections)")], ["name", qsTr("By name")], ["date", qsTr("Newest first")]]
            delegate: StyledMenuItem {
                required property var modelData
                text: modelData[1]
                iconName: shelf.sort === modelData[0] ? "check" : ""
                onTriggered: shelf.sort = modelData[0]
            }
            onObjectAdded: (index, object) => sortMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => sortMenu.removeItem(object)
        }
    }
    StyledMenu {
        id: addMenu
        function has(id) {
            for (var i = 0; i < shelf.locations.length; ++i)
                if (shelf.locations[i].id === id)
                    return true
            return false
        }
        StyledMenuItem {
            text: qsTr("A folder of this PC…")
            iconName: "folder-open"
            onTriggered: folderDialog.open()
        }
        StyledMenuItem {
            text: qsTr("A folder of the console…")
            iconName: "gamepad"
            enabled: app.consoleName.length > 0
            onTriggered: consoleFolder.open()
        }
        MenuSeparator {
            contentItem: Rectangle { implicitHeight: Theme.hairline; color: Theme.divider }
        }
        StyledMenuItem {
            text: qsTr("Desktop")
            iconName: "laptop"
            enabled: !addMenu.has("preset-desktop")
            onTriggered: shelf.addPreset("desktop")
        }
        StyledMenuItem {
            text: qsTr("Downloads")
            iconName: "download"
            enabled: !addMenu.has("preset-downloads")
            onTriggered: shelf.addPreset("downloads")
        }
        StyledMenuItem {
            text: qsTr("Documents")
            iconName: "file"
            enabled: !addMenu.has("preset-documents")
            onTriggered: shelf.addPreset("documents")
        }
        StyledMenuItem {
            text: qsTr("The console's data/pkg")
            iconName: "package"
            enabled: !addMenu.has("preset-console-pkg") && app.consoleName.length > 0
            onTriggered: shelf.addPreset("console-pkg")
        }
        MenuSeparator {
            contentItem: Rectangle { implicitHeight: Theme.hairline; color: Theme.divider }
        }
        Instantiator {
            model: shelf.volumes
            delegate: StyledMenuItem {
                required property var modelData
                text: qsTr("Drive %1").arg(modelData.name)
                iconName: modelData.removable ? "usb" : "hard-drive"
                onTriggered: shelf.addPlace(modelData.path, "pc")
            }
            onObjectAdded: (index, object) => addMenu.addItem(object)
            onObjectRemoved: (index, object) => addMenu.removeItem(object)
        }
    }

    OrganizeDialog { id: organizeDialog }

    CheatsDialog { id: cheatsDialog }

    ArchivePasswordDialog { id: archivePassword }

    FolderDialog {
        id: folderDialog
        title: qsTr("A folder for the library")
        onAccepted: shelf.addFolder(selectedFolder)
    }

    // ── a console folder, by its path
    GlassDialog {
        id: consoleFolder
        size: "small"
        eyebrow: qsTr("Add a place")
        title: qsTr("A folder of the console")
        onOpened: {
            consolePath.text = "/data/"
            consolePath.forceActiveFocus()
        }
        function add() {
            shelf.addPlace(consolePath.text, "console")
            consoleFolder.close()
        }
        contentItem: GlassDialog.Body {
            spacing: Theme.space3
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeBody
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineBody
                text: qsTr("Its path on the console, as the Files (FTP) tab in Transfers shows it: /data/games, /mnt/usb0/games…")
            }
            StyledField {
                id: consolePath
                Layout.fillWidth: true
                mono: true
                Accessible.name: qsTr("A folder of the console")
                onAccepted: if (consolePath.text.trim().length > 1) consoleFolder.add()
            }
        }
        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Cancel")
                onClicked: consoleFolder.close()
            }
            StyledButton {
                text: qsTr("Add")
                primary: true
                enabled: consolePath.text.trim().length > 1
                onClicked: consoleFolder.add()
            }
        }
    }

    // ── a file deleted from the console, asked first
    ConfirmDialog {
        id: removal
        property var card: ({ name: "" })
        property string address: "" // the console it is on
        function ask(c) {
            card = c
            address = app.consoleAddress
            open()
        }
        eyebrow: qsTr("Library")
        heading: qsTr("Delete %1 from the console?").arg(removal.card.name)
        body: qsTr("The file goes from the console. What was installed from it stays installed.")
        confirmText: qsTr("Delete")
        confirmIcon: "trash"
        onConfirmed: {
            shelf.act(removal.card.key, "delete", removal.address)
            details.close()
        }
    }

    ConsolesDialog {
        id: consolesDialog
        objectName: "consolesDialog"
    }

    // ── a payload of this PC, run on the console: any file, after the warning
    ConfirmDialog {
        id: runPayloadDialog
        objectName: "runPayloadDialog"
        property string name: ""
        property string address: "" // the console it was asked for
        function ask(card) {
            payload = card.key
            name = card.name || ""
            address = app.consoleAddress
            open()
        }
        eyebrow: qsTr("Library")
        heading: qsTr("Run this payload on the console?")
        // The name here, where it wraps whole whatever its length.
        body: runPayloadDialog.name + "\n\n" + qsTr("It goes from this PC to the loader of %1 now.").arg(app.consoleName)
        warning: qsTr("This runs code on the console, at your own risk.")
        confirmText: qsTr("Run")
        confirmIcon: "play"
        onConfirmed: (key) => shelf.act(key, "runPayload", address)
    }

    // ── the files picked, deleted from the console together, asked first
    ConfirmDialog {
        id: bulkRemoval
        property var keys: []
        property var names: []
        function ask(picked) {
            var cards = view.cardsFor(picked).filter(function (c) {
                return (c.actions || []).indexOf("delete") >= 0
            })
            keys = cards.map(function (c) { return c.key })
            names = cards.map(function (c) { return c.name })
            if (keys.length > 0)
                open()
        }
        readonly property string list: {
            var shown = names.slice(0, 4)
            var more = names.length - shown.length
            return shown.join(", ") + (more > 0 ? " " + qsTr("and %n more", "", more) : "")
        }
        eyebrow: qsTr("Library")
        heading: qsTr("Delete %n file(s) from the console?", "", bulkRemoval.keys.length)
        body: bulkRemoval.list + "\n\n" + qsTr("The files go from the console. What was installed from them stays installed.")
        confirmText: qsTr("Delete")
        confirmIcon: "trash"
        onConfirmed: {
            shelf.actMany(bulkRemoval.keys, "delete")
            view.stopPicking()
        }
    }

    // ── a game taken off the console (or only its update), asked first
    ConfirmDialog {
        id: uninstallDialog
        property var card: ({ title: "" })
        property string action: "uninstall"
        property string address: "" // the console it is on
        readonly property bool updateOnly: action === "uninstallUpdate"
        function ask(c, a) {
            card = c
            action = a
            address = app.consoleAddress
            open()
        }
        eyebrow: uninstallDialog.card.titleId || qsTr("Library")
        heading: uninstallDialog.updateOnly ? qsTr("Uninstall the update of %1?").arg(uninstallDialog.card.title)
                                            : qsTr("Uninstall %1?").arg(uninstallDialog.card.title)
        body: uninstallDialog.updateOnly
              ? qsTr("The update goes from the console, and the game is back at the version it was installed with.")
              : qsTr("The game, its update and its add-ons go from the console, through Remote Package Installer. "
                     + "Its saves stay. Copy it to this PC first to keep it.")
        confirmText: qsTr("Uninstall")
        confirmIcon: "trash"
        onConfirmed: {
            shelf.act(uninstallDialog.card.key, uninstallDialog.action, uninstallDialog.address)
            details.close()
        }
    }

    // ── games installed on the console, copied to this PC: what, where to,
    // and whether it fits
    GlassDialog {
        id: copyDialog
        property var keys: []
        property var cards: []
        property bool updates: true
        property bool addons: true
        readonly property var first: cards.length > 0 ? cards[0] : ({})
        readonly property var plan: visible && shelf.copyFolder.length >= 0
                                    ? shelf.copyPlan(keys, updates, addons) : ({})
        readonly property bool anyUpdate: cards.some(function (c) {
            return (c.parts || []).some(function (p) { return p.what === "update" })
        })
        readonly property bool anyAddon: cards.some(function (c) {
            return (c.parts || []).some(function (p) { return p.what === "addon" })
        })
        function ask(list) {
            keys = list
            cards = view.cardsFor(list).filter(function (c) { return (c.actions || []).indexOf("copyToPc") >= 0 })
            updates = true
            addons = true
            open()
        }
        size: "small"
        eyebrow: qsTr("Library")
        title: qsTr("Copy to this PC")
        contentItem: GlassDialog.Body {
            spacing: Theme.space4
            // What: the game (or how many), and what it has.
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space3
                CoverArt {
                    implicitWidth: Theme.gameIcon
                    implicitHeight: Theme.gameIcon
                    crop: true
                    radius: Theme.radiusRow
                    picture: copyDialog.first.picture || ""
                    placeholder: copyDialog.first.placeholder || "bd"
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    ElideText {
                        Layout.fillWidth: true
                        text: copyDialog.cards.length === 1 ? (copyDialog.first.title || "")
                                                            : qsTr("%n game(s)", "", copyDialog.cards.length)
                        font: Theme.typeBodyStrong
                    }
                    ElideText {
                        Layout.fillWidth: true
                        text: copyDialog.cards.length === 1 ? (copyDialog.first.partsText || "")
                                                            : qsTr("%n file(s)", "", copyDialog.plan.files || 0)
                        color: Theme.textSecondary
                        font: Theme.typeCaption
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.space1
                visible: copyDialog.anyUpdate || copyDialog.anyAddon
                StyledCheck {
                    visible: copyDialog.anyUpdate
                    text: copyDialog.cards.length === 1 ? qsTr("With its update") : qsTr("With their updates")
                    checked: copyDialog.updates
                    onToggled: copyDialog.updates = checked
                }
                StyledCheck {
                    visible: copyDialog.anyAddon
                    text: copyDialog.cards.length === 1 ? qsTr("With its add-ons") : qsTr("With their add-ons")
                    checked: copyDialog.addons
                    onToggled: copyDialog.addons = checked
                }
            }
            // Where to, and whether it fits there.
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: copyWhere.implicitHeight + 2 * Theme.space3
                radius: Theme.radiusRow
                color: Theme.surfaceSunken
                border.width: Theme.hairline
                border.color: Theme.strokeSubtle
                RowLayout {
                    id: copyWhere
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: Theme.rowPadding
                    anchors.rightMargin: Theme.space3
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.space3
                    Icon {
                        name: "folder"
                        size: Theme.iconControl
                        color: Theme.textSecondary
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        ElideText {
                            Layout.fillWidth: true
                            text: shelf.copyFolder
                            font: Theme.typeMonoSmall
                            elide: Text.ElideMiddle
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: (copyDialog.plan.freeText || "").length > 0
                                  ? qsTr("%1 to copy  ·  %2 free").arg(copyDialog.plan.sizeText || "")
                                                                  .arg(copyDialog.plan.freeText)
                                  : qsTr("%1 to copy").arg(copyDialog.plan.sizeText || "")
                            color: copyDialog.plan.enough === false ? Theme.errorText : Theme.textSecondary
                            font: Theme.typeCaption
                            wrapMode: Text.WordWrap
                        }
                    }
                    StyledButton {
                        chip: true
                        text: qsTr("Change…")
                        onClicked: copyFolderDialog.open()
                    }
                }
            }
            Banner {
                Layout.fillWidth: true
                visible: copyDialog.plan.enough === false
                tone: "error"
                text: qsTr("Not enough room on that drive: free some space or choose another folder.")
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: qsTr("Each game in a folder of its own, its files named after it. One game at a time, as fast as "
                           + "the network goes; a copy stopped goes on from where it was the next time. A fake package "
                           + "installs again on any console with a homebrew enabler; a game from the PlayStation Store "
                           + "or a disc stays tied to its licence.")
                color: Theme.textSecondary
                font: Theme.typeCaption
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineCaption
                wrapMode: Text.WordWrap
            }
        }
        footer: GlassDialog.Footer {
            leading: StyledButton {
                subtle: true
                text: qsTr("Open the folder")
                iconName: "folder-open"
                onClicked: shelf.openCopyFolder()
            }
            StyledButton {
                text: qsTr("Cancel")
                onClicked: copyDialog.close()
            }
            StyledButton {
                text: qsTr("Copy")
                iconName: "laptop"
                primary: true
                enabled: (copyDialog.plan.files || 0) > 0 && copyDialog.plan.enough !== false && app.canUseFtp
                onClicked: {
                    shelf.copyToPc(copyDialog.keys, copyDialog.updates, copyDialog.addons)
                    copyDialog.close()
                    view.stopPicking()
                }
            }
        }
    }
    FolderDialog {
        id: copyFolderDialog
        title: qsTr("Where games copied from the console go")
        currentFolder: games.folderUrl(shelf.copyFolder)
        onAccepted: shelf.setCopyFolder(selectedFolder)
    }

    // ── the places, managed: one list, every row the same height and the
    // same columns — the place, favourite, search, take it off
    GlassDialog {
        id: places
        size: "medium"
        eyebrow: qsTr("Library")
        title: qsTr("Places in the library")
        // In a low window the list gives way, and scrolls.
        height: Math.min(implicitHeight, parent.height - 2 * Theme.space6)
        // A column of the list: wide enough for its name in either language.
        readonly property int columnWidth: Theme.space12 + Theme.space10
        contentItem: ColumnLayout {
            spacing: Theme.space3
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeBody
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineBody
                text: qsTr("Renaming or taking a place off the library never touches the folder itself. "
                           + "USB drives and the console's own library show up by themselves.")
            }
            // The columns' names, over their columns.
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.rowPadding
                Layout.rightMargin: Theme.rowPadding
                spacing: 0
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: qsTr("Place")
                    color: Theme.textSecondary
                    font: Theme.typeGroupLabel
                }
                Repeater {
                    model: [qsTr("Favourite"), qsTr("Search")]
                    ElideText {
                        required property string modelData
                        Layout.preferredWidth: places.columnWidth
                        horizontalAlignment: Text.AlignHCenter
                        text: modelData
                        color: Theme.textSecondary
                        font: Theme.typeGroupLabel
                    }
                }
                // Over the remove button's column.
                Item { Layout.preferredWidth: Theme.space10 }
            }
            // As high as its rows, up to a list's height in a dialog.
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredHeight: Math.min(placeList.contentHeight + 2 * Theme.hairline,
                                                 Theme.dialogListMaxHeight)
                Layout.maximumHeight: Layout.preferredHeight
                radius: Theme.radiusRow
                color: Theme.surfaceSunken
                border.width: Theme.hairline
                border.color: Theme.strokeSubtle
                ListView {
                    id: placeList
                    anchors.fill: parent
                    anchors.margins: Theme.hairline
                    clip: true
                    model: shelf.locations
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ThemedScrollBar { policy: ScrollBar.AsNeeded }
                    delegate: Item {
                        id: placeRow
                        required property var modelData
                        required property int index
                        readonly property bool onConsole: modelData.where === "console"
                        width: placeList.width
                        height: Theme.rowHeightTwoLine + Theme.space2
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.rowPadding
                            anchors.rightMargin: Theme.rowPadding
                            spacing: 0
                            // The kind of place, on a tinted tile.
                            Rectangle {
                                Layout.preferredWidth: Theme.space8
                                Layout.preferredHeight: Theme.space8
                                Layout.rightMargin: Theme.space2
                                radius: Theme.radiusRow
                                color: Theme.accentLabels ? Theme.surfaceSunken : placeRow.onConsole ? Theme.accentSubtle : Theme.surfaceRaised
                                border.width: Theme.accentLabels ? Theme.hairline : 0
                                border.color: Theme.strokeSubtle
                                Icon {
                                    anchors.centerIn: parent
                                    name: placeRow.onConsole ? "gamepad"
                                        : placeRow.modelData.kind === "drive" ? "hard-drive"
                                        : placeRow.modelData.kind === "usb" ? "usb"
                                        : placeRow.modelData.kind === "pc" ? "laptop" : "folder"
                                    size: Theme.iconControl
                                    color: Theme.accentLabels ? Theme.textSecondary : placeRow.onConsole ? Theme.accentText : Theme.textPrimary
                                }
                            }
                            // Its name (renamed in place) and where it is.
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                InlineField {
                                    Layout.fillWidth: true
                                    text: placeRow.modelData.name || ""
                                    // The style draws it, as markup when it looks like some: a word joiner keeps a folder's "<b>" or "&lt;" as it is.
                                    placeholderText: placeRow.modelData.shownName.replace(/[<&]/g, "$&\u2060")
                                    placeholderTextColor: Theme.accentLabels ? Theme.textPrimary : Theme.textTertiary
                                    font: Theme.typeBodyStrong
                                    Accessible.name: qsTr("Name of %1").arg(placeRow.modelData.shownName)
                                    onEditingFinished: if (text !== (placeRow.modelData.name || ""))
                                                           shelf.renameLocation(placeRow.modelData.id, text)
                                }
                                InlineField {
                                    visible: placeRow.onConsole
                                    Layout.fillWidth: true
                                    mono: true
                                    font: Theme.typeMonoSmall
                                    color: Theme.textSecondary
                                    text: placeRow.modelData.path
                                    Accessible.name: qsTr("Path of %1").arg(placeRow.modelData.shownName)
                                    onEditingFinished: if (text !== placeRow.modelData.path)
                                                           shelf.setLocationPath(placeRow.modelData.id, text)
                                }
                                ElideText {
                                    visible: !placeRow.onConsole
                                    Layout.fillWidth: true
                                    // As high as the console's path field, so every row's lines meet.
                                    Layout.preferredHeight: Theme.chipHeight
                                    Layout.leftMargin: Theme.space2
                                    verticalAlignment: Text.AlignVCenter
                                    text: placeRow.modelData.path
                                          + (placeRow.modelData.available ? "" : "  ·  " + qsTr("not found"))
                                    color: placeRow.modelData.available ? Theme.textSecondary : Theme.warnText
                                    font: Theme.typeMonoSmall
                                    elide: Text.ElideMiddle
                                }
                            }
                            Item {
                                Layout.preferredWidth: places.columnWidth
                                Layout.fillHeight: true
                                StyledToolButton {
                                    anchors.centerIn: parent
                                    chip: true
                                    iconName: "star"
                                    active: placeRow.modelData.favorite
                                    Accessible.name: ToolTip.text
                                    ToolTip.visible: hovered
                                    ToolTip.text: placeRow.modelData.favorite ? qsTr("Favourite: shown first")
                                                                              : qsTr("Make it a favourite")
                                    ToolTip.delay: Theme.tooltipDelay
                                    onClicked: shelf.setFavorite(placeRow.modelData.id, !placeRow.modelData.favorite)
                                }
                            }
                            Item {
                                Layout.preferredWidth: places.columnWidth
                                Layout.fillHeight: true
                                StyledCheck {
                                    anchors.centerIn: parent
                                    checked: placeRow.modelData.inSearch
                                    Accessible.name: qsTr("Looked in by the library's search")
                                    onToggled: shelf.setInSearch(placeRow.modelData.id, checked)
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Looked in by the library's search")
                                    ToolTip.delay: Theme.tooltipDelay
                                }
                            }
                            Item {
                                Layout.preferredWidth: Theme.space10
                                Layout.fillHeight: true
                                StyledToolButton {
                                    anchors.centerIn: parent
                                    chip: true
                                    iconName: "trash"
                                    danger: true
                                    Accessible.name: ToolTip.text
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Take it off the library (the folder stays)")
                                    ToolTip.delay: Theme.tooltipDelay
                                    onClicked: shelf.removeLocation(placeRow.modelData.id)
                                }
                            }
                        }
                        // A divider between rows, from the name on.
                        EngravedRule {
                            visible: placeRow.index < placeList.count - 1
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: Theme.rowPadding + Theme.space8 + Theme.space2
                            anchors.bottom: parent.bottom
                        }
                    }
                }
            }
        }
        footer: GlassDialog.Footer {
            leading: StyledButton {
                id: addPlaceFooter
                text: qsTr("Add a place")
                iconName: "plus"
                onClicked: addMenu.openFrom(addPlaceFooter)
            }
            StyledButton {
                text: qsTr("Done")
                primary: true
                onClicked: places.close()
            }
        }
    }

    // Where Packwright's program is, when it was not found by itself.
    FileDialog {
        id: packwrightDialog
        title: qsTr("Packwright's program")
        onAccepted: games.setPackwrightPath(selectedFile)
    }
}
