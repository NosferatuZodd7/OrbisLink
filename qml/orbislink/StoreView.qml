// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The homebrew store: the apps of every store turned on, together, as a
// list — prosperostore.net's catalog (checked by its signature), whose apps are
// folders for a jailbroken PS5 (they go to /data/homebrew, where
// ShadowMountPlus puts them on the home screen), and the Homebrew Store
// databases (PKG-Zone, and those added), whose apps are packages installed
// through the queue on the console in use. Each row says what an app is and
// has its one action (Install, Update) in sight; "⋯" has the rest. The app
// picked is shown whole in the inspector beside the list (on a narrow page,
// in a dialog): what it does on the console, its licence and source. An app
// in more than one store asks which store to take it from.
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

    // Which apps: "all", "installed", "updates", or "local" — the app
    // archives of a folder of this PC. `kind` narrows it to one kind
    // ("app", "game"…; "" for all of them).
    property string filter: typeof demoView !== "undefined" && demoView === "store-local" ? "local" : "all"
    property string kind: ""
    property string search: ""
    // Only the apps for one console ("ps4", "ps5"), or for any ("").
    property string platform: ""
    // The app shown in the inspector (or the dialog), by its title ID; until
    // one is picked, the first of the list.
    property string picked: ""
    property bool pickedByHand: false

    function runsOn(app, platform) {
        return platform.length === 0 || (app.platforms !== undefined && app.platforms.indexOf(platform) >= 0)
    }
    function platformCount(platform) {
        var n = 0
        for (var i = 0; i < store.apps.length; ++i)
            if (runsOn(store.apps[i], platform))
                ++n
        return n
    }
    readonly property int ps4Count: platformCount("ps4")
    readonly property int ps5Count: platformCount("ps5")
    // Numbers as the interface's language writes them, not the system's.
    readonly property var numberLocale: Qt.locale(qsTr("en_US", "the locale numbers are written in: pt_PT in Portuguese"))
    // 2706838 → "2.7M", 15234 → "15K": how many times, in short.
    function shortCount(n) {
        if (n >= 1000000)
            return qsTr("%1M", "millions of downloads").arg(Number(n / 1000000).toLocaleString(root.numberLocale, "f", n >= 10000000 ? 0 : 1))
        if (n >= 1000)
            return qsTr("%1K", "thousands of downloads").arg(Number(n / 1000).toLocaleString(root.numberLocale, "f", n >= 10000 ? 0 : 1))
        return String(n)
    }

    readonly property var kinds: {
        var seen = {}
        var list = []
        for (var i = 0; i < store.apps.length; ++i) {
            var k = store.apps[i].kind
            if (k.length > 0 && seen[k] === undefined) {
                seen[k] = true
                list.push(k)
            }
        }
        list.sort()
        return list
    }
    readonly property int installedCount: {
        var n = 0
        for (var i = 0; i < store.apps.length; ++i)
            if (store.apps[i].installed)
                ++n
        return n
    }
    readonly property int updateCount: {
        var n = 0
        for (var i = 0; i < store.apps.length; ++i)
            if (store.apps[i].update)
                ++n
        return n
    }
    readonly property var shown: {
        var needle = search.trim().toLowerCase()
        var list = []
        for (var i = 0; i < store.apps.length; ++i) {
            var a = store.apps[i]
            if (filter === "local") continue
            if (filter === "installed" && !a.installed) continue
            if (filter === "updates" && !a.update) continue
            if (kind.length > 0 && a.kind !== kind) continue
            if (!runsOn(a, platform)) continue
            if (needle.length > 0 && a.name.toLowerCase().indexOf(needle) < 0
                    && a.author.toLowerCase().indexOf(needle) < 0 && a.titleId.toLowerCase().indexOf(needle) < 0)
                continue
            list.push(a)
        }
        list.sort(function (x, y) {
            // The most downloaded first, whatever is shown; those no store
            // counts after them, by name.
            var dx = x.downloads !== undefined ? x.downloads : -1
            var dy = y.downloads !== undefined ? y.downloads : -1
            if (dx !== dy) return dy - dx
            return x.name.localeCompare(y.name)
        })
        return list
    }
    function kindLabel(k) {
        return k === "app" ? qsTr("Apps") : k === "game" ? qsTr("Games") : k === "tool" ? qsTr("Tools")
             : k === "emulator" ? qsTr("Emulators") : k === "media" ? qsTr("Media") : k === "theme" ? qsTr("Themes")
             : k === "mod" ? qsTr("Mods") : k.charAt(0).toUpperCase() + k.slice(1)
    }
    // The stores turned on, by name, and those that could not be read.
    readonly property var storesOn: {
        var names = []
        for (var i = 0; i < store.stores.length; ++i)
            if (store.stores[i].enabled)
                names.push(store.stores[i].name)
        return names
    }
    // The stores an app can come from now, onto the console in use.
    function readySources(app) {
        var list = []
        var sources = app.sources !== undefined ? app.sources : []
        for (var i = 0; i < sources.length; ++i) {
            var s = sources[i]
            if (s.installable && (s.format === "pkg" ? store.canInstallPackages : store.canInstall))
                list.push(s)
        }
        return list
    }
    // Installing: straight away from the one store that can, else asking.
    function installApp(app) {
        // A package already on the console has to come off before the new one
        // goes on (the console does not install a package over itself): asked first.
        // Over an app folder it is the store that asks, once it is known what goes on.
        if (app.installedAs === "pkg")
            replaceDialog.ask(app)
        else
            chooseSource(app)
    }
    function chooseSource(app) {
        var ready = readySources(app)
        if (ready.length === 1)
            store.install(app.titleId, ready[0].store)
        else if (ready.length > 1)
            sourceDialog.ask(app, ready)
    }
    function formatLabel(f) {
        return f === "folder" ? qsTr("app folder") : qsTr("package")
    }
    // Why none of its stores can put it on this console, in a word or two.
    function briefNote(app) {
        var sources = app.sources !== undefined ? app.sources : []
        for (var i = 0; i < sources.length; ++i)
            if (sources[i].brief.length > 0)
                return sources[i].brief
        return qsTr("Not for this console")
    }
    // "45% · 3.2 MB/s" while bytes move (the download, the copy to the
    // PS5); "" in the stages that have none to count.
    function progressLine() {
        if (store.amountText.length === 0)
            return ""
        var percent = qsTr("%1%").arg(Math.floor(Math.min(1, store.progress) * 100))
        return store.speedText.length > 0 ? percent + "  ·  " + store.speedText : percent
    }
    function stageText(stage) {
        return stage === "download" ? qsTr("Downloading…")
             : stage === "verify" ? qsTr("Checking the download…")
             : stage === "remove" ? qsTr("Removing the old version…")
             : stage === "unpack" ? qsTr("Copying to the PS5…")
             : stage === "finish" ? qsTr("Putting it in place…")
             : stage
    }
    // Where an app stands: "soon", "update", "installed", "other" (not for
    // this console) or "" (it can be installed).
    function stateOf(app) {
        return !app.available ? "soon" : app.update ? "update" : app.installed ? "installed"
             : !app.installable ? "other" : ""
    }
    // Its facts on one line: who made it, the version, the size, how many
    // times it was downloaded.
    function versionText(v) {
        return !v ? "" : v.charAt(0) === "v" || v.charAt(0) === "V" ? v : "v" + v
    }
    function factLine(app) {
        return [app.author || "", versionText(app.version), app.size || "",
                app.downloads !== undefined && app.downloads >= 0
                ? qsTr("%1 downloads", "how many times an app was downloaded").arg(shortCount(app.downloads)) : ""]
               .filter(function (t) { return t.length > 0 }).join("  ·  ")
    }

    // The inspector beside the list, from a page wide enough for both;
    // narrower, an app's details open in a dialog.
    readonly property bool wide: content.width >= Theme.stateViewWidth + Theme.cardGap + Theme.inspectorWidth
    readonly property bool inspecting: wide && filter !== "local" && shown.length > 0
    function shows(titleId) {
        for (var i = 0; i < shown.length; ++i)
            if (shown[i].titleId === titleId)
                return true
        return false
    }
    // The inspector always shows an app of the list: the one picked, else the first.
    function follow() {
        if (!inspecting || shown.length === 0)
            return
        var id = pickedByHand && shows(picked) ? picked : shown[0].titleId
        if (id !== picked || store.detail.titleId !== id) {
            picked = id
            store.showDetails(id)
        }
    }
    function pick(titleId) {
        picked = titleId
        pickedByHand = true
        store.showDetails(titleId)
        if (!inspecting)
            detailsDialog.open()
    }
    onShownChanged: follow()
    onInspectingChanged: {
        follow()
        if (inspecting)
            detailsDialog.close()
    }

    // The console an app is for, as a tag: the PS4 in the accent, the PS5
    // in the ink (both in the ink where the accent names things).
    component PlatformTag: Tag {
        required property string platform
        text: platform === "ps4" ? "PS4" : "PS5"
        tone: platform === "ps4" && !Theme.accentLabels ? "accent" : "neutral"
    }

    onVisibleChanged: if (visible && (store.apps.length === 0 || store.consoleUnread) && !store.loading) store.refresh()
    // Shown from the start (a page opened by --demo-view).
    Component.onCompleted: {
        if (!visible)
            return
        visibleChanged()
        if (filter === "local")
            store.scanLocal()
    }
    Connections {
        target: store
        function onFinished(message, error) { toast.show(message, error) }
        function onReplaceAsked(app) { replaceDialog.ask(app) }
        function onUpdateAsked(app) {
            updateConfirm.payload = app
            updateConfirm.heading = qsTr("Is %1 closed on the console?").arg(app.name)
            updateConfirm.open()
        }
        // A console that answered after the page was read, or was chosen
        // since: what it has.
        function onConsolesChanged() { root.readConsole() }
        function onStateChanged() { root.readConsole() }
    }
    function readConsole() {
        if (visible && store.consoleUnread && !store.loading)
            store.refresh()
    }

    // ── the page, straight on the sheet: no panel of its own (in the main
    // area the sheet is the frame; over Remote Play the overlay is)
    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: root.framed ? Theme.space6 : 0
        anchors.rightMargin: root.framed ? Theme.space6 : 0
        anchors.topMargin: root.framed ? Theme.space6 : 0
        anchors.bottomMargin: root.framed ? Theme.space3 : 0
        spacing: 0

        // ── the page's head: how many apps, the console they go to, the
        // stores. Over Remote Play the overlay names the page: only the
        // summary and the actions.
        PageHeader {
            title: root.framed ? qsTr("Homebrew store") : ""
            page: "store"
            rule: false
            subtitle: root.filter === "local" ? qsTr("App archives in a folder on this PC")
                    : store.loading && store.apps.length === 0 ? qsTr("Reading the stores…")
                    : root.storesOn.length === 0 ? qsTr("Every store is turned off")
                    : store.apps.length === 0 && store.error.length > 0 ? qsTr("The catalog could not be read")
                    : qsTr("%n app(s), the most downloaded first", "", store.apps.length)
                      + (store.loading ? "  ·  " + qsTr("still reading…") : "")

            // The console apps go to: the one in use.
            StyledButton {
                id: targetChip
                Layout.alignment: Qt.AlignVCenter
                visible: store.consoles.length > 0
                iconName: "gamepad"
                opensMenu: store.consoles.length > 1
                asIs: true
                text: store.targetName
                maximumWidth: Theme.sideNavWidth
                enabled: store.working.length === 0
                ToolTip.visible: hovered
                ToolTip.text: !enabled && hovered && app.consoleSwitchBlock().length > 0 ? app.consoleSwitchBlock()
                              : enabled && store.consoles.length > 1
                              ? qsTr("Apps are installed on this console, the one in use. Click for another (it becomes the one in use).")
                              : qsTr("Apps are installed on this console")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: if (store.consoles.length > 1) targetMenu.openFrom(targetChip)
            }
            StyledToolButton {
                Layout.alignment: Qt.AlignVCenter
                iconName: store.loading ? "loader" : "refresh"
                spinning: store.loading
                enabled: !store.loading
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Read the stores again")
                ToolTip.delay: Theme.tooltipDelay
                Accessible.name: ToolTip.text
                onClicked: root.filter === "local" ? store.scanLocal() : store.refresh()
            }
            StyledButton {
                Layout.alignment: Qt.AlignVCenter
                subtle: true
                iconName: "sliders"
                text: qsTr("Stores")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("The stores: add one, turn them on and off")
                ToolTip.delay: Theme.tooltipDelay
                onClicked: storesDialog.open()
            }
        }

        // ── where the apps come from: one tag per store turned on (a store
        // that could not be read says so in its tag), and the order forming
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: Theme.space3
            // On "On this PC" too, so the tabs under it stay where they were clicked.
            visible: store.stores.length > 0
            spacing: Theme.space3
            Eyebrow {
                Layout.alignment: Qt.AlignTop
                Layout.preferredHeight: Theme.tagHeight
                verticalAlignment: Text.AlignVCenter
                text: qsTr("Sources")
            }
            Flow {
                Layout.fillWidth: true
                spacing: Theme.space2
                Repeater {
                    model: store.stores
                    Tag {
                        required property var modelData
                        visible: modelData.enabled
                        maximumWidth: Theme.listRowWidth
                        asIs: true
                        text: modelData.name + (modelData.count > 0 ? "  " + modelData.count : "")
                        tone: modelData.error.length > 0 ? "warn" : "ok"
                        iconName: modelData.error.length > 0 ? "warning"
                                : modelData.kind === "catalog" ? "shield-check" : "store"
                        ToolTip.visible: sourceHover.hovered
                        ToolTip.delay: Theme.tooltipDelay
                        ToolTip.text: modelData.error.length === 0 ? modelData.address
                                    : modelData.offline
                                      ? qsTr("%1 did not answer: its apps are the ones kept from last time.").arg(modelData.name)
                                      : qsTr("%1 could not be read: %2").arg(modelData.name).arg(app.plainNetworkError(modelData.error))
                        Accessible.description: ToolTip.text
                        HoverHandler { id: sourceHover; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: storesDialog.open() }
                    }
                }
                // The first time a store's downloads are counted: the order
                // forms as they come (on its own line where it does not fit).
                ElideText {
                    height: Theme.tagHeight
                    width: Math.min(implicitWidth, parent.width)
                    verticalAlignment: Text.AlignVCenter
                    visible: store.countsTotal > 0 && !store.loading
                    text: store.countsWaiting
                          ? qsTr("Ordering by downloads: the store is busy, waiting… %1 of %2").arg(store.countsDone).arg(store.countsTotal)
                          : qsTr("Ordering by downloads… %1 of %2").arg(store.countsDone).arg(store.countsTotal)
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                }
            }
        }

        // ── what is needed, when it is not there
        Banner {
            id: need
            readonly property bool needFtp: store.targetType === "ps5" && !store.canInstall
            // Checked, and no installer answers ("not-applicable": on a PS5).
            readonly property bool needInstaller: store.target === app.consoleAddress
                     && (app.installerState === "unavailable" || app.installerState === "not-applicable")
            // In a short window how to turn one on is behind a button: the
            // lines would leave no room for the apps (the FTP has no such button).
            readonly property bool brief: root.height < (Theme.accentLabels && !needFtp ? 600 : 520)
            // It has a jailbreak, but one that runs on both.
            readonly property bool needType: store.targetType === "" && app.jailbreaks[store.target] !== undefined
            visible: store.consoles.length === 0 || needFtp || needType || needInstaller
            Layout.fillWidth: true
            Layout.topMargin: Theme.space3
            tone: "warn"
            text: store.consoles.length === 0
                  ? qsTr("These apps are for a jailbroken console. Add yours under Settings → Consoles to install them.")
                  : needFtp
                  ? qsTr("%1's FTP is not answering. Turn it on, with kstuff and ShadowMountPlus running, "
                         + "to install app folders; packages wait in the queue for its installer.")
                      .arg(store.targetName)
                    + (brief || store.target !== app.consoleAddress ? "" : "\n" + app.ftpWays)
                  : needType
                  ? qsTr("It is not known whether %1 is a PS4 or a PS5, so app folders are not sent to it. "
                         + "The app learns which once it finds the console on the network, turned on.")
                      .arg(store.targetName)
                    + (brief || !needInstaller ? "" : "\n" + app.installerWays)
                  : qsTr("%1's installer does not answer: packages wait in the queue until it does.").arg(store.targetName)
                    + (brief ? "" : "\n" + app.installerWays)
            StyledButton {
                visible: need.brief && need.needInstaller && !need.needFtp && store.consoles.length > 0
                chip: true
                text: qsTr("How to turn it on")
                onClicked: window.showInstallerHelp()
            }
            StyledButton {
                visible: store.consoles.length === 0
                chip: true
                iconName: "settings"
                text: qsTr("Open the settings")
                onClicked: window.openSettings(0)
            }
        }

        // ── the stores' catalog | the archives on this PC, as tabs; beside
        // them the search and the consoles' filter. When the two do not fit
        // side by side, the search takes a line of its own.
        Item {
            id: tabRow
            Layout.fillWidth: true
            Layout.topMargin: Theme.space4
            readonly property bool stacked: tools.visible && width > 0
                                            && storeTabs.implicitWidth + Theme.space4 + tools.minimumWidth > width
            implicitHeight: storeTabs.implicitHeight + (stacked ? Theme.space3 + tools.implicitHeight : 0)

            // The hairline under the tabs runs the page's width.
            ShelfTile.TabTrack {
                width: tabRow.width
                height: storeTabs.height
            }
            TabBar {
                id: storeTabs
                width: Math.min(implicitWidth, tabRow.width)
                currentIndex: root.filter === "local" ? 1 : 0
                onCurrentIndexChanged: {
                    if ((currentIndex === 1) === (root.filter === "local"))
                        return
                    root.filter = currentIndex === 1 ? "local" : "all"
                    if (currentIndex === 1)
                        store.scanLocal()
                }
                spacing: 0
                background: null
                StyledTab {
                    width: implicitWidth
                    text: qsTr("Catalog") + (store.apps.length > 0 ? "  " + store.apps.length : "")
                }
                StyledTab {
                    width: implicitWidth
                    text: qsTr("On this PC") + (store.localApps.length > 0 ? "  " + store.localApps.length : "")
                }
            }
            RowLayout {
                id: tools
                visible: root.filter !== "local"
                readonly property real minimumWidth: implicitWidth - searchField.implicitWidth + searchField.Layout.minimumWidth
                x: tabRow.width - width
                y: tabRow.stacked ? storeTabs.implicitHeight + Theme.space3 : Math.round((storeTabs.height - height) / 2)
                width: tabRow.stacked ? tabRow.width
                                      : Math.min(implicitWidth, tabRow.width - storeTabs.implicitWidth - Theme.space4)
                spacing: Theme.space2
                StyledField {
                    id: searchField
                    Layout.fillWidth: true
                    Layout.preferredWidth: Theme.placeCard
                    Layout.minimumWidth: Theme.factLabelWidth + Theme.space10
                    search: true
                    placeholderText: qsTr("Search apps")
                    text: root.search
                    onTextChanged: root.search = text
                }
                // Only one console's apps: a click again shows both.
                Repeater {
                    model: ["ps4", "ps5"]
                    FilterPill {
                        required property string modelData
                        readonly property string label: modelData === "ps4" ? "PS4" : "PS5"
                        visible: store.apps.length > 0
                        Layout.alignment: Qt.AlignVCenter
                        iconName: "gamepad"
                        chosen: root.platform === modelData
                        text: label
                        count: String(modelData === "ps4" ? root.ps4Count : root.ps5Count)
                        tip: root.platform === modelData
                             ? qsTr("Showing only the apps for the %1. Click again to show those for both consoles.").arg(label)
                             : qsTr("Show only the apps for the %1").arg(label)
                        onClicked: root.platform = root.platform === modelData ? "" : modelData
                    }
                }
            }
        }

        // ── which apps: all, installed or with an update, and of what kind
        Flow {
            visible: root.filter !== "local" && store.apps.length > 0
            Layout.fillWidth: true
            Layout.topMargin: Theme.space3
            spacing: Theme.space2
            SegmentedControl {
                slim: true
                Accessible.name: qsTr("Which apps")
                model: [qsTr("All"),
                        qsTr("Installed", "filter: the apps installed") + (root.installedCount > 0 ? "  " + root.installedCount : ""),
                        qsTr("Updates") + (root.updateCount > 0 ? "  " + root.updateCount : "")]
                currentIndex: root.filter === "installed" ? 1 : root.filter === "updates" ? 2 : 0
                onActivated: (index) => root.filter = ["all", "installed", "updates"][index]
            }
            // A gap a segment wide between the two groups.
            Item { width: Theme.space2; height: Theme.chipHeight }
            FilterPill {
                chosen: root.kind.length === 0
                text: qsTr("All kinds")
                onClicked: root.kind = ""
            }
            Repeater {
                model: root.kinds
                FilterPill {
                    required property string modelData
                    chosen: root.kind === modelData
                    text: root.kindLabel(modelData)
                    onClicked: root.kind = root.kind === modelData ? "" : modelData
                }
            }
        }

        // ── the apps, and the one picked beside them
        Item {
            id: content
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: Theme.space4

            RowLayout {
                anchors.fill: parent
                visible: root.filter !== "local" && root.shown.length > 0
                spacing: Theme.cardGap

                ListView {
                    id: list
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 0
                    model: root.shown
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ThemedScrollBar { policy: ScrollBar.AsNeeded }

                    delegate: ListRow {
                        id: appRow
                        required property var modelData
                        required property int index
                        readonly property bool busy: store.working === modelData.titleId
                        readonly property string state_: root.stateOf(modelData)
                        readonly property int ready: root.readySources(modelData).length
                        // In the scroll bar's lane, the actions keep clear of it.
                        width: list.width - Theme.space3
                        selected: root.inspecting && root.picked === modelData.titleId
                        title: modelData.name
                        meta: busy ? root.stageText(store.stage)
                                     + (root.progressLine().length > 0 ? "  ·  " + root.progressLine() : "")
                                   : root.factLine(modelData)
                        hasMenu: true
                        opacity: modelData.available ? 1 : Theme.disabledOpacity
                        onActivated: root.pick(modelData.titleId)
                        onMenuRequested: (from) => rowMenu.ask(modelData, from)

                        leading: CoverArt {
                            width: Theme.rowHeightTwoLine - 2 * Theme.space2
                            height: width
                            crop: true
                            picture: appRow.modelData.icon ? String(appRow.modelData.icon) : ""
                            placeholder: "archive"
                        }

                        // How far it got, while it installs.
                        ProgressTrack {
                            visible: appRow.busy
                            Layout.preferredWidth: Theme.factLabelWidth
                            value: Math.max(0, Math.min(1, store.progress))
                        }
                        StyledButton {
                            visible: appRow.busy
                            chip: true
                            text: qsTr("Cancel")
                            enabled: store.stage !== "remove" // the new version goes on after it, or none is left
                            onClicked: store.cancel()
                        }
                        // The one thing to do with it, or where it stands.
                        StyledButton {
                            visible: !appRow.busy && (appRow.state_ === "" || appRow.state_ === "update")
                            chip: true
                            maximumWidth: Theme.placeCard
                            iconName: appRow.state_ === "update" ? "arrow-up" : "download"
                            text: (appRow.state_ === "update" ? qsTr("Update") : qsTr("Install"))
                                  + (appRow.ready > 1 ? "…" : "")
                            enabled: appRow.ready > 0 && store.working.length === 0
                            onClicked: root.installApp(appRow.modelData)
                        }
                        Tag {
                            visible: !appRow.busy && appRow.state_ !== "" && appRow.state_ !== "update"
                            maximumWidth: Theme.placeCard
                            tone: appRow.state_ === "installed" ? "ok" : "neutral"
                            iconName: appRow.state_ === "installed" ? "check-circle" : ""
                            text: appRow.state_ === "soon" ? qsTr("Coming soon")
                                : appRow.state_ === "installed" ? qsTr("Installed", "one app")
                                : root.briefNote(appRow.modelData)
                        }
                    }
                }

                // The inspector: the app picked, as high as what it holds (it
                // scrolls in a short window).
                Plate {
                    id: inspector
                    visible: root.inspecting
                    Layout.preferredWidth: Theme.inspectorWidth
                    Layout.alignment: Qt.AlignTop
                    Layout.preferredHeight: Math.min(inspectorSlot.contentHeight + 2 * Theme.cardPadding, parent.height)
                    Accessible.role: Accessible.Pane
                    Accessible.name: appInfo.listed.name || ""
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

            // ── "On this PC": the app archives of a folder of this PC
            ColumnLayout {
                anchors.fill: parent
                visible: root.filter === "local"
                spacing: Theme.space3
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space3
                    Eyebrow {
                        text: qsTr("Folder")
                    }
                    Tag {
                        Layout.maximumWidth: implicitWidth
                        Layout.fillWidth: true
                        maximumWidth: Theme.listRowWidth
                        mono: true
                        iconName: "folder"
                        text: store.localFolder
                    }
                    StyledButton {
                        chip: true
                        iconName: "folder-open"
                        text: qsTr("Change…")
                        onClicked: localFolderDialog.open()
                    }
                    Item { Layout.fillWidth: true }
                    // Always here: on Qt 6.4 a row whose button comes while the page is
                    // hidden keeps its old places, the button over the folder.
                    StyledButton {
                        chip: true
                        iconName: "upload"
                        text: qsTr("Install a file…")
                        enabled: store.canInstall && store.working.length === 0
                        onClicked: localFileDialog.open()
                    }
                }
                // Each archive, what it holds, and installing it.
                ListView {
                    id: localList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: store.localApps.length > 0
                    clip: true
                    spacing: 0
                    model: store.localApps
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ThemedScrollBar { policy: ScrollBar.AsNeeded }
                    delegate: ListRow {
                        id: localRow
                        required property var modelData
                        required property int index
                        readonly property bool usable: (modelData.problem || "").length === 0
                        readonly property bool busy: store.working.length > 0 && store.working === modelData.titleId
                        width: localList.width - Theme.space3
                        title: modelData.name || modelData.file
                        meta: usable
                              ? [modelData.titleId, modelData.version, modelData.sizeText, modelData.file].filter(function (t) {
                                    return t && t.length > 0
                                }).join("  ·  ")
                              : qsTr("Not an app archive: %1").arg(modelData.problem)
                        metaMono: usable
                        onActivated: if (usable && store.canInstall && store.working.length === 0)
                                         store.installLocal(modelData.path)
                        leading: Rectangle {
                            width: Theme.rowHeightTwoLine - 2 * Theme.space2
                            height: width
                            radius: Theme.radiusRow
                            color: localRow.usable ? Theme.surfaceSunken : Theme.warnFill
                            border.width: Theme.hairline
                            border.color: Theme.strokeSubtle
                            Icon {
                                anchors.centerIn: parent
                                name: localRow.usable ? "package" : "warning"
                                size: Theme.iconControl
                                color: localRow.usable ? Theme.textSecondary : Theme.warn
                            }
                        }
                        Tag {
                            visible: localRow.modelData.installed === true
                            maximumWidth: Theme.placeCard
                            tone: localRow.modelData.update ? "accent" : "ok"
                            iconName: localRow.modelData.update ? "arrow-up" : "check-circle"
                            asIs: localRow.modelData.update === true
                            text: localRow.modelData.update
                                  ? qsTr("Newer than on the PS5 (%1)").arg(localRow.modelData.installedVersion)
                                  : qsTr("On the PS5")
                        }
                        StyledButton {
                            visible: localRow.usable
                            chip: true
                            maximumWidth: Theme.placeCard
                            iconName: localRow.busy ? "loader" : localRow.modelData.update ? "arrow-up" : "download"
                            text: localRow.modelData.update ? qsTr("Update")
                                  : localRow.modelData.installed ? qsTr("Install again") : qsTr("Install")
                            enabled: store.canInstall && store.working.length === 0
                            onClicked: store.installLocal(localRow.modelData.path)
                        }
                    }
                }
                Item {
                    visible: store.localApps.length === 0
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                }
            }

            // Reading: the shape of the rows about to come.
            Column {
                id: storeSkeletons
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                visible: store.loading && root.filter !== "local" && root.shown.length === 0
                spacing: Theme.space1
                Repeater {
                    model: storeSkeletons.visible ? 5 : 0
                    SkeletonRow {
                        required property int index
                        width: storeSkeletons.width
                        delay: index * Theme.space10 * 2
                    }
                }
            }

            // Nothing to show: why, and the way on, in the list's place.
            StateRoom {
                id: emptyStore
                anchors.fill: parent
                // Under the folder's own line.
                anchors.topMargin: local ? Theme.chipHeight + Theme.space3 : 0
                visible: local ? store.localApps.length === 0 : !store.loading && root.shown.length === 0
                readonly property bool local: root.filter === "local"
                readonly property bool failed: !local && store.error.length > 0 && store.apps.length === 0
                kind: local && store.localScanning ? "loading" : failed ? "error" : "empty"
                iconName: local ? "package" : failed ? "globe" : "search"
                title: local ? (store.localScanning ? qsTr("Reading the folder…") : qsTr("No app archives (.zip) in this folder"))
                     : failed ? qsTr("The catalog could not be read")
                     : root.storesOn.length === 0 ? qsTr("Every store is turned off")
                     : qsTr("Nothing here.")
                text: local ? qsTr("Choose another folder, or install a file from anywhere on this PC.")
                    : failed ? app.plainNetworkError(store.error)
                    : ""
                details: failed ? store.error : ""
                StyledButton {
                    visible: emptyStore.failed
                    primary: true
                    iconName: "refresh"
                    text: qsTr("Try again")
                    onClicked: store.refresh()
                }
                StyledButton {
                    visible: emptyStore.failed || (!emptyStore.local && root.storesOn.length === 0)
                    subtle: emptyStore.failed
                    iconName: "sliders"
                    text: qsTr("Stores")
                    onClicked: storesDialog.open()
                }
                StyledButton {
                    visible: !emptyStore.local && store.apps.length > 0
                             && (root.filter !== "all" || root.kind.length > 0 || root.platform.length > 0
                                 || root.search.length > 0)
                    text: qsTr("Show all")
                    onClicked: { root.filter = "all"; root.kind = ""; root.platform = ""; root.search = "" }
                }
            }
        }

        // The one thing to know, said quietly, under a hairline.
        EngravedRule {
            Layout.fillWidth: true
            Layout.topMargin: Theme.space3
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: Theme.space2
            spacing: Theme.space2
            Icon {
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: Math.round((Theme.lineCaption - height) / 2)
                name: "info"
                size: Theme.iconInline
                color: Theme.textSecondary
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                // Two lines at most, so the list keeps the room; the whole of
                // it under the mouse.
                maximumLineCount: 2
                elide: Text.ElideRight
                HoverHandler { id: storeNoteHover }
                ToolTip.visible: storeNoteHover.hovered && truncated
                ToolTip.text: text
                ToolTip.delay: Theme.tooltipDelay
                color: Theme.textSecondary
                font: Theme.typeCaption
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineCaption
                text: root.filter === "local"
                      ? qsTr("An archive of this PC installs the same way, as its folder in /data/homebrew; being "
                             + "your own file, nothing checks it against the catalog. Only install what you trust.")
                      : qsTr("prosperostore.net's apps install as their folder in /data/homebrew on a PS5, checked "
                           + "against the catalog first; ShadowMountPlus (with kstuff) puts them on the home "
                           + "screen. A store's packages are downloaded to this PC (checked against their MD5 when "
                           + "the store has one) and installed through the queue on the console in use. The apps "
                           + "are their authors' work, under their own licences.")
            }
        }
    }

    // ── an app's details and what can be done with it: in the inspector
    // beside the list, or in a dialog on a narrow page (one body, moved
    // between the two).
    QtObject {
        id: appInfo
        readonly property var app: store.detail
        readonly property bool busy: store.working.length > 0 && store.working === app.titleId
        // What ShadowMountPlus said about this app, when it was asked.
        readonly property var check: store.homeCheck.titleId === app.titleId ? store.homeCheck : ({})
        readonly property bool checking: check.busy === true
        function verdictText(c) {
            switch (c.verdict) {
            case "registered":
                return qsTr("ShadowMountPlus registered it: it is on the home screen (at the end, or in the "
                            + "game library). If not, restart the console once.")
            case "settling":
                return qsTr("ShadowMountPlus saw it while its files were still changing; it looks again every "
                            + "15 seconds.")
            case "bad-metadata":
                return qsTr("ShadowMountPlus cannot read its sce_sys/param.json. Install it again.")
            case "failed":
                return qsTr("The console refused to register it%1. The app may need a newer ShadowMountPlus "
                            + "(see its notes above); update it and install again.")
                       .arg(c.code !== undefined && c.code.length > 0 ? " (" + c.code + ")" : "")
            case "gave-up":
                return c.rescanned
                    ? qsTr("ShadowMountPlus had given up on it after failed tries; it was asked to try again now.")
                    : qsTr("ShadowMountPlus gave up on it after failed tries. Restart the console, or let "
                           + "OrbisLink ask it to try again: api_bind_address=0.0.0.0 in "
                           + "/data/shadowmount/config.ini.")
            case "duplicate":
                return qsTr("Another copy with the same title ID is in a folder ShadowMountPlus checks (another "
                            + "drive, or etaHEN/games): ShadowMountPlus keeps that one. Remove one of them.")
            case "not-seen":
                return qsTr("ShadowMountPlus has not mentioned it. Is it running? (\"ShadowMount+\" shows on the "
                            + "console when it starts.) It checks /data/homebrew every 15 seconds.")
            case "no-log":
                return qsTr("This PS5 has no ShadowMountPlus log: it is not installed, or its log is off. It is "
                            + "what puts these apps on the home screen.")
            case "no-ftp":
                return qsTr("This PS5's FTP is not answering.")
            }
            return ""
        }
        // The same app as listed now (installed, update), with what was read.
        readonly property var listed: {
            for (var i = 0; i < store.apps.length; ++i)
                if (store.apps[i].titleId === app.titleId)
                    return store.apps[i]
            return app
        }
        readonly property var sources: listed.sources !== undefined ? listed.sources : []
        readonly property bool fromCatalog: {
            for (var i = 0; i < sources.length; ++i)
                if (sources[i].format === "folder")
                    return true
            return false
        }
        readonly property int ready: root.readySources(listed).length
        function sandboxText(s) {
            return s === "stays" ? qsTr("Stays inside the app sandbox.")
                 : s === "leaves" ? qsTr("Leaves the app sandbox (it uses the jailbreak's kernel access).")
                 : s === "unclear" ? qsTr("Whether it leaves the app sandbox is not clear.")
                 : ""
        }
        // What it does on the console, as the catalog's scan found.
        readonly property var onConsole: {
            var lines = []
            var sandbox = sandboxText(listed.sandbox !== undefined ? listed.sandbox : "")
            if (sandbox.length > 0)
                lines.push({ icon: "shield-check", text: sandbox })
            if (app.safetyKnown === true) {
                if (app.safetyNetwork === true)
                    lines.push({ icon: "globe", text: qsTr("Uses the network.") })
                if (app.safetyHelpers > 0)
                    lines.push({ icon: "zap", text: qsTr("Starts %n helper payload(s)", "", app.safetyHelpers)
                                 + (app.safetyHelpersUnapproved > 0
                                    ? " " + qsTr("(%n not reviewed by the catalog)", "", app.safetyHelpersUnapproved) : "") + "." })
                if (app.safetyRoutes !== undefined && app.safetyRoutes.length > 0)
                    lines.push({ icon: "link", text: qsTr("Reaches: %1").arg(app.safetyRoutes.join(", ")) })
            } else {
                lines.push({ icon: "info", text: qsTr("The catalog has not looked into what it does yet.") })
            }
            return lines
        }
    }

    ColumnLayout {
        id: detailsBody
        parent: root.inspecting ? inspectorSlot.contentItem : dialogSlot
        width: parent ? parent.width : 0
        spacing: Theme.space3

        // What it is: the icon, the name (in the dialog its header says it),
        // who made it and its facts in mono.
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space3
            CoverArt {
                Layout.alignment: Qt.AlignTop
                implicitWidth: Theme.gameArt
                implicitHeight: Theme.gameArt
                crop: true
                picture: appInfo.listed.icon !== undefined ? String(appInfo.listed.icon) : ""
                placeholder: "archive"
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                spacing: Theme.space1
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    visible: root.inspecting
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    text: appInfo.listed.name !== undefined ? appInfo.listed.name : ""
                    color: Theme.textPrimary
                    font: Theme.typeHeading
                    Accessible.role: Accessible.Heading
                    Accessible.name: text
                }
                ElideText {
                    Layout.fillWidth: true
                    text: [appInfo.listed.author, root.versionText(appInfo.listed.version),
                           appInfo.listed.size].filter(function (t) { return t !== undefined && t.length > 0 })
                                               .join("  ·  ")
                    color: Theme.textSecondary
                    font: Theme.typeCaption
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.space1
                    Repeater {
                        model: appInfo.listed.platforms !== undefined ? appInfo.listed.platforms : []
                        PlatformTag {
                            required property string modelData
                            platform: modelData
                        }
                    }
                    Tag {
                        visible: appInfo.listed.installed === true
                        tone: appInfo.listed.update ? "accent" : "ok"
                        iconName: appInfo.listed.update ? "arrow-up" : "check-circle"
                        text: appInfo.listed.update ? qsTr("Update") : qsTr("Installed", "one app")
                    }
                    Tag {
                        visible: appInfo.app.prerelease === true
                        tone: "warn"
                        text: qsTr("Pre-release")
                    }
                }
            }
        }

        // How many times, when, under what licence, from which store; and,
        // installed, which version.
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            readonly property real downloads: appInfo.listed.downloads !== undefined ? appInfo.listed.downloads : -1
            visible: text.length > 0
            wrapMode: Text.WordWrap
            text: [downloads >= 0 ? qsTr("Downloaded %1 times").arg(Number(downloads).toLocaleString(root.numberLocale, "f", 0)) : "",
                   appInfo.listed.updated !== undefined && appInfo.listed.updated.length > 0
                   ? qsTr("Updated %1").arg(appInfo.listed.updated) : "",
                   appInfo.app.license !== undefined && appInfo.app.license.length > 0
                   ? qsTr("Licence: %1").arg(appInfo.app.license) : "",
                   appInfo.listed.installed === true
                   ? (appInfo.listed.update ? qsTr("Installed: %1 · an update is out").arg(appInfo.listed.installedVersion)
                                            : qsTr("Installed on %1").arg(store.targetName)) : ""]
                  .filter(function (t) { return t.length > 0 }).join("  ·  ")
            color: Theme.textSecondary
            font: Theme.typeCaption
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineCaption
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: appInfo.app.prerelease === true
            wrapMode: Text.WordWrap
            text: qsTr("A pre-release: it may not be finished.")
            color: Theme.warnText
            font: Theme.typeCaption
        }

        // The main action, at the full width; installing, how far it got.
        StyledButton {
            Layout.fillWidth: true
            visible: !appInfo.busy && appInfo.listed.installable === true
            primary: true
            maximumWidth: detailsBody.width
            iconName: appInfo.listed.update ? "arrow-up" : "download"
            asIs: true
            text: (appInfo.listed.update ? qsTr("Update on %1").arg(store.targetName)
                : appInfo.listed.installed ? qsTr("Install again")
                : store.targetName.length > 0 ? qsTr("Install on %1").arg(store.targetName) : qsTr("Install"))
                  + (appInfo.ready > 1 ? "…" : "")
            enabled: appInfo.ready > 0 && store.working.length === 0
            onClicked: root.installApp(appInfo.listed)
        }
        ColumnLayout {
            visible: appInfo.busy
            Layout.fillWidth: true
            spacing: Theme.space2
            ElideText {
                Layout.fillWidth: true
                text: root.stageText(store.stage) + (store.amountText.length > 0 ? "  ·  " + store.amountText : "")
                font: Theme.typeCaption
            }
            ProgressTrack {
                Layout.fillWidth: true
                value: Math.max(0, Math.min(1, store.progress))
                valueText: root.progressLine()
            }
            StyledButton {
                text: qsTr("Cancel")
                enabled: store.stage !== "remove" // the new version goes on after it, or none is left
                onClicked: store.cancel()
            }
        }
        // Installed as a folder: not on the home screen (ShadowMountPlus,
        // which puts it there, says why in its log), and removing it.
        Flow {
            visible: appInfo.listed.installedAs === "folder" && !appInfo.busy
            Layout.fillWidth: true
            spacing: Theme.space2
            StyledButton {
                chip: true
                maximumWidth: detailsBody.width
                iconName: appInfo.checking ? "loader" : "info"
                text: qsTr("Not on the home screen?")
                enabled: !appInfo.checking
                onClicked: store.checkHomeScreen(appInfo.listed.titleId)
            }
            StyledButton {
                chip: true
                danger: true
                iconName: "trash"
                text: qsTr("Remove")
                enabled: store.canInstall && store.working.length === 0
                onClicked: root.askRemove(appInfo.listed)
            }
        }
        ShadowMountStartRow {
            Layout.fillWidth: true
        }
        // ShadowMountPlus's word on it.
        Banner {
            visible: appInfo.check.verdict !== undefined && !appInfo.checking
            Layout.fillWidth: true
            tone: appInfo.check.verdict === "registered" ? "ok" : "warn"
            text: appInfo.verdictText(appInfo.check)
        }
        Rectangle {
            visible: appInfo.check.lines !== undefined && appInfo.check.lines.length > 0 && !appInfo.checking
            Layout.fillWidth: true
            implicitHeight: checkLog.implicitHeight + 2 * Theme.space3
            radius: Theme.radiusRow
            color: Theme.surfaceSunken
            border.width: Theme.hairline
            border.color: Theme.strokeSubtle
            Text {
                id: checkLog
                textFormat: Text.PlainText
                anchors.fill: parent
                anchors.margins: Theme.space3
                wrapMode: Text.WrapAnywhere
                text: appInfo.check.lines !== undefined ? appInfo.check.lines.slice(-10).join("\n") : ""
                color: Theme.textSecondary
                font: Theme.typeMonoSmall
            }
        }
        Spinner {
            Layout.alignment: Qt.AlignHCenter
            visible: appInfo.app.ready !== true
            size: Theme.iconEmpty
        }
        Banner {
            visible: appInfo.app.error !== undefined && appInfo.app.error.length > 0
            Layout.fillWidth: true
            tone: "error"
            text: qsTr("Its details could not be read.") + " " + app.plainNetworkError(appInfo.app.error || "")
            details: appInfo.app.error || ""
        }

        EngravedRule {
            Layout.fillWidth: true
        }
        Text {
            textFormat: Text.PlainText
            // The catalog's words, else the store's few lines.
            readonly property string words: appInfo.app.description !== undefined && appInfo.app.description.length > 0
                                            ? appInfo.app.description
                                            : appInfo.listed.description !== undefined ? appInfo.listed.description : ""
            visible: words.length > 0
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: words
            color: Theme.textPrimary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
        }
        // What it does on the console, as the catalog's scan found.
        ColumnLayout {
            visible: appInfo.app.ready === true && appInfo.fromCatalog
            Layout.fillWidth: true
            spacing: Theme.space2
            Eyebrow {
                text: qsTr("On the console")
            }
            Repeater {
                model: appInfo.onConsole
                RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    Icon {
                        Layout.alignment: Qt.AlignTop
                        Layout.topMargin: Math.round((Theme.lineCaption - height) / 2)
                        name: parent.modelData.icon
                        size: Theme.iconInline
                        color: Theme.textSecondary
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: parent.modelData.text
                        color: Theme.textPrimary
                        font: Theme.typeCaption
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineCaption
                    }
                }
            }
        }
        // Where it can come from: each store, what it has of it and whether
        // that goes on this console.
        ColumnLayout {
            visible: appInfo.sources.length > 0
            Layout.fillWidth: true
            spacing: Theme.space2
            Eyebrow {
                text: qsTr("In the stores")
            }
            Repeater {
                model: appInfo.sources
                RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    Tag {
                        Layout.alignment: Qt.AlignTop
                        maximumWidth: Theme.factLabelWidth
                        asIs: true
                        text: parent.modelData.storeName
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        Layout.minimumHeight: Theme.tagHeight
                        verticalAlignment: Text.AlignVCenter
                        wrapMode: Text.WordWrap
                        text: [root.formatLabel(parent.modelData.format), parent.modelData.version,
                               parent.modelData.size,
                               parent.modelData.firmware !== undefined && parent.modelData.firmware.length > 0
                               ? qsTr("PS4 firmware %1").arg(parent.modelData.firmware) : ""]
                              .filter(function (t) { return t && t.length > 0 }).join("  ·  ")
                              + (parent.modelData.note.length > 0 ? "\n" + parent.modelData.note : "")
                        color: parent.modelData.installable ? Theme.textSecondary : Theme.warnText
                        font: Theme.typeCaption
                    }
                }
            }
        }
        // What changed in this version.
        ColumnLayout {
            visible: appInfo.app.releaseNotes !== undefined && appInfo.app.releaseNotes.length > 0
            Layout.fillWidth: true
            spacing: Theme.space2
            Eyebrow {
                text: qsTr("What's new")
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: appInfo.app.releaseNotes !== undefined
                      ? appInfo.app.releaseNotes + (appInfo.app.releaseNotesTruncated ? " …" : "") : ""
                color: Theme.textSecondary
                font: Theme.typeCaption
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineCaption
            }
        }
        Flow {
            Layout.fillWidth: true
            spacing: Theme.space2
            StyledButton {
                visible: appInfo.app.sourceRepo !== undefined && appInfo.app.sourceRepo.length > 0
                chip: true
                subtle: true
                iconName: "external-link"
                text: qsTr("Source code")
                onClicked: Qt.openUrlExternally(appInfo.app.sourceRepo)
            }
            StyledButton {
                visible: appInfo.app.page !== undefined && appInfo.app.page.length > 0
                chip: true
                subtle: true
                iconName: "globe"
                text: qsTr("Catalog page")
                onClicked: Qt.openUrlExternally(appInfo.app.page)
            }
            StyledButton {
                visible: appInfo.app.releaseUrl !== undefined && appInfo.app.releaseUrl.length > 0
                chip: true
                subtle: true
                iconName: "external-link"
                text: qsTr("Release")
                onClicked: Qt.openUrlExternally(appInfo.app.releaseUrl)
            }
        }
    }

    // On a narrow page: the same details, in a dialog.
    GlassDialog {
        id: detailsDialog
        size: "medium"
        title: appInfo.listed.name !== undefined ? appInfo.listed.name : ""
        contentItem: GlassDialog.Body {
            Item {
                id: dialogSlot
                Layout.fillWidth: true
                implicitHeight: detailsBody.implicitHeight
            }
        }
        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Close")
                onClicked: detailsDialog.close()
            }
        }
    }

    // The rest of a row: its details, installing it again, removing it.
    StyledMenu {
        id: rowMenu
        property var app: ({})
        function ask(a, from) {
            app = a
            openFrom(from)
        }
        background: Plate {
            implicitWidth: Theme.listRowWidth * 2 / 3
            level: "overlay"
        }
        StyledMenuItem {
            text: qsTr("Details")
            iconName: "info"
            onTriggered: root.pick(rowMenu.app.titleId)
        }
        StyledMenuItem {
            visible: rowMenu.app.installed === true && !rowMenu.app.update && rowMenu.app.installable === true
            height: visible ? implicitHeight : 0
            text: qsTr("Install again")
            iconName: "download"
            enabled: root.readySources(rowMenu.app).length > 0 && store.working.length === 0
            onTriggered: root.installApp(rowMenu.app)
        }
        StyledMenuItem {
            visible: rowMenu.app.installedAs === "folder"
            height: visible ? implicitHeight : 0
            text: qsTr("Remove…")
            iconName: "trash"
            danger: true
            enabled: store.canInstall && store.working.length === 0
            onTriggered: root.askRemove(rowMenu.app)
        }
    }

    // Removing moves the app's folder aside on the console: asked first.
    function askRemove(app) {
        removeConfirm.payload = app.titleId
        removeConfirm.heading = qsTr("Remove %1?").arg(app.name)
        removeConfirm.open()
    }
    ConfirmDialog {
        id: removeConfirm
        objectName: "storeRemoveConfirm"
        body: qsTr("It is moved aside, with your files, and can be deleted in Settings › Storage. "
                   + "ShadowMountPlus then takes it off the home screen; if ShadowMountPlus is not running, "
                   + "the icon stays until it next runs.")
        confirmText: qsTr("Remove")
        onConfirmed: (titleId) => store.uninstall(titleId, true)
    }
    // An app that is open may still be writing in the folder about to move.
    readonly property string closeFirst:
        qsTr("Close it on the console first: open, it may still be writing its files. What you have in its "
             + "folder goes on into the new version, and the earlier version stays aside in "
             + "Settings › Storage.")
    ConfirmDialog {
        id: updateConfirm
        objectName: "storeUpdateConfirm"
        body: root.closeFirst
        confirmText: qsTr("Install")
        onConfirmed: (app) => app.path ? store.installLocal(app.path, true) : store.install(app.titleId, app.store, true)
    }

    // The PS5 apps go to.
    StyledMenu {
        id: targetMenu
        background: Plate {
            implicitWidth: Theme.listRowWidth * 2 / 3
            level: "overlay"
        }
        Instantiator {
            model: store.consoles
            delegate: StyledMenuItem {
                required property var modelData
                text: modelData.name + (modelData.type.length > 0 ? "  ·  " + modelData.type.toUpperCase() : "")
                      + (modelData.ftp ? "" : "  ·  " + qsTr("no FTP"))
                iconName: modelData.target ? "check" : "gamepad"
                onTriggered: {
                    var block = modelData.target ? "" : app.consoleSwitchBlock()
                    if (block.length > 0)
                        toast.show(block, true)
                    else
                        store.setTarget(modelData.address)
                }
            }
            onObjectAdded: (index, object) => targetMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => targetMenu.removeItem(object)
        }
    }

    // Updating or installing again a package that is on the console: its old
    // version is removed first, after the new one is downloaded and checked.
    // Or an app over a folder that may be another app's, with the same ID.
    GlassDialog {
        id: replaceDialog
        warns: true
        property var app: ({})
        function ask(app) {
            replaceDialog.app = app
            open()
        }
        size: "small"
        title: qsTr("Replace %1?").arg(replaceDialog.app.name !== undefined ? replaceDialog.app.name : "")
        contentItem: GlassDialog.Body {
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: replaceDialog.app.installedAs === "folder"
                      ? qsTr("Two apps use the ID %1, and %2 keeps only one of them. If the one installed is the other "
                             + "app, this one takes its place and uses the same saved data.")
                          .arg(replaceDialog.app.titleId).arg(store.targetName)
                        + (replaceDialog.app.format === "pkg" ? "" : "\n\n" + root.closeFirst)
                      : qsTr("%1 is installed on %2, and the console does not install a package over itself. "
                           + "Once the new version is downloaded and checked, OrbisLink removes the installed one "
                           + "(with its update, if it has one), then installs the new one. If the app keeps "
                           + "saved data, back it up first.")
                      .arg(replaceDialog.app.name !== undefined ? replaceDialog.app.name : "").arg(store.targetName)
                color: Theme.textSecondary
                font: Theme.typeBody
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineBody
            }
        }
        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Cancel")
                onClicked: replaceDialog.close()
            }
            StyledButton {
                primary: true
                text: qsTr("Replace")
                onClicked: {
                    replaceDialog.close()
                    if (replaceDialog.app.path !== undefined)
                        store.installLocal(replaceDialog.app.path, true)
                    else if (replaceDialog.app.store !== undefined)
                        store.install(replaceDialog.app.titleId, replaceDialog.app.store, true)
                    else
                        root.chooseSource(replaceDialog.app)
                }
            }
        }
    }

    // ── which store an app in more than one comes from
    GlassDialog {
        id: sourceDialog
        property var app: ({})
        property var choices: []
        function ask(app, choices) {
            sourceDialog.app = app
            sourceDialog.choices = choices
            open()
        }
        size: "small"
        title: qsTr("Install %1 from which store?").arg(sourceDialog.app.name !== undefined ? sourceDialog.app.name : "")
        contentItem: GlassDialog.Body {
            spacing: Theme.space2
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.bottomMargin: Theme.space1
                wrapMode: Text.WordWrap
                text: qsTr("It is in more than one store. Each has its own copy, and it goes on %1 from the one you pick.")
                      .arg(store.targetName)
                color: Theme.textSecondary
                font: Theme.typeBody
            }
            Repeater {
                model: sourceDialog.choices
                ListRow {
                    id: choice
                    required property var modelData
                    Layout.fillWidth: true
                    title: modelData.storeName
                    meta: [root.formatLabel(modelData.format), modelData.version, modelData.size]
                          .filter(function (t) { return t && t.length > 0 }).join("  ·  ")
                    onActivated: {
                        sourceDialog.close()
                        store.install(sourceDialog.app.titleId, choice.modelData.store)
                    }
                    leading: Icon {
                        name: choice.modelData.format === "folder" ? "folder" : "package"
                        size: Theme.iconNav
                        color: Theme.textSecondary
                    }
                    StyledButton {
                        chip: true
                        iconName: "download"
                        text: qsTr("Install")
                        onClicked: choice.activated()
                    }
                }
            }
        }
        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Cancel")
                onClicked: sourceDialog.close()
            }
        }
    }

    // ── the stores: those built in and the user's, on or off, and adding one
    GlassDialog {
        id: storesDialog
        objectName: "storesDialog"
        property string message: ""
        property bool failed: false
        title: qsTr("Stores")
        onOpened: {
            message = ""
            newStoreField.text = ""
            newStoreName.text = ""
        }
        Connections {
            target: store
            function onStoreAdded(ok, message) {
                storesDialog.failed = !ok
                storesDialog.message = message
                if (ok) {
                    newStoreField.text = ""
                    newStoreName.text = ""
                }
            }
        }
        contentItem: GlassDialog.Body {
            spacing: Theme.space3
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("The apps of every store turned on are shown together; an app in more than one shows "
                           + "each store's tag, and installing it asks which to take it from.")
                color: Theme.textSecondary
                font: Theme.typeBody
            }
            Plate {
                Layout.fillWidth: true
                implicitHeight: storeRows.implicitHeight + 2 * Theme.space1
                ColumnLayout {
                    id: storeRows
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: Theme.space1
                    spacing: 0
                    Repeater {
                        model: store.stores
                        Item {
                            id: storeRow
                            required property var modelData
                            required property int index
                            Layout.fillWidth: true
                            implicitHeight: Math.max(Theme.rowHeightTwoLine, storeRowLayout.implicitHeight + 2 * Theme.space2)
                            EngravedRule {
                                visible: storeRow.index > 0
                                y: Theme.accentLabels ? -Math.round(height / 2) : 0
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.leftMargin: Theme.rowPadding
                                anchors.rightMargin: Theme.rowPadding
                            }
                            RowLayout {
                                id: storeRowLayout
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.leftMargin: Theme.rowPadding
                                anchors.rightMargin: Theme.space2
                                spacing: Theme.space3
                                Icon {
                                    name: storeRow.modelData.kind === "catalog" ? "shield-check" : "store"
                                    size: Theme.iconControl
                                    color: storeRow.modelData.enabled ? Theme.accentText : Theme.textSecondary
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0
                                    ElideText {
                                        Layout.fillWidth: true
                                        text: storeRow.modelData.name
                                        color: storeRow.modelData.enabled ? Theme.textPrimary : Theme.textSecondary
                                        font: Theme.typeBodyStrong
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        text: [storeRow.modelData.address,
                                               storeRow.modelData.kind === "catalog"
                                               ? qsTr("signed catalog · PS5 app folders") : qsTr("packages · PS4 and PS5"),
                                               storeRow.modelData.enabled && storeRow.modelData.count > 0
                                               ? qsTr("%n app(s)", "", storeRow.modelData.count) : ""]
                                              .filter(function (t) { return t.length > 0 }).join("  ·  ")
                                        color: Theme.textSecondary
                                        font: Theme.typeCaption
                                    }
                                    // What to check in the app's language; what the network said under the pointer.
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        visible: storeRow.modelData.enabled && storeRow.modelData.error.length > 0
                                        wrapMode: Text.WordWrap
                                        text: storeRow.modelData.offline
                                              ? qsTr("Did not answer: the apps kept from last time are shown.")
                                              : app.plainNetworkError(storeRow.modelData.error)
                                        color: Theme.warnText
                                        font: Theme.typeCaption
                                        ToolTip.visible: storeErrorHover.hovered
                                        ToolTip.text: storeRow.modelData.error
                                        ToolTip.delay: Theme.tooltipDelay
                                        Accessible.description: storeRow.modelData.error
                                        HoverHandler { id: storeErrorHover }
                                    }
                                }
                                // prosperostore.net's catalog can come from a mirror.
                                StyledButton {
                                    visible: storeRow.modelData.kind === "catalog"
                                    chip: true
                                    iconName: "link"
                                    text: store.catalogAddress.length > 0 ? qsTr("Mirror ✓") : qsTr("Mirror…")
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("A mirror of the catalog, tried first")
                                    ToolTip.delay: Theme.tooltipDelay
                                    onClicked: catalogDialog.ask()
                                }
                                StyledCheck {
                                    Layout.fillWidth: false
                                    checked: storeRow.modelData.enabled
                                    Accessible.name: storeRow.modelData.name
                                    ToolTip.visible: hovered
                                    ToolTip.text: checked ? qsTr("Shown: click to leave its apps out")
                                                          : qsTr("Left out: click to show its apps")
                                    ToolTip.delay: Theme.tooltipDelay
                                    onToggled: store.setStoreEnabled(storeRow.modelData.url, checked)
                                }
                                StyledToolButton {
                                    visible: !storeRow.modelData.builtIn
                                    chip: true
                                    iconName: "trash"
                                    danger: true
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Take this store away")
                                    ToolTip.delay: Theme.tooltipDelay
                                    Accessible.name: ToolTip.text
                                    onClicked: store.removeStore(storeRow.modelData.url)
                                }
                            }
                        }
                    }
                }
            }
            // Adding one.
            Eyebrow {
                Layout.topMargin: Theme.space2
                text: qsTr("Add a store")
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("The address of a Homebrew Store (the one whose store.db the PS4's Homebrew Store "
                           + "reads, as PKG-Zone's). Its apps are its own: nothing signs them, so only add stores "
                           + "you trust.")
                color: Theme.textSecondary
                font: Theme.typeCaption
            }
            GridLayout {
                Layout.fillWidth: true
                // The name and Add under the address when the dialog is narrow.
                columns: width >= Theme.dialogSmall ? 3 : 1
                columnSpacing: Theme.space2
                rowSpacing: Theme.space2
                StyledField {
                    id: newStoreField
                    Layout.fillWidth: true
                    placeholderText: "https://…"
                    enabled: !store.addingStore
                    onTextEdited: storesDialog.message = ""
                    onAccepted: addStoreButton.clicked()
                }
                StyledField {
                    id: newStoreName
                    Layout.fillWidth: parent.columns === 1
                    Layout.preferredWidth: Theme.fieldNameWidth
                    placeholderText: qsTr("Name (optional)")
                    enabled: !store.addingStore
                    onAccepted: addStoreButton.clicked()
                }
                StyledButton {
                    id: addStoreButton
                    primary: true
                    iconName: store.addingStore ? "loader" : "plus"
                    text: store.addingStore ? qsTr("Looking…") : qsTr("Add")
                    enabled: !store.addingStore && newStoreField.text.trim().length > 0
                    onClicked: {
                        if (!store.addStore(newStoreField.text, newStoreName.text)) {
                            storesDialog.failed = true
                            storesDialog.message = qsTr("That is not an http(s) address.")
                        }
                    }
                }
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: storesDialog.message.length > 0
                wrapMode: Text.WordWrap
                text: storesDialog.message
                color: storesDialog.failed ? Theme.errorText : Theme.okText
                font: Theme.typeCaption
            }
        }
        footer: GlassDialog.Footer {
            StyledButton {
                text: qsTr("Close")
                onClicked: storesDialog.close()
            }
        }
    }

    // ── the catalog's address: a mirror of the user's own, tried first
    GlassDialog {
        id: catalogDialog
        property bool invalid: false
        function ask() {
            addressField.text = store.catalogAddress
            invalid = false
            open()
        }
        size: "small"
        title: qsTr("The catalog's address")
        onOpened: addressField.forceActiveFocus()
        contentItem: GlassDialog.Body {
            spacing: Theme.space3
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.textSecondary
                font: Theme.typeBody
                text: qsTr("A mirror of the catalog, tried before the built-in addresses. Whatever it serves is "
                           + "checked against the catalog's signature, as always: a mirror cannot change the apps. "
                           + "Empty, the built-in addresses alone.")
            }
            StyledField {
                id: addressField
                Layout.fillWidth: true
                error: catalogDialog.invalid
                placeholderText: store.defaultCatalogAddress()
                onTextEdited: catalogDialog.invalid = false
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: catalogDialog.invalid
                text: qsTr("That is not an http(s) address.")
                color: Theme.errorText
                font: Theme.typeCaption
            }
        }
        footer: GlassDialog.Footer {
            leading: StyledButton {
                subtle: true
                text: qsTr("Built-in addresses")
                enabled: store.catalogAddress.length > 0
                onClicked: {
                    store.setCatalogAddress("")
                    catalogDialog.close()
                }
            }
            StyledButton {
                text: qsTr("Cancel")
                onClicked: catalogDialog.close()
            }
            StyledButton {
                text: qsTr("Save")
                primary: true
                onClicked: {
                    if (store.setCatalogAddress(addressField.text))
                        catalogDialog.close()
                    else
                        catalogDialog.invalid = true
                }
            }
        }
    }

    FolderDialog {
        id: localFolderDialog
        title: qsTr("The folder with your app archives")
        currentFolder: store.localFolderUrl()
        onAccepted: store.setLocalFolder(selectedFolder)
    }
    FileDialog {
        id: localFileDialog
        title: qsTr("An app archive to install")
        currentFolder: store.localFolderUrl()
        nameFilters: [qsTr("App archives (*.zip)")]
        onAccepted: store.installLocal(selectedFile.toString())
    }
}
