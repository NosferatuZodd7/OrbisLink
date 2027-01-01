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

    readonly property bool online: payloads.online
    readonly property bool ps5: payloads.kind === "ps5"
    // Its jailbreak runs on both, and it never said which it is.
    readonly property bool unknownKind: online && payloads.kind === ""
    // 0: what is on the console; 1: the library (PS5).
    property int tab: typeof demoView !== "undefined" && demoView === "payloads-library" ? 1 : 0
    readonly property bool library: ps5 && tab === 1
    property string search: ""
    property string category: "all"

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
            return qsTr("The payloads Payload Guest lists. ▶ sends one to GoldHEN's BinLoader (port 9090).")
        case "goldhen-plugins":
            return qsTr("Switched on: the plugin loads with every game ([default] in plugins.ini).")
        case "etahen-payloads":
            return qsTr("Switched on: it starts every time etaHEN loads. ▶ runs one now (port 9021).")
        case "etahen-plugins":
            return qsTr("Switched on: it starts every time etaHEN loads.")
        case "nexhen-payloads":
            return qsTr("Which ones start by themselves, and in what order, is set in nexHEN's toolbox. "
                        + "▶ runs one now (port 9021).")
        case "nexhen-plugins":
            return qsTr("Which ones load, and with which games, is set in nexHEN's toolbox.")
        case "onionhen-payloads":
            return qsTr("Switched on: it starts every time OnionHEN loads. ▶ runs one now (port 9021).")
        case "onionhen-plugins":
            return qsTr("Switched on: it is marked to start with OnionHEN, whose guide says it starts every plugin "
                        + "in this folder.")
        case "autoloader":
            return qsTr("Switched on: it is in autoload.txt and starts after the exploit, in that order. A list on a USB "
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

    // The head of a plate on this page: a small glass disc with its icon,
    // the name in bold, a count, and the line under it (a path).
    component SectionHead: RowLayout {
        id: head
        property string iconName: ""
        property string title: ""
        property string count: ""
        property string path: ""
        default property alias actions: headActions.data
        Layout.fillWidth: true
        spacing: 12
        Rectangle {
            Layout.alignment: Qt.AlignTop
            implicitWidth: 36
            implicitHeight: 36
            radius: 18
            color: Theme.controlFill
            border.width: 1
            border.color: Theme.light ? Qt.rgba(1, 1, 1, 0.95) : Qt.rgba(1, 1, 1, Theme.glassBorder + 0.10)
            Icon {
                anchors.centerIn: parent
                name: head.iconName
                size: 16
                color: Theme.ink
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    Layout.maximumWidth: implicitWidth + 2 // at exactly its width a long one was cut
                    elide: Text.ElideRight
                    text: head.title
                    color: Theme.ink
                    font.family: Theme.fontDisplay
                    font.pixelSize: Theme.fontCardTitle
                    font.weight: Font.Bold
                    font.letterSpacing: -0.2
                }
                Tag {
                    visible: head.count.length > 0
                    text: head.count
                    mono: true
                }
                Item { Layout.fillWidth: true }
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: head.path.length > 0
                elide: Text.ElideMiddle
                text: head.path
                color: Theme.textSecondary
                font.pixelSize: 11
                font.family: Theme.fontMono
            }
        }
        RowLayout {
            id: headActions
            Layout.alignment: Qt.AlignTop
            spacing: 6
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

        // ── the page's head: which console, which jailbreak, and the two
        // actions that do not depend on a folder
        PageHeader {
            id: pageHeader
            visible: root.framed
            eyebrow: qsTr("Console tools")
            title: qsTr("Payloads")
            subtitle: payloads.busy && payloads.status.length > 0 ? payloads.status
                    : root.unknownKind ? payloads.enabler
                    : root.ps5 ? "PS5" + (payloads.enabler.length > 0 ? " · " + payloads.enabler : "")
                    : qsTr("PS4 · GoldHEN")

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

            StyledButton {
                anchors.verticalCenter: parent.verticalCenter
                id: consoleChip
                chip: true
                iconName: "gamepad"
                text: payloads.targetName + (payloads.consoles.length > 1 ? "  ▾" : "")
                width: Math.min(implicitWidth, 220)
                enabled: !payloads.busy
                ToolTip.visible: hovered
                ToolTip.text: payloads.consoles.length > 1 ? qsTr("The console shown: click for another")
                                                           : qsTr("The console shown")
                onClicked: if (payloads.consoles.length > 1) consoleMenu.popup(consoleChip, 0, consoleChip.height + 4)
            }
            StyledButton {
                anchors.verticalCenter: parent.verticalCenter
                iconName: "upload"
                text: qsTr("Send from this PC…")
                // The page's one solid button, except in the library, where
                // an update waiting is what stands out.
                primary: !root.library
                enabled: !payloads.busy && payloads.target.length > 0
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Run a payload from this PC on the console now, without copying it there")
                onClicked: pcPayloadDialog.open()
            }
            StyledToolButton {
                anchors.verticalCenter: parent.verticalCenter
                iconName: payloads.busy || (root.library && payloads.catalogLoading) ? "loader" : "refresh"
                spinning: payloads.busy || (root.library && payloads.catalogLoading)
                enabled: root.library ? !payloads.catalogLoading : !payloads.busy
                ToolTip.visible: hovered
                ToolTip.text: root.library ? qsTr("Read the payload list again") : qsTr("Read the console again")
                Accessible.name: ToolTip.text
                onClicked: {
                    root.probeConsoles()
                    if (root.library)
                        payloads.refreshCatalog()
                    payloads.refresh()
                }
            }
        }

        // ── on the console | the library (PS5): a segmented row of tabs
        RowLayout {
            visible: root.ps5
            Layout.fillWidth: true
            Layout.topMargin: -4
            spacing: 12
            TabBar {
                id: pageTabs
                Layout.fillWidth: false
                currentIndex: root.tab
                onCurrentIndexChanged: root.tab = currentIndex
                padding: 3
                spacing: 2
                background: ShelfTile.TabTrack {}
                StyledTab {
                    width: implicitWidth
                    leftPadding: 14
                    rightPadding: 14
                    text: qsTr("On the console")
                }
                StyledTab {
                    readonly property int updates: root.countWhere(function (p) { return p.update })
                    width: implicitWidth
                    leftPadding: 14
                    rightPadding: 14
                    text: updates > 0 ? qsTr("Library (%n update(s))", "", updates) : qsTr("Library")
                }
            }
            Item { Layout.fillWidth: true }
            StyledField {
                visible: root.library
                Layout.preferredWidth: 240
                placeholderText: qsTr("Search payloads")
                text: root.search
                onTextChanged: root.search = text
            }
        }

        // A payload did not go, and why the loader may be silent.
        Rectangle {
            visible: payloads.loaderAdvice.length > 0
            Layout.fillWidth: true
            implicitHeight: adviceRow.implicitHeight + 24
            radius: Theme.radius
            color: Theme.alpha(Theme.warn, 0.08)
            border.width: 1
            border.color: Theme.alpha(Theme.warn, 0.4)
            RowLayout {
                id: adviceRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 16
                anchors.rightMargin: 12
                spacing: 12
                Icon { name: "warning"; size: 18; color: Theme.light ? Qt.darker(Theme.warn, 1.3) : Theme.warn }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Theme.text
                    font.pixelSize: 12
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
                }
                StyledButton {
                    visible: payloads.loaderAdvice === "manager"
                    chip: true
                    iconName: "external-link"
                    text: qsTr("Open Payload Manager")
                    onClicked: root.openManager()
                }
            }
        }

        // ── no FTP: nothing to read on the console, though a payload from
        // this PC can still be sent — or not known whose folders to read
        ColumnLayout {
            visible: (!root.online || root.unknownKind) && !root.library
            Layout.fillWidth: true
            Layout.fillHeight: true
            // A layout is no wider than its widest child allows (the text,
            // up to 520): without this it would sit at the left.
            Layout.alignment: Qt.AlignHCenter
            spacing: 10
            Item { Layout.fillHeight: true }
            Image {
                // In a short window the orb goes first.
                visible: root.height > 520
                Layout.alignment: Qt.AlignHCenter
                source: "qrc:/icons/mark.png"
                sourceSize.width: 112
                sourceSize.height: 112
                fillMode: Image.PreserveAspectFit
                opacity: Theme.light ? 0.35 : 0.45
            }
            Text {
                textFormat: Text.PlainText
                Layout.alignment: Qt.AlignHCenter
                text: root.unknownKind ? qsTr("A PS4 or a PS5?") : qsTr("No FTP to read the console with")
                color: Theme.ink
                font.family: Theme.fontDisplay
                font.pixelSize: Theme.fontHeading
                font.weight: Font.Bold
            }
            Text {
                textFormat: Text.PlainText
                Layout.alignment: Qt.AlignHCenter
                Layout.maximumWidth: 520
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: 13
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
            }
            StyledButton {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 6
                iconName: "refresh"
                text: qsTr("Read the console again")
                enabled: !payloads.busy
                onClicked: { root.probeConsoles(); payloads.refresh() }
            }
            Item { Layout.fillHeight: true }
        }

        // ── the folders, the settings files and what the payloads said
        Flickable {
            id: body
            visible: !root.library && root.online && !root.unknownKind
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: sections.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            ColumnLayout {
                id: sections
                width: body.width - 14
                spacing: 16

                // Reading: the shape of the folders about to come.
                Repeater {
                    model: payloads.busy && payloads.folders.length === 0 ? 4 : 0
                    SkeletonRow {
                        required property int index
                        Layout.fillWidth: true
                        delay: index * 80
                    }
                }

                // The first reading broke: nothing of the console is known.
                StyledButton {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 40
                    visible: payloads.scanned && !payloads.busy && payloads.folders.length === 0
                    iconName: "refresh"
                    text: qsTr("Read the console again")
                    onClicked: payloads.refresh()
                }

                // At a glance: how many payloads the console holds, how many
                // start by themselves, and in how many folders.
                RowLayout {
                    visible: payloads.folders.length > 0
                    Layout.fillWidth: true
                    spacing: 12
                    Repeater {
                        model: [
                            { icon: "zap", label: qsTr("Payloads"), value: root.overview.files },
                            { icon: "play", label: qsTr("Auto-start"), value: root.overview.auto },
                            { icon: "folder", label: qsTr("Folders"), value: root.overview.folders }
                        ]
                        Plate {
                            required property var modelData
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            implicitHeight: 74
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 16
                                anchors.rightMargin: 12
                                spacing: 12
                                Rectangle {
                                    implicitWidth: 36
                                    implicitHeight: 36
                                    radius: 18
                                    color: Theme.controlFill
                                    border.width: 1
                                    border.color: Theme.light ? Qt.rgba(1, 1, 1, 0.95) : Qt.rgba(1, 1, 1, Theme.glassBorder + 0.10)
                                    Icon {
                                        anchors.centerIn: parent
                                        name: modelData.icon
                                        size: 16
                                        color: Theme.ink
                                    }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0
                                    Text {
                                        textFormat: Text.PlainText
                                        text: modelData.value
                                        color: Theme.ink
                                        font.family: Theme.fontDisplay
                                        font.pixelSize: 22
                                        font.weight: Font.Bold
                                        font.letterSpacing: -0.3
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                        text: modelData.label
                                        color: Theme.textSecondary
                                        font.pixelSize: 11
                                    }
                                }
                            }
                        }
                    }
                }

                // Each folder: a plate with its head, what switching on
                // means there, and its files in a hairline list.
                Repeater {
                    model: root.online ? payloads.folders : []

                    Plate {
                        id: folderCard
                        required property var modelData
                        Layout.fillWidth: true
                        implicitHeight: folderColumn.implicitHeight + 36

                        ColumnLayout {
                            id: folderColumn
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 18
                            spacing: 10

                            SectionHead {
                                iconName: root.folderIcon(folderCard.modelData.id)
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
                                    onClicked: {
                                        addDialog.folderId = folderCard.modelData.id
                                        addDialog.open()
                                    }
                                }
                            }
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                Layout.leftMargin: 48
                                wrapMode: Text.WordWrap
                                color: Theme.textSecondary
                                font.pixelSize: 12
                                text: folderCard.modelData.exists
                                      ? root.folderNote(folderCard.modelData)
                                      : qsTr("Not on this console yet. Adding a file makes the folder.")
                            }

                            // The files, one per line under a hairline.
                            ColumnLayout {
                                visible: folderCard.modelData.files.length > 0
                                Layout.fillWidth: true
                                Layout.topMargin: 2
                                spacing: 0
                                Rectangle {
                                    Layout.fillWidth: true
                                    implicitHeight: 1
                                    color: Theme.glassEdge
                                }

                                Repeater {
                                    model: folderCard.modelData.files

                                    Rectangle {
                                        id: fileRow
                                        required property var modelData
                                        required property int index
                                        // What it does: the payload list's words, what is
                                        // known of it, or what kind of file it is.
                                        readonly property string about: (modelData.description || "").length > 0
                                                                        ? modelData.description : (modelData.typeNote || "")
                                        Layout.fillWidth: true
                                        implicitHeight: about.length > 0 ? 56 : 46
                                        radius: Theme.radiusSmall
                                        color: rowHover.hovered ? Theme.controlFill : "transparent"
                                        Behavior on color { ColorAnimation { duration: Theme.fast } }
                                        HoverHandler { id: rowHover }

                                        // The hairline under each but the last.
                                        Rectangle {
                                            visible: fileRow.index < folderCard.modelData.files.length - 1
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.bottom: parent.bottom
                                            anchors.leftMargin: 60
                                            height: 1
                                            color: Theme.glassEdge
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 8
                                            anchors.rightMargin: 4
                                            spacing: 12

                                            // Starts by itself, where the folder allows it;
                                            // the same width either way, so names line up.
                                            Item {
                                                Layout.preferredWidth: 40
                                                Layout.preferredHeight: 24
                                                StyledCheck {
                                                    anchors.fill: parent
                                                    visible: folderCard.modelData.autoStart !== "none"
                                                    checked: fileRow.modelData.autoStart
                                                    enabled: !payloads.busy && !folderCard.modelData.readOnly
                                                    Accessible.name: qsTr("Start %1 by itself").arg(fileRow.modelData.name)
                                                    ToolTip.visible: hovered
                                                    ToolTip.text: checked ? qsTr("Starts by itself: click to stop that")
                                                                          : qsTr("Click to start it by itself")
                                                    onToggled: {
                                                        if (checked && root.asksAutoStart(fileRow.modelData.name, fileRow.modelData.path))
                                                            checked = Qt.binding(() => fileRow.modelData.autoStart)
                                                        else
                                                            payloads.setAutoStart(fileRow.modelData.path, checked)
                                                    }
                                                    // A click ends the binding, and a list that did not change makes no new rows.
                                                    onEnabledChanged: if (enabled) checked = Qt.binding(() => fileRow.modelData.autoStart)
                                                }
                                                Icon {
                                                    anchors.centerIn: parent
                                                    visible: folderCard.modelData.autoStart === "none"
                                                    name: "file"
                                                    size: 16
                                                    color: Theme.textSecondary
                                                }
                                            }
                                            // Its picture, from the library; a drawn sign for one it does not know.
                                            Item {
                                                visible: payloads.kind === "ps5"
                                                Layout.preferredWidth: 28
                                                Layout.preferredHeight: 28
                                                CoverArt {
                                                    id: fileArt
                                                    anchors.fill: parent
                                                    visible: ready
                                                    picture: fileRow.modelData.picture || ""
                                                    radius: 7
                                                    edge: false
                                                }
                                                Icon {
                                                    anchors.centerIn: parent
                                                    visible: !fileArt.ready
                                                    name: "zap"
                                                    size: 15
                                                    color: Theme.textSecondary
                                                }
                                            }
                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 2
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 8
                                                    // A file's name: in the mono, as on the console.
                                                    Text {
                                                        textFormat: Text.PlainText
                                                        Layout.fillWidth: implicitWidth > width
                                                        Layout.maximumWidth: implicitWidth
                                                        elide: Text.ElideMiddle
                                                        text: fileRow.modelData.name
                                                        color: fileRow.modelData.autoStart || folderCard.modelData.autoStart === "none"
                                                               ? Theme.ink : Theme.text
                                                        font.family: Theme.fontMono
                                                        font.pixelSize: 12
                                                        font.weight: Font.Medium
                                                    }
                                                    Tag {
                                                        visible: fileRow.modelData.version.length > 0
                                                        // What a file on the console says of itself: any length.
                                                        text: fileRow.modelData.version.substring(0, 24)
                                                        mono: true
                                                    }
                                                    Tag {
                                                        visible: fileRow.modelData.critical
                                                        text: qsTr("the jailbreak")
                                                        tone: "brass"
                                                        solid: true
                                                    }
                                                    Item { Layout.fillWidth: true }
                                                }
                                                Text {
                                                    id: aboutText
                                                    textFormat: Text.PlainText
                                                    Layout.fillWidth: true
                                                    visible: fileRow.about.length > 0
                                                    elide: Text.ElideRight
                                                    text: fileRow.about
                                                    color: Theme.textSecondary
                                                    // Only the kind of file it is: quieter.
                                                    opacity: (fileRow.modelData.description || "").length > 0 ? 1 : 0.8
                                                    font.pixelSize: 11
                                                    ToolTip.visible: aboutHover.hovered && aboutText.truncated
                                                    ToolTip.text: fileRow.about
                                                    HoverHandler { id: aboutHover }
                                                }
                                            }
                                            // Its authors' page, for the ones whose page is known.
                                            StyledToolButton {
                                                visible: (fileRow.modelData.source || "").length > 0
                                                iconName: "external-link"
                                                ToolTip.visible: hovered
                                                ToolTip.text: qsTr("Its page, at its author's")
                                                Accessible.name: ToolTip.text
                                                onClicked: Qt.openUrlExternally(fileRow.modelData.source)
                                            }
                                            Text {
                                                textFormat: Text.PlainText
                                                text: root.sizeText(fileRow.modelData.size)
                                                color: Theme.textSecondary
                                                font.family: Theme.fontMono
                                                font.pixelSize: 11
                                            }
                                            StyledToolButton {
                                                visible: fileRow.modelData.sendable
                                                iconName: "play"
                                                enabled: !payloads.busy
                                                ToolTip.visible: hovered
                                                ToolTip.text: qsTr("Run it now (port %1)").arg(fileRow.modelData.port)
                                                Accessible.name: ToolTip.text
                                                onClicked: payloads.sendFromConsole(fileRow.modelData.path, 0)
                                            }
                                            StyledToolButton {
                                                iconName: "download"
                                                enabled: !payloads.busy
                                                ToolTip.visible: hovered
                                                ToolTip.text: qsTr("Download to this PC")
                                                Accessible.name: ToolTip.text
                                                onClicked: payloads.download(fileRow.modelData.path)
                                            }
                                            StyledToolButton {
                                                visible: !folderCard.modelData.readOnly
                                                iconName: "pencil"
                                                enabled: !payloads.busy
                                                ToolTip.visible: hovered
                                                ToolTip.text: qsTr("Rename")
                                                Accessible.name: ToolTip.text
                                                onClicked: renameDialog.ask(fileRow.modelData)
                                            }
                                            StyledToolButton {
                                                visible: !folderCard.modelData.readOnly
                                                iconName: "trash"
                                                danger: true
                                                enabled: !payloads.busy
                                                ToolTip.visible: hovered
                                                ToolTip.text: qsTr("Delete from the console…")
                                                Accessible.name: ToolTip.text
                                                onClicked: deleteDialog.ask(fileRow.modelData)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // ── settings files: plugins.ini, autoload.txt, config.ini…
                Plate {
                    visible: root.online && payloads.configs.length > 0
                    Layout.fillWidth: true
                    implicitHeight: configColumn.implicitHeight + 36

                    ColumnLayout {
                        id: configColumn
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 18
                        spacing: 8
                        SectionHead {
                            iconName: "settings"
                            title: qsTr("Settings files")
                        }
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: 1
                            color: Theme.glassEdge
                        }
                        Repeater {
                            model: payloads.configs
                            RowLayout {
                                id: configRow
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 10
                                Icon {
                                    name: "file"
                                    size: 14
                                    color: Theme.textSecondary
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    Layout.fillWidth: true
                                    elide: Text.ElideMiddle
                                    text: configRow.modelData.path
                                    color: configRow.modelData.exists ? Theme.ink : Theme.textSecondary
                                    font.pixelSize: 12
                                    font.family: Theme.fontMono
                                }
                                Tag {
                                    visible: !configRow.modelData.exists
                                    text: qsTr("not there yet")
                                }
                                StyledButton {
                                    chip: true
                                    iconName: "pencil"
                                    text: qsTr("Edit")
                                    enabled: !payloads.busy
                                    onClicked: payloads.loadText(configRow.modelData.path)
                                }
                            }
                        }
                    }
                }

                // ── what the payloads said: a log, so a sunken well
                Plate {
                    visible: payloads.output.length > 0
                    sunken: true
                    Layout.fillWidth: true
                    implicitHeight: outputColumn.implicitHeight + 32

                    ColumnLayout {
                        id: outputColumn
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 16
                        spacing: 8
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            Icon { name: "terminal"; size: 14; color: Theme.brass }
                            Eyebrow {
                                Layout.fillWidth: true
                                text: qsTr("What the console answered")
                            }
                            StyledButton {
                                chip: true
                                text: qsTr("Clear")
                                onClicked: payloads.clearOutput()
                            }
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            wrapMode: Text.WrapAnywhere
                            text: payloads.output.slice(-40).join("\n")
                            color: Theme.text
                            font.pixelSize: 12
                            font.family: Theme.fontMono
                            lineHeight: 1.15
                        }
                    }
                }

                Item { implicitHeight: 4 }
            }
        }

        // ── the library (PS5)
        ColumnLayout {
            visible: root.library
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12

            Flow {
                visible: payloads.catalog.length > 0
                Layout.fillWidth: true
                spacing: 6
                FilterPill {
                    chosen: root.category === "all"
                    text: qsTr("All")
                    count: String(payloads.catalog.length)
                    onClicked: root.category = "all"
                }
                Repeater {
                    model: root.library ? root.categories() : []
                    FilterPill {
                        required property string modelData
                        chosen: root.category === modelData
                        text: modelData
                        onClicked: root.category = modelData
                    }
                }
                FilterPill {
                    readonly property int n: root.countWhere(function (p) { return p.installed })
                    visible: n > 0
                    iconName: "check"
                    chosen: root.category === "installed"
                    text: qsTr("Installed", "filter: the payloads on the console")
                    count: String(n)
                    onClicked: root.category = "installed"
                }
                FilterPill {
                    readonly property int n: root.countWhere(function (p) { return p.update })
                    visible: n > 0
                    iconName: "arrow-up"
                    chosen: root.category === "updates"
                    text: qsTr("Updates")
                    count: String(n)
                    onClicked: root.category = "updates"
                }
            }

            // Could not read the list (perhaps showing last time's).
            Rectangle {
                visible: payloads.catalogError.length > 0 && !payloads.catalogLoading
                Layout.fillWidth: true
                implicitHeight: catalogErrorRow.implicitHeight + 24
                radius: Theme.radius
                color: Theme.alpha(Theme.warn, 0.08)
                border.width: 1
                border.color: Theme.alpha(Theme.warn, 0.4)
                RowLayout {
                    id: catalogErrorRow
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 16
                    anchors.rightMargin: 12
                    spacing: 12
                    Icon { name: "warning"; size: 18; color: Theme.light ? Qt.darker(Theme.warn, 1.3) : Theme.warn }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Theme.text
                        font.pixelSize: 12
                        text: payloads.catalogError
                              + (payloads.catalogOffline ? " " + qsTr("Shown: the list from last time.") : "")
                    }
                    StyledButton {
                        chip: true
                        iconName: "refresh"
                        text: qsTr("Try again")
                        onClicked: payloads.refreshCatalog()
                    }
                }
            }

            // What the last payload run said (all of it under "On the console").
            Plate {
                visible: payloads.output.length > 0
                sunken: true
                Layout.fillWidth: true
                Layout.rightMargin: 14
                implicitHeight: libraryOutput.implicitHeight + 22
                RowLayout {
                    id: libraryOutput
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 14
                    anchors.rightMargin: 10
                    spacing: 10
                    Icon { name: "terminal"; size: 14; color: Theme.brass; Layout.alignment: Qt.AlignTop; Layout.topMargin: 2 }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.WrapAnywhere
                        maximumLineCount: 4
                        elide: Text.ElideRight
                        text: payloads.output.slice(-4).join("\n")
                        color: Theme.text
                        font.pixelSize: 12
                        font.family: Theme.fontMono
                    }
                    StyledButton {
                        chip: true
                        text: qsTr("Clear")
                        Layout.alignment: Qt.AlignTop
                        onClicked: payloads.clearOutput()
                    }
                }
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                // Reading the list: the shape of the rows about to come.
                Column {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.rightMargin: 14
                    y: libraryList.headerItem ? libraryList.headerItem.height : 0
                    visible: payloads.catalogLoading && payloads.catalog.length === 0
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

                // The payloads: a card of glass each, the name in bold.
                ListView {
                    id: libraryList
                    anchors.fill: parent
                    clip: true
                    spacing: 10
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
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

                    // It scrolls with the cards: above them, it left no room
                    // for one in a small window.
                    header: Column {
                        width: libraryList.width - 14
                        spacing: 12
                        bottomPadding: 12
                        property real was: 0
                        // At the top, a note that comes in is seen.
                        onHeightChanged: {
                            if (libraryList.contentY <= y + height - was)
                                libraryList.positionViewAtBeginning()
                            was = height
                        }

                        Text {
                            textFormat: Text.PlainText
                            width: parent.width
                            wrapMode: Text.WordWrap
                            color: Theme.textSecondary
                            font.pixelSize: 12
                            text: payloads.catalogLoading && payloads.catalog.length === 0
                                  ? qsTr("Reading the payload list…")
                                  : !root.online
                                    ? qsTr("%1's FTP is not answering: installing needs it. ▶ runs a payload without it.")
                                      .arg(payloads.targetName)
                                    : qsTr("The payloads PLK's Payload Manager lists, each one checked against its "
                                           + "SHA-256. ▶ runs one now; installing puts it in a folder on the console, "
                                           + "in place of an older copy there.")
                                      + (payloads.catalogDate.length > 0
                                         ? " " + qsTr("The list is made once a day (this one: %1); what is newer comes from its author.")
                                                 .arg(payloads.catalogDate) : "")
                        }

                        // A tool from its author's release that could not be checked.
                        Text {
                            visible: payloads.catalogNote.length > 0 && !payloads.catalogLoading
                            width: parent.width
                            wrapMode: Text.WordWrap
                            textFormat: Text.PlainText
                            color: Theme.textSecondary
                            font.pixelSize: 12
                            text: payloads.catalogNote
                        }

                        ColumnLayout {
                            visible: libraryList.count === 0 && payloads.catalog.length > 0
                            anchors.horizontalCenter: parent.horizontalCenter
                            spacing: 8
                            Icon {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: 20
                                name: "search"
                                size: 22
                                color: Theme.textSecondary
                            }
                            Text {
                                textFormat: Text.PlainText
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("No payload here.")
                                color: Theme.ink
                                font.family: Theme.fontDisplay
                                font.pixelSize: Theme.fontHeading
                                font.weight: Font.Bold
                            }
                            StyledButton {
                                Layout.alignment: Qt.AlignHCenter
                                visible: root.category !== "all" || root.search.length > 0
                                text: qsTr("Show all")
                                onClicked: { root.category = "all"; root.search = "" }
                            }
                        }
                    }

                    delegate: Plate {
                        id: payloadCard
                        required property int index
                        readonly property var modelData: libraryList.shown[Math.max(index, 0)]
                        width: libraryList.width - 14
                        implicitHeight: payloadRow.implicitHeight + 32
                        hoverable: true
                        // An update waiting: the card's edge in the accent.
                        border.color: modelData.update ? Theme.alpha(Theme.accent, hovered ? 0.75 : 0.5)
                                    : hovered ? (Theme.light ? Qt.rgba(1, 1, 1, 1) : Qt.rgba(1, 1, 1, Theme.glassBorder + 0.16))
                                    : Theme.light ? Qt.rgba(1, 1, 1, 0.80) : Theme.glassEdge

                        // Under this width the transfers take the page's right
                        // side or float over it (Main's panelFloats): the
                        // buttons go under the text, on the left.
                        readonly property bool stacked: width < 910
                        GridLayout {
                            id: payloadRow
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.leftMargin: 16
                            anchors.rightMargin: 12
                            columnSpacing: 14
                            rowSpacing: 8

                            // Its sign: a glass disc, the accent when it is on
                            // the console.
                            Rectangle {
                                Layout.alignment: Qt.AlignTop
                                implicitWidth: 40
                                implicitHeight: 40
                                radius: payloadArt.ready ? 10 : 20
                                color: Theme.controlFill
                                border.width: 1
                                border.color: payloadCard.modelData.installed ? Theme.alpha(Theme.accent, 0.55)
                                            : Theme.light ? Qt.rgba(1, 1, 1, 0.95) : Qt.rgba(1, 1, 1, Theme.glassBorder + 0.10)
                                CoverArt {
                                    id: payloadArt
                                    anchors.fill: parent
                                    anchors.margins: 1
                                    visible: ready
                                    picture: payloadCard.modelData.picture || ""
                                    radius: 9
                                    edge: false
                                }
                                Icon {
                                    anchors.centerIn: parent
                                    visible: !payloadArt.ready
                                    name: "zap"
                                    size: 17
                                    color: payloadCard.modelData.installed ? (Theme.light ? Qt.darker(Theme.accent, 1.3) : Theme.accent) : Theme.ink
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 4
                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Text {
                                        textFormat: Text.PlainText
                                        width: Math.min(implicitWidth, parent.width)
                                        height: 22
                                        verticalAlignment: Text.AlignVCenter
                                        elide: Text.ElideRight
                                        text: payloadCard.modelData.name
                                        color: Theme.ink
                                        font.family: Theme.fontDisplay
                                        font.pixelSize: 16
                                        font.weight: Font.Bold
                                        font.letterSpacing: -0.2
                                    }
                                    Tag {
                                        visible: payloadCard.modelData.version.length > 0
                                        text: payloadCard.modelData.version
                                        mono: true
                                    }
                                    Tag {
                                        visible: payloadCard.modelData.installed
                                        tone: payloadCard.modelData.update ? "accent" : "ok"
                                        iconName: payloadCard.modelData.update ? "arrow-up" : "check"
                                        text: payloadCard.modelData.update
                                              ? qsTr("Update: %1 → %2").arg(payloadCard.modelData.installedVersion.substring(0, 24))
                                                .arg(payloadCard.modelData.version)
                                              : payloadCard.modelData.differs
                                                ? qsTr("Installed: %1").arg(payloadCard.modelData.installedVersion.substring(0, 24))
                                                : qsTr("Installed", "a payload on the console")
                                    }
                                    Tag {
                                        visible: payloads.ps5Firmware > 0
                                                 && ((payloadCard.modelData.newestFirmware || 0) > 0
                                                     && payloads.ps5Firmware > payloadCard.modelData.newestFirmware
                                                     || payloads.ps5Firmware < (payloadCard.modelData.oldestFirmware || 0))
                                        tone: "warn"
                                        iconName: "warning"
                                        text: qsTr("May not work on this console's firmware")
                                    }
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: payloadCard.modelData.description
                                    color: Theme.text
                                    font.pixelSize: 12
                                }
                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Text {
                                        textFormat: Text.PlainText
                                        text: payloadCard.modelData.category
                                        color: Theme.brass
                                        font.pixelSize: Theme.fontEyebrow
                                        font.weight: Font.Bold
                                        font.letterSpacing: Theme.eyebrowSpacing
                                        font.capitalization: Font.AllUppercase
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        visible: payloadCard.modelData.lastUpdate.length > 0
                                        text: payloadCard.modelData.lastUpdate
                                        color: Theme.textSecondary
                                        font.family: Theme.fontMono
                                        font.pixelSize: 11
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        visible: payloadCard.modelData.from.length > 0
                                        text: payloadCard.modelData.from
                                        color: Theme.textSecondary
                                        font.pixelSize: 11
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        width: Math.min(implicitWidth, parent.width)
                                        visible: payloadCard.modelData.installed
                                        elide: Text.ElideRight
                                        text: qsTr("in %1").arg(root.copyLine(payloadCard.modelData))
                                        color: Theme.textSecondary
                                        font.pixelSize: 11
                                    }
                                }
                                // A tool from its author's own release: where from,
                                // its licence, and whether new versions need asking.
                                RowLayout {
                                    visible: (payloadCard.modelData.origin || "").length > 0
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Text {
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        textFormat: Text.PlainText
                                        text: qsTr("From %1 · licence: %2").arg(payloadCard.modelData.origin || "")
                                              .arg((payloadCard.modelData.licence || "").length > 0
                                                   ? payloadCard.modelData.licence : qsTr("none stated in its repository"))
                                        color: Theme.textSecondary
                                        font.pixelSize: 11
                                    }
                                    StyledCheck {
                                        objectName: "autoUpdateSwitch"
                                        Layout.fillWidth: false
                                        visible: payloadCard.modelData.agreed === true
                                        text: qsTr("Update automatically")
                                        checked: payloadCard.modelData.autoUpdate === true
                                        ToolTip.visible: hovered
                                        ToolTip.text: qsTr("Newer versions are downloaded without asking again, still "
                                                           + "checked against the SHA-256 of their release.")
                                        onToggled: payloads.setAutoUpdate(payloadCard.modelData.name, checked)
                                    }
                                }
                            }
                            RowLayout {
                                Layout.row: payloadCard.stacked ? 1 : 0
                                Layout.column: payloadCard.stacked ? 1 : 2
                                Layout.fillWidth: false
                                spacing: 14
                                StyledToolButton {
                                    visible: payloadCard.modelData.source.length > 0
                                    iconName: "external-link"
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Its page, at its author's")
                                    Accessible.name: ToolTip.text
                                    onClicked: Qt.openUrlExternally(payloadCard.modelData.source)
                                }
                                StyledToolButton {
                                    visible: payloadCard.modelData.sendable
                                    iconName: "play"
                                    enabled: !payloads.busy && payloads.target.length > 0
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Run it now, without installing it (port %1)")
                                                  .arg(payloadCard.modelData.port)
                                    Accessible.name: ToolTip.text
                                    onClicked: payloadCard.modelData.askFirst
                                               ? fetchConsent.ask(payloadCard.modelData, "")
                                               : payloads.runFromCatalog(payloadCard.modelData.name)
                                }
                                StyledButton {
                                    id: installButton
                                    iconName: payloadCard.modelData.update ? "arrow-up" : "download"
                                    text: payloadCard.modelData.update ? qsTr("Update…")
                                          : payloadCard.modelData.installed && !payloadCard.modelData.differs
                                            ? qsTr("Install again…") : qsTr("Install…")
                                    primary: payloadCard.modelData.update
                                    enabled: !payloads.busy && root.online && payloads.folders.length > 0 // none when the reading was cut
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Put it in a folder on the console")
                                    onClicked: installMenu.ask(payloadCard.modelData, installButton)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // ───────────────────────────── menus and dialogs

    // Where a payload from the library goes.
    Menu {
        id: installMenu
        property var payload: ({ name: "", filename: "", copies: [] })
        property var choices: []
        function ask(p, from) {
            payload = p
            choices = root.installFolders(p.filename)
            popup(from, 0, from.height + 4)
        }
        function copyIn(folderId) {
            for (var i = 0; i < payload.copies.length; ++i)
                if (payload.copies[i].folder === folderId)
                    return payload.copies[i]
            return null
        }
        topPadding: 8
        bottomPadding: 8
        background: ShelfTile.MenuGlass { implicitWidth: 320 }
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
            // "body" alone is the page's (an id of this file).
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

    Menu {
        id: addStepMenu
        topPadding: 8
        bottomPadding: 8
        background: ShelfTile.MenuGlass { implicitWidth: 280 }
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

    Menu {
        id: consoleMenu
        topPadding: 8
        bottomPadding: 8
        background: ShelfTile.MenuGlass { implicitWidth: 280 }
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
    Dialog {
        id: pcPayloadDialog
        property string file: ""
        readonly property string fileName: file.length > 0 ? decodeURIComponent(file.split("/").pop()) : ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(520, parent.width - 32)
        modal: true
        padding: 0
        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            title: qsTr("Run a payload from this PC")
            dialog: pcPayloadDialog
        }
        contentItem: ColumnLayout {
            spacing: 10
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                Layout.topMargin: 6
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: 12
                text: root.ps5
                      ? qsTr("ELF payloads go to the ELF loader (port 9021: elfldr, or the jailbreak's own); .bin to the "
                             + "exploit's loader (9020); .lua to 9026, .jar to 9025, .js to 50000.")
                      : root.unknownKind
                      ? qsTr("The port depends on the console: 9090 on a PS4, 9021 for ELF payloads on a PS5.")
                      : qsTr("Payloads go to GoldHEN's BinLoader, port 9090: turn it on in GoldHEN's settings.")
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                spacing: 10
                StyledButton {
                    iconName: "folder-open"
                    text: pcPayloadDialog.fileName.length > 0 ? pcPayloadDialog.fileName : qsTr("Choose the file…")
                    Layout.fillWidth: true
                    onClicked: pcFileDialog.open()
                }
                Text { textFormat: Text.PlainText; text: qsTr("Port"); color: Theme.textMuted; font.pixelSize: 12 }
                StyledField {
                    id: portField
                    Layout.preferredWidth: 90
                    text: root.ps5 ? "9021" : root.unknownKind ? "" : "9090"
                    inputMethodHints: Qt.ImhDigitsOnly
                    validator: IntValidator { bottom: 1; top: 65535 }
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
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Cancel")
                    onClicked: pcPayloadDialog.close()
                }
                StyledButton {
                    text: qsTr("Send")
                    iconName: "play"
                    primary: true
                    enabled: pcPayloadDialog.file.length > 0 && portField.acceptableInput
                    onClicked: {
                        payloads.sendFromPc(pcPayloadDialog.file, parseInt(portField.text))
                        pcPayloadDialog.close()
                    }
                }
            }
        }
    }

    Dialog {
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
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(460, parent.width - 32)
        modal: true
        padding: 0
        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            title: qsTr("Rename %1").arg(renameDialog.name)
            dialog: renameDialog
        }
        contentItem: ColumnLayout {
            StyledField {
                id: renameField
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                Layout.topMargin: 8
                Layout.bottomMargin: 8
                onAccepted: renameButton.clicked()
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
    }

    Dialog {
        id: deleteDialog
        property var file: ({ name: "", path: "", critical: false })
        function ask(f) {
            file = f
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(480, parent.width - 32)
        modal: true
        padding: 0
        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            title: qsTr("Delete %1 from the console?").arg(deleteDialog.file.name)
            dialog: deleteDialog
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
                text: deleteDialog.file.path.indexOf("/data/nexHEN/") === 0
                      ? qsTr("It goes from the console. If nexHEN starts it by itself, turn that off in its toolbox "
                             + "too. Download it first if you have no other copy.")
                      : qsTr("It goes from the console, and from the lists that start it by itself. Download it "
                             + "first if you have no other copy.")
            }
            Text {
                textFormat: Text.PlainText
                visible: deleteDialog.file.critical === true
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                wrapMode: Text.WordWrap
                color: Theme.error
                font.pixelSize: 13
                font.weight: Font.DemiBold
                text: qsTr("This is the jailbreak itself: without it, GoldHEN does not come back after a "
                           + "restart until it is copied there again.")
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
                Item { Layout.fillWidth: true }
                StyledButton {
                    text: qsTr("Cancel")
                    onClicked: deleteDialog.close()
                }
                StyledButton {
                    text: qsTr("Delete")
                    iconName: "trash"
                    danger: true
                    solid: true
                    onClicked: {
                        payloads.remove(deleteDialog.file.path)
                        deleteDialog.close()
                    }
                }
            }
        }
    }

    // A settings file, as text.
    Dialog {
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
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(760, parent.width - 48)
        height: Math.min(620, parent.height - 48)
        modal: true
        padding: 0
        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            title: editor.path
            dialog: editor
        }
        contentItem: Item {
            ScrollView {
                anchors.fill: parent
                anchors.leftMargin: Theme.dialogMargin
                anchors.rightMargin: Theme.dialogMargin
                anchors.topMargin: 4
                TextArea {
                    id: editorArea
                    wrapMode: TextEdit.NoWrap
                    selectByMouse: true
                    color: Theme.text
                    selectionColor: Theme.alpha(Theme.accent, 0.4)
                    font.family: Theme.fontMono
                    font.pixelSize: 13
                    background: Rectangle {
                        color: Theme.panelAltFill
                        border.color: Theme.border
                        radius: 8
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
                    text: editorArea.text !== editor.original ? qsTr("Changed — saving puts it on the console.") : ""
                    color: Theme.textSecondary
                    font.pixelSize: 12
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
    }

    // An autoload list: which start, in what order, and the wait before each.
    Dialog {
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
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(620, parent.width - 48)
        modal: true
        padding: 0
        Overlay.modal: Rectangle { color: Theme.scrim }
        background: ShelfTile.DialogGlass {}
        header: DialogHeader {
            title: qsTr("%1: order and waits").arg(orderDialog.listTitle)
            dialog: orderDialog
        }
        contentItem: ColumnLayout {
            spacing: 10
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                Layout.topMargin: 6
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: 12
                text: qsTr("They start from the top. The wait holds one back, in milliseconds (1000 is one second): "
                           + "for a payload that needs the one before it running first.")
            }
            ListView {
                id: stepList
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                Layout.preferredHeight: Math.min(contentHeight, 340)
                clip: true
                spacing: 4
                boundsBehavior: Flickable.StopAtBounds
                model: orderSteps
                delegate: Rectangle {
                    id: stepRow
                    required property int index
                    required property string name
                    required property int delayMs
                    width: stepList.width
                    implicitHeight: 44
                    radius: 10
                    color: Theme.panelAltFill
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 4
                        spacing: 8
                        Text {
                            textFormat: Text.PlainText
                            text: (stepRow.index + 1) + "."
                            color: Theme.textSecondary
                            font.pixelSize: 12
                            Layout.preferredWidth: 22
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            elide: Text.ElideMiddle
                            text: stepRow.name
                            color: Theme.text
                            font.pixelSize: 13
                        }
                        Text { textFormat: Text.PlainText; text: qsTr("wait"); color: Theme.textMuted; font.pixelSize: 12 }
                        StyledField {
                            Layout.preferredWidth: 84
                            implicitHeight: 32
                            horizontalAlignment: TextInput.AlignRight
                            inputMethodHints: Qt.ImhDigitsOnly
                            validator: IntValidator { bottom: 0; top: 600000 }
                            Component.onCompleted: text = stepRow.delayMs
                            onTextEdited: {
                                orderSteps.setProperty(stepRow.index, "delayMs", parseInt(text) || 0)
                                orderDialog.touch()
                            }
                        }
                        Text { textFormat: Text.PlainText; text: qsTr("ms"); color: Theme.textMuted; font.pixelSize: 12 }
                        StyledToolButton {
                            iconName: "arrow-up"
                            iconSize: 16
                            enabled: stepRow.index > 0
                            onClicked: { orderSteps.move(stepRow.index, stepRow.index - 1, 1); orderDialog.touch() }
                        }
                        StyledToolButton {
                            iconName: "arrow-down"
                            iconSize: 16
                            enabled: stepRow.index < orderSteps.count - 1
                            onClicked: { orderSteps.move(stepRow.index, stepRow.index + 1, 1); orderDialog.touch() }
                        }
                        StyledToolButton {
                            iconName: "close"
                            iconSize: 16
                            danger: true
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Take it out: it no longer starts by itself")
                            onClicked: { orderSteps.remove(stepRow.index); orderDialog.touch() }
                        }
                    }
                }
            }
            Text {
                textFormat: Text.PlainText
                visible: orderSteps.count === 0
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font.pixelSize: 13
                text: qsTr("Nothing starts by itself from here yet.")
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.dialogMargin
                Layout.rightMargin: Theme.dialogMargin
                StyledButton {
                    id: addStepButton
                    chip: true
                    iconName: "plus"
                    text: qsTr("Add a file from the folder")
                    enabled: orderDialog.unlisted.length > 0
                    onClicked: addStepMenu.popup(addStepButton, 0, addStepButton.height + 4)
                }
                Item { Layout.fillWidth: true }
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
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: orderDialog.path
                    color: Theme.textSecondary
                    font.pixelSize: 11
                    font.family: Theme.fontMono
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
}
