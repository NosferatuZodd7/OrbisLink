// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The payload manager: what a jailbroken console keeps in its payload and
// plugin folders — GoldHEN on a PS4, the enabler it runs, the autoloader and
// PLK's Payload Manager (read only) on a PS5 — read over FTP. Files are added from this PC,
// renamed, deleted or downloaded; a switch decides which start by
// themselves, and the autoload lists can be put in order with waits between;
// the settings files open in an editor; and any payload, on the console or
// on this PC, can be sent to the console's loader to run now. On a PS5 the
// Library tab lists the community's payloads (the list PLK's Payload Manager
// reads): run one now, or install it, or bring an older copy up to date.
//
// A file is a row: its switch, its name and what it does, its size, Run (or
// Download) in sight, Download, Rename and Delete beside it under the mouse
// or the keyboard, and all of them under "⋯". The settings files and what
// the console answered sit in a column beside the folders on a wide page.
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
    // Its question before sending is open: the window's own wait for it.
    readonly property bool asking: firmwareDialog.visible

    readonly property bool online: payloads.online
    readonly property bool ps5: payloads.kind === "ps5"
    // Its jailbreak runs on both, and it never said which it is.
    readonly property bool unknownKind: online && payloads.kind === ""
    // 0: what is on the console; 1: the library (PS5).
    property int tab: typeof demoView !== "undefined" && demoView === "payloads-library" ? 1 : 0
    readonly property bool library: ps5 && tab === 1
    property string search: ""
    property string category: "all"
    // The settings files and the console's answers beside the folders, in
    // a column a place card wide.
    readonly property bool wide: width - (framed ? 2 * Theme.space6 : 0)
                                 >= Theme.stateViewWidth + Theme.cardGap + Theme.placeCard

    // The console's payloads at a glance: the files in its folders, those
    // that start by themselves, and the folders that are there.
    readonly property var overview: {
        var files = 0, auto = 0, folders = 0
        var list = payloads.folders
        for (var i = 0; i < list.length; ++i) {
            if (list[i].exists)
                ++folders
            files += list[i].files.length
            for (var j = 0; j < list[i].files.length; ++j)
                if (list[i].files[j].autoStart === true && !list[i].leftover)
                    ++auto
        }
        return { files: files, auto: auto, folders: folders }
    }

    // The folders a payload from the library can go to: of those shown, the
    // ones that take its kind of file, plugins aside.
    function installFolders(fileName) {
        var dot = fileName.lastIndexOf(".")
        var ext = dot > 0 ? fileName.substring(dot).toLowerCase() : ""
        var list = payloads.folders
        var out = []
        for (var i = 0; i < list.length; ++i)
            if (!list[i].readOnly && list[i].id.indexOf("plugins") < 0 && list[i].extensions.indexOf(ext) >= 0)
                out.push(list[i].id)
        return out
    }
    function categories() {
        var seen = []
        var items = payloads.catalog
        for (var i = 0; i < items.length; ++i)
            if (seen.indexOf(items[i].category) < 0)
                seen.push(items[i].category)
        seen.sort()
        return seen
    }
    function countWhere(test) {
        var n = 0
        var items = payloads.catalog
        for (var i = 0; i < items.length; ++i)
            if (test(items[i]))
                ++n
        return n
    }
    readonly property int installedCount: countWhere(function (p) { return p.installed })
    readonly property int updateCount: countWhere(function (p) { return p.update })
    function shownPayloads() {
        var needle = search.trim().toLowerCase()
        var out = []
        var items = payloads.catalog
        for (var i = 0; i < items.length; ++i) {
            var p = items[i]
            if (category === "installed" ? !p.installed : category === "updates" ? !p.update
                : category !== "all" && p.category !== category)
                continue
            if (needle.length > 0 && p.name.toLowerCase().indexOf(needle) < 0
                    && p.description.toLowerCase().indexOf(needle) < 0)
                continue
            out.push(p)
        }
        return out
    }
    function copyLine(p) {
        var places = []
        for (var i = 0; i < p.copies.length; ++i) {
            var c = p.copies[i]
            places.push(folderTitle(c.folder) + (c.version.length > 0 ? " (" + c.version + ")" : ""))
        }
        return places.join(", ")
    }

    function sizeText(bytes) {
        if (bytes < 1024)
            return qsTr("%1 B").arg(bytes)
        if (bytes < 1024 * 1024)
            return qsTr("%1 KB").arg((bytes / 1024).toFixed(0))
        return qsTr("%1 MB").arg((bytes / (1024 * 1024)).toFixed(1))
    }
    function folderTitle(id) {
        switch (id) {
        case "goldhen-payloads": return qsTr("GoldHEN payloads")
        case "payload-library": return qsTr("Payload library")
        case "goldhen-plugins": return qsTr("GoldHEN plugins")
        case "etahen-payloads": return qsTr("etaHEN payloads")
        case "etahen-plugins": return qsTr("etaHEN plugins")
        case "nexhen-payloads": return qsTr("nexHEN payloads")
        case "nexhen-plugins": return qsTr("nexHEN plugins")
        case "onionhen-payloads": return qsTr("OnionHEN payloads")
        case "onionhen-plugins": return qsTr("OnionHEN plugins")
        case "autoloader": return qsTr("Autoloader")
        case "pldmgr": return qsTr("Payload Manager (PLDMGR)")
        }
        return id
    }
    function openManager() { Qt.openUrlExternally("http://" + payloads.target + ":8084") }
    function folderNote(folder) {
        if (folder.readOnly)
            return qsTr("PLK's Payload Manager keeps these itself: add, update, remove and order them on its page. "
                        + "Marked here: the ones in its autoload list.")
        if (folder.leftover)
            return (folder.autoStart !== "none"
                    ? qsTr("This console runs %1, not %2: these switches count only when %2 loads.")
                    : qsTr("This console runs %1, not %2: nothing here starts by itself until %2 loads."))
                   .arg(payloads.enabler).arg(folder.enabler)
        switch (folder.id) {
        case "goldhen-payloads":
            return qsTr("goldhen.bin is GoldHEN itself: the loader starts it at every boot.")
        case "payload-library":
            return qsTr("The payloads Payload Guest lists. Run sends one to GoldHEN's BinLoader (port 9090).")
        case "goldhen-plugins":
            return qsTr("Switched on: the plugin loads with every game ([default] in plugins.ini).")
        case "etahen-payloads":
            return qsTr("Switched on: it starts every time etaHEN loads. Run starts one now (port 9021).")
        case "etahen-plugins":
            return qsTr("Switched on: it starts every time etaHEN loads.")
        case "nexhen-payloads":
            return qsTr("Which ones start by themselves, and in what order, is set in nexHEN's toolbox. "
                        + "Run starts one now (port 9021).")
        case "nexhen-plugins":
            return qsTr("Which ones load, and with which games, is set in nexHEN's toolbox.")
        case "onionhen-payloads":
            return qsTr("Switched on: it starts every time OnionHEN loads. Run starts one now (port 9021).")
        case "onionhen-plugins":
            return qsTr("Switched on: it is marked to start with OnionHEN, whose guide says it starts every plugin "
                        + "in this folder.")
        case "autoloader":
            return qsTr("Switched on: it is in autoload.txt and starts after the jailbreak, in that order. A list on a USB "
                        + "drive, or one made for the app you start from, comes before this one.")
        case "pldmgr":
            return qsTr("PLK's Payload Manager. Switched on: it is in its autoload list and starts when the "
                        + "Payload Manager loads, in that order.")
        }
        return ""
    }
    function folderIcon(id) {
        return id.indexOf("plugins") >= 0 ? "plug" : id === "autoloader" ? "list-ordered" : "zap"
    }
    function typeLabel(c) {
        return c.type === "ps5" ? "PS5" : c.type === "ps4" ? "PS4" : ""
    }
    function probeConsoles() {
        var all = []
        var items = payloads.consoles
        for (var i = 0; i < items.length; ++i)
            all.push(items[i].address)
        app.probeFtp(all)
    }
    function readAgain() {
        probeConsoles()
        if (library)
            payloads.refreshCatalog()
        payloads.refresh()
    }

    onVisibleChanged: {
        if (!visible)
            return
        probeConsoles()
        if (!payloads.busy)
            payloads.refresh()
    }
    // Shown from the start (a page opened by --demo-view).
    Component.onCompleted: if (visible) visibleChanged()
    // The list is read the first time the library is opened.
    onLibraryChanged: if (library) payloads.openCatalog()
    // FTP came back (or went): read again.
    onOnlineChanged: if (visible && online && !payloads.busy) payloads.refresh()
    // Another console, that answers already or was chosen during a job.
    function readUnread() {
        if (visible && payloads.online && !payloads.scanned && !payloads.busy)
            payloads.refresh()
    }

    Connections {
        target: payloads
        function onFinished(message, error) { toast.show(message, error) }
        function onReplaceAsked(name, folderId, there, version) {
            replaceDialog.payload = { name: name, folderId: folderId, there: there, version: version }
            replaceDialog.open()
        }
        function onFirmwareAsked(name, question) {
            firmwareDialog.heading = qsTr("Send %1?").arg(name)
            firmwareDialog.body = question
            firmwareDialog.open()
        }
        function onAutoStartAsked(name, path, question) { root.askAutoStart(name, path, question) }
        function onFoldersChanged() { root.readUnread() }
        function onBusyChanged() {
            if (payloads.busy)
                return
            orderDialog.pending = ""
            root.readUnread()
        }
        function onTextLoaded(path, text, error) {
            if (path === orderDialog.pending) {
                orderDialog.pending = ""
                orderDialog.show(path, text)
            } else {
                editor.show(path, text)
            }
        }
    }

    // Sized once for the longer of a file's main actions, so Run and
    // Download are one width and the sizes beside them make a column.
    StyledButton {
        id: runSizer
        visible: false
        chip: true
        iconName: "download"
        text: qsTr("Run").length >= qsTr("Download").length ? qsTr("Run") : qsTr("Download")
    }

    // A card's head on this page: the name, a count, the path in mono, and
    // the card's actions on the right — on a line of their own under the
    // rest when they do not fit beside it.
    component CardHead: GridLayout {
        id: head
        property string title: ""
        property string count: ""
        property string path: ""
        default property alias actions: headActions.data
        readonly property bool stacked: width > 0 && headActions.implicitWidth > 0
            && headTitle.implicitWidth + (count.length > 0 ? Theme.tagHeight + Theme.space2 : 0)
               + (path.length > 0 ? Theme.factLabelWidth + Theme.space2 : 0)
               + Theme.space3 + headActions.implicitWidth > width
        Layout.fillWidth: true
        Layout.minimumWidth: 0 // else a narrow card grows with its title, and never stacks
        columns: stacked ? 1 : 2
        columnSpacing: Theme.space3
        rowSpacing: Theme.space2
        // Chip-high with or without actions, so titles of cards side by side line up.
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: Theme.chipHeight
            Layout.alignment: Qt.AlignVCenter
            spacing: Theme.space2
            ElideText {
                id: headTitle
                Layout.fillWidth: implicitWidth > width
                Layout.maximumWidth: implicitWidth
                text: head.title
                font: Theme.typeCardTitle
                Accessible.role: Accessible.Heading
            }
            Tag {
                visible: head.count.length > 0
                text: head.count
                mono: true
            }
            ElideText {
                Layout.fillWidth: true
                visible: head.path.length > 0
                elide: Text.ElideMiddle
                text: head.path
                color: Theme.textSecondary
                font: Theme.typeMonoSmall
            }
        }
        RowLayout {
            id: headActions
            Layout.alignment: head.stacked ? Qt.AlignLeft : Qt.AlignRight | Qt.AlignVCenter
            Layout.fillWidth: false
            spacing: Theme.space2
        }
    }

    // The page, straight on the sheet: no panel of its own (in the main
    // area the sheet is the frame; over Remote Play the overlay is).
    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: root.framed ? Theme.space6 : 0
        anchors.rightMargin: root.framed ? Theme.space6 : 0
        anchors.topMargin: root.framed ? Theme.space6 : 0
        anchors.bottomMargin: root.framed ? Theme.space3 : 0
        spacing: 0

        // ── the page's head: which console, which jailbreak, how many
        // payloads, and the actions that do not depend on a folder. Over
        // Remote Play the overlay names the page: only the summary and the
        // actions.
        PageHeader {
            title: root.framed ? qsTr("Payloads") : ""
            page: "payloads"
            rule: false
            subtitle: payloads.busy && payloads.status.length > 0 ? payloads.status
                    : [root.unknownKind ? payloads.enabler
                       : root.ps5 ? "PS5" + (payloads.enabler.length > 0 ? " · " + payloads.enabler : "") : qsTr("PS4 · GoldHEN"),
                       root.library
                       ? (payloads.catalog.length > 0
                          ? qsTr("%n in the library", "", payloads.catalog.length) + ", "
                            + qsTr("%n installed", "payloads of the library on the console", root.installedCount) : "")
                       : root.online && payloads.folders.length > 0
                         ? qsTr("%n payload(s)", "", root.overview.files) + ", "
                           + qsTr("%n starting by itself", "payloads", root.overview.auto) + ", "
                           + qsTr("%n folder(s)", "", root.overview.folders) : ""]
                      .filter(function (t) { return t.length > 0 }).join("  ·  ")

            StyledButton {
                id: consoleChip
                Layout.alignment: Qt.AlignVCenter
                iconName: "gamepad"
                opensMenu: payloads.consoles.length > 1
                asIs: true
                text: payloads.targetName
                maximumWidth: Theme.sideNavWidth
                enabled: !payloads.busy
                ToolTip.visible: hovered
                ToolTip.text: payloads.consoles.length > 1 ? qsTr("The console shown: click for another")
                                                           : qsTr("The console shown")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: if (payloads.consoles.length > 1) consoleMenu.openFrom(consoleChip)
            }
            StyledToolButton {
                Layout.alignment: Qt.AlignVCenter
                iconName: payloads.busy || (root.library && payloads.catalogLoading) ? "loader" : "refresh"
                spinning: payloads.busy || (root.library && payloads.catalogLoading)
                enabled: root.library ? !payloads.catalogLoading : !payloads.busy
                ToolTip.visible: hovered
                ToolTip.text: root.library ? qsTr("Read the payload list again") : qsTr("Read the console again")
                ToolTip.delay: Theme.tooltipDelay
                Accessible.name: ToolTip.text
                onClicked: root.readAgain()
            }
            StyledButton {
                Layout.alignment: Qt.AlignVCenter
                iconName: "upload"
                text: qsTr("Send from this PC…")
                // The page's one solid button, except where a state view or
                // an update waiting in the library is what stands out.
                primary: root.online && !root.library && !root.unknownKind
                enabled: !payloads.busy && payloads.target.length > 0
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Run a payload from this PC on the console now, without copying it there")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: pcPayloadDialog.open()
            }
        }

        // ── on the console | the library (PS5), as tabs; beside them the
        // library's search (on a line of its own when they do not fit)
        Item {
            id: tabRow
            visible: root.ps5
            Layout.fillWidth: true
            Layout.topMargin: Theme.space4
            readonly property bool stacked: searchField.visible && width > 0
                && pageTabs.implicitWidth + Theme.space4 + searchField.Layout.minimumWidth > width
            implicitHeight: pageTabs.implicitHeight + (stacked ? Theme.space3 + searchField.implicitHeight : 0)

            ShelfTile.TabTrack {
                width: tabRow.width
                height: pageTabs.height
            }
            TabBar {
                id: pageTabs
                width: Math.min(implicitWidth, tabRow.width)
                currentIndex: root.tab
                onCurrentIndexChanged: root.tab = currentIndex
                spacing: 0
                background: null
                StyledTab {
                    width: implicitWidth
                    text: qsTr("On the console")
                }
                StyledTab {
                    width: implicitWidth
                    text: root.updateCount > 0 ? qsTr("Library (%n update(s))", "", root.updateCount) : qsTr("Library")
                }
            }
            StyledField {
                id: searchField
                visible: root.library
                Layout.minimumWidth: Theme.factLabelWidth + Theme.space10
                x: tabRow.width - width
                y: tabRow.stacked ? pageTabs.implicitHeight + Theme.space3 : Math.round((pageTabs.height - height) / 2)
                width: tabRow.stacked ? tabRow.width
                                      : Math.min(Theme.placeCard, tabRow.width - pageTabs.implicitWidth - Theme.space4)
                search: true
                placeholderText: qsTr("Search payloads")
                text: root.search
                onTextChanged: root.search = text
            }
        }

        // A payload did not go, and why the loader may be silent.
        Banner {
            visible: payloads.loaderAdvice.length > 0
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            Layout.topMargin: Theme.space4
            tone: "warn"
            text: payloads.loaderAdvice === "nexhen"
                  ? qsTr("Nothing answered on port 9021. With nexHEN, ELF Loader has to be on in its toolbox: "
                         + "turn it on, then try again.")
                  : payloads.ps5Firmware >= 0x1423
                  ? qsTr("The console is running Payload Manager, but its ELF loader does not accept this PC. "
                         + "Start the payload from Payload Manager's page, or load nexHEN there and turn on its "
                         + "ELF Loader. The official elfldr 0.28 does not know this firmware.")
                  : qsTr("The console is running Payload Manager, but its ELF loader does not accept this PC. "
                         + "In Payload Manager, start elfldr, then try again.")
                    + (payloads.ps5Firmware > 0 ? "" : " " + qsTr("From firmware 14.23 on, the official elfldr "
                         + "0.28 does not start: start the payload from Payload Manager's page, or load nexHEN "
                         + "there and turn on its ELF Loader."))
            StyledButton {
                visible: payloads.loaderAdvice === "manager"
                chip: true
                iconName: "external-link"
                text: qsTr("Open Payload Manager")
                onClicked: root.openManager()
            }
        }

        // ── no FTP: nothing to read on the console, though a payload from
        // this PC can still be sent (the header's Send from this PC),
        // or not known whose folders to read
        Item {
            visible: (!root.online || root.unknownKind) && !root.library
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: Theme.space4
            StateView {
                anchors.centerIn: parent
                width: Math.min(parent.width - 2 * Theme.space4, Theme.stateViewWidth)
                kind: root.unknownKind ? "empty" : "offline"
                iconName: root.unknownKind ? "gamepad" : ""
                title: root.unknownKind ? qsTr("A PS4 or a PS5?") : qsTr("No FTP to read the console with")
                // Without a name (no console saved yet), not "'s FTP".
                text: root.unknownKind
                      ? qsTr("It is not known whether %1 is a PS4 or a PS5, so its folders are not shown. The app learns "
                             + "which once it finds the console on the network, turned on.").arg(payloads.targetName)
                      : (payloads.targetName.length > 0
                         ? qsTr("%1's FTP is not answering. Load the jailbreak with its FTP server on, then read "
                                + "again. Payloads from this PC can still be sent.").arg(payloads.targetName)
                         : qsTr("The console's FTP is not answering. Load the jailbreak with its FTP server on, then "
                                + "read again. Payloads from this PC can still be sent."))
                        // The ways are those of the console in use.
                        + (payloads.target === app.consoleAddress ? "\n" + app.ftpWays : "")
                StyledButton {
                    primary: true
                    iconName: "refresh"
                    text: qsTr("Read the console again")
                    enabled: !payloads.busy
                    onClicked: root.readAgain()
                }
                StyledButton {
                    subtle: true
                    iconName: "settings"
                    text: qsTr("Console settings")
                    onClicked: window.openSettings(0)
                }
            }
        }

        // ── the folders; beside them (or under them) the settings files
        // and what the payloads said
        Flickable {
            id: body
            visible: !root.library && root.online && !root.unknownKind
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: Theme.space4
            // The scroll bar's lane is in the page's margin: the cards end on
            // the header's right edge.
            Layout.rightMargin: root.framed ? -Theme.space4 : 0
            contentWidth: width
            contentHeight: sections.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ThemedScrollBar { policy: ScrollBar.AsNeeded }

            GridLayout {
                id: sections
                width: body.width - (root.framed ? Theme.space4 : Theme.space3)
                columns: root.wide ? 2 : 1
                columnSpacing: Theme.cardGap
                rowSpacing: Theme.cardGap

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    spacing: Theme.cardGap

                    // Reading: the shape of the folders about to come.
                    Repeater {
                        model: payloads.busy && payloads.folders.length === 0 ? 4 : 0
                        SkeletonRow {
                            required property int index
                            Layout.fillWidth: true
                            delay: index * Theme.space10 * 2
                        }
                    }

                    // The first reading broke: nothing of the console is known.
                    StyledButton {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.topMargin: Theme.space10
                        visible: payloads.scanned && !payloads.busy && payloads.folders.length === 0
                        iconName: "refresh"
                        text: qsTr("Read the console again")
                        onClicked: payloads.refresh()
                    }

                    // Each folder: a card with its head, what switching on
                    // means there, and its files.
                    Repeater {
                        model: root.online ? payloads.folders : []

                        Plate {
                            id: folderCard
                            required property var modelData
                            Layout.fillWidth: true
                            implicitHeight: folderColumn.implicitHeight + 2 * Theme.cardPadding
                                            - (folderCard.modelData.files.length > 0 ? Theme.space2 : 0)

                            ColumnLayout {
                                id: folderColumn
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: Theme.cardPadding
                                spacing: Theme.space1

                                CardHead {
                                    title: root.folderTitle(folderCard.modelData.id)
                                    count: folderCard.modelData.files.length > 0 ? String(folderCard.modelData.files.length) : ""
                                    path: folderCard.modelData.path

                                    StyledButton {
                                        visible: folderCard.modelData.readOnly
                                        chip: true
                                        iconName: "external-link"
                                        text: qsTr("Open Payload Manager")
                                        onClicked: root.openManager()
                                    }
                                    StyledButton {
                                        visible: folderCard.modelData.autoStart === "list" && folderCard.modelData.exists
                                                 && !folderCard.modelData.readOnly
                                        chip: true
                                        iconName: "list-ordered"
                                        text: qsTr("Order and waits…")
                                        enabled: !payloads.busy
                                        ToolTip.visible: hovered
                                        ToolTip.text: qsTr("The order they start in, and how long to wait before each")
                                        ToolTip.delay: Theme.tooltipDelay
                                        onClicked: {
                                            orderDialog.files = folderCard.modelData.files
                                            orderDialog.listTitle = root.folderTitle(folderCard.modelData.id)
                                            orderDialog.pending = folderCard.modelData.configPath
                                            payloads.loadText(folderCard.modelData.configPath)
                                        }
                                    }
                                    StyledButton {
                                        visible: !folderCard.modelData.readOnly
                                        chip: true
                                        iconName: "plus"
                                        text: qsTr("Add…")
                                        enabled: !payloads.busy
                                        ToolTip.visible: hovered
                                        ToolTip.text: qsTr("Copy files from this PC into %1").arg(folderCard.modelData.path)
                                        ToolTip.delay: Theme.tooltipDelay
                                        onClicked: {
                                            addDialog.folderId = folderCard.modelData.id
                                            addDialog.open()
                                        }
                                    }
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    color: Theme.textSecondary
                                    font: Theme.typeCaption
                                    lineHeightMode: Text.FixedHeight
                                    lineHeight: Theme.lineCaption
                                    text: folderCard.modelData.exists
                                          ? root.folderNote(folderCard.modelData)
                                          : qsTr("Not on this console yet. Adding a file makes the folder.")
                                }

                                // The files, one per row; a hairline between two.
                                ColumnLayout {
                                    visible: folderCard.modelData.files.length > 0
                                    Layout.fillWidth: true
                                    // The rows 8 px from the card's edges, their actions on its padding.
                                    Layout.leftMargin: -Theme.space2
                                    Layout.rightMargin: -Theme.space2
                                    Layout.topMargin: Theme.space1
                                    spacing: 0

                                    Repeater {
                                        model: folderCard.modelData.files

                                        Item {
                                            id: fileItem
                                            required property var modelData
                                            required property int index
                                            Layout.fillWidth: true
                                            implicitHeight: fileRow.implicitHeight

                                            EngravedRule {
                                                visible: fileItem.index > 0
                                                y: Theme.accentLabels ? -Math.round(height / 2) : 0
                                                anchors.left: parent.left
                                                anchors.right: parent.right
                                                anchors.leftMargin: Theme.rowPadding
                                                anchors.rightMargin: Theme.space2
                                                z: 1
                                            }

                                            ListRow {
                                                id: fileRow
                                                readonly property var file: fileItem.modelData
                                                readonly property bool switchable: folderCard.modelData.autoStart !== "none"
                                                // Download, Rename and Delete beside the main action, under
                                                // the mouse or the keyboard.
                                                readonly property bool near: hovered || activeFocus
                                                anchors.left: parent.left
                                                anchors.right: parent.right
                                                title: file.name
                                                titleMono: true
                                                // What it does: the payload list's words, what is known
                                                // of it, or what kind of file it is; and its version.
                                                meta: [(file.description || "").length > 0 ? file.description : (file.typeNote || ""),
                                                       file.version.substring(0, 24)] // what a file on the console says of itself: any length
                                                      .filter(function (t) { return t.length > 0 }).join("  ·  ")
                                                trailing: root.sizeText(file.size)
                                                hasMenu: true
                                                onMenuRequested: (from) => fileMenu.ask(file, from, folderCard.modelData.readOnly)

                                                // Starts by itself, where the folder allows it; the same
                                                // width either way, so names line up. Then, on a PS5, its picture
                                                // from the library, or a drawn sign.
                                                leading: Row {
                                                    height: Theme.rowHeight
                                                    spacing: Theme.space2
                                                    Column {
                                                        visible: fileRow.switchable
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        width: Theme.space12 + Theme.space6
                                                        spacing: 0
                                                        StyledCheck {
                                                            anchors.horizontalCenter: parent.horizontalCenter
                                                            checked: fileRow.file.autoStart
                                                            enabled: !payloads.busy && !folderCard.modelData.readOnly
                                                            Accessible.name: qsTr("Start %1 by itself").arg(fileRow.file.name)
                                                            ToolTip.visible: hovered
                                                            ToolTip.text: checked ? qsTr("Starts by itself: click to stop that")
                                                                                  : qsTr("Click to start it by itself")
                                                            ToolTip.delay: Theme.tooltipDelay
                                                            onToggled: {
                                                                if (checked && root.asksAutoStart(fileRow.file.name, fileRow.file.path))
                                                                    checked = Qt.binding(() => fileRow.file.autoStart)
                                                                else
                                                                    payloads.setAutoStart(fileRow.file.path, checked)
                                                            }
                                                            // A click ends the binding, and a list that did not change makes no new rows.
                                                            onEnabledChanged: if (enabled) checked = Qt.binding(() => fileRow.file.autoStart)
                                                        }
                                                        ElideText {
                                                            width: parent.width
                                                            horizontalAlignment: Text.AlignHCenter
                                                            text: fileRow.file.autoStart ? qsTr("Auto", "a payload that starts by itself")
                                                                                         : qsTr("Off", "a payload that does not start by itself")
                                                            color: Theme.textSecondary
                                                            font: Theme.typeCaption
                                                        }
                                                    }
                                                    Rectangle {
                                                        visible: !fileRow.switchable || payloads.kind === "ps5"
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        width: payloads.kind === "ps5" ? Theme.space8 : Theme.iconControl
                                                        height: width
                                                        radius: Theme.radiusRow
                                                        color: payloads.kind === "ps5" ? Theme.surfaceSunken : "transparent"
                                                        border.width: payloads.kind === "ps5" ? Theme.hairline : 0
                                                        border.color: Theme.strokeSubtle
                                                        CoverArt {
                                                            id: fileArt
                                                            anchors.fill: parent
                                                            visible: ready
                                                            picture: fileRow.file.picture || ""
                                                            edge: false
                                                            radius: parent.radius
                                                        }
                                                        Icon {
                                                            visible: !fileArt.ready
                                                            anchors.centerIn: parent
                                                            name: fileRow.file.critical ? "unlock" : payloads.kind === "ps5" ? "zap" : "file"
                                                            size: Theme.iconControl
                                                            color: fileRow.file.critical ? Theme.henIcon : Theme.textSecondary
                                                        }
                                                    }
                                                }

                                                // One slot as wide on every row, so the sizes make a
                                                // column: "the jailbreak" at rest, and under the mouse
                                                // or the keyboard Download, Rename and Delete in its
                                                // place (kept in the layout, so nothing moves).
                                                // On a row with no room for them and a long name they
                                                // are in "⋯" alone: an empty slot would cut the name.
                                                Item {
                                                    visible: fileRow.width >= 2 * Theme.listRowWidth
                                                    implicitWidth: Math.max(jailbreakTag.implicitWidth, nearTools.implicitWidth)
                                                    implicitHeight: nearTools.implicitHeight
                                                    Tag {
                                                        id: jailbreakTag
                                                        anchors.right: parent.right
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        visible: fileRow.file.critical && !fileRow.near
                                                        text: qsTr("the jailbreak")
                                                        tone: "brass"
                                                    }
                                                    RowLayout {
                                                        id: nearTools
                                                        anchors.right: parent.right
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        opacity: fileRow.near ? 1 : 0
                                                        enabled: fileRow.near
                                                        spacing: Theme.space1
                                                        StyledToolButton {
                                                            chip: true
                                                            iconName: "download"
                                                            // What does not run has Download as its main action.
                                                            opacity: fileRow.file.sendable ? 1 : 0
                                                            enabled: fileRow.file.sendable && !payloads.busy
                                                            ToolTip.visible: hovered
                                                            ToolTip.text: qsTr("Download to this PC")
                                                            ToolTip.delay: Theme.tooltipDelay
                                                            Accessible.name: ToolTip.text
                                                            Accessible.ignored: !fileRow.file.sendable
                                                            onClicked: payloads.download(fileRow.file.path)
                                                        }
                                                        StyledToolButton {
                                                            visible: !folderCard.modelData.readOnly
                                                            chip: true
                                                            iconName: "pencil"
                                                            enabled: !payloads.busy
                                                            ToolTip.visible: hovered
                                                            ToolTip.text: qsTr("Rename")
                                                            ToolTip.delay: Theme.tooltipDelay
                                                            Accessible.name: ToolTip.text
                                                            onClicked: renameDialog.ask(fileRow.file)
                                                        }
                                                        StyledToolButton {
                                                            visible: !folderCard.modelData.readOnly
                                                            chip: true
                                                            iconName: "trash"
                                                            danger: true
                                                            enabled: !payloads.busy
                                                            ToolTip.visible: hovered
                                                            ToolTip.text: qsTr("Delete from the console…")
                                                            ToolTip.delay: Theme.tooltipDelay
                                                            Accessible.name: ToolTip.text
                                                            onClicked: deleteDialog.ask(fileRow.file)
                                                        }
                                                    }
                                                }
                                                // The main action: Run, or for what does not run, Download.
                                                StyledButton {
                                                    chip: true
                                                    minimumWidth: runSizer.implicitWidth
                                                    iconName: fileRow.file.sendable ? "play" : "download"
                                                    text: fileRow.file.sendable ? qsTr("Run") : qsTr("Download")
                                                    enabled: !payloads.busy
                                                    ToolTip.visible: hovered
                                                    ToolTip.text: fileRow.file.sendable ? qsTr("Run it now (port %1)").arg(fileRow.file.port)
                                                                                        : qsTr("Download to this PC")
                                                    ToolTip.delay: Theme.tooltipDelay
                                                    onClicked: fileRow.file.sendable ? payloads.sendFromConsole(fileRow.file.path, 0)
                                                                                     : payloads.download(fileRow.file.path)
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // ── the settings files and what the payloads said
                ColumnLayout {
                    Layout.fillWidth: !root.wide
                    Layout.preferredWidth: root.wide ? Theme.placeCard : -1
                    Layout.alignment: Qt.AlignTop
                    spacing: Theme.cardGap

                    // ── settings files: plugins.ini, autoload.txt, config.ini…
                    Plate {
                        visible: root.online && payloads.configs.length > 0
                        Layout.fillWidth: true
                        implicitHeight: configColumn.implicitHeight + 2 * Theme.cardPadding - Theme.space2

                        ColumnLayout {
                            id: configColumn
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: Theme.cardPadding
                            spacing: Theme.space1
                            CardHead {
                                title: qsTr("Settings files")
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                // The rows' icons and actions on the card's padding.
                                Layout.leftMargin: -Theme.rowPadding
                                Layout.rightMargin: -Theme.space2
                                spacing: 0
                                Repeater {
                                    model: payloads.configs
                                    ListRow {
                                        id: configRow
                                        required property var modelData
                                        readonly property int cut: modelData.path.lastIndexOf("/")
                                        Layout.fillWidth: true
                                        title: modelData.path.substring(cut + 1)
                                        titleMono: true
                                        meta: modelData.exists ? modelData.path.substring(0, cut) : qsTr("not there yet")
                                        metaMono: modelData.exists
                                        onActivated: if (!payloads.busy) payloads.loadText(modelData.path)
                                        leading: Icon {
                                            name: "file"
                                            size: Theme.iconControl
                                            color: Theme.textSecondary
                                        }
                                        StyledButton {
                                            chip: true
                                            subtle: true
                                            iconName: "pencil"
                                            text: qsTr("Edit")
                                            enabled: !payloads.busy
                                            onClicked: payloads.loadText(configRow.modelData.path)
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // ── what the payloads said: a log, in a sunken well
                    Plate {
                        visible: payloads.output.length > 0
                        Layout.fillWidth: true
                        implicitHeight: outputColumn.implicitHeight + 2 * Theme.cardPadding

                        ColumnLayout {
                            id: outputColumn
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: Theme.cardPadding
                            spacing: Theme.space3
                            CardHead {
                                title: qsTr("What the console answered")
                                StyledButton {
                                    chip: true
                                    subtle: true
                                    text: qsTr("Clear")
                                    onClicked: payloads.clearOutput()
                                }
                            }
                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: outputText.implicitHeight + 2 * Theme.space3
                                radius: Theme.radiusRow
                                color: Theme.surfaceSunken
                                border.width: Theme.hairline
                                border.color: Theme.strokeSubtle
                                Text {
                                    id: outputText
                                    textFormat: Text.PlainText
                                    anchors.fill: parent
                                    anchors.margins: Theme.space3
                                    wrapMode: Text.WrapAnywhere
                                    text: payloads.output.slice(-40).join("\n")
                                    color: Theme.textPrimary
                                    font: Theme.typeMonoSmall
                                }
                            }
                        }
                    }
                }
            }
        }

        // ── the library (PS5)
        ColumnLayout {
            visible: root.library
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: Theme.space4
            spacing: Theme.space3

            Flow {
                visible: payloads.catalog.length > 0
                Layout.fillWidth: true
                spacing: Theme.space2
                SegmentedControl {
                    slim: true
                    Accessible.name: qsTr("Which payloads")
                    model: [qsTr("All"),
                            qsTr("Installed", "filter: the payloads on the console") + (root.installedCount > 0 ? "  " + root.installedCount : ""),
                            qsTr("Updates") + (root.updateCount > 0 ? "  " + root.updateCount : "")]
                    currentIndex: root.category === "installed" ? 1 : root.category === "updates" ? 2 : 0
                    onActivated: (index) => root.category = ["all", "installed", "updates"][index]
                }
                // A gap a segment wide between the two groups.
                Item { width: Theme.space2; height: Theme.chipHeight }
                Repeater {
                    model: root.library ? root.categories() : []
                    FilterPill {
                        required property string modelData
                        chosen: root.category === modelData
                        text: modelData
                        onClicked: root.category = root.category === modelData ? "all" : modelData
                    }
                }
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.minimumHeight: implicitHeight
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeCaption
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineCaption
                text: payloads.catalogLoading && payloads.catalog.length === 0
                      ? qsTr("Reading the payload list…")
                      : !root.online
                        ? qsTr("%1's FTP is not answering: installing needs it. Run starts a payload without it.")
                          .arg(payloads.targetName)
                        : qsTr("The payloads PLK's Payload Manager lists, each one checked against its "
                               + "SHA-256. Run starts one now; installing puts it in a folder on the console, "
                               + "in place of an older copy there.")
                          + (payloads.catalogDate.length > 0
                             ? " " + qsTr("The list is made once a day (this one: %1); what is newer comes from its author.")
                                     .arg(payloads.catalogDate) : "")
            }

            // Could not read the list (perhaps showing last time's).
            Banner {
                visible: payloads.catalogError.length > 0 && !payloads.catalogLoading && payloads.catalog.length > 0
                Layout.fillWidth: true
                // Never squeezed under the text around it when the page is short.
                Layout.minimumHeight: implicitHeight
                tone: "warn"
                // What to check in the app's language; what the network said
                // in the tooltip and the log.
                text: qsTr("The payload list could not be read.") + " " + app.plainNetworkError(payloads.catalogError)
                      + (payloads.catalogOffline ? " " + qsTr("Shown: the list from last time.") : "")
                details: payloads.catalogError
                StyledButton {
                    chip: true
                    iconName: "refresh"
                    text: qsTr("Try again")
                    onClicked: payloads.refreshCatalog()
                }
            }

            // A tool from its author's release that could not be checked.
            Text {
                textFormat: Text.PlainText
                visible: payloads.catalogNote.length > 0 && !payloads.catalogLoading
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeCaption
                text: payloads.catalogNote
            }

            // What the last payload run said (all of it under "On the console").
            Rectangle {
                visible: payloads.output.length > 0
                Layout.fillWidth: true
                implicitHeight: libraryOutput.implicitHeight + 2 * Theme.space2
                radius: Theme.radiusRow
                color: Theme.surfaceSunken
                border.width: Theme.hairline
                border.color: Theme.strokeSubtle
                RowLayout {
                    id: libraryOutput
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: Theme.rowPadding
                    anchors.rightMargin: Theme.space2
                    spacing: Theme.space3
                    Icon {
                        Layout.alignment: Qt.AlignTop
                        Layout.topMargin: Math.round((Theme.chipHeight - height) / 2)
                        name: "terminal"
                        size: Theme.iconInline
                        color: Theme.textSecondary
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignVCenter
                        wrapMode: Text.WrapAnywhere
                        maximumLineCount: 4
                        elide: Text.ElideRight
                        text: payloads.output.slice(-4).join("\n")
                        color: Theme.textPrimary
                        font: Theme.typeMonoSmall
                    }
                    StyledButton {
                        Layout.alignment: Qt.AlignTop
                        chip: true
                        subtle: true
                        text: qsTr("Clear")
                        onClicked: payloads.clearOutput()
                    }
                }
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                // Under all the notes above, some rows still: the page scrolls.
                Layout.minimumHeight: Math.min(3, libraryList.count) * Theme.rowHeightTwoLine + 2 * Theme.space1

                // Reading the list: the shape of the rows about to come.
                Column {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    visible: payloads.catalogLoading && payloads.catalog.length === 0
                    spacing: Theme.space1
                    Repeater {
                        model: parent.visible ? 5 : 0
                        SkeletonRow {
                            required property int index
                            width: parent.width
                            delay: index * Theme.space10 * 2
                        }
                    }
                }

                // Not read, and none kept from last time, or nothing that matches:
                // why, in the list's place.
                StateRoom {
                    id: emptyLibrary
                    anchors.fill: parent
                    visible: libraryList.count === 0 && !payloads.catalogLoading && (failed || payloads.catalog.length > 0)
                    readonly property bool failed: payloads.catalogError.length > 0 && payloads.catalog.length === 0
                    kind: failed ? "error" : "empty"
                    iconName: failed ? "globe" : "search"
                    title: failed ? qsTr("The payload list could not be read") : qsTr("No payload here")
                    text: failed ? app.plainNetworkError(payloads.catalogError) : ""
                    details: failed ? payloads.catalogError : ""
                    StyledButton {
                        visible: emptyLibrary.failed
                        primary: true
                        iconName: "refresh"
                        text: qsTr("Try again")
                        onClicked: payloads.refreshCatalog()
                    }
                    StyledButton {
                        visible: !emptyLibrary.failed && (root.category !== "all" || root.search.length > 0)
                        text: qsTr("Show all")
                        onClicked: { root.category = "all"; root.search = "" }
                    }
                }

                // The payloads: rows on one card.
                Plate {
                    visible: libraryList.count > 0
                    width: parent.width
                    height: Math.min(parent.height, libraryList.contentHeight + 2 * Theme.space1)

                    // Sized once for the longest of its words, so every row's
                    // Run lines up over the one above.
                    StyledButton {
                        id: installSizer
                        visible: false
                        chip: true
                        iconName: "download"
                        text: [qsTr("Update…"), qsTr("Install again…"), qsTr("Install…")].reduce(function (a, b) {
                            return a.length >= b.length ? a : b
                        })
                    }

                    ListView {
                        id: libraryList
                        anchors.fill: parent
                        anchors.margins: Theme.space1
                        clip: true
                        spacing: 0
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ThemedScrollBar { policy: ScrollBar.AsNeeded }
                        // Rows only: a list read again changes what they show, and
                        // keeps the place and a menu open on one of them.
                        model: ListModel { id: libraryRows }
                        property var shown: []
                        readonly property var wanted: root.library ? root.shownPayloads() : []
                        onWantedChanged: {
                            if (libraryRows.count > wanted.length)
                                libraryRows.remove(wanted.length, libraryRows.count - wanted.length)
                            // The rows taken off (their index is -1) are read a moment more.
                            shown = wanted.concat(shown.slice(wanted.length))
                            while (libraryRows.count < wanted.length)
                                libraryRows.append({})
                        }
                        readonly property string filter: root.category + "\n" + root.search
                        onFilterChanged: positionViewAtBeginning()

                        delegate: Item {
                            id: payloadItem
                            required property int index
                            readonly property var modelData: libraryList.shown[Math.max(index, 0)]
                            width: libraryList.width
                            implicitHeight: payloadRow.implicitHeight
                            height: implicitHeight
                            EngravedRule {
                                visible: payloadItem.index > 0
                                y: Theme.accentLabels ? -Math.round(height / 2) : 0
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.leftMargin: Theme.rowPadding
                                anchors.rightMargin: Theme.space2
                                z: 1
                            }

                            ListRow {
                                id: payloadRow
                                readonly property var payload: payloadItem.modelData
                                anchors.left: parent.left
                                anchors.right: parent.right
                                title: payload.name + (payload.version.length > 0 ? "  " + payload.version : "")
                                titleMono: true
                                // Its picture; a drawn sign for one that has none.
                                leading: Rectangle {
                                    width: Theme.rowHeightTwoLine - 2 * Theme.space2
                                    height: width
                                    radius: Theme.radiusRow
                                    color: Theme.surfaceSunken
                                    border.width: Theme.hairline
                                    border.color: Theme.strokeSubtle
                                    CoverArt {
                                        id: payloadArt
                                        anchors.fill: parent
                                        visible: ready
                                        picture: payloadRow.payload.picture || ""
                                        edge: false
                                        radius: parent.radius
                                    }
                                    Icon {
                                        visible: !payloadArt.ready
                                        anchors.centerIn: parent
                                        name: "zap"
                                        size: Theme.iconControl
                                        color: Theme.textSecondary
                                    }
                                }
                                // A tool from its author's own release: where from, its licence
                                // and what it does; else its kind, its date and what it does.
                                // First of all, that this console's firmware may not take it.
                                readonly property bool wrongFirmware: payloads.ps5Firmware > 0
                                                               && ((payload.newestFirmware || 0) > 0 && payloads.ps5Firmware > payload.newestFirmware
                                                                   || payloads.ps5Firmware < (payload.oldestFirmware || 0))
                                metaColor: wrongFirmware ? Theme.warnText : Theme.textSecondary
                                meta: [wrongFirmware ? qsTr("May not work on this console's firmware") : ""]
                                      .concat((payload.origin || "").length > 0
                                              ? [qsTr("From %1 · licence: %2").arg(payload.origin)
                                                 .arg((payload.licence || "").length > 0 ? payload.licence
                                                                                         : qsTr("none stated in its repository")),
                                                 payload.description]
                                              : [payload.from, payload.category, payload.lastUpdate, payload.description])
                                      .filter(function (t) { return t && t.length > 0 }).join("  ·  ")

                                Tag {
                                    visible: payloadRow.payload.installed
                                    maximumWidth: Theme.placeCard
                                    tone: payloadRow.payload.update ? "accent" : "ok"
                                    iconName: payloadRow.payload.update ? "arrow-up" : "check-circle"
                                    text: payloadRow.payload.update
                                          ? qsTr("Update: %1 → %2").arg(payloadRow.payload.installedVersion.substring(0, 24))
                                            .arg(payloadRow.payload.version)
                                          : payloadRow.payload.differs
                                          ? qsTr("Installed: %1").arg(payloadRow.payload.installedVersion.substring(0, 24))
                                          : qsTr("Installed", "a payload on the console")
                                    ToolTip.visible: installedHover.hovered
                                    ToolTip.text: qsTr("in %1").arg(root.copyLine(payloadRow.payload))
                                    ToolTip.delay: Theme.tooltipDelay
                                    Accessible.description: ToolTip.text
                                    HoverHandler { id: installedHover }
                                }
                                // New versions without asking again, once agreed to.
                                StyledCheck {
                                    objectName: "autoUpdateSwitch"
                                    Layout.fillWidth: false
                                    visible: payloadRow.payload.agreed === true
                                    text: checked ? qsTr("Auto", "updates without asking") : qsTr("Manual", "asks before each update")
                                    labelColor: Theme.textSecondary
                                    font: Theme.typeCaption
                                    checked: payloadRow.payload.autoUpdate === true
                                    Accessible.name: qsTr("Update automatically")
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Newer versions are downloaded without asking again, still "
                                                       + "checked against the SHA-256 of their release.")
                                    ToolTip.delay: Theme.tooltipDelay
                                    onToggled: payloads.setAutoUpdate(payloadRow.payload.name, checked)
                                }
                                StyledToolButton {
                                    visible: payloadRow.payload.source.length > 0
                                    chip: true
                                    iconName: "external-link"
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Its page, at its author's")
                                    ToolTip.delay: Theme.tooltipDelay
                                    Accessible.name: ToolTip.text
                                    onClicked: Qt.openUrlExternally(payloadRow.payload.source)
                                }
                                StyledButton {
                                    id: runButton
                                    visible: payloadRow.payload.sendable
                                    chip: true
                                    iconName: "play"
                                    text: qsTr("Run")
                                    enabled: !payloads.busy && payloads.target.length > 0
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Run it now, without installing it (port %1)")
                                                  .arg(payloadRow.payload.port)
                                    ToolTip.delay: Theme.tooltipDelay
                                    onClicked: payloadRow.payload.askFirst
                                               ? fetchConsent.ask(payloadRow.payload, "")
                                               : payloads.runFromCatalog(payloadRow.payload.name)
                                }
                                StyledButton {
                                    id: installButton
                                    chip: true
                                    minimumWidth: installSizer.implicitWidth
                                    iconName: payloadRow.payload.update ? "arrow-up" : "download"
                                    text: payloadRow.payload.update ? qsTr("Update…")
                                          : payloadRow.payload.installed && !payloadRow.payload.differs
                                          ? qsTr("Install again…") : qsTr("Install…")
                                    primary: payloadRow.payload.update
                                    enabled: !payloads.busy && root.online && payloads.folders.length > 0 // none when the reading was cut
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Put it in a folder on the console")
                                    ToolTip.delay: Theme.tooltipDelay
                                    onClicked: installMenu.ask(payloadRow.payload, installButton)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // ───────────────────────────── menus and dialogs

    // The rest of a file's row: everything it can do, the destructive one last.
    StyledMenu {
        id: fileMenu
        property var file: ({ name: "", path: "", sendable: false, source: "" })
        property bool readOnly: false
        function ask(f, from, kept) {
            file = f
            readOnly = kept
            openFrom(from)
        }
        background: Plate {
            implicitWidth: Theme.listRowWidth * 2 / 3
            level: "overlay"
        }
        StyledMenuItem {
            visible: fileMenu.file.sendable === true
            height: visible ? implicitHeight : 0
            text: qsTr("Run it now (port %1)").arg(fileMenu.file.port)
            iconName: "play"
            enabled: !payloads.busy
            onTriggered: payloads.sendFromConsole(fileMenu.file.path, 0)
        }
        StyledMenuItem {
            text: qsTr("Download to this PC")
            iconName: "download"
            enabled: !payloads.busy
            onTriggered: payloads.download(fileMenu.file.path)
        }
        StyledMenuItem {
            visible: (fileMenu.file.source || "").length > 0
            height: visible ? implicitHeight : 0
            text: qsTr("Its page, at its author's")
            iconName: "external-link"
            onTriggered: Qt.openUrlExternally(fileMenu.file.source)
        }
        StyledMenuItem {
            visible: !fileMenu.readOnly
            height: visible ? implicitHeight : 0
            text: qsTr("Rename")
            iconName: "pencil"
            enabled: !payloads.busy
            onTriggered: renameDialog.ask(fileMenu.file)
        }
        MenuSeparator {
            visible: !fileMenu.readOnly
            height: visible ? implicitHeight : 0
            contentItem: EngravedRule {}
        }
        StyledMenuItem {
            visible: !fileMenu.readOnly
            height: visible ? implicitHeight : 0
            text: qsTr("Delete from the console…")
            iconName: "trash"
            danger: true
            enabled: !payloads.busy
            onTriggered: deleteDialog.ask(fileMenu.file)
        }
    }

    // Where a payload from the library goes.
    StyledMenu {
        id: installMenu
        property var payload: ({ name: "", filename: "", copies: [] })
        property var choices: []
        function ask(p, from) {
            payload = p
            choices = root.installFolders(p.filename)
            openFrom(from)
        }
        function copyIn(folderId) {
            for (var i = 0; i < payload.copies.length; ++i)
                if (payload.copies[i].folder === folderId)
                    return payload.copies[i]
            return null
        }
        background: Plate {
            implicitWidth: Theme.listRowWidth * 5 / 6
            level: "overlay"
        }
        Instantiator {
            model: installMenu.choices
            delegate: StyledMenuItem {
                required property string modelData
                readonly property var copy: installMenu.copyIn(modelData)
                text: root.folderTitle(modelData)
                      + (copy ? "  ·  " + (copy.version.length > 0 ? qsTr("has %1").arg(copy.version) : qsTr("has it"))
                              : "")
                iconName: root.folderIcon(modelData)
                onTriggered: {
                    var p = installMenu.payload
                    installMenu.close()
                    if (p.askFirst)
                        fetchConsent.ask(p, modelData)
                    else
                        payloads.installFromCatalog(p.name, modelData)
                }
            }
            onObjectAdded: (index, object) => installMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => installMenu.removeItem(object)
        }
    }

    // Before a tool from its author's own release is first downloaded (and
    // before each newer version, unless it updates automatically): where it
    // comes from, which version and under what licence. The C++ side refuses
    // to download it until agreed.
    ConfirmDialog {
        id: fetchConsent
        objectName: "fetchConsent"
        // "" runs it now; else the folder it is installed in.
        property string folderId: ""
        confirmText: qsTr("Download")
        function ask(p, folder) {
            folderId = folder
            payload = { name: p.name, tag: p.tag }
            heading = qsTr("Download %1 %2?").arg(p.name).arg(p.version)
            // By its id: "body" alone is the page's own Flickable.
            fetchConsent.body = qsTr("OrbisLink downloads it now from its author's own release on GitHub and uses it only if its "
                        + "SHA-256 matches the one the release gives. It is not part of OrbisLink.") + "\n\n"
                   + qsTr("Origin: %1").arg(p.origin) + "\n"
                   + qsTr("Version: %1").arg(p.tag) + "\n"
                   + qsTr("Licence: %1").arg(p.licence.length > 0 ? p.licence : qsTr("none stated in its repository"))
                   + "\n\n" + qsTr("Click Download to agree. Later versions ask again, unless you turn on "
                                    + "\"Update automatically\" on its card.")
            open()
        }
        onConfirmed: (value) => {
            payloads.agreeToFetch(value.name, value.tag)
            if (folderId.length > 0)
                payloads.installFromCatalog(value.name, folderId)
            else
                payloads.runFromCatalog(value.name)
        }
    }

    // Before a copy on the console that may be newer is deleted. The C++ side
    // asks, and replaces it only for the two versions shown here.
    ConfirmDialog {
        id: replaceDialog
        objectName: "replaceDialog"
        payload: ({ name: "", folderId: "", there: "", version: "" })
        heading: qsTr("Replace %1 on the console?").arg(payload.name)
        body: qsTr("On the console, in %1: %2").arg(root.folderTitle(payload.folderId)).arg(payload.there) + "\n"
              + qsTr("From the library: %1").arg(payload.version) + "\n\n"
              + qsTr("The one on the console may be the newer of the two, and it is deleted.")
        confirmText: qsTr("Replace")
        onConfirmed: (value) => payloads.installFromCatalog(value.name, value.folderId, value.there, value.version)
    }

    // Before a payload that does not know this PS5's firmware, or an account activator: nothing was sent yet.
    ConfirmDialog {
        id: firmwareDialog
        objectName: "firmwareDialog"
        confirmText: qsTr("Send anyway")
        onConfirmed: payloads.sendAnyway()
    }

    // Before an account activator, or a kstuff for other firmware or beside another one, starts by itself. path: its switch;
    // "" for a step of the list being put in order; a folder's id to install it there.
    ConfirmDialog {
        id: autoStartDialog
        objectName: "autoStartDialog"
        confirmText: installs(payload.path) ? qsTr("Install anyway") : qsTr("Turn on anyway")
        function installs(path) { return path.length > 0 && path[0] !== "/" }
        payload: ({ name: "", path: "" })
        onConfirmed: (value) => {
            if (installs(value.path))
                payloads.installFromCatalog(value.name, value.path, "", "", true)
            else if (value.path.length > 0)
                payloads.setAutoStart(value.path, true, true)
            else
                orderDialog.addStep(value.name)
        }
    }
    function asksAutoStart(name, path) {
        const note = root.ps5 ? payloads.activatorNote(name) : ""
        const beside = path.length === 0 ? payloads.kstuffBeside(name, orderDialog.steps().map((step) => step.name)) : ""
        if (beside.length > 0) {
            root.askAutoStart(name, path, beside)
            return true
        }
        if (note.length === 0)
            return false
        root.askAutoStart(name, path, note + "\n\n" + qsTr("Starting by itself, it runs again each time, for whichever user is the current one then."))
        return true
    }
    function askAutoStart(name, path, question) {
        autoStartDialog.payload = { name: name, path: path }
        autoStartDialog.heading = autoStartDialog.installs(path) ? qsTr("Install %1?").arg(name) : qsTr("Start %1 by itself?").arg(name)
        autoStartDialog.body = question
        autoStartDialog.open()
    }

    // The steps of the autoload list being put in order.
    ListModel { id: orderSteps }

    StyledMenu {
        id: addStepMenu
        background: Plate {
            implicitWidth: Theme.listRowWidth * 3 / 4
            level: "overlay"
        }
        Instantiator {
            model: orderDialog.unlisted
            delegate: StyledMenuItem {
                required property string modelData
                text: modelData
                iconName: "plus"
                onTriggered: {
                    var name = modelData
                    addStepMenu.close()
                    if (!root.asksAutoStart(name, ""))
                        orderDialog.addStep(name)
                }
            }
            onObjectAdded: (index, object) => addStepMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => addStepMenu.removeItem(object)
        }
    }

    StyledMenu {
        id: consoleMenu
        background: Plate {
            implicitWidth: Theme.listRowWidth * 3 / 4
            level: "overlay"
        }
        Instantiator {
            model: payloads.consoles
            delegate: StyledMenuItem {
                required property var modelData
                text: modelData.name + (root.typeLabel(modelData).length > 0 ? "  ·  " + root.typeLabel(modelData) : "")
                      + (modelData.ftp ? "" : "  ·  " + qsTr("no FTP"))
                iconName: modelData.target ? "check" : "gamepad"
                // Closed first: picking rebuilds this list.
                onTriggered: {
                    consoleMenu.close()
                    payloads.setTarget(modelData.address)
                }
            }
            onObjectAdded: (index, object) => consoleMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => consoleMenu.removeItem(object)
        }
    }

    FileDialog {
        id: addDialog
        property string folderId: ""
        title: qsTr("Files to copy to the console")
        fileMode: FileDialog.OpenFiles
        onAccepted: {
            var files = []
            for (var i = 0; i < selectedFiles.length; ++i)
                files.push(selectedFiles[i].toString())
            payloads.upload(folderId, files)
        }
    }

    FileDialog {
        id: pcFileDialog
        title: qsTr("Payload to run on the console")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Payloads (*.elf *.bin *.self *.lua *.js *.jar)"), qsTr("All files (*)")]
        onAccepted: {
            pcPayloadDialog.file = selectedFile.toString()
            var name = pcPayloadDialog.file.split("/").pop()
            if (!root.unknownKind)
                portField.text = payloads.portFor(name)
        }
    }

    // A payload from this PC: which file, to which port.
    GlassDialog {
        id: pcPayloadDialog
        objectName: "pcPayloadDialog"
        property string file: ""
        readonly property var parts: file.length > 0 ? decodeURIComponent(file.replace(/^file:\/\/(\/(?=[A-Za-z]:))?/, "")).split("/") : []
        readonly property string fileName: parts.length > 0 ? parts[parts.length - 1] : ""
        readonly property string folder: parts.length > 1 ? parts.slice(0, -1).join("/") : ""
        title: qsTr("Run a payload from this PC")
        size: "small"
        contentItem: GlassDialog.Body {
            spacing: Theme.space3
            // The file: its name and folder, and choosing another.
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: Theme.rowHeightTwoLine
                radius: Theme.radiusRow
                color: Theme.surfaceSunken
                border.width: Theme.hairline
                border.color: Theme.strokeSubtle
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.rowPadding
                    anchors.rightMargin: Theme.space2
                    spacing: Theme.space3
                    Icon {
                        name: "file"
                        size: Theme.iconControl
                        color: Theme.textSecondary
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        // Not a name: wraps to two lines rather than being cut.
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            visible: pcPayloadDialog.fileName.length === 0
                            text: qsTr("No file chosen yet")
                            wrapMode: Text.WordWrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                            color: Theme.textSecondary
                            font: Theme.typeBody
                        }
                        ElideText {
                            Layout.fillWidth: true
                            visible: pcPayloadDialog.fileName.length > 0
                            elide: Text.ElideMiddle
                            text: pcPayloadDialog.fileName
                            font: Theme.typeMono
                        }
                        ElideText {
                            Layout.fillWidth: true
                            visible: pcPayloadDialog.folder.length > 0
                            elide: Text.ElideMiddle
                            text: pcPayloadDialog.folder
                            color: Theme.textSecondary
                            font: Theme.typeMonoSmall
                        }
                    }
                    StyledButton {
                        chip: true
                        subtle: true
                        iconName: "folder-open"
                        text: qsTr("Choose the file…")
                        onClicked: pcFileDialog.open()
                    }
                }
            }
            Eyebrow {
                text: qsTr("Port")
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space3
                StyledField {
                    id: portField
                    Layout.preferredWidth: Theme.factLabelWidth
                    Layout.alignment: Qt.AlignTop
                    mono: true
                    text: root.ps5 ? "9021" : root.unknownKind ? "" : "9090"
                    inputMethodHints: Qt.ImhDigitsOnly
                    validator: IntValidator { bottom: 1; top: 65535 }
                    Accessible.name: qsTr("Port")
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    Layout.minimumHeight: Theme.controlHeight
                    verticalAlignment: Text.AlignVCenter
                    wrapMode: Text.WordWrap
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                    text: root.ps5
                          ? qsTr("ELF payloads go to the ELF loader (port 9021: elfldr, or the jailbreak's own); .bin to the "
                                 + "jailbreak's loader (9020); .lua to 9026, .jar to 9025, .js to 50000.")
                          : root.unknownKind
                          ? qsTr("The port depends on the console: 9090 on a PS4, 9021 for ELF payloads on a PS5.")
                          : qsTr("Payloads go to GoldHEN's BinLoader, port 9090: turn it on in GoldHEN's settings.")
                }
            }
            // For any file, whatever its name; it never keeps Send off.
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2
                Icon {
                    name: "warning"
                    size: Theme.iconInline
                    color: Theme.warn
                }
                Text {
                    textFormat: Text.PlainText
                    objectName: "pcPayloadWarning"
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Theme.warnText
                    font: Theme.typeBody
                    text: qsTr("This runs code on the console, at your own risk.")
                    Accessible.role: Accessible.AlertMessage
                    Accessible.name: text
                }
            }
        }
        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Cancel")
                onClicked: pcPayloadDialog.close()
            }
            StyledButton {
                objectName: "pcPayloadSend"
                text: qsTr("Send")
                iconName: "upload"
                primary: true
                enabled: pcPayloadDialog.file.length > 0 && portField.acceptableInput
                onClicked: {
                    payloads.sendFromPc(pcPayloadDialog.file, parseInt(portField.text))
                    pcPayloadDialog.close()
                }
            }
        }
    }

    GlassDialog {
        id: renameDialog
        property string path: ""
        property string name: ""
        function ask(file) {
            path = file.path
            name = file.name
            renameField.text = file.name
            open()
            renameField.forceActiveFocus()
            renameField.selectAll()
        }
        title: qsTr("Rename %1").arg(renameDialog.name)
        size: "small"
        contentItem: StyledField {
            id: renameField
            mono: true
            Accessible.name: qsTr("Rename %1").arg(renameDialog.name)
            onAccepted: renameButton.clicked()
        }
        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Cancel")
                onClicked: renameDialog.close()
            }
            StyledButton {
                id: renameButton
                text: qsTr("Rename")
                primary: true
                enabled: renameField.text.trim().length > 0 && renameField.text.indexOf("/") < 0
                         && renameField.text.trim() !== renameDialog.name
                onClicked: {
                    payloads.rename(renameDialog.path, renameField.text.trim())
                    renameDialog.close()
                }
            }
        }
    }

    // Deleting a file from the console: asked first, Cancel the default.
    ConfirmDialog {
        id: deleteDialog
        objectName: "payloadDelete"
        function ask(f) {
            payload = f.path
            heading = qsTr("Delete %1 from the console?").arg(f.name)
            warning = f.critical === true
                      ? qsTr("This is the jailbreak itself: without it, GoldHEN does not come back after a "
                             + "restart until it is copied there again.") : ""
            open()
        }
        body: String(payload || "").indexOf("/data/nexHEN/") === 0
              ? qsTr("It goes from the console. If nexHEN starts it by itself, turn that off in its toolbox "
                     + "too. Download it first if you have no other copy.")
              : qsTr("It goes from the console, and from the lists that start it by itself. Download it "
                     + "first if you have no other copy.")
        confirmText: qsTr("Delete")
        confirmIcon: "trash"
        onConfirmed: (path) => payloads.remove(path)
    }

    // A settings file, as text.
    GlassDialog {
        id: editor
        property string path: ""
        property string original: ""
        function show(p, text) {
            path = p
            original = text
            editorArea.text = text
            open()
            editorArea.forceActiveFocus()
        }
        title: editor.path
        size: "large"
        height: Math.min(Theme.dialogMaxHeight, parent ? parent.height - 2 * Theme.space6 : Theme.dialogMaxHeight)
        contentItem: ScrollView {
            TextArea {
                id: editorArea
                wrapMode: TextEdit.NoWrap
                selectByMouse: true
                color: Theme.textPrimary
                selectionColor: Theme.accentSubtle
                selectedTextColor: Theme.textPrimary
                font: Theme.typeMono
                padding: Theme.space3
                Accessible.name: editor.path
                background: Rectangle {
                    color: Theme.surfaceSunken
                    // A field's edit edge, as StyledField draws it.
                    border.width: editorArea.activeFocus ? 2 * Theme.hairline : Theme.hairline
                    border.color: editorArea.activeFocus ? Theme.accent : Theme.strokeControl
                    radius: Theme.radiusRow
                }
            }
        }
        footer: GlassDialog.Footer {
            leading: Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: editorArea.text !== editor.original ? qsTr("Changed — saving puts it on the console.") : ""
                color: Theme.textSecondary
                font: Theme.typeCaption
            }
            StyledButton {
                text: qsTr("Cancel")
                onClicked: editor.close()
            }
            StyledButton {
                text: qsTr("Save on the console")
                iconName: "save"
                primary: true
                enabled: editorArea.text !== editor.original && !payloads.busy
                onClicked: {
                    payloads.saveText(editor.path, editorArea.text)
                    editor.close()
                }
            }
        }
    }

    // An autoload list: which start, in what order, and the wait before each.
    GlassDialog {
        id: orderDialog
        // The list asked for: its text opens this, not the editor.
        property string pending: ""
        property string path: ""
        property string original: ""
        property string listTitle: ""
        property var files: []
        property int revision: 0
        // The folder's files not in the list yet.
        readonly property var unlisted: {
            revision
            var listed = []
            for (var i = 0; i < orderSteps.count; ++i)
                listed.push(orderSteps.get(i).name)
            var out = []
            for (var j = 0; j < files.length; ++j)
                if (listed.indexOf(files[j].name) < 0 && files[j].sendable)
                    out.push(files[j].name)
            return out
        }
        function show(p, text) {
            path = p
            original = text
            orderSteps.clear()
            var list = payloads.autoloadSteps(text)
            for (var i = 0; i < list.length; ++i)
                orderSteps.append({ name: list[i].name, delayMs: list[i].delayMs })
            revision = 0
            open()
        }
        function touch() { revision += 1 }
        function addStep(name) {
            orderSteps.append({ name: name, delayMs: 0 })
            touch()
        }
        function steps() {
            var out = []
            for (var i = 0; i < orderSteps.count; ++i)
                out.push({ name: orderSteps.get(i).name, delayMs: orderSteps.get(i).delayMs })
            return out
        }
        title: qsTr("%1: order and waits").arg(orderDialog.listTitle)
        size: "medium"
        contentItem: GlassDialog.Body {
            spacing: Theme.space3
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeBody
                text: qsTr("They start from the top. The wait holds one back, in milliseconds (1000 is one second): "
                           + "for a payload that needs the one before it running first.")
            }
            ListView {
                id: stepList
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, Theme.dialogListMaxHeight)
                visible: orderSteps.count > 0
                clip: true
                spacing: Theme.space1
                boundsBehavior: Flickable.StopAtBounds
                model: orderSteps
                delegate: RowLayout {
                    id: stepRow
                    required property int index
                    required property string name
                    required property int delayMs
                    width: stepList.width
                    height: Theme.rowHeight
                    spacing: Theme.space2
                    Tag {
                        text: String(stepRow.index + 1)
                        mono: true
                    }
                    ElideText {
                        Layout.fillWidth: true
                        elide: Text.ElideMiddle
                        text: stepRow.name
                        font: Theme.typeMono
                    }
                    Text { textFormat: Text.PlainText; text: qsTr("wait"); color: Theme.textSecondary; font: Theme.typeCaption }
                    StyledField {
                        Layout.preferredWidth: Theme.factLabelWidth - Theme.space4
                        horizontalAlignment: TextInput.AlignRight
                        mono: true
                        inputMethodHints: Qt.ImhDigitsOnly
                        validator: IntValidator { bottom: 0; top: 600000 }
                        Accessible.name: qsTr("wait") + " " + stepRow.name
                        Component.onCompleted: text = stepRow.delayMs
                        onTextEdited: {
                            orderSteps.setProperty(stepRow.index, "delayMs", parseInt(text) || 0)
                            orderDialog.touch()
                        }
                    }
                    Text { textFormat: Text.PlainText; text: qsTr("ms"); color: Theme.textSecondary; font: Theme.typeCaption }
                    StyledToolButton {
                        chip: true
                        iconName: "arrow-up"
                        enabled: stepRow.index > 0
                        Accessible.name: qsTr("Start it earlier")
                        onClicked: { orderSteps.move(stepRow.index, stepRow.index - 1, 1); orderDialog.touch() }
                    }
                    StyledToolButton {
                        chip: true
                        iconName: "arrow-down"
                        enabled: stepRow.index < orderSteps.count - 1
                        Accessible.name: qsTr("Start it later")
                        onClicked: { orderSteps.move(stepRow.index, stepRow.index + 1, 1); orderDialog.touch() }
                    }
                    StyledToolButton {
                        chip: true
                        iconName: "close"
                        danger: true
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Take it out: it no longer starts by itself")
                        ToolTip.delay: Theme.tooltipDelay
                        Accessible.name: ToolTip.text
                        onClicked: { orderSteps.remove(stepRow.index); orderDialog.touch() }
                    }
                }
            }
            Text {
                textFormat: Text.PlainText
                visible: orderSteps.count === 0
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeBody
                text: qsTr("Nothing starts by itself from here yet.")
            }
            StyledButton {
                id: addStepButton
                chip: true
                iconName: "plus"
                text: qsTr("Add a file from the folder")
                enabled: orderDialog.unlisted.length > 0
                onClicked: addStepMenu.openFrom(addStepButton)
            }
        }
        footer: GlassDialog.Footer {
            leading: ElideText {
                Layout.fillWidth: true
                text: orderDialog.path
                color: Theme.textSecondary
                font: Theme.typeMonoSmall
            }
            StyledButton {
                text: qsTr("Cancel")
                onClicked: orderDialog.close()
            }
            StyledButton {
                text: qsTr("Save on the console")
                iconName: "save"
                primary: true
                enabled: orderDialog.revision > 0 && !payloads.busy
                onClicked: {
                    payloads.saveText(orderDialog.path, payloads.autoloadText(orderDialog.steps(), orderDialog.original))
                    orderDialog.close()
                }
            }
        }
    }
}
