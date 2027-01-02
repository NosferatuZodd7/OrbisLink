// SPDX-License-Identifier: AGPL-3.0-or-later
//
// NOVA's page (builds with NOVA, experimental), about the console in use, in
// two tabs: the console itself (NovaConsole.qml), and the connection: the
// cable between the console and this PC with the one thing to do next
// (NovaLink.qml), the free space, what this PC may show and send, what NOVA
// lets it do, NOVA's log; and, apart from the rest, ending the pairing.
// The state is novaState's; what is started here goes to the nova controller,
// one thing at a time.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Item {
    id: root

    property bool framed: true
    // A low window: the cable and its button come first.
    readonly property bool shallow: height < 480
    // The window can be seen and is the active one: else nothing moves.
    readonly property bool awake: visible && Window.visibility !== Window.Hidden && Window.visibility !== Window.Minimized
                                  && Qt.application.state !== Qt.ApplicationInactive
                                  && Qt.application.state !== Qt.ApplicationHidden
                                  && Qt.application.state !== Qt.ApplicationSuspended
    readonly property bool wide: board.width >= 720
    readonly property bool lacksSpace: novaState.session && novaState.spaceState === "missing"
    // 0 the console, 1 the connection; until one is chosen, the console while NOVA is connected.
    property int chosenTab: -1
    readonly property int tab: chosenTab >= 0 ? chosenTab : novaState.session ? 0 : 1
    property bool detailsOpen: false
    property bool logOpen: false

    // Which release is the newest, as the page is shown and not on a timer
    // (the controller asks once an hour at most), unless looking for updates
    // is off in Settings: then only "Check again" asks.
    function askNewest() {
        if (visible && app.settingsMap().checkForUpdates !== false)
            nova.checkNewest(novaState.consoleId, novaState.address)
    }
    onVisibleChanged: {
        askNewest()
        askSettings()
    }
    Component.onCompleted: askNewest()
    Connections {
        target: novaState
        function onAddressChanged() {
            root.chosenTab = -1
            root.askNewest()
        }
        function onTypeChanged() { root.askNewest() }
        // NOVA's log goes with the login it was read with.
        function onSessionChanged() { root.logOpen = false }
    }

    // NOVA's settings are not the ones last saved, and what found it was started here: Reconnect, or the choices being
    // written, which can also wait for a login. Asked once the page is seen, while its message still stands.
    property bool reconnecting: false
    property string settingsSaid: ""
    function askSettings() {
        if (!visible || settingsSaid.length === 0 || settingsSaid !== novaState.message)
            return
        settingsSaid = ""
        connectDialog.askSettings()
    }
    Connections {
        target: nova
        function onSettingsAsked(functions) {
            if (connectDialog.opened || prepareDialog.opened || !(functions || root.reconnecting))
                return
            if (functions)
                root.reconnecting = false
            root.settingsSaid = novaState.message
            root.askSettings()
        }
    }

    // This PC's pairing lacks the notices' permission, and they are wanted.
    function lacksPermission() {
        return novaState.paired && novaState.noticesOn && !nova.noticesGranted(novaState.consoleId, novaState.address)
    }
    function act() {
        const id = novaState.consoleId, address = novaState.address
        switch (novaState.panel.action) {
        case "pair":
            if (lacksPermission())
                pairDialog.startForNotices(id, address, novaState.port)
            else
                pairDialog.start(id, address, novaState.port, novaState.noticesOn)
            break
        case "check":
            check()
            break
        case "connect":
        case "update":
            connect(false)
        }
    }
    // The newest file, or with `choosing` one from this PC too: never the one kept here.
    function connect(choosing) {
        connectDialog.start(lacksPermission() ? "notices" : "connect", novaState.consoleId, novaState.address,
                            novaState.type === "ps5", novaState.ftpPort, false, choosing)
    }
    // `settings`: which of NOVA's settings stay, once asked ("keep", "saved").
    function reconnect(settings) {
        reconnecting = true
        nova.reconnectNova(novaState.consoleId, novaState.address, novaState.ftpPort, settings || "")
    }
    function check() {
        nova.refresh(novaState.consoleId, novaState.address, novaState.port)
        nova.checkNewest(novaState.consoleId, novaState.address, true)
    }
    function choose(space, notices, settings) {
        nova.chooseFunctions(novaState.consoleId, novaState.address, novaState.ftpPort, novaState.port, space, notices, settings || "")
    }

    readonly property var defaultScopes: ["READ_SYSTEM", "READ_TELEMETRY", "READ_DIAGNOSTICS", "READ_LIBRARY", "MEDIA_STREAM",
                                          "MEDIA_EXPORT", "MANAGE_PROFILES", "MANAGE_JOBS"]
    function scopeText(scope) {
        switch (scope) {
        case "READ_SYSTEM": return qsTr("The state of NOVA and of the console")
        case "READ_TELEMETRY": return qsTr("The free space, and NOVA's measurements of itself")
        case "READ_DIAGNOSTICS": return qsTr("NOVA's own log")
        case "NOTIFY_CONSOLE": return qsTr("The notices on the TV")
        case "MANAGE_POWER": return qsTr("Turning the console off and restarting it")
        case "MANAGE_INSTALLS": return qsTr("The console's own queue of installs")
        }
        return qsTr("Nothing on the console uses it today")
    }
    // NOVA's own manifest after login: what this PC may use, and why not the rest.
    function capabilitiesText() {
        const usable = [], refused = [], missing = []
        const items = novaState.session ? nova.capabilities : []
        for (let i = 0; i < items.length; ++i) {
            const item = items[i]
            if (item.usable)
                usable.push(item.id)
            else if (item.supported && item.available)
                refused.push(qsTr("%1 (needs %2)").arg(item.id).arg(item.permission))
            else
                missing.push(item.supported ? qsTr("%1 (not available now)").arg(item.id)
                                            : qsTr("%1 (not supported)").arg(item.id))
        }
        return [usable.length > 0 ? qsTr("Usable: %1").arg(usable.join(", ")) : "",
                refused.length > 0 ? qsTr("Not granted: %1").arg(refused.join(", ")) : "",
                missing.length > 0 ? qsTr("Not usable: %1").arg(missing.join(", ")) : ""]
               .filter(function (line) { return line.length > 0 }).join("\n")
    }

    // A plain fact, with a sign before it.
    component Fact: RowLayout {
        property alias iconName: sign.name
        property alias tone: sign.color
        property alias text: words.text
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        Layout.alignment: Qt.AlignTop
        spacing: Theme.space2
        Icon {
            id: sign
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: Math.round((Theme.lineBody - height) / 2)
            size: Theme.iconControl
            color: Theme.textSecondary
        }
        Text {
            id: words
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            color: Theme.textPrimary
            font: Theme.typeBody
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineBody
            wrapMode: Text.WordWrap
        }
    }
    // Opens and closes what is under it.
    component Opener: StyledButton {
        property bool open: false
        subtle: true
        link: true
        trailingIcon: open ? "chevron-down" : "chevron-right"
        Accessible.checkable: true
        Accessible.checked: open
    }

    ConfirmDialog {
        id: forgetConfirm
        objectName: "novaForgetConfirm"
        heading: qsTr("Forget this PC?")
        body: qsTr("This PC can no longer talk to NOVA on %1 until you pair it again. The other devices stay paired, and the "
                   + "console keeps this PC in its list until NOVA is removed from it.").arg(novaState.consoleName)
        confirmText: qsTr("Forget this PC")
        confirmEnabled: !nova.busy
        onConfirmed: nova.forget(novaState.consoleId, novaState.address)
    }
    NovaPairDialog { id: pairDialog }
    NovaConnectDialog {
        id: connectDialog
        onOpened: {
            root.reconnecting = false
            root.settingsSaid = ""
        }
        onSettingsChosen: (settings) => root.reconnecting ? root.reconnect(settings)
                                                          : root.choose(novaState.spaceOn, novaState.noticesOn, settings)
        onPairInstead: (port, forNotices) => pairDialog.start(consoleId, address, port, forNotices)
    }

    ColumnLayout {
        id: page
        anchors.fill: parent
        anchors.leftMargin: root.framed ? Theme.space6 : 0
        // Over Remote Play the panel gives the margins: here only the scroll bar's room.
        anchors.rightMargin: root.framed ? Theme.space6 : Theme.space3
        anchors.topMargin: root.framed ? Theme.space6 : root.shallow ? Theme.space3 : 0
        spacing: root.shallow ? Theme.space2 : Theme.space4

        PageHeader {
            id: header
            title: root.framed ? qsTr("NOVA") : ""
            page: "nova"
            rule: false
            subtitle: root.shallow ? "" : root.tab === 0 && novaState.session
                      ? qsTr("How the console is now. The numbers change every 5 seconds.")
                      : qsTr("A small program that runs on the console and talks to this PC.")
            Tag {
                text: qsTr("Experimental")
                Accessible.description: tried.text
                ToolTip.visible: triedHover.hovered
                ToolTip.delay: Theme.tooltipDelay
                ToolTip.text: tried.text
                HoverHandler { id: triedHover }
            }
        }

        StateRoom {
            visible: novaState.address.length === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            title: qsTr("No console in use")
            text: qsTr("NOVA runs on a console: add yours first.")
            StyledButton {
                text: qsTr("Show the consoles")
                onClicked: window.showConsoles()
            }
        }

        Item {
            id: tabs
            visible: novaState.address.length > 0
            Layout.fillWidth: true
            implicitHeight: pageTabs.implicitHeight
            ShelfTile.TabTrack {
                width: parent.width
                height: pageTabs.height
            }
            TabBar {
                id: pageTabs
                objectName: "novaTabs"
                width: Math.min(implicitWidth, parent.width)
                currentIndex: root.tab
                spacing: 0
                background: null
                StyledTab {
                    width: implicitWidth
                    text: qsTr("Console")
                    onClicked: root.chosenTab = 0
                }
                StyledTab {
                    width: implicitWidth
                    text: qsTr("Connection")
                    onClicked: root.chosenTab = 1
                }
            }
            Connections {
                target: root
                // A tab pressed breaks the bar's own binding.
                function onTabChanged() {
                    pageTabs.currentIndex = root.tab
                    body.contentY = 0
                }
            }
        }

        Flickable {
            id: body
            objectName: "novaBody"
            visible: novaState.address.length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: board.implicitHeight + Theme.space4
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ThemedScrollBar {
                // In the margin beside the list, clear of the cards.
                parent: root
                x: root.width - width - (root.framed ? Theme.space1 : 0)
                y: page.y + body.y
                height: body.height
                policy: body.visible && body.contentHeight > body.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            }

            ColumnLayout {
                id: board
                width: body.width
                spacing: Theme.space3

                NovaLink {
                    objectName: "novaLink"
                    visible: root.tab === 1
                    Layout.fillWidth: true
                    shallow: root.shallow
                    awake: root.awake
                    available: nova.setupAvailable(novaState.type === "ps5")
                    onMainClicked: root.act()
                    onReconnectClicked: root.reconnect()
                    onCheckClicked: root.check()
                    onConnectClicked: root.connect(true)
                }

                // How the last thing went (while it runs, its words are on the cable's card).
                Banner {
                    objectName: "novaMessage"
                    visible: novaState.message.length > 0 && novaState.name !== "busy"
                    Layout.fillWidth: true
                    tone: novaState.failedMessage ? "error" : "info"
                    text: novaState.message
                }
                // Something runs for another console: one at a time.
                Banner {
                    objectName: "novaElsewhere"
                    visible: novaState.workingOn.length > 0
                    Layout.fillWidth: true
                    text: qsTr("The app is still busy with NOVA on %1. The buttons here work again once it ends.").arg(novaState.workingOn)
                }

                // How turning the console off goes: in both tabs, as NOVA's connection ends with it.
                Banner {
                    objectName: "novaPowerMessage"
                    visible: novaConsole.powerMessage.length > 0 && novaConsole.powerAddress === novaState.address
                    Layout.fillWidth: true
                    tone: novaConsole.powerFailed ? "error" : "info"
                    text: novaConsole.powerMessage
                }

                NovaConsole {
                    id: consoleTab
                    objectName: "novaConsole"
                    visible: root.tab === 0 && novaState.session
                    Layout.fillWidth: true
                    wide: root.wide
                    space: space
                    follows: visible && space.onScreen
                    onPairAgain: pairDialog.start(novaState.consoleId, novaState.address, novaState.port, novaState.noticesOn, false, true)
                }
                NovaParts.Card {
                    objectName: "novaNotThere"
                    visible: root.tab === 0 && !novaState.session
                    Layout.fillWidth: true
                    NovaParts.Heading { text: qsTr("NOVA is not connected to this PC") }
                    NovaParts.Small {
                        font: Theme.typeBody
                        text: qsTr("The console's temperatures, its queue of installs and turning it off show here while it is.")
                    }
                    StyledButton {
                        text: qsTr("Show the connection")
                        onClicked: root.chosenTab = 1
                    }
                }

                GridLayout {
                    visible: root.tab === 1
                    Layout.fillWidth: true
                    columns: root.wide ? 2 : 1
                    columnSpacing: Theme.space3
                    rowSpacing: Theme.space3

                    // ── the disks
                    NovaParts.Card {
                        objectName: "novaSpaceCard"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 54

                        NovaParts.Heading { text: qsTr("Free space") }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            visible: !novaState.spaceOn
                            text: root.lacksSpace ? nova.spaceNote : novaState.noticesOn
                                  ? qsTr("The free space is turned off.")
                                  : qsTr("The free space and the notices on the TV are turned off.")
                            color: Theme.textPrimary
                            font: Theme.typeBody
                            wrapMode: Text.WordWrap
                        }
                        StyledButton {
                            objectName: "novaTurnOn"
                            visible: !novaState.spaceOn && !root.lacksSpace
                            enabled: !nova.busy
                            text: novaState.noticesOn ? qsTr("Turn on the free space") : qsTr("Turn on free space and notices")
                            onClicked: root.choose(true, true)
                        }
                        NovaSpace {
                            id: space
                            objectName: "novaSpace"
                            visible: novaState.spaceOn
                            alsoShown: root.visible && root.tab === 0
                            Layout.fillWidth: true
                            awake: root.awake
                        }
                        NovaParts.Small {
                            visible: novaState.spaceOn
                            text: space.ready ? qsTr("A USB drive shows here while it is plugged into the console.")
                                : !novaState.session ? qsTr("The numbers show here while NOVA answers.")
                                : novaState.waits ? qsTr("The numbers show here after step 3.") : nova.spaceNote
                        }
                        Item { Layout.fillHeight: true }
                    }

                    // ── the two switches
                    NovaParts.Card {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 46

                        NovaParts.Heading { text: qsTr("Choices") }
                        StyledCheck {
                            objectName: "novaSpaceSwitch"
                            text: qsTr("Show the free space of the disks")
                            enabled: !nova.busy && (novaState.spaceOn || !root.lacksSpace)
                            checked: novaState.spaceOn
                            onToggled: {
                                const wanted = checked
                                // It shows what is saved, whatever comes of the click.
                                checked = Qt.binding(function () { return novaState.spaceOn })
                                root.choose(wanted, novaState.noticesOn)
                            }
                        }
                        StyledCheck {
                            objectName: "novaNotices"
                            text: qsTr("Tell me on the console's screen when a transfer or an install ends")
                            enabled: !nova.busy
                            checked: novaState.noticesOn
                            onToggled: {
                                const wanted = checked
                                checked = Qt.binding(function () { return novaState.noticesOn })
                                root.choose(novaState.spaceOn, wanted)
                            }
                        }
                        NovaParts.Small {
                            objectName: "novaNoticeNote"
                            text: novaState.session && (novaState.noticeState === "missing" || novaState.noticeState === "unavailable")
                                  ? nova.noticeNote
                                  : qsTr("A short fixed sentence, with no name of a game, a file, an account or a console. Anyone "
                                         + "who sees the TV, a recording or a broadcast sees it too.")
                        }
                        StyledButton {
                            objectName: "novaTestNotice"
                            visible: novaState.noticesOn
                            enabled: novaState.session && novaState.noticeState === "ready" && !nova.sendingNotice && !nova.busy
                            chip: true
                            text: qsTr("Send a test notice")
                            onClicked: nova.sendTestNotice(novaState.consoleId, novaState.address, novaState.port)
                        }
                        NovaParts.Small {
                            objectName: "novaNoticeResult"
                            visible: novaState.noticesOn && novaState.session && text.length > 0
                            color: nova.noticeMessageIsError ? Theme.errorText : Theme.textSecondary
                            text: nova.noticeMessage
                            Accessible.role: Accessible.AlertMessage
                            Accessible.name: text
                        }
                        Item { Layout.fillHeight: true }
                        NovaParts.Small {
                            text: novaState.answers
                                  ? qsTr("NOVA reads these choices only as it starts: one it was not started with needs a restart of the console.")
                                  : qsTr("What you choose goes with NOVA and works right after connecting.")
                        }
                    }
                }

                // ── what NOVA lets this PC do
                NovaParts.Card {
                    visible: root.tab === 1
                    Layout.fillWidth: true

                    NovaParts.Heading { text: qsTr("What OrbisLink can do through NOVA") }
                    GridLayout {
                        Layout.fillWidth: true
                        columns: root.wide ? 2 : 1
                        columnSpacing: Theme.space6
                        rowSpacing: Theme.space2
                        // Ticked once the console said yes to all of it.
                        Fact {
                            readonly property bool given: novaState.session && novaState.readsLog && novaState.spaceState === "ready"
                            iconName: given ? "check" : "minus"
                            tone: given ? Theme.ok : Theme.textSecondary
                            text: qsTr("See the state of NOVA and of the console, the free space and NOVA's log.")
                        }
                        Fact {
                            readonly property bool given: novaState.session && novaState.noticesOn && novaState.noticeState === "ready"
                            iconName: given ? "check" : "minus"
                            tone: given ? Theme.ok : Theme.textSecondary
                            text: novaState.noticesOn ? qsTr("Show notices on the TV, because you turned them on.")
                                                      : qsTr("Show notices on the TV, only if you turn them on.")
                        }
                        Fact {
                            readonly property bool given: novaState.powerState === "ready"
                            iconName: given ? "check" : "minus"
                            tone: given ? Theme.ok : Theme.textSecondary
                            text: given ? qsTr("Turn the console off, restart it and install what is on it, because you allowed it.")
                                        : qsTr("Turn the console off, restart it and install what is on it, only if you allow it.")
                        }
                        Fact {
                            iconName: "close"
                            text: qsTr("It cannot see or change the console's files.")
                        }
                        Fact {
                            iconName: "unlock"
                            tone: Theme.warn
                            text: qsTr("What passes between the two is not encrypted: use it only on your home network.")
                        }
                        Fact {
                            id: tried
                            iconName: "info"
                            text: qsTr("Tried on one PS4. Never on a PS5.")
                        }
                    }
                    Opener {
                        objectName: "novaDetails"
                        text: qsTr("Details")
                        open: root.detailsOpen
                        onClicked: root.detailsOpen = !root.detailsOpen
                    }
                    NovaParts.Small {
                        visible: root.detailsOpen
                        text: novaState.granted.length > 0 ? qsTr("The permissions this PC was given as it was paired:")
                              : qsTr("The permissions this PC asks for as it is paired (and NOTIFY_CONSOLE with the notices on):")
                    }
                    GridLayout {
                        id: scopes
                        visible: root.detailsOpen
                        Layout.fillWidth: true
                        columns: root.wide ? 4 : 2
                        columnSpacing: Theme.space3
                        rowSpacing: Theme.space1
                        Repeater {
                            model: {
                                const names = novaState.granted.length > 0 ? novaState.granted : root.defaultScopes
                                const cells = []
                                for (let i = 0; i < names.length; ++i)
                                    cells.push(names[i], root.scopeText(names[i]))
                                return cells
                            }
                            delegate: Text {
                                required property string modelData
                                required property int index
                                readonly property bool words: index % 2 === 1
                                Layout.fillWidth: words
                                Layout.preferredWidth: words ? 1 : implicitWidth
                                Layout.alignment: Qt.AlignTop
                                text: modelData
                                textFormat: Text.PlainText
                                color: words ? Theme.textSecondary : Theme.textPrimary
                                font: words ? Theme.typeCaption : Theme.typeMonoSmall
                                wrapMode: words ? Text.WordWrap : Text.NoWrap
                            }
                        }
                    }
                    NovaParts.Small {
                        visible: root.detailsOpen && text.length > 0
                        text: root.capabilitiesText()
                    }
                }

                // ── NOVA's log
                NovaParts.Card {
                    visible: root.tab === 1
                    Layout.fillWidth: true

                    NovaParts.Heading { text: qsTr("NOVA's log") }
                    NovaParts.Small {
                        text: !novaState.session ? qsTr("It can be read while NOVA is connected.")
                            : !novaState.readsLog ? qsTr("The console does not let this PC read it.")
                            : qsTr("The last lines NOVA wrote, for when something fails. Read as you open it.")
                    }
                    Opener {
                        objectName: "novaLog"
                        enabled: novaState.readsLog && novaState.port > 0
                        text: open ? qsTr("Hide the log") : qsTr("Show the log")
                        open: root.logOpen
                        onClicked: {
                            root.logOpen = !root.logOpen
                            if (root.logOpen)
                                nova.readLog(novaState.consoleId, novaState.address, novaState.port)
                        }
                    }
                    NovaParts.Small {
                        visible: root.logOpen && text.length > 0
                        text: nova.logNote.length > 0 ? nova.logNote : nova.log.length === 0 ? qsTr("Nothing in it.") : ""
                    }
                    Plate {
                        visible: root.logOpen && nova.log.length > 0
                        sunken: true
                        radius: Theme.radiusRow
                        Layout.fillWidth: true
                        implicitHeight: Math.min(lines.contentHeight + 2 * Theme.space2, 260)
                        ListView {
                            id: lines
                            anchors.fill: parent
                            anchors.margins: Theme.space2
                            clip: true
                            activeFocusOnTab: true
                            Accessible.role: Accessible.List
                            Accessible.name: qsTr("NOVA's log")
                            boundsBehavior: Flickable.StopAtBounds
                            ScrollBar.vertical: ThemedScrollBar { }
                            model: nova.log
                            // The newest line is the last one.
                            onCountChanged: Qt.callLater(positionViewAtEnd)
                            Keys.onUpPressed: flick(0, 600)
                            Keys.onDownPressed: flick(0, -600)
                            delegate: Text {
                                required property var modelData
                                width: ListView.view.width - Theme.space3
                                text: [modelData.time, modelData.level, modelData.source, modelData.message].join("  ")
                                textFormat: Text.PlainText
                                color: Theme.textPrimary
                                font: Theme.typeMonoSmall
                                wrapMode: Text.WrapAnywhere
                            }
                        }
                        FocusRing { visible: lines.activeFocus }
                    }
                }

                // ── apart from the rest: ending it
                NovaParts.Card {
                    objectName: "novaEnd"
                    visible: novaState.paired && root.tab === 1
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.space3

                    NovaParts.Heading { text: qsTr("End the pairing") }
                    NovaParts.Small {
                        text: qsTr("Forgetting this PC ends only its own pairing. Removing NOVA ends every one, the TV's too: it goes "
                                   + "over FTP, so the console has to be on, and NOVA does not have to answer.")
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.space2
                        StyledButton {
                            objectName: "novaForget"
                            enabled: !nova.busy
                            text: qsTr("Forget this PC")
                            onClicked: forgetConfirm.open()
                        }
                        StyledButton {
                            objectName: "novaRemove"
                            enabled: !nova.busy
                            danger: true
                            iconName: "trash"
                            text: qsTr("Remove NOVA…")
                            onClicked: connectDialog.start("remove", novaState.consoleId, novaState.address,
                                                           novaState.type === "ps5", novaState.ftpPort)
                        }
                    }
                }
            }
        }
    }
}
