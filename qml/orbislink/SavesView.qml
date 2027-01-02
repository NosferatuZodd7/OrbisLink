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
        if (e.name.length > 0) {
            // Two owners of one name: the end of the PSID tells them apart.
            var twins = groups.filter(function (g) { return g.name === e.name }).length
            return twins > 1 && e.psidFolder.length > 0 ? e.name + " · " + e.psidFolder.slice(-4) : e.name
        }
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


    // An owner's line under the pointer: its PSID, its console user, and
    // whether its saves can be backed up yet.
    function groupTip(e) {
        var who = e.consoleName.length > 0 ? e.consoleName : e.user
        if (e.psidFolder.length === 0)
            return qsTr("Console user %1 · PSID unknown: link it to an Account ID to back up its saves.").arg(who)
        return e.user.length > 0 ? qsTr("PSID %1 · console user %2").arg(e.psidFolder).arg(who)
                                 : qsTr("PSID %1 · no user of %2 has it").arg(e.psidFolder).arg(saves.sourceName)
    }
    // The owner whose link to an Account ID the filter row offers: the one
    // shown, or the only one.
    readonly property var linkOwner: groups.length === 1 ? groups[0] : shownGroup

    // The summary's figures: on the console, on this PC, without a backup.
    readonly property int onConsole: counts.all - counts.vault - counts.usb
    readonly property int onPc: counts.same + counts.changed + counts.older + counts.vault
    readonly property int unsaved: counts.changed + counts.console
    // How much of what the console holds has a copy on the PC.
    readonly property real coverage: onConsole > 0 ? Math.max(0, Math.min(1, (onConsole - unsaved) / onConsole)) : 0

    // A save's state, as its tag says it: tone, icon and words.
    function syncTone(s) {
        return s.sync === "same" ? "ok" : s.sync === "changed" || s.sync === "usb" ? "warn"
             : s.sync === "vault" || s.sync === "older" ? "accent" : "neutral"
    }
    function syncIcon(s) {
        return s.sync === "same" ? "check" : s.sync === "changed" ? "history" : s.sync === "older" ? "arrow-down"
             : s.sync === "vault" ? "archive" : s.sync === "usb" ? "usb" : "upload"
    }
    function syncText(s) {
        return s.sync === "same" ? qsTr("On the PC")
             : s.sync === "changed" ? qsTr("Changed since the backup")
             : s.sync === "older" ? qsTr("The PC has a newer one")
             : s.sync === "vault" ? qsTr("Only on the PC")
             : s.sync === "usb" ? (s.usbOnConsole ? qsTr("On the console's USB drive") : qsTr("On a USB drive"))
             : qsTr("Not backed up")
    }
    // Every state's tag, measured once: the tags make a column of one width.
    Column {
        id: tagSizer
        visible: false
        Repeater {
            model: [{ sync: "same" }, { sync: "changed" }, { sync: "older" }, { sync: "vault" },
                    { sync: "usb", usbOnConsole: true }, { sync: "usb" }, { sync: "console" }]
            Tag {
                required property var modelData
                text: root.syncText(modelData)
                iconName: root.syncIcon(modelData)
            }
        }
    }
    // A size over a date, in the mono: the widest of either.
    TextMetrics {
        id: valueMetrics
        font: Theme.typeMonoSmall
        text: "0000-00-00 00:00"
    }
    readonly property real valueWidth: Math.ceil(valueMetrics.advanceWidth)
    // The scroll bar's lane, in the page's margin: the rows end on the
    // header's right edge.
    readonly property int lane: framed ? Theme.space4 : Theme.space3

    // The page, straight on the sheet: no panel of its own (in the main
    // area the sheet is the frame; over Remote Play the overlay is).
    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: root.framed ? Theme.space6 : 0
        anchors.rightMargin: root.framed ? Theme.space6 : 0
        anchors.topMargin: root.framed ? Theme.space6 : 0
        anchors.bottomMargin: root.framed ? Theme.space3 : 0
        spacing: 0

        // ── the page's head: the title, then the actions of the area shown.
        // Over Remote Play the overlay names the page: only the actions.
        PageHeader {
            title: root.framed ? qsTr("Save vault") : ""
            page: "saves"
            rule: false

            // Whose saves these are: the console read. Another one with FTP
            // is a click away.
            StyledButton {
                id: sourceChip
                Layout.alignment: Qt.AlignVCenter
                visible: root.area === "vault"
                iconName: "gamepad"
                opensMenu: saves.consoles.length > 1
                asIs: true
                text: saves.sourceName
                maximumWidth: Theme.sideNavWidth
                enabled: !saves.busy
                ToolTip.visible: hovered
                ToolTip.text: saves.consoles.length > 1 ? qsTr("The console whose saves are shown: click for another")
                                                        : qsTr("The console whose saves are shown")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: if (saves.consoles.length > 1) sourceMenu.openFrom(sourceChip)
            }
            StyledToolButton {
                Layout.alignment: Qt.AlignVCenter
                readonly property bool busy: root.area === "vault" ? saves.busy : saves.decryptedBusy
                iconName: busy ? "loader" : "refresh"
                spinning: busy
                enabled: !busy
                ToolTip.visible: hovered
                ToolTip.text: root.area === "vault" ? qsTr("Read the console again") : qsTr("Read the folder again")
                ToolTip.delay: Theme.tooltipDelay
                Accessible.name: ToolTip.text
                onClicked: {
                    if (root.area === "vault") {
                        root.probeConsoles()
                        saves.refresh()
                    } else {
                        saves.refreshDecrypted()
                    }
                }
            }
            // The saves the console no longer has, sent back to it.
            StyledButton {
                Layout.alignment: Qt.AlignVCenter
                visible: root.area === "vault" && root.online && root.counts.missing > 0
                iconName: "archive-restore"
                text: qsTr("Send back what's missing")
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
            // The one thing most people come for: the console against the
            // PC brought level. Everything, or everything of the owner shown.
            StyledButton {
                Layout.alignment: Qt.AlignVCenter
                visible: root.area === "vault"
                text: qsTr("Back up all to PC")
                iconName: "download"
                // With saves selected, their bar holds the page's solid button.
                primary: root.selectedCount === 0
                enabled: !saves.busy && ((root.online && root.unsaved > 0) || root.counts.usb > 0)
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
            // The decrypted saves' folder, and one more added to it.
            StyledButton {
                Layout.alignment: Qt.AlignVCenter
                visible: root.area === "decrypted"
                iconName: "folder-open"
                text: qsTr("Open the folder")
                ToolTip.visible: hovered
                ToolTip.text: saves.decryptedFolder
                ToolTip.delay: Theme.tooltipDelay
                onClicked: saves.openDecrypted("")
            }
            StyledButton {
                Layout.alignment: Qt.AlignVCenter
                visible: root.area === "decrypted"
                // The one solid button while cards are shown; the empty state offers its own.
                primary: saves.decryptedSaves.length > 0
                iconName: "folder-plus"
                text: qsTr("Add a decrypted save folder…")
                enabled: !saves.decryptedBusy
                onClicked: decryptedPanel.add()
            }
        }

        // ── where things stand, in one line: the figures, the saves without
        // a backup in the warning tone with its sign and word, and what else
        // to know. While a read or a copy runs: what it is doing, and how far.
        Flow {
            Layout.fillWidth: true
            Layout.topMargin: root.framed ? Theme.space2 : 0
            spacing: Theme.space2
            readonly property bool busy: root.area === "vault" ? saves.busy : saves.decryptedBusy

            ElideText {
                // Whole when it fits: the tags follow it, on the next line in a narrow page.
                height: Theme.tagHeight
                width: Math.min(Math.ceil(implicitWidth) + 1,
                                parent.width - (parent.busy && root.area === "vault" ? Theme.fieldNameWidth + parent.spacing : 0))
                verticalAlignment: Text.AlignVCenter
                color: Theme.textSecondary
                text: root.area === "decrypted"
                      ? (saves.decryptedBusy && saves.decryptedStatus.length > 0 ? saves.decryptedStatus
                         : qsTr("Decrypted saves kept on this PC, as tools like Apollo export them."))
                      : saves.busy ? saves.status
                      : !root.online ? qsTr("%n save(s) on this PC", "", root.onPc)
                      : [qsTr("%n on the console", "saves", root.onConsole),
                         qsTr("%n on this PC", "saves", root.onPc),
                         root.onConsole > 0 ? qsTr("%1 % backed up").arg(Math.round(root.coverage * 100)) : ""]
                        .filter(function (t) { return t.length > 0 }).join("  ·  ")
            }
            Item {
                visible: parent.busy && root.area === "vault"
                width: Theme.fieldNameWidth
                height: Theme.tagHeight
                ProgressTrack {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width
                    value: Math.max(0.03, Math.min(1, saves.progress))
                }
            }
            // Never only a colour: the sign and the word say it too.
            Tag {
                visible: !parent.busy && root.area === "vault" && root.online && root.unsaved > 0
                tone: "warn"
                iconName: "warning"
                text: qsTr("%n without a backup", "saves", root.unsaved)
            }
            Tag {
                visible: !parent.busy && root.area === "vault" && root.online && root.unsaved === 0
                         && root.onConsole > 0 && saves.unread === 0
                tone: "ok"
                iconName: "check"
                text: qsTr("All backed up")
            }
            Tag {
                visible: !parent.busy && root.area === "vault" && root.online && saves.unread > 0
                maximumWidth: Math.min(Theme.listRowWidth, parent.width)
                tone: "warn"
                iconName: "warning"
                asIs: true
                text: qsTr("%n folder(s) of saves on the console could not be read.", "", saves.unread)
            }
            Tag {
                visible: !parent.busy && root.area === "vault" && root.openGame.length > 0
                         && saves.source === root.streamAddress
                maximumWidth: parent.width
                tone: "warn"
                iconName: "gamepad"
                asIs: true
                text: qsTr("%1 is open: its saves wait until it closes.")
                      .arg(root.openGameName.length > 0 ? root.openGameName : root.openGame)
            }
            // The rest: saves only on a USB drive, saves the console no
            // longer has, saves older on the console than on the PC.
            ElideText {
                visible: !parent.busy && root.area === "vault" && text.length > 0
                height: Theme.tagHeight
                width: Math.min(Math.ceil(implicitWidth) + 1, parent.width)
                verticalAlignment: Text.AlignVCenter
                color: Theme.textSecondary
                text: [root.counts.usb > 0 && root.counts.all > root.counts.usb
                       ? qsTr("%n save(s) on a USB drive without a backup on the PC.", "", root.counts.usb) : "",
                       root.counts.missing > 0 && root.online
                       ? qsTr("%n save(s) the console no longer has are kept on the PC.", "", root.counts.missing) : "",
                       root.counts.older > 0 && root.online
                       ? qsTr("%n save(s) on the console are older than the PC's copy.", "",
                              root.counts.older) : ""]
                      .filter(function (t) { return t.length > 0 }).join("  ")
            }
        }

        // ── the vault's saves or the decrypted ones, as tabs; beside them
        // the search (on a line of its own when they do not fit)
        Item {
            id: tabRow
            Layout.fillWidth: true
            Layout.topMargin: Theme.space4
            readonly property bool stacked: searchField.visible && width > 0
                && areaTabs.implicitWidth + Theme.space4 + Theme.factLabelWidth + Theme.space10 > width
            implicitHeight: areaTabs.implicitHeight + (stacked ? Theme.space3 + searchField.implicitHeight : 0)

            ShelfTile.TabTrack {
                width: tabRow.width
                height: areaTabs.height
            }
            TabBar {
                id: areaTabs
                width: Math.min(implicitWidth, tabRow.width)
                spacing: 0
                background: null
                currentIndex: root.area === "decrypted" ? 1 : 0
                StyledTab {
                    width: implicitWidth
                    text: qsTr("Vault")
                    onClicked: root.area = "vault"
                }
                StyledTab {
                    width: implicitWidth
                    text: saves.decryptedSaves.length > 0 ? qsTr("Decrypted") + "  " + saves.decryptedSaves.length
                                                          : qsTr("Decrypted")
                    onClicked: {
                        root.area = "decrypted"
                        saves.refreshDecrypted()
                    }
                }
            }
            StyledField {
                id: searchField
                visible: root.area === "vault"
                x: tabRow.width - width
                y: tabRow.stacked ? areaTabs.implicitHeight + Theme.space3 : Math.round((areaTabs.height - height) / 2)
                width: tabRow.stacked ? tabRow.width
                                      : Math.min(Theme.placeCard, tabRow.width - areaTabs.implicitWidth - Theme.space4)
                search: true
                placeholderText: qsTr("Game, title ID or save")
                text: root.query
                onTextChanged: if (text !== root.query) { root.query = text; root.selected = ({}) }
                Accessible.name: qsTr("Search the saves")
            }
        }

        // ── the console is not answering: one banner, and what the PC
        // holds under it
        Banner {
            visible: root.area === "vault" && !root.online && !saves.busy
            Layout.fillWidth: true
            Layout.topMargin: Theme.space4
            tone: "warn"
            text: saves.sourceName.length > 0
                  ? qsTr("%1's FTP is not answering: this is what the PC holds. Load the jailbreak with its FTP "
                         + "server on, then read again.").arg(saves.sourceName)
                    + (root.height > 520 && saves.source === app.consoleAddress ? "\n" + app.ftpWays : "")
                  : qsTr("No console to read")
            StyledButton {
                chip: true
                primary: true
                iconName: "refresh"
                text: qsTr("Read the console again")
                onClicked: { root.probeConsoles(); saves.refresh() }
            }
            StyledButton {
                chip: true
                text: qsTr("Console settings")
                onClicked: window.openSettings(0)
            }
        }

        // ── which saves: their state as segments, then whose (one menu, and
        // the link of the owner shown), the platform, the order and the
        // selection. The chips wrap under the segments when they do not fit.
        Item {
            id: filterBar
            visible: root.area === "vault"
            Layout.fillWidth: true
            Layout.topMargin: Theme.space3
            readonly property real extrasWidth: {
                var sum = 0, n = 0
                for (var i = 0; i < filterExtras.children.length; ++i) {
                    var c = filterExtras.children[i]
                    if (c.visible && c.implicitWidth > 0) {
                        sum += c.implicitWidth
                        ++n
                    }
                }
                return sum + Math.max(0, n - 1) * filterExtras.spacing
            }
            readonly property bool roomy: filterTabs.implicitWidth + Theme.space4 + extrasWidth <= width
            implicitHeight: roomy ? filterTabs.implicitHeight
                                  : filterTabs.implicitHeight + Theme.space2 + filterExtras.implicitHeight

            SegmentedControl {
                id: filterTabs
                slim: true
                Accessible.name: qsTr("Which saves")
                readonly property var ids: ["all", "console", "changed", "vault"]
                model: [qsTr("All") + "  " + root.tabCounts.all,
                        qsTr("Not backed up") + "  " + (root.tabCounts.console + root.tabCounts.usb),
                        qsTr("Changed") + "  " + (root.tabCounts.changed + root.tabCounts.older),
                        qsTr("Only on the PC") + "  " + root.tabCounts.vault]
                currentIndex: Math.max(0, ids.indexOf(root.filter))
                onActivated: (index) => { root.filter = ids[index]; root.selected = ({}) }
            }
            Flow {
                id: filterExtras
                x: filterBar.roomy ? Math.round(filterBar.width - width) : 0
                y: filterBar.roomy ? 0 : filterTabs.implicitHeight + Theme.space2
                width: filterBar.roomy ? filterBar.extrasWidth : filterBar.width
                spacing: Theme.space2
                layoutDirection: Qt.LeftToRight

                // Whose saves: everyone's, or one owner's (PSID), in one
                // click while the owners fit the row; else in a menu.
                SegmentedControl {
                    id: ownerTabs
                    objectName: "ownerTabs"
                    visible: root.groups.length > 1 && implicitWidth <= filterBar.width
                    slim: true
                    asIs: true
                    Accessible.name: qsTr("Accounts")
                    model: [{ text: qsTr("Everyone") + "  " + root.groups.reduce(function (n, e) { return n + e.count }, 0),
                              icon: "users", tip: qsTr("Accounts"), asIs: false }]
                           .concat(root.groups.map(function (e) {
                               return { text: root.groupLabel(e) + "  " + e.count, icon: "user", tip: root.groupTip(e) }
                           }))
                    currentIndex: root.group === "" ? 0
                                : 1 + root.groups.findIndex(function (e) { return e.id === root.group })
                    onActivated: (index) => {
                        root.group = index === 0 ? "" : root.groups[index - 1].id
                        root.selected = ({})
                    }
                }
                StyledButton {
                    id: accountButton
                    visible: root.groups.length > 0 && !ownerTabs.visible
                    chip: true
                    opensMenu: true
                    iconName: root.shownGroup !== null ? "user" : "users"
                    text: root.shownGroup !== null ? root.groupLabel(root.shownGroup) : qsTr("Everyone")
                    maximumWidth: Theme.fieldNameWidth + Theme.space10
                    Accessible.name: qsTr("Accounts") + ": " + text
                    ToolTip.visible: hovered
                    ToolTip.text: root.shownGroup !== null ? root.groupTip(root.shownGroup) : qsTr("Accounts")
                    ToolTip.delay: Theme.tooltipDelay
                    onClicked: accountMenu.openFrom(accountButton)
                }
                // The shown owner's console user and its link to an Account
                // ID: names it, and gives the PSID its saves go under.
                StyledButton {
                    visible: root.linkOwner !== null && root.linkOwner.user.length > 0
                    chip: true
                    iconName: "link"
                    text: root.linkOwner === null ? "" : root.linkOwner.linked ? qsTr("Change the link…")
                        : root.linkOwner.psidFolder.length > 0 ? qsTr("Link…") : qsTr("Link to an Account ID…")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Which of the app's Account IDs this console user is")
                    ToolTip.delay: Theme.tooltipDelay
                    onClicked: linkDialog.ask(root.linkOwner)
                }
                // Which console's games: PS4, PS5 or both.
                StyledButton {
                    id: platformButton
                    chip: true
                    opensMenu: true
                    iconName: "gamepad"
                    text: root.platformFilter === "ps4" ? qsTr("PS4 games  %1").arg(root.tabCounts.ps4)
                        : root.platformFilter === "ps5" ? qsTr("PS5 games  %1").arg(root.tabCounts.ps5)
                        : qsTr("PS4 and PS5")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Which console's games: a PS4 game's saves go to a PS4 or a PS5, a PS5 game's only to a PS5")
                    ToolTip.delay: Theme.tooltipDelay
                    onClicked: platformMenu.openFrom(platformButton)
                }
                StyledButton {
                    id: sortButton
                    chip: true
                    opensMenu: true
                    iconName: "arrow-up-down"
                    text: root.sortBy === "date" ? qsTr("Date") : root.sortBy === "size" ? qsTr("Size") : qsTr("Name")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Order of the games and their saves")
                    ToolTip.delay: Theme.tooltipDelay
                    onClicked: sortMenu.openFrom(sortButton)
                }
                // The box says what is selected, as a checkbox does: empty
                // (none: a click selects all), ticked (all: a click selects
                // none), a dash (some: how many, and a choice of all or none).
                StyledButton {
                    id: pickButton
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
                            pickMenu.openFrom(pickButton)
                    }
                }
            }
        }

        // ── the saves, by game: the game's head over its saves, as rows
        Item {
            id: listArea
            visible: root.area === "vault"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: Theme.space3
            Layout.rightMargin: root.framed ? -Theme.space4 : 0
            // Nothing spills over the filters above or the note below.
            clip: true

            ListView {
                id: list
                anchors.fill: parent
                // The selection's bar has the foot of the area to itself: in a low
                // window it would be over most of the rows there are.
                anchors.bottomMargin: selectionBar.visible ? selectionBar.height + 2 * Theme.space4 : 0
                clip: true
                spacing: 0
                model: root.rows
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ThemedScrollBar { policy: ScrollBar.AsNeeded }

                delegate: Item {
                    id: entry
                    required property var modelData
                    required property int index
                    readonly property bool header: modelData.header === true
                    width: list.width - root.lane
                    // A save's tag and button take a line of their own where they leave the name no room.
                    height: header ? Theme.rowHeight + (index > 0 ? Theme.space4 : 0)
                                   : Math.max(Theme.rowHeightTwoLine, line.implicitHeight)

                    Loader {
                        id: line
                        anchors.fill: parent
                        sourceComponent: entry.header ? gameHeader : saveRow
                    }

                    // A game: a rule from the one before, its picture, its
                    // name, which console's game and its ID, and every save
                    // of it picked at once.
                    Component {
                        id: gameHeader
                        Item {
                            EngravedRule {
                                visible: entry.index > 0
                                y: Theme.space2
                                width: parent.width
                            }
                            RowLayout {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                anchors.leftMargin: Theme.rowPadding
                                anchors.rightMargin: Theme.space2
                                height: Theme.rowHeight
                                spacing: Theme.space3
                                Rectangle {
                                    implicitWidth: Theme.space8
                                    implicitHeight: Theme.space8
                                    radius: Theme.radiusRow
                                    color: Theme.surfaceSunken
                                    border.width: Theme.hairline
                                    border.color: Theme.strokeSubtle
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
                                        size: Theme.iconControl
                                        color: Theme.textSecondary
                                    }
                                }
                                // The name, then which console's game (a PS5
                                // game's saves go only to a PS5, over the same
                                // save) and its ID; the name gives way first.
                                Item {
                                    Layout.fillWidth: true
                                    implicitHeight: Theme.tagHeight
                                    Row {
                                        id: gameTags
                                        anchors.verticalCenter: parent.verticalCenter
                                        spacing: Theme.space2
                                        ElideText {
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: Math.min(Math.ceil(implicitWidth),
                                                            gameTags.parent.width - platformTag.width - idTag.width
                                                            - 2 * gameTags.spacing)
                                            text: entry.modelData.gameTitle.length > 0 ? entry.modelData.gameTitle
                                                                                       : entry.modelData.titleId
                                            font: Theme.typeCardTitle
                                            Accessible.role: Accessible.Heading
                                        }
                                        Tag {
                                            id: platformTag
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: entry.modelData.platform === "ps5" ? "PS5" : "PS4"
                                            tone: entry.modelData.platform === "ps5" && !Theme.accentLabels ? "accent" : "neutral"
                                            Accessible.name: entry.modelData.platform === "ps5" ? qsTr("PS5 game")
                                                                                               : qsTr("PS4 game")
                                        }
                                        Tag {
                                            id: idTag
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: entry.modelData.titleId
                                            mono: true
                                        }
                                    }
                                }
                                // Every save of the game, or none of them.
                                StyledButton {
                                    readonly property var mine: root.shownByGame[entry.modelData.titleId] || []
                                    readonly property bool all: root.allPicked(mine)
                                    readonly property int some: root.pickedOf(mine)
                                    chip: true
                                    subtle: true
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
                                    ToolTip.delay: Theme.tooltipDelay
                                    onClicked: root.pickAll(mine)
                                }
                            }
                        }
                    }

                    // A save: picked or not, its picture, what it is and
                    // whose, its size and last backup, where it stands, and
                    // what its files say.
                    Component {
                        id: saveRow
                        ListRow {
                            id: row
                            readonly property var save: entry.modelData
                            readonly property bool picked: root.isSelected(save.key)
                            title: save.saveTitle
                            // Whose it is (the name kept in the app, or the
                            // PSID), then what the game says about it; on a
                            // narrow row its size, which has no column there.
                            readonly property bool compact: width < Theme.pageNarrow
                            meta: [root.ownerOf(save), compact ? save.size || "" : "", save.detail || ""]
                                  .filter(function (t) { return t.length > 0 }).join("  ·  ")
                            selected: picked
                            Accessible.role: Accessible.CheckBox
                            Accessible.checkable: true
                            Accessible.checked: picked
                            Accessible.onToggleAction: root.toggle(save.key)
                            onActivated: root.toggle(save.key)

                            leading: Row {
                                spacing: Theme.space3
                                Icon {
                                    anchors.verticalCenter: parent.verticalCenter
                                    name: row.picked ? "square-check" : "square"
                                    size: Theme.iconControl
                                    color: row.picked ? Theme.accent : Theme.textSecondary
                                }
                                Rectangle {
                                    width: Theme.space8
                                    height: Theme.space8
                                    radius: Theme.radiusRow
                                    color: Theme.surfaceSunken
                                    border.width: Theme.hairline
                                    border.color: Theme.strokeSubtle
                                    CoverArt {
                                        id: saveIcon
                                        anchors.fill: parent
                                        visible: ready
                                        crop: true
                                        edge: false
                                        radius: parent.radius
                                        // The save's own icon, or else the game's.
                                        picture: row.save.icon.toString().length > 0 ? row.save.icon.toString()
                                                                                    : (row.save.gameIcon || "").toString()
                                    }
                                    Icon {
                                        anchors.centerIn: parent
                                        visible: !saveIcon.ready
                                        name: "save"
                                        size: Theme.iconControl
                                        color: Theme.textSecondary
                                    }
                                }
                            }

                            // Its size, and when it was last backed up: a
                            // column of one width, right-aligned.
                            Column {
                                visible: !row.compact
                                Layout.preferredWidth: root.valueWidth
                                Text {
                                    textFormat: Text.PlainText
                                    width: parent.width
                                    horizontalAlignment: Text.AlignRight
                                    visible: text.length > 0
                                    text: row.save.size || ""
                                    color: Theme.textPrimary
                                    font: Theme.typeMonoSmall
                                    elide: Text.ElideLeft
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    width: parent.width
                                    horizontalAlignment: Text.AlignRight
                                    visible: text.length > 0
                                    text: row.save.backedUpAt
                                    color: Theme.textSecondary
                                    font: Theme.typeMonoSmall
                                    elide: Text.ElideLeft
                                }
                            }
                            // Where it stands.
                            Item {
                                Layout.preferredWidth: tagSizer.implicitWidth
                                implicitHeight: Theme.tagHeight
                                Tag {
                                    anchors.right: parent.right
                                    width: Theme.accentLabels ? implicitWidth : parent.width
                                    tone: root.syncTone(row.save)
                                    iconName: root.syncIcon(row.save)
                                    text: root.syncText(row.save)
                                    ToolTip.visible: badgeHover.hovered && row.save.backedUpAt.length > 0
                                    ToolTip.text: qsTr("Last backup: %1 (%n kept)", "", row.save.versions)
                                                  .arg(row.save.backedUpAt)
                                    ToolTip.delay: Theme.tooltipDelay
                                    HoverHandler { id: badgeHover }
                                }
                            }
                            // What its files say about it, read only.
                            StyledToolButton {
                                chip: true
                                iconName: "info"
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Details")
                                ToolTip.delay: Theme.tooltipDelay
                                Accessible.name: qsTr("Details of %1").arg(row.save.saveTitle)
                                onClicked: detailsDialog.ask(row.save)
                            }
                        }
                    }
                }
            }

            // Reading: the shape of the rows about to come.
            Column {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.rightMargin: root.lane
                visible: root.shown.length === 0 && saves.busy
                spacing: Theme.space2
                Repeater {
                    model: parent.visible ? 5 : 0
                    SkeletonRow {
                        required property int index
                        width: parent.width
                        delay: index * Theme.space10 * 2
                    }
                }
            }

            // Nothing to show: why, and the way on. Offline, the banner
            // above says why; this says what the PC holds.
            StateRoom {
                anchors.fill: parent
                anchors.rightMargin: root.lane
                visible: root.shown.length === 0 && !saves.busy && parent.height > Theme.space10 * 2
                // What could not be read is no empty vault: no scene over it.
                kind: Theme.accentLabels && !root.narrowed && root.online && saves.unread > 0 ? "offline" : "empty"
                title: root.narrowed ? qsTr("Nothing here")
                     : root.online && saves.unread > 0
                       ? qsTr("%n folder(s) of saves on the console could not be read.", "", saves.unread)
                     : root.online ? qsTr("No saves on the console or on the PC")
                     : qsTr("No saves on this PC yet")
                text: root.narrowed ? qsTr("No save of this kind for the owner shown.")
                    : root.online ? qsTr("Saves the console's users make show up here once it is read again.")
                    : qsTr("The saves backed up from a console are kept here.")
                StyledButton {
                    visible: root.online && !root.narrowed
                    primary: true
                    iconName: "refresh"
                    text: qsTr("Read the console again")
                    onClicked: { root.probeConsoles(); saves.refresh() }
                }
                StyledButton {
                    visible: root.narrowed
                    text: qsTr("Show all")
                    onClicked: {
                        root.filter = "all"
                        root.platformFilter = "all"
                        root.query = ""
                        searchField.text = ""
                        root.selected = ({})
                    }
                }
            }

            // Several selected: what to do with them, at the foot of the list.
            ShelfTile.SelectionBar {
                id: selectionBar
                visible: root.selectedCount > 0 && !saves.busy
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Theme.space4
                z: 5
                text: qsTr("%n selected", "", root.selectedCount)

                StyledButton {
                    chip: true
                    iconName: "download"
                    text: qsTr("Back up to PC")
                    enabled: root.countWhere(function (s) { return root.canBackUp(s) }) > 0
                    onClicked: root.backupKeys(root.selectedKeys())
                }
                // Named after the console it goes to; the arrow picks another
                // when more than one has FTP.
                StyledButton {
                    id: sendButton
                    chip: true
                    primary: true
                    iconName: "upload"
                    asIs: true
                    text: root.sendConsole !== null ? qsTr("Send to %1").arg(root.sendConsole.name)
                                                   : qsTr("Send to a console")
                    enabled: root.sendConsole !== null && root.countWhere(function (s) { return s.inVault || s.onUsb }) > 0
                    ToolTip.visible: hovered && root.sendConsole === null
                    ToolTip.text: qsTr("No console's FTP is answering.")
                    ToolTip.delay: Theme.tooltipDelay
                    onClicked: root.askSend(root.selectedKeys(), root.sendConsole.address)
                }
                StyledToolButton {
                    visible: root.targets.length > 1
                    chip: true
                    iconName: "chevron-down"
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Send to another console")
                    ToolTip.delay: Theme.tooltipDelay
                    Accessible.name: ToolTip.text
                    onClicked: targetMenu.openFrom(sendButton)
                }
                // A copy for another PSN account, made by a jailbroken PS5:
                // PS4 games' saves only. Disabled for PS5 games' saves, with
                // the reason under the mouse (a disabled button hears no
                // hover, so the item around it does).
                Item {
                    id: resignSlot
                    readonly property int ps4InVault: root.countWhere(function (s) { return s.inVault && s.platform !== "ps5" })
                    readonly property int ps5Picked: root.countWhere(function (s) { return s.platform === "ps5" })
                    implicitWidth: resignButton.implicitWidth
                    implicitHeight: resignButton.implicitHeight
                    width: implicitWidth
                    height: implicitHeight
                    HoverHandler { id: resignHover }
                    ToolTip.visible: resignHover.hovered
                    ToolTip.text: resignSlot.ps5Picked > 0 && resignSlot.ps4InVault === 0
                                  ? qsTr("Not for PS5 games' saves: the PS5's save helper only re-signs PS4 games' saves.")
                                  : resignSlot.ps5Picked > 0
                                    ? qsTr("Re-sign for another account with a jailbroken PS5 (optional)… PS5 games' saves are left out.")
                                    : qsTr("Re-sign for another account with a jailbroken PS5 (optional)…")
                    ToolTip.delay: Theme.tooltipDelay
                    StyledToolButton {
                        id: resignButton
                        chip: true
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
                    chip: true
                    danger: true
                    iconName: "trash"
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Delete from the PC…")
                    ToolTip.delay: Theme.tooltipDelay
                    Accessible.name: ToolTip.text
                    onClicked: confirmDelete.open()
                }
                StyledToolButton {
                    chip: true
                    iconName: "close"
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Clear the selection")
                    ToolTip.delay: Theme.tooltipDelay
                    Accessible.name: ToolTip.text
                    onClicked: root.selected = ({})
                }
            }
        }

        // ── the decrypted saves: their own area, in place of the vault's
        DecryptedSavesPanel {
            id: decryptedPanel
            visible: root.area === "decrypted"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: Theme.space4
            Layout.rightMargin: root.framed ? -Theme.space4 : 0
            lane: root.lane
        }

        // The one thing to know, said quietly, under a rule, beside the
        // folder the vault is in.
        EngravedRule {
            visible: root.area === "vault"
            Layout.fillWidth: true
            Layout.topMargin: Theme.space2
        }
        RowLayout {
            visible: root.area === "vault"
            Layout.fillWidth: true
            Layout.topMargin: Theme.space2
            spacing: Theme.space2
            Icon {
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: Math.round((Theme.lineCaption - Theme.iconInline) / 2)
                name: "info"
                size: Theme.iconInline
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
                font: Theme.typeCaption
                HoverHandler { id: noteHover }
                ToolTip.visible: noteHover.hovered && truncated
                ToolTip.text: text
                ToolTip.delay: Theme.tooltipDelay
                text: qsTr("Saves are kept on the PC as the PS4 copies them to a USB drive: PS4/SAVEDATA/<PSID>/<game>. "
                           + "A save only goes to a console user with its PSID, on this console or another — a PS4 "
                           + "game's save works on a PS5 too.")
            }
            // Where on this PC they are kept: open it, or (right click, or the
            // gear) choose another.
            StyledButton {
                Layout.alignment: Qt.AlignVCenter
                iconName: "folder-open"
                chip: true
                subtle: true
                text: saves.vaultFolder
                elide: Text.ElideMiddle
                font.family: Theme.fontMono
                maximumWidth: Theme.fieldNameWidth + Theme.space10 * 2
                ToolTip.visible: hovered
                // The path whole, as the label may be cut.
                ToolTip.text: saves.vaultFolder + "\n" + qsTr("Open the folder on the PC (right click to change it)")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: saves.openVaultFolder()
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: vaultFolderDialog.open()
                }
            }
            StyledToolButton {
                Layout.alignment: Qt.AlignVCenter
                chip: true
                iconName: "settings"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Change the folder on the PC")
                ToolTip.delay: Theme.tooltipDelay
                Accessible.name: ToolTip.text
                onClicked: vaultFolderDialog.open()
            }
        }
    }

    // ── the filter row's menus
    StyledMenu {
        id: accountMenu
        background: ShelfTile.MenuGlass { implicitWidth: Theme.listRowWidth - Theme.space10 * 2 }
        StyledMenuItem {
            text: qsTr("Everyone") + "  " + root.groups.reduce(function (n, e) { return n + e.count }, 0)
            iconName: root.group === "" ? "check" : "users"
            onTriggered: { root.group = ""; root.selected = ({}) }
        }
        Instantiator {
            model: root.groups
            delegate: StyledMenuItem {
                required property var modelData
                text: root.groupLabel(modelData) + "  " + modelData.count
                iconName: root.group === modelData.id ? "check" : "user"
                ToolTip.visible: hovered
                ToolTip.text: root.groupTip(modelData)
                ToolTip.delay: Theme.tooltipDelay
                onTriggered: { root.group = modelData.id; root.selected = ({}) }
            }
            onObjectAdded: (index, object) => accountMenu.insertItem(index + 1, object)
            onObjectRemoved: (index, object) => accountMenu.removeItem(object)
        }
    }
    StyledMenu {
        id: platformMenu
        background: ShelfTile.MenuGlass { implicitWidth: Theme.listRowWidth - Theme.space10 * 2 }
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
    StyledMenu {
        id: sortMenu
        background: ShelfTile.MenuGlass { implicitWidth: Theme.listRowWidth - Theme.space10 * 2 }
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
    StyledMenu {
        id: pickMenu
        background: ShelfTile.MenuGlass { implicitWidth: Theme.fieldNameWidth + Theme.space10 }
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
    GlassDialog {
        id: confirmDelete
        warns: true
        size: "small"
        readonly property int inVault: root.countWhere(function (s) { return s.inVault })
        // Saves the vault is the only copy of.
        readonly property int lastCopies: root.countWhere(function (s) { return s.inVault && !s.onConsole })
        title: qsTr("Delete %n save(s) from the PC?", "", confirmDelete.inVault)
        contentItem: GlassDialog.Body {
            spacing: Theme.space3
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeBody
                text: qsTr("Their copies on this PC go, every backup kept. The consoles' saves are not "
                           + "touched: those are deleted on the console itself (Settings → Saved Data), so "
                           + "it stays in order.")
            }
            Banner {
                visible: confirmDelete.lastCopies > 0
                Layout.fillWidth: true
                tone: "warn"
                text: qsTr("%n of them are not on the console: this may be their only copy.", "",
                           confirmDelete.lastCopies)
            }
        }
        footer: GlassDialog.Footer {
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

    // A line of a dialog: a sign, then the words beside it.
    component NoteLine: RowLayout {
        id: note
        property string iconName: "info"
        property color tone: Theme.textSecondary
        property string text: ""
        Layout.fillWidth: true
        spacing: Theme.space3
        Icon {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: Math.round((Theme.lineBody - Theme.iconInline) / 2)
            name: note.iconName
            size: Theme.iconInline
            color: note.tone
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.textSecondary
            font: Theme.typeBody
            text: note.text
        }
    }

    // Sending asks first: to which console, to whom there, and what it needs.
    GlassDialog {
        id: confirmSend
        warns: true
        property var keys: []
        property string address: ""
        // Of one save alone: its backups to choose from ([{ name, text }]),
        // as they were when asked, so that a read of the console does not
        // undo the choice.
        property var copies: []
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
        function copyText(c) {
            return [c.date, c.size, c.latest ? qsTr("latest backup") : "", c.madeOnPc ? qsTr("made on this PC") : "",
                    here && c.onConsole ? qsTr("on the console now")
                    : c.fromConsole ? qsTr("kept when another was sent") : ""]
                   .filter(function (t) { return t.length > 0 }).join("  ·  ")
        }
        function ask(chosen, to) {
            keys = chosen
            address = to
            var one = chosen.length === 1 ? saves.saves.find(function (s) { return s.key === chosen[0] }) : undefined
            copies = one !== undefined && one.copies !== undefined
                     ? one.copies.map(function (c) { return { name: c.name, text: copyText(c) } }) : []
            copyBox.currentIndex = 0
            if (to !== saves.source)
                saves.inspectTarget(to)
            open()
        }

        title: qsTr("Send %n save(s) to %1?", "", confirmSend.keys.length).arg(confirmSend.name)
        contentItem: GlassDialog.Body {
            spacing: Theme.space3
            // Where: the console, by name and kind.
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space3
                Icon {
                    name: "gamepad"
                    size: Theme.iconControl
                    color: Theme.accent
                }
                ElideText {
                    Layout.fillWidth: true
                    text: confirmSend.targetConsole !== null && root.typeLabel(confirmSend.targetConsole).length > 0
                          ? confirmSend.name + "  ·  " + root.typeLabel(confirmSend.targetConsole) : confirmSend.name
                    font: Theme.typeBodyStrong
                }
                Spinner {
                    visible: !confirmSend.ready
                    size: Theme.iconNav
                }
            }
            Banner {
                visible: confirmSend.ready && !confirmSend.reachable
                Layout.fillWidth: true
                tone: "error"
                text: qsTr("%1's FTP did not answer: %2").arg(confirmSend.name)
                      .arg(saves.target.error !== undefined ? saves.target.error : "")
            }
            // To whom: each owner's user there.
            Repeater {
                model: confirmSend.ready && confirmSend.reachable ? confirmSend.owners : []
                ColumnLayout {
                    id: ownerLine
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space3
                        Icon {
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: Math.round((Theme.lineBody - Theme.iconInline) / 2)
                            name: ownerLine.modelData.user !== null ? "user" : "warning"
                            size: Theme.iconInline
                            color: ownerLine.modelData.user !== null ? Theme.textSecondary : Theme.warn
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font: Theme.typeBody
                            color: ownerLine.modelData.user !== null ? Theme.textPrimary : Theme.warnText
                            text: ownerLine.modelData.user !== null
                                  ? qsTr("%1 (%n save(s)) → %2", "", ownerLine.modelData.count)
                                        .arg(ownerLine.modelData.name)
                                        .arg(confirmSend.userName(ownerLine.modelData.user))
                                  : ownerLine.modelData.psidFolder.length > 0
                                    ? qsTr("%1: no user of %2 has this PSID. Which one is it?")
                                          .arg(ownerLine.modelData.name).arg(confirmSend.name)
                                    : qsTr("%1: whose these are is not known; link the console user first.")
                                          .arg(ownerLine.modelData.name)
                        }
                    }
                    // Giving that PSID to a user there whose PSID is not known.
                    Flow {
                        visible: ownerLine.modelData.user === null && ownerLine.modelData.psidFolder.length > 0
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.iconInline + Theme.space3
                        spacing: Theme.space2
                        Repeater {
                            model: confirmSend.freeUsers
                            StyledButton {
                                required property var modelData
                                chip: true
                                iconName: "user"
                                asIs: true
                                text: confirmSend.userName(modelData)
                                onClicked: saves.linkPsid(modelData.user, ownerLine.modelData.psidFolder)
                            }
                        }
                        Text {
                            textFormat: Text.PlainText
                            visible: confirmSend.freeUsers.length === 0
                            text: qsTr("Sign in with that account on the console once, then try again.")
                            color: Theme.textSecondary
                            font: Theme.typeCaption
                        }
                    }
                }
            }
            // Which of its backups: the latest, unless another is picked.
            Eyebrow {
                visible: confirmSend.copies.length > 1
                text: qsTr("Which copy")
            }
            StyledCombo {
                id: copyBox
                visible: confirmSend.copies.length > 1
                Layout.fillWidth: true
                model: confirmSend.copies.map(function (c) { return c.text })
            }
            NoteLine {
                text: qsTr("The game must be closed (the console on its home screen): a save written while "
                           + "its game runs comes out corrupted.")
            }
            NoteLine {
                text: copyBox.currentIndex > 0
                      ? qsTr("The copy chosen replaces the console's, and is checked to have arrived whole. The others "
                             + "stay on the PC.")
                      : confirmSend.here
                      ? qsTr("Each replaces the console's copy with the latest backup, and is checked to have "
                             + "arrived whole.")
                      : qsTr("Each goes to the user with its PSID there, replacing that console's copy with the "
                             + "latest backup, and is checked to have arrived whole.")
            }
            NoteLine {
                text: confirmSend.copies.length > 1 && copyBox.currentIndex === 0
                      ? qsTr("If the PC does not have the console's copy yet, that one is kept first, with the earlier "
                             + "backups, and the oldest may be deleted to make room for it.")
                      : qsTr("If the PC does not have the console's copy yet, that one is kept first, with the earlier "
                             + "backups.")
            }
            // A PS5 game's save: only over the same save there, game closed.
            NoteLine {
                visible: confirmSend.ps5Saves > 0
                iconName: "warning"
                tone: Theme.warn
                text: confirmSend.targetConsole !== null && confirmSend.targetConsole.type === "ps4"
                      ? qsTr("%n PS5 game save(s): a PS4 cannot take them.", "", confirmSend.ps5Saves)
                      : qsTr("%n PS5 game save(s): close the game first. A PS5 save only goes back where that "
                             + "same save (same user, game and name) already exists on the console; one the "
                             + "console does not have is refused.", "", confirmSend.ps5Saves)
            }
            NoteLine {
                visible: confirmSend.targetConsole !== null && confirmSend.targetConsole.type === "ps5"
                         && confirmSend.ps4Saves > 0
                tone: Theme.accent
                text: qsTr("On a PS5 these are saves of the PS4 version of each game (CUSA). A game's PS5 "
                           + "version keeps saves of its own.")
            }
            NoteLine {
                visible: confirmSend.missing > 0
                iconName: "archive"
                tone: Theme.accent
                text: qsTr("Any of them the console does not list are added to its list of saves too, so "
                           + "it shows them. A copy of that list stays on this PC first.")
            }
        }
        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Cancel")
                onClicked: confirmSend.close()
            }
            StyledButton {
                asIs: true
                text: qsTr("The game is closed — send to %1").arg(confirmSend.name)
                iconName: "upload"
                primary: true
                enabled: !saves.busy && confirmSend.ready && confirmSend.reachable
                         && confirmSend.unplaced < confirmSend.keys.length
                         // Only PS5 games' saves, to a PS4: nothing can go.
                         && !(confirmSend.ps4Saves === 0 && confirmSend.targetConsole !== null
                              && confirmSend.targetConsole.type === "ps4")
                onClicked: {
                    saves.send(confirmSend.keys, confirmSend.address,
                               confirmSend.copies.length > 1 ? confirmSend.copies[copyBox.currentIndex].name : "")
                    confirmSend.close()
                }
            }
        }
    }

    // The console whose saves are shown.
    StyledMenu {
        id: sourceMenu
        background: ShelfTile.MenuGlass { implicitWidth: Theme.sideNavWidth + Theme.space10 }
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
    StyledMenu {
        id: targetMenu
        background: ShelfTile.MenuGlass { implicitWidth: Theme.sideNavWidth + Theme.space10 }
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
    GlassDialog {
        id: linkDialog
        size: "small"
        property var user: null
        property bool chosen: false
        function ask(u) {
            user = u
            chosen = false
            open()
        }
        // Closed with none chosen (a choice reads again): nothing waits.
        onClosed: if (!chosen || !saves.busy) root.waitingForLink = []
        title: linkDialog.user ? qsTr("Console user %1").arg(linkDialog.user.consoleName !== undefined
                                                             && linkDialog.user.consoleName.length > 0
                                                             ? linkDialog.user.consoleName : linkDialog.user.user) : ""
        contentItem: GlassDialog.Body {
            spacing: Theme.space1
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.bottomMargin: Theme.space2
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeBody
                text: app.accounts.length > 0
                      ? (root.waitingForLink.length > 0
                         ? qsTr("To back up this user's saves, say which Account ID it is: they are kept under its PSID, as the PS4 keeps them on a USB drive.")
                         : qsTr("Which Account ID is this user? Its saves take its name, and are kept under its PSID."))
                      : qsTr("No Account IDs kept in the app yet: add them under Settings → Account IDs.")
            }
            Repeater {
                model: app.accounts
                ListRow {
                    id: linkRow
                    required property var modelData
                    readonly property bool current: linkDialog.user !== null && linkDialog.user.linked
                                                    && linkDialog.user.name === modelData.label
                    Layout.fillWidth: true
                    title: modelData.label
                    selected: current
                    leading: Icon {
                        name: linkRow.current ? "check" : "user"
                        size: Theme.iconControl
                        color: Theme.textSecondary
                    }
                    onActivated: {
                        linkDialog.chosen = true
                        saves.linkAccount(linkDialog.user.user, modelData.accountId)
                        linkDialog.close()
                    }
                }
            }
        }
        footer: GlassDialog.Footer {
            leading: [
                StyledButton {
                    visible: linkDialog.user !== null && linkDialog.user.linked
                    subtle: true
                    text: qsTr("Unlink")
                    onClicked: { saves.linkAccount(linkDialog.user.user, ""); linkDialog.close() }
                },
                // No Account IDs yet: the way to Settings → Account IDs, which the text names.
                StyledButton {
                    visible: app.accounts.length === 0
                    subtle: true
                    iconName: "settings"
                    text: qsTr("Open the settings")
                    onClicked: { linkDialog.close(); window.openSettings(1) }
                }
            ]
            StyledButton {
                text: qsTr("Close")
                onClicked: linkDialog.close()
            }
        }
    }

    // Re-signing: a copy of each save for another PSN account, made by a
    // jailbroken PS5 with GarlicTransfer's save helper. Asks for the
    // account, the PS5 and, the first time, the helper's download.
    GlassDialog {
        id: resignDialog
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

        eyebrow: qsTr("Re-sign with a jailbroken PS5 (optional)")
        title: qsTr("Re-sign %n save(s) for another account", "", resignDialog.inVault)
        contentItem: GlassDialog.Body {
            spacing: Theme.space2
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeBody
                text: qsTr("Optional: this path needs a jailbroken PS5 with an ELF loader (port 9021), which "
                           + "does the re-signing. A copy of each save's latest backup is made for the account "
                           + "chosen and kept in the vault under its PSID; the save itself is not changed. Only "
                           + "saves of PS4 games.")
            }
            Banner {
                visible: resignDialog.inVault < resignDialog.keys.length
                Layout.fillWidth: true
                tone: "warn"
                text: qsTr("%n of the selected saves are not in the vault: back them up first.", "",
                           resignDialog.keys.length - resignDialog.inVault)
            }
            Banner {
                visible: resignDialog.leftOut > 0
                Layout.fillWidth: true
                tone: "warn"
                text: qsTr("%n PS5 game save(s) left out: the PS5's save helper only re-signs PS4 games' saves.", "",
                           resignDialog.leftOut)
            }

            Eyebrow {
                Layout.topMargin: Theme.space2
                text: qsTr("For the account")
            }
            Repeater {
                model: app.accounts
                ListRow {
                    required property var modelData
                    Layout.fillWidth: true
                    title: modelData.label
                    trailing: resignDialog.accountShown(modelData.accountId)
                    selected: resignDialog.account === modelData.accountId
                    leading: Icon {
                        name: "user"
                        size: Theme.iconControl
                        color: Theme.textSecondary
                    }
                    onActivated: resignDialog.account = modelData.accountId
                }
            }
            ListRow {
                Layout.fillWidth: true
                title: qsTr("Another Account ID")
                selected: resignDialog.account === "typed"
                leading: Icon {
                    name: "pencil"
                    size: Theme.iconControl
                    color: Theme.textSecondary
                }
                onActivated: resignDialog.account = "typed"
            }
            AccountIdField {
                id: typedAccount
                visible: resignDialog.account === "typed"
                Layout.fillWidth: true
            }

            Eyebrow {
                Layout.topMargin: Theme.space2
                text: qsTr("Re-signed by")
            }
            Banner {
                visible: resignDialog.consoles.length === 0
                Layout.fillWidth: true
                tone: "warn"
                text: qsTr("No PS5 in the app's list of consoles. Re-signing needs a jailbroken PS5 with an ELF "
                           + "loader: a PS4 alone cannot do it here.")
            }
            StyledCombo {
                visible: resignDialog.consoles.length > 0
                Layout.fillWidth: true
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
                Layout.topMargin: Theme.space2
                radius: Theme.radiusRow
                color: Theme.surfaceSunken
                border.width: Theme.hairline
                border.color: Theme.strokeSubtle
                implicitHeight: helperColumn.implicitHeight + 2 * Theme.space3
                ColumnLayout {
                    id: helperColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: Theme.space3
                    anchors.rightMargin: Theme.space3
                    spacing: Theme.space2
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                        color: Theme.textPrimary
                        font: Theme.typeCaption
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
        }
        footer: GlassDialog.Footer {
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

    // While it runs: where it is, and what the helper says.
    GlassDialog {
        id: resignProgress
        closePolicy: saves.resigning ? Popup.NoAutoClose : Popup.CloseOnEscape
        title: saves.resigning ? qsTr("Re-signing…") : qsTr("Re-signing finished")
        contentItem: GlassDialog.Body {
            spacing: Theme.space3
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeBody
                text: saves.resigning ? saves.status : qsTr("The outcome is in the notice; the copies made are in the vault.")
            }
            ProgressTrack {
                visible: saves.resigning
                Layout.fillWidth: true
                value: Math.max(0.03, Math.min(1, saves.progress))
            }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: Theme.dialogListMaxHeight * 2 / 3
                radius: Theme.radiusRow
                color: Theme.surfaceSunken
                border.width: Theme.hairline
                border.color: Theme.strokeSubtle
                ListView {
                    id: resignLines
                    anchors.fill: parent
                    anchors.margins: Theme.space3
                    clip: true
                    model: saves.resignLog
                    onCountChanged: positionViewAtEnd()
                    delegate: Text {
                        textFormat: Text.PlainText
                        required property string modelData
                        width: resignLines.width
                        wrapMode: Text.WrapAnywhere
                        text: modelData
                        color: Theme.textPrimary
                        font: Theme.typeMonoSmall
                    }
                }
            }
        }
        footer: GlassDialog.Footer {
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
