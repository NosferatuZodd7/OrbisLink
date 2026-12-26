// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The save vault: a console's saves next to the copies kept on this PC.
// One click backs up to the PC everything new or changed; another sends
// saves to a console — the one they came from, or another console of the
// same PSN account (a PS4 game's save goes from a PS4 to a PS5 and back).
// The backups are laid out as the PS4 copies saves to a USB drive
// (PS4/SAVEDATA/<PSID>/<game>).
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: root

    signal back()

    // In the main area (framed) the page sits on the sheet with its margins;
    // over Remote Play (SectionOverlay) the overlay is the frame and closes it.
    // back() stays for whoever shows it to listen to.
    property bool framed: true

    readonly property bool online: saves.online
    // "all", "console" (not backed up: on the console, or only on a USB
    // drive), "changed" (and older), "vault" (only on the PC).
    property string filter: "all"
    // Which console's games: "all", "ps4" or "ps5".
    property string platformFilter: "all"
    // The search box: matched against the game's name, its title ID and the
    // save's own name and detail.
    property string query: ""
    // "name", "date" (newest backup first) or "size" (largest first).
    property string sortBy: "name"
    // What the page shows: the vault's saves ("vault") or the decrypted
    // saves kept beside them ("decrypted").
    property string area: "vault"
    property var selected: ({})
    // Whose saves are shown: an owner's PSID, or "user:<folder>" for a
    // console user whose PSID is not known yet; "" everyone's.
    property string group: ""
    function inGroup(s) {
        return group === "" || s.group === group
    }
    // Each owner found in the saves: its name (the app's name for its PSID,
    // else the console's for its user), its console user here, its PSID.
    readonly property var groups: {
        var seen = {}
        var list = []
        for (var i = 0; i < saves.saves.length; ++i) {
            var s = saves.saves[i]
            if (seen[s.group] === undefined) {
                seen[s.group] = list.length
                list.push({ id: s.group, user: "", name: "", consoleName: "", psidFolder: s.psidFolder,
                            linked: false, count: 0 })
            }
            var e = list[seen[s.group]]
            e.count++
            if (e.user.length === 0 && s.account.length > 0)
                e.user = s.account
            if (e.consoleName.length === 0)
                e.consoleName = s.consoleUser
            // As ownerOf(): the user's linked account names only saves with
            // no PSID of their own (a user's folder can hold another's).
            if (e.name.length === 0)
                e.name = s.psidName.length > 0 ? s.psidName
                       : s.consoleUser.length > 0 ? s.consoleUser
                       : s.psidFolder.length > 0 ? "" : s.userName
            if (s.linked)
                e.linked = true
        }
        return list
    }
    function groupLabel(e) {
        if (e.name.length > 0)
            return e.name
        if (e.psidFolder.length > 0)
            return qsTr("PSID %1").arg(e.psidFolder)
        return qsTr("User %1").arg(e.user)
    }
    readonly property var shownGroup: {
        for (var i = 0; i < groups.length; ++i)
            if (groups[i].id === group)
                return groups[i]
        return null
    }
    // Whose a save is, in a word: the app's name for its PSID, the
    // console's name for its user, or the PSID.
    function ownerOf(s) {
        if (s.psidName.length > 0)
            return s.psidName
        if (s.consoleUser.length > 0)
            return s.consoleUser
        if (s.psidFolder.length > 0)
            return s.psidFolder
        return s.userName
    }
    readonly property int selectedCount: Object.keys(selected).length
    // Too short for the hero's figures and a list worth the name.
    readonly property bool shortWindow: height < 600
    // A filter, the platform or the search leaves saves out.
    readonly property bool narrowed: filter !== "all" || platformFilter !== "all" || query.trim().length > 0

    readonly property var counts: {
        var c = { all: 0, same: 0, changed: 0, older: 0, console: 0, vault: 0, usb: 0, missing: 0 }
        for (var i = 0; i < saves.saves.length; ++i) {
            var s = saves.saves[i]
            if (!root.inGroup(s))
                continue
            c.all++
            c[s.sync]++
            if (s.sync === "vault" && s.wasHere && s.account.length > 0)
                c.missing++
        }
        return c
    }
    // What "Back up all" would copy: never an older copy over a newer backup.
    readonly property int pending: counts.changed + counts.console + counts.usb
    // A save "Back up" can copy: from the console while its FTP answers, or
    // from the USB drive it is on.
    function canBackUp(s) {
        return (s.onConsole && online) || s.sync === "usb"
    }

    function matchesFilter(s) {
        return filter === "all" || s.sync === filter || (filter === "changed" && s.sync === "older")
            || (filter === "console" && s.sync === "usb")
    }
    function matchesPlatform(s) {
        return platformFilter === "all" || s.platform === platformFilter
    }
    function matchesQuery(s) {
        var q = query.trim().toLowerCase()
        if (q.length === 0)
            return true
        return s.gameTitle.toLowerCase().indexOf(q) >= 0 || s.titleId.toLowerCase().indexOf(q) >= 0
            || s.saveTitle.toLowerCase().indexOf(q) >= 0 || (s.detail || "").toLowerCase().indexOf(q) >= 0
    }
    // The tabs' figures: the owner shown, with the platform and the search
    // applied (the hero's figures are the owner's, whatever is searched).
    readonly property var tabCounts: {
        var c = { all: 0, same: 0, changed: 0, older: 0, console: 0, vault: 0, usb: 0, ps4: 0, ps5: 0, any: 0 }
        for (var i = 0; i < saves.saves.length; ++i) {
            var s = saves.saves[i]
            if (!root.inGroup(s) || !root.matchesQuery(s))
                continue
            c.any++
            c[s.platform]++
            if (!root.matchesPlatform(s))
                continue
            c.all++
            c[s.sync]++
        }
        return c
    }
    readonly property var shown: {
        var list = []
        // Each game's place in the list: by its name, its newest backup or
        // the size of its saves; its saves are kept together under it.
        var games = {}
        for (var i = 0; i < saves.saves.length; ++i) {
            var s = saves.saves[i]
            if (!matchesFilter(s) || !inGroup(s) || !matchesPlatform(s) || !matchesQuery(s))
                continue
            list.push(s)
            var g = games[s.titleId]
            if (g === undefined)
                g = games[s.titleId] = { date: "", bytes: 0 }
            if (s.backedUpAt > g.date)
                g.date = s.backedUpAt
            g.bytes += s.bytes || 0
        }
        var by = sortBy
        list.sort(function (a, b) {
            if (a.titleId !== b.titleId) {
                var ga = games[a.titleId], gb = games[b.titleId]
                if (by === "date" && ga.date !== gb.date) return ga.date > gb.date ? -1 : 1
                if (by === "size" && ga.bytes !== gb.bytes) return gb.bytes - ga.bytes
                if (a.gameTitle !== b.gameTitle) return a.gameTitle.localeCompare(b.gameTitle)
                return a.titleId < b.titleId ? -1 : 1
            }
            if (by === "date" && a.backedUpAt !== b.backedUpAt) return a.backedUpAt > b.backedUpAt ? -1 : 1
            if (by === "size" && a.bytes !== b.bytes) return (b.bytes || 0) - (a.bytes || 0)
            if (a.group !== b.group) return a.group < b.group ? -1 : 1
            return a.saveTitle.localeCompare(b.saveTitle)
        })
        return list
    }
    // What the list shows: each game's name and picture, then its saves.
    // Built here rather than with the list's own sections: those, over a
    // list that is replaced as a whole when a filter changes, can leave a
    // game's name behind where it no longer belongs.
    readonly property var rows: {
        var out = []
        var last = null
        for (var i = 0; i < shown.length; ++i) {
            var s = shown[i]
            if (s.titleId !== last) {
                last = s.titleId
                out.push({ header: true, titleId: s.titleId, gameTitle: s.gameTitle,
                           gameIcon: s.gameIcon || "", platform: s.platform })
            }
            out.push(s)
        }
        return out
    }

    // The consoles saves can go to: the ones whose FTP answers.
    readonly property var targets: {
        var list = []
        var all = saves.consoles
        for (var i = 0; i < all.length; ++i)
            if (all[i].ftp)
                list.push(all[i])
        return list
    }
    // Where "Send to" sends: the one picked, else the console shown, else
    // the first that answers.
    property string sendTarget: ""
    readonly property var sendConsole: {
        var list = targets
        for (var i = 0; i < list.length; ++i)
            if (list[i].address === sendTarget)
                return list[i]
        for (i = 0; i < list.length; ++i)
            if (list[i].source)
                return list[i]
        return list.length > 0 ? list[0] : null
    }
    function typeLabel(c) {
        return c.type === "ps5" ? "PS5" : c.type === "ps4" ? "PS4" : ""
    }

    // The game open on Remote Play's console (its title ID, from its
    // discovery): its saves are not copied either way while it runs, or the
    // save comes out corrupted. That console is the one in use, unless a
    // session holds another (streamAddress says which).
    readonly property string streamAddress: typeof stream !== "undefined" && stream !== null
                                            ? stream.address : ""
    readonly property string openGame: typeof stream !== "undefined" && stream !== null
                                       ? stream.runningAppTitleId : ""
    readonly property string openGameName: typeof stream !== "undefined" && stream !== null
                                           ? stream.runningApp : ""
    // The keys, without the open game's saves when the console is the one in
    // use; says so when it left some out.
    function withoutOpenGame(keys, address) {
        if (openGame.length === 0 || address !== streamAddress)
            return keys
        var kept = []
        for (var i = 0; i < saves.saves.length; ++i) {
            var s = saves.saves[i]
            if (keys.indexOf(s.key) >= 0 && s.titleId !== openGame)
                kept.push(s.key)
        }
        if (kept.length < keys.length)
            toast.show(qsTr("%1 is open on the console: its saves were left alone. Close it and try again.")
                       .arg(openGameName.length > 0 ? openGameName : openGame), true)
        return kept
    }
    // Saves whose owner is not known yet (no PSID) wait for their console
    // user to be linked to an Account ID; the rest go now. One older than
    // the PC's copy is left out: backing it up would put an earlier save
    // over a newer one.
    property var waitingForLink: []
    function backupKeys(keys) {
        var kept = withoutOpenGame(keys, saves.source)
        var ready = []
        var waiting = []
        var older = 0
        var user = null
        for (var i = 0; i < saves.saves.length; ++i) {
            var s = saves.saves[i]
            if (kept.indexOf(s.key) < 0 || !canBackUp(s))
                continue
            if (s.sync === "older") {
                ++older
            } else if (s.psidFolder.length > 0) {
                ready.push(s.key)
            } else {
                // By where it is: its key changes once its PSID is known.
                waiting.push(s.account + "/" + s.titleId + "/" + s.dir)
                if (user === null)
                    for (var g = 0; g < groups.length; ++g)
                        if (groups[g].user === s.account)
                            user = groups[g]
            }
        }
        if (older > 0)
            toast.show(qsTr("%n of them are older than the copy on the PC and were left out: send the PC's copy "
                            + "to the console instead.", "", older), false)
        if (ready.length > 0)
            saves.backup(ready)
        if (waiting.length > 0 && user !== null) {
            waitingForLink = waiting
            linkDialog.ask(user)
        }
    }

    // Sending always asks first, naming the console.
    function askSend(keys, address) {
        var kept = withoutOpenGame(keys, address)
        if (kept.length > 0)
            confirmSend.ask(kept, address)
    }

    function isSelected(key) { return selected[key] === true }
    function toggle(key) {
        var next = Object.assign({}, selected)
        if (next[key]) delete next[key]
        else next[key] = true
        selected = next
    }
    // Whether every save of the list is selected.
    function allPicked(list) {
        for (var i = 0; i < list.length; ++i)
            if (selected[list[i].key] !== true)
                return false
        return list.length > 0
    }
    readonly property bool allShownPicked: allPicked(shown)
    // How many of the list are selected.
    function pickedOf(list) {
        var n = 0
        for (var i = 0; i < list.length; ++i)
            if (selected[list[i].key] === true)
                ++n
        return n
    }
    readonly property int shownPicked: pickedOf(shown)

    // Selects every save of the list, whatever else is selected already;
    // when they all are, unselects them.
    function pickAll(list) {
        var next = Object.assign({}, selected)
        var drop = allPicked(list)
        for (var i = 0; i < list.length; ++i) {
            if (drop)
                delete next[list[i].key]
            else
                next[list[i].key] = true
        }
        selected = next
    }
    // The saves shown of each game, by its title ID.
    readonly property var shownByGame: {
        var map = {}
        for (var i = 0; i < shown.length; ++i) {
            var id = shown[i].titleId
            if (map[id] === undefined)
                map[id] = []
            map[id].push(shown[i])
        }
        return map
    }
    function selectedKeys() { return Object.keys(selected) }
    // Of the selection, how many can go each way.
    function countWhere(test) {
        var n = 0
        for (var i = 0; i < saves.saves.length; ++i)
            if (selected[saves.saves[i].key] && test(saves.saves[i]))
                ++n
        return n
    }
    // Every console's FTP: which ones saves can be read from and sent to.
    function probeConsoles() {
        var all = []
        var items = saves.consoles
        for (var i = 0; i < items.length; ++i)
            all.push(items[i].address)
        app.probeFtp(all)
    }

    // Shown again: read again only when the last read is a minute old (the
    // refresh button reads at once).
    onVisibleChanged: {
        if (!visible)
            return
        probeConsoles()
        saves.refreshIfStale()
        saves.refreshDecrypted()
        askAside()
    }
    // Shown from the start (a page opened by --demo-view).
    Component.onCompleted: if (visible) visibleChanged()
    // FTP came back: read the console again.
    onOnlineChanged: if (visible && online && !saves.busy) saves.refresh()
    Connections {
        target: saves
        function onSavesChanged() {
            // What is no longer there is no longer selected.
            var next = {}
            for (var i = 0; i < saves.saves.length; ++i)
                if (root.selected[saves.saves[i].key])
                    next[saves.saves[i].key] = true
            root.selected = next
            root.askAside()
        }
        function onFinished(message, error) { toast.show(message, error) }
        function onReadWanted() { if (root.visible && !saves.busy) saves.refresh() }
        // Another vault: its decrypted saves.
        function onVaultFolderChanged() { saves.refreshDecrypted() }
        function onBusyChanged() {
            if (saves.busy)
                return
            // A read that ran before FTP answered left the console unread.
            if (root.visible && root.online && !saves.scanned) {
                saves.refresh()
                return
            }
            // Linked: what was waiting for it is backed up.
            if (root.waitingForLink.length === 0 || linkDialog.visible)
                return
            var keys = []
            for (var i = 0; i < saves.saves.length; ++i) {
                var s = saves.saves[i]
                if (root.waitingForLink.indexOf(s.account + "/" + s.titleId + "/" + s.dir) >= 0
                        && s.psidFolder.length > 0)
                    keys.push(s.key)
            }
            root.waitingForLink = []
            if (keys.length > 0)
                saves.backup(keys)
        }
    }
    // Another console shown: everyone's saves again, none selected.
    readonly property string shownSource: saves.source
    onShownSourceChanged: {
        if (waitingForLink.length > 0)
            toast.show(qsTr("Another console was chosen: the saves that waited were not backed up."), true)
        waitingForLink = []
        group = ""
        selected = ({})
    }

    // An owner to show the saves of: a round-ended pill of glass, bright
    // when it is the one shown (a chip button cannot say "chosen").
    component OwnerPill: Rectangle {
        id: pill
        property string text: ""
        property string iconName: "user"
        property string count: ""
        property bool chosen: false
        property string tip: ""
        signal clicked()

        implicitWidth: pillRow.implicitWidth + 26
        implicitHeight: 32
        radius: height / 2
        color: chosen ? (Theme.light ? Qt.rgba(1, 1, 1, 0.92) : Qt.rgba(1, 1, 1, 0.14))
             : pillHover.hovered ? Theme.controlHover : Theme.controlFill
        border.width: activeFocus ? 2 : 1
        border.color: activeFocus ? Theme.alpha(Theme.accent, 0.8)
                    : chosen ? (Theme.light ? Qt.rgba(1, 1, 1, 1) : Qt.rgba(1, 1, 1, Theme.glassBorder + 0.14))
                    : Theme.light ? Qt.rgba(1, 1, 1, 0.75) : Theme.glassEdge
        Behavior on color { ColorAnimation { duration: Theme.fast } }

        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: text
        Keys.onSpacePressed: clicked()
        Keys.onReturnPressed: clicked()
        ToolTip.visible: pillHover.hovered && tip.length > 0
        ToolTip.text: tip
        ToolTip.delay: 400

        HoverHandler { id: pillHover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: pill.clicked() }

        Row {
            id: pillRow
            anchors.centerIn: parent
            spacing: 7
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: pill.iconName
                size: 13
                color: pill.chosen ? Theme.accent : Theme.textSecondary
            }
            Text {
                textFormat: Text.PlainText
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, 200)
                elide: Text.ElideRight
                text: pill.text
                color: pill.chosen ? Theme.ink : Theme.text
                font.pixelSize: 12
                font.weight: pill.chosen ? Font.DemiBold : Font.Medium
            }
            Text {
                textFormat: Text.PlainText
                visible: pill.count.length > 0
                anchors.verticalCenter: parent.verticalCenter
                text: pill.count
                color: Theme.textSecondary
                font.family: Theme.fontMono
                font.pixelSize: 11
            }
        }
    }

    // One of the hero's figures: where, in small capitals, over how many.
    component Figure: ColumnLayout {
        id: figure
        property string label: ""
        property int value: 0
        property color tone: Theme.ink
        spacing: 2
        Eyebrow {
            text: figure.label
        }
        Text {
            textFormat: Text.PlainText
            text: figure.value
            color: Theme.light && figure.tone !== Theme.ink ? Qt.darker(figure.tone, 1.3) : figure.tone
            font.family: Theme.fontDisplay
            font.pixelSize: 24
            font.weight: Font.Bold
            font.letterSpacing: -0.3
        }
    }

    // The page, straight on the sheet: no panel of its own (in the main
    // area the sheet is the frame; over Remote Play the overlay is).
    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: root.framed ? Theme.gutter : 18
        anchors.rightMargin: root.framed ? Theme.gutter : 18
        anchors.topMargin: root.framed ? 22 : 18
        anchors.bottomMargin: root.framed ? 12 : 14
        spacing: 16

        // ── the page's head: what it is, whose saves, and where they are kept
        PageHeader {
            id: pageHeader
            visible: root.framed
            eyebrow: qsTr("Backups")
            title: qsTr("Save vault")
            subtitle: root.area === "decrypted"
                      ? (saves.decryptedBusy && saves.decryptedStatus.length > 0 ? saves.decryptedStatus
                         : qsTr("Decrypted saves kept on this PC, as tools like Apollo export them."))
                      : saves.busy && saves.status.length > 0 ? saves.status
                      : qsTr("The saves of %1 beside the copies kept on this PC.").arg(saves.sourceName)

            // The page's actions sit here; over Remote Play, where the
            // overlay's own header names the page, on the line below.
            Item {
                id: headerSlot
                implicitWidth: childrenRect.width
                implicitHeight: childrenRect.height
            }
        }
        // Over Remote Play: what stands, in a line, and the same actions.
        RowLayout {
            visible: !root.framed
            Layout.fillWidth: true
            spacing: 12
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: pageHeader.subtitle
                color: Theme.textSecondary
                font.pixelSize: 12
            }
            Item {
                id: overlaySlot
                implicitWidth: childrenRect.width
                implicitHeight: childrenRect.height
            }
        }
        Row {
            id: pageActions
            parent: root.framed ? headerSlot : overlaySlot
            spacing: 8

            // The vault's saves, or the decrypted ones kept beside them.
            TabBar {
                id: areaTabs
                anchors.verticalCenter: parent.verticalCenter
                padding: 3
                spacing: 2
                currentIndex: root.area === "decrypted" ? 1 : 0
                background: ShelfTile.TabTrack {}
                StyledTab {
                    width: implicitWidth
                    leftPadding: 12
                    rightPadding: 12
                    text: qsTr("Vault")
                    onClicked: root.area = "vault"
                }
                StyledTab {
                    width: implicitWidth
                    leftPadding: 12
                    rightPadding: 12
                    text: saves.decryptedSaves.length > 0 ? qsTr("Decrypted") + "  " + saves.decryptedSaves.length
                                                          : qsTr("Decrypted")
                    onClicked: {
                        root.area = "decrypted"
                        saves.refreshDecrypted()
                    }
                }
            }
            // Whose saves these are: the console read. Another one with
            // FTP is a click away.
            StyledButton {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.area === "vault"
                id: sourceChip
                chip: true
                iconName: "gamepad"
                text: saves.sourceName + (saves.consoles.length > 1 ? "  ▾" : "")
                width: Math.min(implicitWidth, 220)
                enabled: !saves.busy
                ToolTip.visible: hovered
                ToolTip.text: saves.consoles.length > 1 ? qsTr("The console whose saves are shown: click for another")
                                                        : qsTr("The console whose saves are shown")
                onClicked: if (saves.consoles.length > 1) sourceMenu.popup(sourceChip, 0, sourceChip.height + 4)
            }
            StyledToolButton {
                anchors.verticalCenter: parent.verticalCenter
                iconName: saves.busy ? "loader" : "refresh"
                spinning: saves.busy
                enabled: !saves.busy
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Read the console again")
                Accessible.name: ToolTip.text
                visible: root.area === "vault"
                onClicked: { root.probeConsoles(); saves.refresh() }
            }
        }

        // ── the one thing most people come for: the console against the PC,
        // and the button that brings them level. With saves selected, what
        // to do with those instead.
        // The page's one ornate plate: the state of the backups in a
        // sentence with its actions, and under it the figures and how much
        // of the console is backed up.
        Plate {
            id: hero
            visible: root.area === "vault"
            ornate: true
            Layout.fillWidth: true
            implicitHeight: heroColumn.implicitHeight + 32

            readonly property int onConsole: root.counts.all - root.counts.vault - root.counts.usb
            readonly property int onPc: root.counts.same + root.counts.changed + root.counts.older + root.counts.vault
            readonly property int unsaved: root.counts.changed + root.counts.console
            // How much of what the console holds has a copy on the PC.
            readonly property real coverage: onConsole > 0 ? Math.max(0, Math.min(1, (onConsole - unsaved) / onConsole)) : 0

            ColumnLayout {
                id: heroColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 22
                anchors.rightMargin: 18
                spacing: 12

            RowLayout {
                id: heroRow
                Layout.fillWidth: true
                // Never taller than its words and buttons: in a short window
                // the page's leftover height went here, leaving the list none.
                Layout.maximumHeight: implicitHeight
                spacing: 18

                // With some selected: how many, in bold.
                ColumnLayout {
                    visible: root.selectedCount > 0 && !saves.busy
                    Layout.fillWidth: true
                    Layout.minimumWidth: implicitWidth
                    spacing: 0
                    Eyebrow {
                        text: qsTr("Selection")
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: qsTr("%n selected", "", root.selectedCount)
                        color: Theme.ink
                        font.family: Theme.fontDisplay
                        font.pixelSize: Theme.fontHeading
                        font.weight: Font.Bold
                    }
                }
                StyledButton {
                    visible: root.selectedCount > 0 && !saves.busy
                    iconName: "download"
                    text: qsTr("Back up to PC")
                    enabled: root.countWhere(function (s) { return root.canBackUp(s) }) > 0
                    onClicked: root.backupKeys(root.selectedKeys())
                }
                // Named after the console it goes to; the arrow picks
                // another when more than one has FTP.
                Row {
                    visible: root.selectedCount > 0 && !saves.busy
                    spacing: 2
                    StyledButton {
                        id: sendButton
                        // A long console name is cut, not the row.
                        width: Math.min(implicitWidth, 300)
                        primary: true
                        iconName: "upload"
                        text: root.sendConsole !== null ? qsTr("Send to %1").arg(root.sendConsole.name)
                                                       : qsTr("Send to a console")
                        enabled: root.sendConsole !== null && root.countWhere(function (s) { return s.inVault || s.onUsb }) > 0
                        // The whole name when it is cut.
                        ToolTip.visible: hovered && (root.sendConsole === null || implicitWidth > width)
                        ToolTip.text: root.sendConsole === null ? qsTr("No console's FTP is answering.") : text
                        onClicked: root.askSend(root.selectedKeys(), root.sendConsole.address)
                    }
                    StyledToolButton {
                        visible: root.targets.length > 1
                        anchors.verticalCenter: parent.verticalCenter
                        iconName: "chevron-down"
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Send to another console")
                        Accessible.name: ToolTip.text
                        onClicked: targetMenu.popup(sendButton, 0, sendButton.height + 4)
                    }
                }
                // A copy for another PSN account, made by a jailbroken PS5:
                // PS4 games' saves only. Disabled for PS5 games' saves, with
                // the reason under the mouse (a disabled button hears no
                // hover, so the item around it does).
                Item {
                    id: resignSlot
                    visible: root.selectedCount > 0 && !saves.busy
                    readonly property int ps4InVault: root.countWhere(function (s) { return s.inVault && s.platform !== "ps5" })
                    readonly property int ps5Picked: root.countWhere(function (s) { return s.platform === "ps5" })
                    implicitWidth: resignButton.implicitWidth
                    implicitHeight: resignButton.implicitHeight
                    HoverHandler { id: resignHover }
                    ToolTip.visible: resignHover.hovered
                    ToolTip.text: resignSlot.ps5Picked > 0 && resignSlot.ps4InVault === 0
                                  ? qsTr("Not for PS5 games' saves: the PS5's save helper only re-signs PS4 games' saves.")
                                  : resignSlot.ps5Picked > 0
                                    ? qsTr("Re-sign for another account with a jailbroken PS5 (optional)… PS5 games' saves are left out.")
                                    : qsTr("Re-sign for another account with a jailbroken PS5 (optional)…")
                    StyledToolButton {
                        id: resignButton
                        iconName: "id-card"
                        enabled: resignSlot.ps4InVault > 0
                        Accessible.name: resignSlot.ToolTip.text
                        onClicked: {
                            var keys = []
                            for (var i = 0; i < saves.saves.length; ++i) {
                                var s = saves.saves[i]
                                if (root.selected[s.key] && s.platform !== "ps5")
                                    keys.push(s.key)
                            }
                            resignDialog.ask(keys, resignSlot.ps5Picked)
                        }
                    }
                }
                StyledToolButton {
                    visible: root.selectedCount > 0 && !saves.busy
                    danger: true
                    iconName: "trash"
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Delete from the PC…")
                    Accessible.name: ToolTip.text
                    onClicked: confirmDelete.open()
                }
                StyledToolButton {
                    visible: root.selectedCount > 0 && !saves.busy
                    iconName: "close"
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Clear the selection")
                    Accessible.name: ToolTip.text
                    onClicked: root.selected = ({})
                }

                // Where things stand, in a sentence, and what else to know.
                ColumnLayout {
                    visible: root.selectedCount === 0 || saves.busy
                    Layout.fillWidth: true
                    // Its width comes from the row alone: the long lines
                    // wrap to it instead of asking for more.
                    Layout.preferredWidth: 1
                    spacing: 4
                    Eyebrow {
                        text: qsTr("Backup status")
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.ink
                        font.family: Theme.fontDisplay
                        font.pixelSize: 15
                        font.weight: Font.Bold
                        font.letterSpacing: -0.2
                        text: !root.online ? qsTr("%1's FTP is not answering: this is what the PC holds.").arg(saves.sourceName)
                            : saves.busy ? saves.status
                            : root.counts.changed + root.counts.console > 0
                              ? qsTr("%n save(s) on the console without a backup on the PC.", "", root.counts.changed + root.counts.console)
                            : saves.unread > 0
                              ? qsTr("%n folder(s) of saves on the console could not be read.", "", saves.unread)
                            : root.counts.all > root.counts.usb ? qsTr("Everything on the console is backed up on the PC.")
                            : root.counts.usb > 0 ? qsTr("%n save(s) on a USB drive without a backup on the PC.", "", root.counts.usb)
                            : qsTr("Read the console to see its saves.")
                    }
                    // The progress of whatever is under way.
                    Rectangle {
                        visible: saves.busy
                        Layout.fillWidth: true
                        Layout.topMargin: 2
                        height: 3
                        radius: 1.5
                        color: Theme.alpha(Theme.accent, 0.18)
                        Rectangle {
                            width: parent.width * Math.max(0.03, Math.min(1, saves.progress))
                            height: parent.height
                            radius: parent.radius
                            color: Theme.accent
                            Behavior on width { NumberAnimation { duration: 200 } }
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: !saves.busy && root.openGame.length > 0 && saves.source === root.streamAddress
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: qsTr("%1 is open: its saves wait until it closes.")
                              .arg(root.openGameName.length > 0 ? root.openGameName : root.openGame)
                        color: Theme.light ? Qt.darker(Theme.warn, 1.3) : Theme.warn
                        font.pixelSize: 12
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: !saves.busy && saves.unread > 0 && root.online
                                 && root.counts.changed + root.counts.console > 0
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: qsTr("%n folder(s) of saves on the console could not be read.", "", saves.unread)
                        color: Theme.light ? Qt.darker(Theme.warn, 1.3) : Theme.warn
                        font.pixelSize: 12
                    }
                    // Saves only on a USB drive (the console's, or one
                    // plugged into this PC), when the line above is
                    // about the console's.
                    Text {
                        textFormat: Text.PlainText
                        visible: !saves.busy && root.counts.usb > 0 && root.counts.all > root.counts.usb
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: qsTr("%n save(s) on a USB drive without a backup on the PC.", "", root.counts.usb)
                        color: Theme.textSecondary
                        font.pixelSize: 12
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: !saves.busy && root.counts.missing > 0 && root.online
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: qsTr("%n save(s) the console no longer has are kept on the PC.", "", root.counts.missing)
                        color: Theme.textSecondary
                        font.pixelSize: 12
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: !saves.busy && root.counts.older > 0 && root.online
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: qsTr("%n save(s) on the console are older than the PC's copy (from another console).", "",
                                   root.counts.older)
                        color: Theme.textSecondary
                        font.pixelSize: 12
                    }
                }
                ColumnLayout {
                    visible: root.selectedCount === 0 || saves.busy
                    spacing: 6
                    StyledButton {
                        Layout.alignment: Qt.AlignRight
                        text: qsTr("Back up all to PC")
                        iconName: "download"
                        primary: true
                        enabled: !saves.busy && ((root.online && root.counts.changed + root.counts.console > 0)
                                                 || root.counts.usb > 0)
                        // Everything, or everything of the owner shown.
                        onClicked: {
                            var keys = []
                            for (var i = 0; i < saves.saves.length; ++i) {
                                var s = saves.saves[i]
                                if (((s.onConsole && root.online && (s.sync === "console" || s.sync === "changed"))
                                     || s.sync === "usb") && root.inGroup(s))
                                    keys.push(s.key)
                            }
                            root.backupKeys(keys)
                        }
                    }
                    StyledButton {
                        visible: root.online && root.counts.missing > 0
                        Layout.alignment: Qt.AlignRight
                        chip: true
                        text: qsTr("Send back what's missing")
                        iconName: "archive-restore"
                        enabled: !saves.busy
                        onClicked: {
                            var keys = []
                            for (var i = 0; i < saves.saves.length; ++i) {
                                var s = saves.saves[i]
                                if (s.sync === "vault" && s.wasHere && s.account.length > 0 && root.inGroup(s))
                                    keys.push(s.key)
                            }
                            root.askSend(keys, saves.source)
                        }
                    }
                }
            }

            // The figures: on the console, on this PC, without a backup, and
            // how much of the console is backed up, as a bar that fills. Left
            // out in a short window, where the list needs the room more.
            Rectangle {
                visible: (root.selectedCount === 0 || saves.busy) && !root.shortWindow
                Layout.fillWidth: true
                implicitHeight: 1
                color: Theme.alpha(Theme.brass, 0.25)
            }
            RowLayout {
                visible: (root.selectedCount === 0 || saves.busy) && !root.shortWindow
                Layout.fillWidth: true
                spacing: 18
                Figure {
                    label: qsTr("On the console")
                    value: hero.onConsole
                }
                Rectangle { Layout.fillHeight: true; implicitWidth: 1; color: Theme.glassEdge }
                Figure {
                    label: qsTr("On this PC")
                    value: hero.onPc
                }
                Rectangle { Layout.fillHeight: true; implicitWidth: 1; color: Theme.glassEdge }
                Figure {
                    label: qsTr("Without a backup")
                    value: hero.unsaved
                    tone: hero.unsaved > 0 && root.online ? Theme.warn : Theme.ink
                }
                ColumnLayout {
                    visible: root.online && hero.onConsole > 0
                    Layout.alignment: Qt.AlignBottom | Qt.AlignRight
                    Layout.fillWidth: true
                    Layout.minimumWidth: 110
                    Layout.maximumWidth: 200
                    Layout.bottomMargin: 6
                    spacing: 8
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            text: qsTr("Backed up")
                            color: Theme.textSecondary
                            font.pixelSize: 12
                        }
                        Text {
                            textFormat: Text.PlainText
                            text: Math.round(hero.coverage * 100) + "%"
                            color: Theme.ink
                            font.family: Theme.fontMono
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 6
                        radius: 3
                        color: Theme.light ? Qt.rgba(0, 0, 0, 0.07) : Qt.rgba(1, 1, 1, 0.08)
                        Rectangle {
                            width: Math.max(height, parent.width * hero.coverage)
                            visible: hero.coverage > 0
                            height: parent.height
                            radius: parent.radius
                            color: hero.coverage >= 1 ? Theme.ok : Theme.accent
                            Behavior on width { NumberAnimation { duration: Theme.slow; easing.type: Theme.easeOut } }
                        }
                    }
                }
            }
            }
        }

        // ── whose saves: one pill per owner (PSID), and its link to an Account ID
        RowLayout {
            Layout.fillWidth: true
            visible: root.groups.length > 0 && root.area === "vault"
            spacing: 14
            Eyebrow {
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: 10
                text: qsTr("Accounts")
            }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                OwnerPill {
                    visible: root.groups.length > 1
                    iconName: "users"
                    chosen: root.group === ""
                    text: qsTr("Everyone")
                    onClicked: { root.group = ""; root.selected = ({}) }
                }
                Repeater {
                    model: root.groups
                    OwnerPill {
                        required property var modelData
                        chosen: root.group === modelData.id
                        text: root.groupLabel(modelData)
                        count: String(modelData.count)
                        tip: modelData.psidFolder.length > 0
                             ? (modelData.user.length > 0
                                ? qsTr("PSID %1 · console user %2").arg(modelData.psidFolder)
                                      .arg(modelData.consoleName.length > 0 ? modelData.consoleName : modelData.user)
                                : qsTr("PSID %1 · no user of %2 has it").arg(modelData.psidFolder).arg(saves.sourceName))
                             : qsTr("Console user %1 · PSID unknown: link it to an Account ID to back up its saves.")
                                   .arg(modelData.consoleName.length > 0 ? modelData.consoleName : modelData.user)
                        onClicked: { root.group = modelData.id; root.selected = ({}) }
                    }
                }
            }
            // The shown owner's console user and its link to an Account
            // ID: names it, and gives the PSID its saves go under.
            StyledButton {
                readonly property var owner: root.groups.length === 1 ? root.groups[0] : root.shownGroup
                visible: owner !== null && owner.user.length > 0
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: 2
                chip: true
                iconName: "link"
                text: owner === null ? "" : owner.linked ? qsTr("Change the link…")
                    : owner.psidFolder.length > 0 ? qsTr("Link…") : qsTr("Link to an Account ID…")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Which of the app's Account IDs this console user is")
                onClicked: linkDialog.ask(owner)
            }
        }

        // ── filters as a segmented row of tabs, the platform, the search, the
        // order, and the selection. In a narrow window (or beside the
        // transfers panel) all but the tabs go on a line of their own.
        ColumnLayout {
            id: filterBar
            visible: root.area === "vault"
            Layout.fillWidth: true
            spacing: 8
            // All on one line takes the tabs, the buttons and a search box
            // of at least 160 pixels.
            readonly property real needed: filterTabs.implicitWidth + platformButton.implicitWidth
                                           + sortButton.implicitWidth + pickButton.implicitWidth + 160 + 12 * 2 + 8 * 3 + 2
            readonly property bool roomy: width >= needed
            // Its width is the page's: what it holds never widens the page.
            Layout.minimumWidth: 0
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                TabBar {
                    id: filterTabs
                    readonly property var ids: ["all", "console", "changed", "vault"]
                    Layout.fillWidth: false
                    padding: 3
                    spacing: 2
                    currentIndex: Math.max(0, ids.indexOf(root.filter))
                    background: ShelfTile.TabTrack {}
                    Repeater {
                        model: [
                            { id: "all", label: qsTr("All"), n: root.tabCounts.all },
                            { id: "console", label: qsTr("Not backed up"), n: root.tabCounts.console + root.tabCounts.usb },
                            { id: "changed", label: qsTr("Changed"), n: root.tabCounts.changed + root.tabCounts.older },
                            { id: "vault", label: qsTr("Only on the PC"), n: root.tabCounts.vault }
                        ]
                        StyledTab {
                            required property var modelData
                            width: implicitWidth
                            leftPadding: 12
                            rightPadding: 12
                            text: modelData.label + "  " + modelData.n
                            onClicked: { root.filter = modelData.id; root.selected = ({}) }
                        }
                    }
                }
                Item { Layout.fillWidth: true }
                Item {
                    id: filterSlot1
                    visible: filterBar.roomy
                    implicitWidth: childrenRect.width
                    implicitHeight: childrenRect.height
                }
            }
            Item {
                id: filterSlot2
                visible: !filterBar.roomy
                Layout.fillWidth: true
                implicitHeight: childrenRect.height
            }
            Row {
                id: filterExtras
                parent: filterBar.roomy ? filterSlot1 : filterSlot2
                spacing: 8
                // Which console's games: PS4, PS5 or both.
                StyledButton {
                    id: platformButton
                    height: filterTabs.height
                    chip: true
                    iconName: "gamepad"
                    text: root.platformFilter === "ps4" ? qsTr("PS4 games  %1").arg(root.tabCounts.ps4)
                        : root.platformFilter === "ps5" ? qsTr("PS5 games  %1").arg(root.tabCounts.ps5)
                        : qsTr("PS4 and PS5")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Which console's games: a PS4 game's saves go to a PS4 or a PS5, a PS5 game's only to a PS5")
                    ToolTip.delay: 500
                    onClicked: platformMenu.popup(platformButton, 0, platformButton.height + 4)
                    Menu {
                        id: platformMenu
                        topPadding: 8
                        bottomPadding: 8
                        background: ShelfTile.MenuGlass { implicitWidth: 230 }
                        StyledMenuItem {
                            text: qsTr("PS4 and PS5 games  %1").arg(root.tabCounts.any)
                            iconName: root.platformFilter === "all" ? "check" : ""
                            onTriggered: { root.platformFilter = "all"; root.selected = ({}) }
                        }
                        StyledMenuItem {
                            text: qsTr("PS4 games  %1").arg(root.tabCounts.ps4)
                            iconName: root.platformFilter === "ps4" ? "check" : ""
                            onTriggered: { root.platformFilter = "ps4"; root.selected = ({}) }
                        }
                        StyledMenuItem {
                            text: qsTr("PS5 games  %1").arg(root.tabCounts.ps5)
                            iconName: root.platformFilter === "ps5" ? "check" : ""
                            onTriggered: { root.platformFilter = "ps5"; root.selected = ({}) }
                        }
                    }
                }
                StyledField {
                    id: searchField
                    width: filterBar.roomy ? Math.min(260, 160 + filterBar.width - filterBar.needed)
                         : Math.max(120, filterSlot2.width - platformButton.width - sortButton.width - pickButton.width
                                    - filterExtras.spacing * 3)
                    height: filterTabs.height
                    leftPadding: 34
                    placeholderText: qsTr("Game, title ID or save")
                    text: root.query
                    onTextEdited: { root.query = text; root.selected = ({}) }
                    Keys.onEscapePressed: { text = ""; root.query = "" }
                    Accessible.name: qsTr("Search the saves")
                    Icon {
                        anchors.left: parent.left
                        anchors.leftMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        name: "search"
                        size: 15
                        color: Theme.textSecondary
                    }
                }
                StyledButton {
                    id: sortButton
                    height: filterTabs.height
                    chip: true
                    iconName: "arrow-up-down"
                    text: root.sortBy === "date" ? qsTr("Date") : root.sortBy === "size" ? qsTr("Size") : qsTr("Name")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Order of the games and their saves")
                    onClicked: sortMenu.popup(sortButton, 0, sortButton.height + 4)
                    Menu {
                        id: sortMenu
                        topPadding: 8
                        bottomPadding: 8
                        background: ShelfTile.MenuGlass { implicitWidth: 230 }
                        StyledMenuItem {
                            text: qsTr("By game name")
                            iconName: root.sortBy === "name" ? "check" : ""
                            onTriggered: root.sortBy = "name"
                        }
                        StyledMenuItem {
                            text: qsTr("Newest backup first")
                            iconName: root.sortBy === "date" ? "check" : ""
                            onTriggered: root.sortBy = "date"
                        }
                        StyledMenuItem {
                            text: qsTr("Largest first")
                            iconName: root.sortBy === "size" ? "check" : ""
                            onTriggered: root.sortBy = "size"
                        }
                    }
                }
                // The box says what is selected, as a checkbox does: empty
                // (none: a click selects all), ticked (all: a click selects
                // none), a dash (some: how many, and a choice of all or none).
                StyledButton {
                    id: pickButton
                    height: filterTabs.height
                    chip: true
                    readonly property bool none: root.shownPicked === 0
                    iconName: root.allShownPicked ? "square-check" : none ? "square" : "square-minus"
                    text: root.allShownPicked ? qsTr("Select none")
                        : none ? qsTr("Select all")
                        : qsTr("%n selected", "", root.shownPicked)
                    enabled: root.shown.length > 0
                    onClicked: {
                        if (root.allShownPicked)
                            root.selected = ({})
                        else if (none)
                            root.pickAll(root.shown)
                        else
                            pickMenu.popup(pickButton, pickButton.width - 200, pickButton.height + 4)
                    }
                    Menu {
                        id: pickMenu
                        topPadding: 6
                        bottomPadding: 6
                        background: Plate {
                            implicitWidth: 200
                            level: "secondary"
                            radius: 16
                            color: Theme.menuFill
                            border.color: Theme.light ? Qt.rgba(1, 1, 1, 1) : Theme.glassEdge
                        }
                        StyledMenuItem {
                            text: qsTr("Select all")
                            iconName: "square-check"
                            onTriggered: root.pickAll(root.shown)
                        }
                        StyledMenuItem {
                            text: qsTr("Select none")
                            iconName: "square"
                            onTriggered: root.selected = ({})
                        }
                    }
                }
            }
        }

        // ── the saves, by game: a card of glass for each game, its heading
        // over its saves
        Item {
            visible: root.area === "vault"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: -8
            // Nothing spills over the filters above or the note below.
            clip: true

            ListView {
                id: list
                anchors.fill: parent
                clip: true
                spacing: 0
                model: root.rows
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: list.contentHeight > list.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded }

                delegate: Item {
                    id: entry
                    required property var modelData
                    required property int index
                    readonly property bool header: modelData.header === true
                    // The last save of its game: the game's card ends here.
                    readonly property bool last: index + 1 >= root.rows.length || root.rows[index + 1].header === true
                    // Room between one game's card and the next.
                    readonly property int gap: header && index > 0 ? 14 : 0
                    width: list.width - 14
                    height: header ? 62 + gap : last ? 66 : 58

                    // The game's card: a pane of glass behind its heading and
                    // its saves, drawn a piece per row (rounded at the top on
                    // the heading, at the bottom on the last save).
                    Item {
                        anchors.fill: parent
                        anchors.topMargin: entry.gap
                        clip: true
                        Rectangle {
                            width: parent.width
                            y: entry.header ? 0 : -Theme.radius * 2
                            height: parent.height + (entry.header ? 0 : Theme.radius * 2) + (entry.last ? 0 : Theme.radius * 2)
                            radius: Theme.radius
                            color: Theme.light ? Qt.rgba(1, 1, 1, Theme.glassSubtle) : Qt.rgba(1, 1, 1, Theme.glassSubtle)
                            border.width: 1
                            border.color: Theme.light ? Qt.rgba(1, 1, 1, 0.80) : Theme.glassEdge
                        }
                        // The light along the top of the card.
                        Rectangle {
                            visible: entry.header
                            anchors.top: parent.top
                            anchors.topMargin: 1
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: parent.width - Theme.radius * 1.6
                            height: 1
                            gradient: Gradient {
                                orientation: Gradient.Horizontal
                                GradientStop { position: 0.0; color: Qt.rgba(1, 1, 1, 0) }
                                GradientStop { position: 0.5; color: Theme.glassStrokeTop }
                                GradientStop { position: 1.0; color: Qt.rgba(1, 1, 1, 0) }
                            }
                        }
                    }

                    // A save is a pill inside the game's card; the last one
                    // keeps the card's bottom padding below it.
                    Loader {
                        anchors.fill: parent
                        anchors.leftMargin: entry.header ? 0 : 6
                        anchors.rightMargin: entry.header ? 0 : 6
                        anchors.bottomMargin: !entry.header && entry.last ? 8 : 0
                        sourceComponent: entry.header ? gameHeader : saveRow
                    }

                    // A game: its picture, its name in bold and its ID, at the
                    // head of its card.
                    Component {
                        id: gameHeader
                        Item {
                            RowLayout {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                anchors.bottomMargin: 8
                                spacing: 12
                                Rectangle {
                                    implicitWidth: 40
                                    implicitHeight: 40
                                    radius: 10
                                    color: Theme.controlFill
                                    border.width: 1
                                    border.color: Theme.glassEdge
                                    CoverArt {
                                        id: sectionIcon
                                        anchors.fill: parent
                                        visible: ready
                                        crop: true
                                        edge: false
                                        radius: parent.radius
                                        picture: entry.modelData.gameIcon.toString()
                                    }
                                    Icon {
                                        anchors.centerIn: parent
                                        visible: !sectionIcon.ready
                                        name: "gamepad"
                                        size: 18
                                        color: Theme.textSecondary
                                    }
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    text: entry.modelData.gameTitle.length > 0 ? entry.modelData.gameTitle
                                                                               : entry.modelData.titleId
                                    color: Theme.ink
                                    font.family: Theme.fontDisplay
                                    font.pixelSize: Theme.fontCardTitle
                                    font.weight: Font.Bold
                                    font.letterSpacing: -0.2
                                }
                                // Which console's game: a PS5 game's saves go
                                // only to a PS5, over the same save.
                                Tag {
                                    text: entry.modelData.platform === "ps5" ? "PS5" : "PS4"
                                    tone: entry.modelData.platform === "ps5" ? "accent" : "neutral"
                                    Accessible.name: entry.modelData.platform === "ps5" ? qsTr("PS5 game")
                                                                                       : qsTr("PS4 game")
                                }
                                Tag {
                                    text: entry.modelData.titleId
                                    mono: true
                                }
                                // Every save of the game, or none of them.
                                StyledButton {
                                    readonly property var mine: root.shownByGame[entry.modelData.titleId] || []
                                    readonly property bool all: root.allPicked(mine)
                                    readonly property int some: root.pickedOf(mine)
                                    chip: true
                                    // As a checkbox: empty, ticked, or a dash
                                    // with how many of the game's are.
                                    iconName: all ? "square-check" : some > 0 ? "square-minus" : "square"
                                    text: all ? qsTr("Unselect %n", "", mine.length)
                                        : some > 0 ? qsTr("%1 of %2").arg(some).arg(mine.length)
                                        : qsTr("Select %n", "", mine.length)
                                    enabled: mine.length > 0
                                    ToolTip.visible: hovered
                                    ToolTip.text: all ? qsTr("Unselect every save of this game")
                                                      : qsTr("Select every save of this game")
                                    onClicked: root.pickAll(mine)
                                }
                            }
                        }
                    }

                    // A save: picked or not, its picture, what it is, its size
                    // and last backup, and where it stands.
                    Component {
                        id: saveRow
                        Rectangle {
                            id: row
                            readonly property var modelData: entry.modelData
                            readonly property bool picked: root.isSelected(modelData.key)
                            radius: Theme.radiusSmall
                            color: picked ? (Theme.light ? Qt.rgba(1, 1, 1, 0.92) : Qt.rgba(1, 1, 1, 0.14))
                                 : rowArea.containsMouse ? Theme.controlFill : "transparent"
                            border.width: activeFocus ? 2 : picked ? 1 : 0
                            border.color: activeFocus ? Theme.alpha(Theme.accent, 0.8)
                                        : Theme.light ? Qt.rgba(1, 1, 1, 1) : Qt.rgba(1, 1, 1, Theme.glassBorder + 0.14)
                            Behavior on color { ColorAnimation { duration: Theme.fast } }

                            activeFocusOnTab: true
                            Accessible.role: Accessible.CheckBox
                            Accessible.name: modelData.saveTitle
                            Accessible.checkable: true
                            Accessible.checked: picked
                            Keys.onSpacePressed: root.toggle(modelData.key)

                            // The hairline between saves.
                            Rectangle {
                                visible: !row.picked && !entry.last
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                anchors.leftMargin: 44
                                height: 1
                                color: Theme.glassEdge
                            }

                            MouseArea {
                                id: rowArea
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.toggle(row.modelData.key)
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                spacing: 12

                                Icon {
                                    name: row.picked ? "square-check" : "square"
                                    size: 18
                                    color: row.picked ? Theme.accent : Theme.textSecondary
                                }
                                Rectangle {
                                    implicitWidth: 36
                                    implicitHeight: 36
                                    radius: 8
                                    color: Theme.controlFill
                                    CoverArt {
                                        id: saveIcon
                                        anchors.fill: parent
                                        visible: ready
                                        crop: true
                                        edge: false
                                        radius: parent.radius
                                        // The save's own icon, or else the game's.
                                        picture: row.modelData.icon.toString().length > 0 ? row.modelData.icon.toString()
                                                                                         : (row.modelData.gameIcon || "").toString()
                                    }
                                    Icon {
                                        anchors.centerIn: parent
                                        visible: !saveIcon.ready
                                        name: "save"
                                        size: 16
                                        color: Theme.textSecondary
                                    }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                        text: row.modelData.saveTitle
                                        color: Theme.ink
                                        font.pixelSize: 13
                                        font.weight: Font.DemiBold
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        // Whose it is: the name kept in the app, or the PSID.
                                        Row {
                                            id: ownerLine
                                            readonly property string owner: root.ownerOf(row.modelData)
                                            readonly property bool named: row.modelData.psidName.length > 0
                                                                          || row.modelData.consoleUser.length > 0
                                            visible: owner.length > 0
                                            spacing: 4
                                            Icon {
                                                anchors.verticalCenter: parent.verticalCenter
                                                name: "user"
                                                size: 11
                                                color: ownerLine.named ? Theme.accent : Theme.textSecondary
                                            }
                                            Text {
                                                textFormat: Text.PlainText
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: ownerLine.owner
                                                color: ownerLine.named ? (Theme.light ? Qt.darker(Theme.accent, 1.2) : Theme.accent)
                                                                       : Theme.textSecondary
                                                // A bare PSID is an ID: in the mono.
                                                font.family: ownerLine.named ? Theme.fontSans : Theme.fontMono
                                                font.pixelSize: 11
                                                font.weight: Font.Medium
                                            }
                                        }
                                        // What the game says about it (chapter, level…).
                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            elide: Text.ElideRight
                                            text: (row.modelData.detail || "").length > 0
                                                  ? (ownerLine.visible ? "·  " : "") + row.modelData.detail : ""
                                            color: Theme.textSecondary
                                            font.pixelSize: 11
                                        }
                                    }
                                }
                                // Its size, and when it was last backed up.
                                ColumnLayout {
                                    spacing: 2
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.alignment: Qt.AlignRight
                                        visible: text.length > 0
                                        text: row.modelData.size || ""
                                        color: Theme.text
                                        font.family: Theme.fontMono
                                        font.pixelSize: 11
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.alignment: Qt.AlignRight
                                        visible: text.length > 0
                                        text: row.modelData.backedUpAt
                                        color: Theme.textSecondary
                                        font.family: Theme.fontMono
                                        font.pixelSize: 10
                                    }
                                }
                                // Where it stands.
                                Tag {
                                    readonly property string sync: row.modelData.sync
                                    Layout.preferredWidth: Math.max(implicitWidth, 112)
                                    tone: sync === "same" ? "ok"
                                        : sync === "changed" || sync === "usb" ? "warn"
                                        : sync === "vault" || sync === "older" ? "accent"
                                        : "neutral"
                                    iconName: sync === "same" ? "check"
                                            : sync === "changed" ? "history"
                                            : sync === "older" ? "arrow-down"
                                            : sync === "vault" ? "archive"
                                            : sync === "usb" ? "usb" : "upload"
                                    text: sync === "same" ? qsTr("On the PC")
                                        : sync === "changed" ? qsTr("Changed since the backup")
                                        : sync === "older" ? qsTr("The PC has a newer one")
                                        : sync === "vault" ? qsTr("Only on the PC")
                                        : sync === "usb" ? (row.modelData.usbOnConsole ? qsTr("On the console's USB drive")
                                                                                       : qsTr("On a USB drive"))
                                        : qsTr("Not backed up")
                                    ToolTip.visible: badgeHover.hovered && row.modelData.backedUpAt.length > 0
                                    ToolTip.text: qsTr("Last backup: %1 (%n kept)", "", row.modelData.versions)
                                                  .arg(row.modelData.backedUpAt)
                                    HoverHandler { id: badgeHover }
                                }
                                // What its files say about it, read only.
                                StyledToolButton {
                                    iconName: "info"
                                    iconSize: 16
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Details")
                                    Accessible.name: qsTr("Details of %1").arg(row.modelData.saveTitle)
                                    onClicked: detailsDialog.ask(row.modelData)
                                }
                            }
                        }
                    }
                }
            }

            // Reading: the shape of the rows about to come.
            Column {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.topMargin: 12
                visible: root.shown.length === 0 && saves.busy
                spacing: 6
                Repeater {
                    model: parent.visible ? 5 : 0
                    SkeletonRow {
                        required property int index
                        width: parent.width
                        delay: index * 80
                    }
                }
            }

            // Empty: the faint orb, what is (not) here, and the way on. In a
            // short window the orb goes first, then the second line.
            ColumnLayout {
                id: emptySaves
                anchors.centerIn: parent
                width: Math.min(parent.width - 32, 440)
                visible: root.shown.length === 0 && !saves.busy && room > 64
                spacing: 10
                readonly property real room: parent.height
                Image {
                    visible: emptySaves.room > 320
                    Layout.alignment: Qt.AlignHCenter
                    source: "qrc:/icons/mark.png"
                    sourceSize.width: 112
                    sourceSize.height: 112
                    fillMode: Image.PreserveAspectFit
                    opacity: Theme.light ? 0.35 : 0.45
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: root.narrowed ? qsTr("Nothing here.")
                        : root.online && saves.unread > 0
                          ? qsTr("%n folder(s) of saves on the console could not be read.", "", saves.unread)
                        : root.online ? qsTr("No saves on the console or on the PC.")
                        : qsTr("No console to read")
                    color: Theme.ink
                    font.family: Theme.fontDisplay
                    font.pixelSize: Theme.fontHeading
                    font.weight: Font.Bold
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    visible: text.length > 0 && emptySaves.room > 170
                    text: root.narrowed ? qsTr("No save of this kind for the owner shown.")
                        : root.online ? qsTr("Saves the console's users make show up here once it is read again.")
                        : qsTr("Connect to a jailbroken console with its FTP on to see its saves.")
                          + (emptySaves.room > 320 && saves.source === app.consoleAddress && saves.source.length > 0
                             ? "\n" + app.ftpWays : "")
                    color: Theme.textSecondary
                    font.pixelSize: 13
                }
                StyledButton {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 6
                    visible: !root.narrowed && emptySaves.room > 120
                    iconName: "refresh"
                    text: qsTr("Read the console again")
                    onClicked: { root.probeConsoles(); saves.refresh() }
                }
                StyledButton {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 6
                    visible: root.narrowed
                    text: qsTr("Show all")
                    onClicked: {
                        root.filter = "all"
                        root.platformFilter = "all"
                        root.query = ""
                        root.selected = ({})
                    }
                }
            }
        }

        // The one thing to know, said quietly, under a hairline, beside the
        // folder the vault is in.
        // ── the decrypted saves: their own area, in place of the vault's
        DecryptedSavesPanel {
            visible: root.area === "decrypted"
            Layout.fillWidth: true
            Layout.fillHeight: true
        }

        Rectangle {
            visible: root.area === "vault"
            Layout.fillWidth: true
            Layout.topMargin: -8
            implicitHeight: 1
            color: Theme.glassEdge
        }
        RowLayout {
            visible: root.area === "vault"
            Layout.fillWidth: true
            Layout.topMargin: -6
            spacing: 8
            Icon {
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: 1
                name: "info"
                size: 13
                color: Theme.textSecondary
            }
            Text {
                id: vaultNote
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                // Two lines at most, so the list keeps the room; the whole
                // of it under the mouse.
                maximumLineCount: 2
                elide: Text.ElideRight
                color: Theme.textSecondary
                font.pixelSize: 11
                HoverHandler { id: noteHover }
                ToolTip.visible: noteHover.hovered && truncated
                ToolTip.text: text
                text: qsTr("Saves are kept on the PC as the PS4 copies them to a USB drive: PS4/SAVEDATA/<PSID>/<game>. "
                           + "A save only goes to a console user with its PSID, on this console or another — a PS4 "
                           + "game's save works on a PS5 too.")
            }
            // Where on this PC they are kept: open it, or (right click, or the
            // gear) choose another.
            StyledButton {
                iconName: "folder-open"
                chip: true
                text: saves.vaultFolder
                font.family: Theme.fontMono
                Layout.maximumWidth: 240
                Layout.alignment: Qt.AlignVCenter
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Open the folder on the PC (right click to change it)")
                onClicked: saves.openVaultFolder()
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: vaultFolderDialog.open()
                }
            }
            StyledToolButton {
                iconName: "settings"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Change the folder on the PC")
                Accessible.name: ToolTip.text
                onClicked: vaultFolderDialog.open()
            }
        }
    }

    // What a save's files say about it, read only.
    SaveDetailsDialog {
        id: detailsDialog
    }

    FolderDialog {
        id: vaultFolderDialog
        title: qsTr("Folder for the saves on the PC")
        currentFolder: saves.vaultUrl
        onAccepted: saves.setVaultFolder(selectedFolder)
    }

    // Only while the page is seen, and once for each file.
    function askAside() {
        const file = saves.aside
        if (!visible || saves.busy || asideConfirm.visible || !file.path)
            return
        saves.asideAsked(file.path)
        asideConfirm.payload = file.path
        asideConfirm.body = qsTr("«%1» is missing, and a copy of it was left aside (%2, %3). Put it back?")
            .arg(file.name).arg(file.size).arg(file.date)
        asideConfirm.open()
    }
    ConfirmDialog {
        id: asideConfirm
        objectName: "asideConfirm"
        heading: qsTr("A save's file is out of its place")
        confirmText: qsTr("Put back")
        onConfirmed: (path) => saves.putBack(path)
    }

    // Deleting is from the vault only. The PS4 keeps a database of its saves:
    // taking the files away over FTP would leave it with a broken entry.
    Dialog {
        id: confirmDelete
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 480
        modal: true
        padding: 0
        readonly property int inVault: root.countWhere(function (s) { return s.inVault })
        // Saves the vault is the only copy of.
        readonly property int lastCopies: root.countWhere(function (s) { return s.inVault && !s.onConsole })

        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            title: qsTr("Delete %n save(s) from the PC?", "", confirmDelete.inVault)
            dialog: confirmDelete
        }
        contentItem: ColumnLayout {
            spacing: 8
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                Layout.topMargin: 6
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: 13
                text: qsTr("Their copies on this PC go, every backup kept. The consoles' saves are not "
                           + "touched: those are deleted on the console itself (Settings → Saved Data), so "
                           + "it stays in order.")
            }
            Text {
                textFormat: Text.PlainText
                visible: confirmDelete.lastCopies > 0
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                wrapMode: Text.WordWrap
                color: Theme.warn
                font.pixelSize: 12
                text: qsTr("%n of them are not on the console: this may be their only copy.", "",
                           confirmDelete.lastCopies)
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
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Cancel")
                    onClicked: confirmDelete.close()
                }
                StyledButton {
                    text: qsTr("Delete from the PC")
                    iconName: "trash"
                    danger: true
                    solid: true
                    enabled: confirmDelete.inVault > 0
                    onClicked: { saves.removeFromVault(root.selectedKeys()); confirmDelete.close() }
                }
            }
        }
    }

    // Sending asks first: to which console, to whom there, and what it needs.
    Dialog {
        id: confirmSend
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(560, parent.width - 32)
        modal: true
        padding: 0
        property var keys: []
        property string address: ""
        readonly property var targetConsole: {
            var all = saves.consoles
            for (var i = 0; i < all.length; ++i)
                if (all[i].address === address)
                    return all[i]
            return null
        }
        readonly property string name: targetConsole !== null ? targetConsole.name : address
        readonly property bool here: address === saves.source
        // That console's users: the ones of the console shown are known; for
        // another, they are read when the dialog opens.
        readonly property var users: here ? saves.users
                                          : (saves.target.address === address ? saves.target.users : [])
        readonly property bool ready: here || (saves.target.address === address && saves.target.ready === true)
        readonly property bool reachable: here || (ready && saves.target.ok === true)
        // One line per owner of the saves sent: who gets them there.
        readonly property var owners: {
            var seen = {}
            var list = []
            for (var i = 0; i < saves.saves.length; ++i) {
                var s = saves.saves[i]
                if (keys.indexOf(s.key) < 0 || !(s.inVault || s.onUsb))
                    continue
                var id = s.psidFolder.length > 0 ? s.psidFolder : "user:" + s.account
                if (seen[id] === undefined) {
                    seen[id] = list.length
                    list.push({ psidFolder: s.psidFolder, name: root.ownerOf(s), count: 0, user: null })
                }
                var o = list[seen[id]]
                o.count++
                // Who gets it there: here, the user the save would go to;
                // elsewhere, the user with its PSID.
                if (o.user === null)
                    for (var u = 0; u < users.length; ++u) {
                        var candidate = users[u]
                        if (here ? candidate.user === s.account
                                 : s.psidFolder.length > 0 && candidate.psidFolder === s.psidFolder)
                            o.user = candidate
                    }
            }
            return list
        }
        readonly property int unplaced: {
            var n = 0
            for (var i = 0; i < owners.length; ++i)
                if (owners[i].user === null)
                    n += owners[i].count
            return n
        }
        // Users there whose PSID is not known: the ones a PSID can be given to.
        readonly property var freeUsers: {
            var list = []
            for (var i = 0; i < users.length; ++i)
                if (users[i].psidFolder.length === 0)
                    list.push(users[i])
            return list
        }
        // PS5 games' saves among those sent, and PS4 games' ones.
        readonly property int ps5Saves: {
            var n = 0
            for (var i = 0; i < saves.saves.length; ++i)
                if (keys.indexOf(saves.saves[i].key) >= 0 && saves.saves[i].platform === "ps5")
                    ++n
            return n
        }
        readonly property int ps4Saves: keys.length - ps5Saves
        readonly property int missing: {
            var n = 0
            for (var i = 0; i < saves.saves.length; ++i)
                if (keys.indexOf(saves.saves[i].key) >= 0 && (saves.saves[i].inVault || saves.saves[i].onUsb)
                        && (!here || !saves.saves[i].onConsole) && saves.saves[i].platform !== "ps5")
                    ++n
            return n
        }
        function userName(u) {
            if (u.name.length > 0)
                return u.name
            if (u.accountLabel !== undefined && u.accountLabel.length > 0)
                return u.accountLabel
            return qsTr("user %1").arg(u.user)
        }
        function ask(chosen, to) {
            keys = chosen
            address = to
            if (to !== saves.source)
                saves.inspectTarget(to)
            open()
        }

        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            title: qsTr("Send %n save(s) to %1?", "", confirmSend.keys.length).arg(confirmSend.name)
            dialog: confirmSend
        }
        contentItem: ColumnLayout {
            spacing: 10
            // Where: the console, by name and kind.
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                spacing: 10
                Icon {
                    name: "gamepad"
                    size: 16
                    color: Theme.accent
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: confirmSend.targetConsole !== null && root.typeLabel(confirmSend.targetConsole).length > 0
                          ? confirmSend.name + "  ·  " + root.typeLabel(confirmSend.targetConsole) : confirmSend.name
                    color: Theme.text
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                }
                Spinner {
                    visible: !confirmSend.ready
                    size: 20
                }
            }
            Text {
                textFormat: Text.PlainText
                visible: confirmSend.ready && !confirmSend.reachable
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                wrapMode: Text.WordWrap
                color: Theme.error
                font.pixelSize: 12
                text: qsTr("%1's FTP did not answer: %2").arg(confirmSend.name)
                      .arg(saves.target.error !== undefined ? saves.target.error : "")
            }
            // To whom: each owner's user there.
            Repeater {
                model: confirmSend.ready && confirmSend.reachable ? confirmSend.owners : []
                ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.rightMargin: Theme.dialogMargin
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Icon {
                            name: parent.parent.modelData.user !== null ? "user" : "warning"
                            size: 14
                            color: parent.parent.modelData.user !== null ? Theme.textSecondary : Theme.warn
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: 13
                            color: parent.parent.modelData.user !== null ? Theme.text : Theme.warn
                            text: parent.parent.modelData.user !== null
                                  ? qsTr("%1 (%n save(s)) → %2", "", parent.parent.modelData.count)
                                        .arg(parent.parent.modelData.name)
                                        .arg(confirmSend.userName(parent.parent.modelData.user))
                                  : parent.parent.modelData.psidFolder.length > 0
                                    ? qsTr("%1: no user of %2 has this PSID. Which one is it?")
                                          .arg(parent.parent.modelData.name).arg(confirmSend.name)
                                    : qsTr("%1: whose these are is not known; link the console user first.")
                                          .arg(parent.parent.modelData.name)
                        }
                    }
                    // Giving that PSID to a user there whose PSID is not known.
                    Flow {
                        visible: parent.modelData.user === null && parent.modelData.psidFolder.length > 0
                        Layout.fillWidth: true
                        Layout.leftMargin: 24
                        spacing: 6
                        Repeater {
                            model: confirmSend.freeUsers
                            StyledButton {
                                required property var modelData
                                chip: true
                                iconName: "user"
                                text: confirmSend.userName(modelData)
                                onClicked: saves.linkPsid(modelData.user, parent.parent.modelData.psidFolder)
                            }
                        }
                        Text {
                            textFormat: Text.PlainText
                            visible: confirmSend.freeUsers.length === 0
                            text: qsTr("Sign in with that account on the console once, then try again.")
                            color: Theme.textSecondary
                            font.pixelSize: 12
                        }
                    }
                }
            }
            Repeater {
                model: [
                    qsTr("The game must be closed (the console on its home screen): a save written while "
                         + "its game runs comes out corrupted."),
                    confirmSend.here
                    ? qsTr("Each replaces the console's copy with the latest backup, and is checked to have "
                           + "arrived whole.")
                    : qsTr("Each goes to the user with its PSID there, replacing that console's copy with the "
                           + "latest backup, and is checked to have arrived whole."),
                    qsTr("If the PC does not have the console's copy yet, that one is kept first, with the earlier "
                         + "backups.")
                ]
                RowLayout {
                    required property string modelData
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.rightMargin: Theme.dialogMargin
                    spacing: 10
                    Icon {
                        Layout.alignment: Qt.AlignTop
                        Layout.topMargin: 2
                        name: "info"
                        size: 14
                        color: Theme.textSecondary
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.textSecondary
                        font.pixelSize: 13
                        text: parent.modelData
                    }
                }
            }
            // A PS5 game's save: only over the same save there, game closed.
            RowLayout {
                visible: confirmSend.ps5Saves > 0
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                spacing: 10
                Icon {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 2
                    name: "warning"
                    size: 14
                    color: Theme.warn
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Theme.text
                    font.pixelSize: 12
                    text: (confirmSend.targetConsole !== null && confirmSend.targetConsole.type === "ps4"
                           ? qsTr("%n PS5 game save(s): a PS4 cannot take them.", "", confirmSend.ps5Saves)
                           : qsTr("%n PS5 game save(s): close the game first. A PS5 save only goes back where that "
                                  + "same save (same user, game and name) already exists on the console; one the "
                                  + "console does not have is refused.", "", confirmSend.ps5Saves))
                }
            }
            RowLayout {
                visible: confirmSend.targetConsole !== null && confirmSend.targetConsole.type === "ps5"
                         && confirmSend.ps4Saves > 0
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                spacing: 10
                Icon {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 2
                    name: "info"
                    size: 14
                    color: Theme.accent
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Theme.text
                    font.pixelSize: 12
                    text: qsTr("On a PS5 these are saves of the PS4 version of each game (CUSA). A game's PS5 "
                               + "version keeps saves of its own.")
                }
            }
            RowLayout {
                visible: confirmSend.missing > 0
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                spacing: 10
                Icon {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 2
                    name: "archive"
                    size: 14
                    color: Theme.accent
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Theme.text
                    font.pixelSize: 12
                    text: qsTr("Any of them the console does not list are added to its list of saves too, so "
                               + "it shows them. A copy of that list stays on this PC first.")
                }
            }
            Item { implicitHeight: 2 }
        }
        footer: Item {
            implicitHeight: Theme.dialogFooter
            RowLayout {
                anchors.fill: parent
                anchors.margins: Theme.dialogInner
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                spacing: 8
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Cancel")
                    onClicked: confirmSend.close()
                }
                StyledButton {
                    text: qsTr("The game is closed — send to %1").arg(confirmSend.name)
                    iconName: "upload"
                    primary: true
                    enabled: !saves.busy && confirmSend.ready && confirmSend.reachable
                             && confirmSend.unplaced < confirmSend.keys.length
                             // Only PS5 games' saves, to a PS4: nothing can go.
                             && !(confirmSend.ps4Saves === 0 && confirmSend.targetConsole !== null
                                  && confirmSend.targetConsole.type === "ps4")
                    onClicked: { saves.send(confirmSend.keys, confirmSend.address); confirmSend.close() }
                }
            }
        }
    }

    // The console whose saves are shown.
    Menu {
        id: sourceMenu
        topPadding: 8
        bottomPadding: 8
        background: ShelfTile.MenuGlass { implicitWidth: 280 }
        Instantiator {
            model: saves.consoles
            delegate: StyledMenuItem {
                required property var modelData
                text: modelData.name + (root.typeLabel(modelData).length > 0 ? "  ·  " + root.typeLabel(modelData) : "")
                      + (modelData.ftp ? "" : "  ·  " + qsTr("no FTP"))
                iconName: modelData.source ? "check" : "gamepad"
                enabled: modelData.ftp || modelData.source
                onTriggered: saves.setSource(modelData.address)
            }
            onObjectAdded: (index, object) => sourceMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => sourceMenu.removeItem(object)
        }
    }

    // The console "Send to" sends to.
    Menu {
        id: targetMenu
        topPadding: 8
        bottomPadding: 8
        background: ShelfTile.MenuGlass { implicitWidth: 280 }
        Instantiator {
            model: root.targets
            delegate: StyledMenuItem {
                required property var modelData
                text: qsTr("Send to %1").arg(modelData.name)
                      + (root.typeLabel(modelData).length > 0 ? "  ·  " + root.typeLabel(modelData) : "")
                iconName: root.sendConsole !== null && root.sendConsole.address === modelData.address ? "check" : "upload"
                onTriggered: {
                    root.sendTarget = modelData.address
                    root.askSend(root.selectedKeys(), modelData.address)
                }
            }
            onObjectAdded: (index, object) => targetMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => targetMenu.removeItem(object)
        }
    }

    // Which of the app's Account IDs a console user is.
    Dialog {
        id: linkDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(460, parent.width - 32)
        modal: true
        padding: 0
        property var user: null
        property bool chosen: false
        function ask(u) {
            user = u
            chosen = false
            open()
        }
        // Closed with none chosen (a choice reads again): nothing waits.
        onClosed: if (!chosen || !saves.busy) root.waitingForLink = []

        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            title: linkDialog.user ? qsTr("Console user %1").arg(linkDialog.user.consoleName !== undefined
                                                                 && linkDialog.user.consoleName.length > 0
                                                                 ? linkDialog.user.consoleName : linkDialog.user.user) : ""
            dialog: linkDialog
        }
        contentItem: ColumnLayout {
            spacing: 6
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                Layout.topMargin: 4
                Layout.bottomMargin: 4
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: 13
                text: app.accounts.length > 0
                      ? (root.waitingForLink.length > 0
                         ? qsTr("To back up this user's saves, say which Account ID it is: they are kept under its PSID, as the PS4 keeps them on a USB drive.")
                         : qsTr("Which Account ID is this user? Its saves take its name, and are kept under its PSID."))
                      : qsTr("No Account IDs kept in the app yet: add them under Settings → Account IDs.")
            }
            Repeater {
                model: app.accounts
                Rectangle {
                    required property var modelData
                    readonly property bool current: linkDialog.user !== null && linkDialog.user.linked
                                                    && linkDialog.user.name === modelData.label
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.rightMargin: Theme.dialogMargin
                    implicitHeight: 44
                    radius: 10
                    color: current ? Theme.accentFill : pick.containsMouse ? Theme.controlHover : Theme.panelAltFill
                    border.width: 1
                    border.color: current ? Theme.alpha(Theme.accent, 0.6) : Theme.glassEdge
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12
                        spacing: 10
                        Icon {
                            name: parent.parent.current ? "check" : "user"
                            size: 15
                            color: parent.parent.current ? Theme.accent : Theme.textSecondary
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            text: parent.parent.modelData.label
                            color: Theme.text
                            font.pixelSize: 13
                            font.weight: Font.Medium
                        }
                    }
                    MouseArea {
                        id: pick
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            linkDialog.chosen = true
                            saves.linkAccount(linkDialog.user.user, parent.modelData.accountId)
                            linkDialog.close()
                        }
                    }
                }
            }
            Item { implicitHeight: 4 }
        }
        footer: Item {
            implicitHeight: Theme.dialogFooter
            RowLayout {
                anchors.fill: parent
                anchors.margins: Theme.dialogInner
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                spacing: 8
                StyledButton {
                    visible: linkDialog.user !== null && linkDialog.user.linked
                    text: qsTr("Unlink")
                    onClicked: { saves.linkAccount(linkDialog.user.user, ""); linkDialog.close() }
                }
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Close")
                    onClicked: linkDialog.close()
                }
            }
        }
    }

    // Re-signing: a copy of each save for another PSN account, made by a
    // jailbroken PS5 with GarlicTransfer's save helper. Asks for the
    // account, the PS5 and, the first time, the helper's download.
    Dialog {
        id: resignDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(580, parent.width - 32)
        height: Math.min(implicitHeight, parent.height - 32)
        modal: true
        padding: 0
        property var keys: []
        // PS5 games' saves of the selection, left out.
        property int leftOut: 0
        // The account chosen (base64), or "typed" for the field below.
        property string account: ""
        property string address: ""
        readonly property var helper: saves.resignHelper
        readonly property var consoles: saves.resignConsoles
        readonly property int inVault: {
            var n = 0
            for (var i = 0; i < saves.saves.length; ++i)
                if (keys.indexOf(saves.saves[i].key) >= 0 && saves.saves[i].inVault)
                    n++
            return n
        }
        readonly property string chosenAccount: account === "typed" ? typedAccount.base64 : account
        readonly property bool canStart: inVault > 0 && chosenAccount.length > 0 && address.length > 0
                                         && (helper.ready === true || agree.checked)

        function ask(list, ps5) {
            keys = list
            leftOut = ps5 || 0
            account = app.accounts.length > 0 ? app.accounts[0].accountId : "typed"
            address = consoles.length > 0 ? consoles[0].address : ""
            agree.checked = false
            open()
        }
        function accountShown(accountId) {
            if (typeof stream !== "undefined" && stream) {
                var forms = stream.accountIdForms(accountId)
                if (forms.valid)
                    return forms.decimal
            }
            return accountId
        }

        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            eyebrow: qsTr("Re-sign with a jailbroken PS5 (optional)")
            title: qsTr("Re-sign %n save(s) for another account", "", resignDialog.inVault)
            dialog: resignDialog
        }
        contentItem: ScrollView {
            id: resignScroll
            clip: true
            contentWidth: availableWidth
            ColumnLayout {
                width: resignScroll.availableWidth
                spacing: 8
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.rightMargin: Theme.dialogMargin
                    Layout.topMargin: 6
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font.pixelSize: 13
                    text: qsTr("Optional: this path needs a jailbroken PS5 with an ELF loader (port 9021), which "
                               + "does the re-signing. A copy of each save's latest backup is made for the account "
                               + "chosen and kept in the vault under its PSID; the save itself is not changed. Only "
                               + "saves of PS4 games.")
                }
                Text {
                    textFormat: Text.PlainText
                    visible: resignDialog.inVault < resignDialog.keys.length
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.rightMargin: Theme.dialogMargin
                    wrapMode: Text.WordWrap
                    color: Theme.warn
                    font.pixelSize: 12
                    text: qsTr("%n of the selected saves are not in the vault: back them up first.", "",
                               resignDialog.keys.length - resignDialog.inVault)
                }
                Text {
                    textFormat: Text.PlainText
                    visible: resignDialog.leftOut > 0
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.rightMargin: Theme.dialogMargin
                    wrapMode: Text.WordWrap
                    color: Theme.warn
                    font.pixelSize: 12
                    text: qsTr("%n PS5 game save(s) left out: the PS5's save helper only re-signs PS4 games' saves.", "",
                               resignDialog.leftOut)
                }

                Eyebrow {
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.topMargin: 6
                    text: qsTr("For the account")
                }
                Repeater {
                    model: app.accounts
                    Rectangle {
                        required property var modelData
                        readonly property bool current: resignDialog.account === modelData.accountId
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.dialogMargin
                        Layout.rightMargin: Theme.dialogMargin
                        implicitHeight: 44
                        radius: 10
                        color: current ? Theme.accentFill : accountPick.containsMouse ? Theme.controlHover : Theme.panelAltFill
                        border.width: 1
                        border.color: current ? Theme.alpha(Theme.accent, 0.6) : Theme.glassEdge
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 12
                            spacing: 10
                            Icon {
                                name: parent.parent.current ? "check" : "user"
                                size: 15
                                color: parent.parent.current ? Theme.accent : Theme.textSecondary
                            }
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                text: parent.parent.modelData.label
                                color: Theme.text
                                font.pixelSize: 13
                                font.weight: Font.Medium
                            }
                            Text {
                                textFormat: Text.PlainText
                                text: resignDialog.accountShown(parent.parent.modelData.accountId)
                                color: Theme.textSecondary
                                font.family: Theme.fontMono
                                font.pixelSize: 12
                            }
                        }
                        MouseArea {
                            id: accountPick
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: resignDialog.account = parent.modelData.accountId
                        }
                    }
                }
                Rectangle {
                    readonly property bool current: resignDialog.account === "typed"
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.rightMargin: Theme.dialogMargin
                    implicitHeight: 44
                    radius: 10
                    color: current ? Theme.accentFill : typedPick.containsMouse ? Theme.controlHover : Theme.panelAltFill
                    border.width: 1
                    border.color: current ? Theme.alpha(Theme.accent, 0.6) : Theme.glassEdge
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12
                        spacing: 10
                        Icon {
                            name: parent.parent.current ? "check" : "pencil"
                            size: 15
                            color: parent.parent.current ? Theme.accent : Theme.textSecondary
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: qsTr("Another Account ID")
                            color: Theme.text
                            font.pixelSize: 13
                            font.weight: Font.Medium
                        }
                    }
                    MouseArea {
                        id: typedPick
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: resignDialog.account = "typed"
                    }
                }
                AccountIdField {
                    id: typedAccount
                    visible: resignDialog.account === "typed"
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.rightMargin: Theme.dialogMargin
                }

                Eyebrow {
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.topMargin: 6
                    text: qsTr("Re-signed by")
                }
                Text {
                    textFormat: Text.PlainText
                    visible: resignDialog.consoles.length === 0
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.rightMargin: Theme.dialogMargin
                    wrapMode: Text.WordWrap
                    color: Theme.warn
                    font.pixelSize: 12
                    text: qsTr("No PS5 in the app's list of consoles. Re-signing needs a jailbroken PS5 with an ELF "
                               + "loader: a PS4 alone cannot do it here.")
                }
                StyledCombo {
                    visible: resignDialog.consoles.length > 0
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.rightMargin: Theme.dialogMargin
                    model: resignDialog.consoles.map(function (c) {
                        return c.active ? qsTr("%1 (in use)").arg(c.name) : c.name
                    })
                    currentIndex: {
                        for (var i = 0; i < resignDialog.consoles.length; ++i)
                            if (resignDialog.consoles[i].address === resignDialog.address)
                                return i
                        return 0
                    }
                    onActivated: (index) => resignDialog.address = resignDialog.consoles[index].address
                }

                // The first time: what is downloaded, from where, under which licence.
                Rectangle {
                    visible: resignDialog.helper.ready !== true
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.dialogMargin
                    Layout.rightMargin: Theme.dialogMargin
                    Layout.topMargin: 6
                    radius: 10
                    color: Theme.panelAltFill
                    border.width: 1
                    border.color: Theme.glassEdge
                    implicitHeight: helperColumn.implicitHeight + 24
                    ColumnLayout {
                        id: helperColumn
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12
                        spacing: 6
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            color: Theme.text
                            font.pixelSize: 12
                            text: qsTr("This needs GarlicTransfer's save helper, %1 (%2), by earthonion. It is not "
                                       + "part of OrbisLink: it is downloaded once, from %3 (commit %4), kept on this "
                                       + "PC, and only used if its SHA-256 is %5. It is then sent to the PS5's ELF "
                                       + "loader, where it runs until the console restarts.")
                                  .arg(resignDialog.helper.name).arg(resignDialog.helper.license)
                                  .arg(resignDialog.helper.source).arg(String(resignDialog.helper.commit).substring(0, 12))
                                  .arg(resignDialog.helper.sha256)
                        }
                        StyledCheck {
                            id: agree
                            text: qsTr("Download it (%1)").arg(resignDialog.helper.size)
                        }
                    }
                }
                Item { implicitHeight: 4 }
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
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Cancel")
                    onClicked: resignDialog.close()
                }
                StyledButton {
                    text: qsTr("Re-sign")
                    iconName: "id-card"
                    primary: true
                    enabled: resignDialog.canStart && !saves.busy
                    onClicked: {
                        saves.resign(resignDialog.keys, resignDialog.chosenAccount, resignDialog.address,
                                     agree.checked)
                        resignDialog.close()
                        resignProgress.open()
                    }
                }
            }
        }
    }

    // While it runs: where it is, and what the helper says.
    Dialog {
        id: resignProgress
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(600, parent.width - 32)
        modal: true
        padding: 0
        closePolicy: saves.resigning ? Popup.NoAutoClose : Popup.CloseOnEscape

        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            title: saves.resigning ? qsTr("Re-signing…") : qsTr("Re-signing finished")
            dialog: resignProgress
        }
        contentItem: ColumnLayout {
            spacing: 8
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                Layout.topMargin: 6
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: 13
                text: saves.resigning ? saves.status : qsTr("The outcome is in the notice; the copies made are in the vault.")
            }
            Rectangle {
                visible: saves.resigning
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                implicitHeight: 4
                radius: 2
                color: Theme.panelAltFill
                Rectangle {
                    width: parent.width * Math.max(0.03, Math.min(1, saves.progress))
                    height: parent.height
                    radius: 2
                    color: Theme.accent
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                Layout.bottomMargin: 6
                implicitHeight: 200
                radius: 10
                color: Theme.panelAltFill
                border.width: 1
                border.color: Theme.glassEdge
                ListView {
                    id: resignLines
                    anchors.fill: parent
                    anchors.margins: 10
                    clip: true
                    model: saves.resignLog
                    onCountChanged: positionViewAtEnd()
                    delegate: Text {
                        textFormat: Text.PlainText
                        required property string modelData
                        width: resignLines.width
                        wrapMode: Text.WrapAnywhere
                        text: modelData
                        color: Theme.text
                        font.family: Theme.fontMono
                        font.pixelSize: 11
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
                Item { Layout.fillWidth: true }
                StyledButton {
                    visible: saves.resigning
                    text: qsTr("Stop")
                    onClicked: saves.cancelResign()
                }
                StyledButton {
                    visible: !saves.resigning
                    text: qsTr("Close")
                    onClicked: resignProgress.close()
                }
            }
        }
    }
}
