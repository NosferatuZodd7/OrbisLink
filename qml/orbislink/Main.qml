// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "Orbit.mjs" as Orbit

ApplicationWindow {
    id: window
    width: 1280
    height: 800
    // The sidebar folded and a page beside it fit from here, also on a
    // 1366x768 screen at 150 % (910x512 there, less the taskbar).
    minimumWidth: 900
    minimumHeight: 480
    visible: true
    color: Theme.backdropBase
    title: qsTr("OrbisLink — %1").arg(app.consoleName)

    property bool panelVisible: true
    // Whether it was open before Remote Play started (see onAnyStreamingChanged).
    property bool openBeforeStream: false
    // What the console in use has shown it offers besides Remote Play. The
    // side panel only opens once FTP or the installer has answered (the
    // installer works without FTP: the console downloads from this PC) —
    // not while the check is still under way, so it never opens on an empty
    // list only to close a moment later when nothing answers. A check under
    // way keeps what was known (no flicker every time the services are
    // asked again); another console in use starts from nothing. Items still
    // in the queue keep the panel available whatever the console offers.
    property bool ftpConfirmed: false
    property bool installerConfirmed: false
    property string confirmedFor: ""
    function noteServices() {
        if (confirmedFor !== app.consoleAddress) {
            confirmedFor = app.consoleAddress
            ftpConfirmed = false
            installerConfirmed = false
        }
        if (app.ftpState === "available")
            ftpConfirmed = true
        else if (app.ftpState === "unavailable" || app.ftpState === "not-applicable")
            ftpConfirmed = false
        if (app.installerState === "available")
            installerConfirmed = true
        else if (app.installerState === "unavailable" || app.installerState === "not-applicable")
            installerConfirmed = false
    }
    Connections {
        target: app
        function onStatusChanged() { window.noteServices() }
        function onSettingsChanged() { window.noteServices() }
    }
    readonly property bool ftpAbsent: !ftpConfirmed
    readonly property bool servicesChecking: !ftpConfirmed && !installerConfirmed
                                             && (app.ftpState === "checking" || app.ftpState === "unknown"
                                                 || app.installerState === "checking"
                                                 || app.installerState === "unknown")
    readonly property bool panelAllowed: ftpConfirmed || installerConfirmed || app.queue.count > 0
                                         || games.conversions.length > 0
    // Whether the transfers' spine is on screen.
    readonly property bool panelShown: panelVisible && panelAllowed && !streamFullscreen
    // The transfers are a pane beside the page at every width, never over it:
    // the page gives up the room and lays itself out again. Under
    // Theme.dockMinWindow (1440 px) the open pane folds the sidebar to its
    // icons (navCompact); under Theme.compactWindow (1140 px) the pane itself
    // is narrower, so at the window's minimum the page keeps 460 px.
    readonly property int panelWidth: width < Theme.compactWindow ? Theme.inspectorCompact : Theme.inspectorWidth
    // Remote Play starts with the stage whole (DEN-04): the pane closes, can
    // be opened beside the stage, and comes back when the session ends.
    onAnyStreamingChanged: {
        if (anyStreaming) {
            openBeforeStream = panelVisible
            panelVisible = false
        } else if (openBeforeStream) {
            panelVisible = true
        }
    }
    // The panel closed while jobs go on: a narrow column with them instead,
    // until they are done.
    readonly property bool railShown: !panelShown && !streamFullscreen && transferPanel.busy
    // In full screen, the same column over the picture (F9, or the button on
    // Remote Play's bar), to glance at the transfers without leaving the game.
    property bool queueOverPicture: false
    // What the main area shows: the consoles ("home"), "games", "store",
    // "saves" or "payloads".
    property string view: typeof demoView !== "undefined" && demoView.length > 0
                          ? (demoView === "store-local" ? "store"
                             : demoView === "payloads-library" ? "payloads" : demoView)
                          : typeof demoGames !== "undefined" && demoGames ? "games" : "home"
    // The console in use in one word, from Theme's one state table: the
    // toolbar's chip and the status line say the same ("" with no console).
    readonly property string consoleMood: {
        if (app.consoleAddress.length === 0 || app.consoles.length === 0)
            return ""
        if (app.ftpState === "available" || app.remotePlayState === "available" || streamsOn(app.consoleAddress))
            return "ready"
        if (app.ftpState === "checking" || app.remotePlayState === "checking")
            return "busy"
        return "offline"
    }
    readonly property string panelLockReason: servicesChecking
        ? qsTr("Still checking the console's FTP and installer: the transfers open as soon as one answers.")
        : qsTr("This console only offers Remote Play: it has "
               + "neither FTP nor the remote installer running (a jailbreak adds them).")
    // Full screen for the stream: hides the navigation and the transfers,
    // and the window takes up the whole screen.
    property bool streamFullscreen: false

    // Remote Play's picture on screen: a page opened then shows over it
    // (SectionOverlay), so the game stays in sight; otherwise it takes the
    // main area, as always.
    readonly property bool demoSectionOn: typeof demoSection !== "undefined" && demoSection.length > 0
    // The two Remote Play sessions (the second one at once on another
    // console): each live while it streams or starts again.
    // The second is live from the moment it starts connecting (it has no
    // card to show that on); the first too while the second is on.
    readonly property bool live2: typeof stream2 !== "undefined" && stream2 !== null
                                  && (stream2.streaming || stream2.restarting || stream2.sessionAddress.length > 0)
    readonly property bool live1: typeof stream !== "undefined" && stream !== null
                                  && (stream.streaming || stream.restarting
                                      || (live2 && stream.sessionAddress.length > 0))
    readonly property bool anyStreaming: live1 || live2
    // The consoles the sessions hold (streaming, connecting, starting again).
    readonly property var sessionAddresses: {
        var out = []
        if (typeof stream !== "undefined" && stream !== null && stream.sessionAddress.length > 0)
            out.push(stream.sessionAddress)
        if (typeof stream2 !== "undefined" && stream2 !== null && stream2.sessionAddress.length > 0)
            out.push(stream2.sessionAddress)
        return out
    }
    function inSession(address) { return address.length > 0 && sessionAddresses.indexOf(address) >= 0 }
    readonly property bool twoSessions: live1 && live2
    // The picture played (1 or 2) while there are two: it takes the
    // controller, the keyboard, the microphone and the sound.
    property int focusedSession: 1
    // The one that has just come in is the one played (not while it is still
    // connecting: the other keeps the controller and the sound until then);
    // when one ends, the other. Nor when it came back by itself after its
    // connection was lost: the other may be the one being played.
    readonly property bool streams1: typeof stream !== "undefined" && stream !== null && stream.streaming
    readonly property bool streams2: typeof stream2 !== "undefined" && stream2 !== null && stream2.streaming
    onStreams1Changed: if (streams1 && live2 && !stream.cameBack) focusedSession = 1
    onStreams2Changed: if (streams2 && !stream2.cameBack) focusedSession = 2
    onLive1Changed: if (!live1 && live2) focusedSession = 2
    onLive2Changed: if (!live2) focusedSession = 1
    // Each session's own sound choice, from before two were on: put back
    // when back to one (the quiet one was only made quiet for the other).
    property bool mutedBefore1: false
    property bool mutedBefore2: false
    // Whether a session streams from this console (not only connecting).
    function streamsOn(address) {
        return address.length > 0
            && ((streams1 && stream.sessionAddress === address) || (streams2 && stream2.sessionAddress === address))
    }
    function applySessionFocus() {
        if (typeof stream === "undefined" || stream === null || typeof stream2 === "undefined" || stream2 === null)
            return
        stream.inputActive = !twoSessions || focusedSession === 1
        stream2.inputActive = !twoSessions || focusedSession === 2
        // The sound follows the picture played; either can be turned back on
        // from the bar afterwards.
        if (twoSessions) {
            stream.muted = focusedSession !== 1
            stream2.muted = focusedSession !== 2
        }
    }
    onFocusedSessionChanged: applySessionFocus()
    onTwoSessionsChanged: {
        if (typeof stream === "undefined" || stream === null || typeof stream2 === "undefined" || stream2 === null)
            return
        if (twoSessions) {
            mutedBefore1 = stream.muted
            mutedBefore2 = stream2.muted
        }
        applySessionFocus()
        // Back to one: the sound made quiet for the other comes back, each as
        // it was before the two were on.
        if (!twoSessions) {
            stream.muted = mutedBefore1
            stream2.muted = mutedBefore2
        }
    }
    readonly property bool streamOnScreen: (demoSectionOn || anyStreaming)
                                           && view === "home" && !streamFullscreen
    // The page over the picture ("games", "store", "saves", "payloads"), or "".
    property string overSection: ""
    onStreamOnScreenChanged: if (!streamOnScreen) overSection = ""
    // The keyboard goes with what is in front: the page while it is open,
    // the console again once it closes.
    onOverSectionChanged: {
        if (overSection.length > 0)
            sectionOverlay.forceActiveFocus()
        else
            streamArea.focusPicture()
    }
    // A page, open (over the picture while it plays), whatever was before.
    function showSection(name) {
        if (streamOnScreen)
            overSection = name
        else
            view = name
    }
    // A page's own way back: out of the overlay, or back to the consoles.
    function closeSection() {
        if (overSection.length > 0)
            overSection = ""
        else
            view = "home"
    }
    function sectionTitle(name) {
        switch (name) {
        case "games": return qsTr("Games")
        case "store": return qsTr("Homebrew store")
        case "saves": return qsTr("Save vault")
        case "trophies": return qsTr("Trophy vault")
        case "payloads": return qsTr("Payloads")
        case "shadowmount": return qsTr("ShadowMountPlus")
        case "nova": return qsTr("NOVA")
        }
        return ""
    }
    function sectionIcon(name) {
        switch (name) {
        case "games": return "disc"
        case "store": return "store"
        case "saves": return "archive"
        case "trophies": return "trophy"
        case "payloads": return "zap"
        case "shadowmount": return "hard-drive"
        case "nova": return "sparkle"
        }
        return ""
    }

    // The navigation: open (wide, with names) or folded to its icons. Left
    // to itself it folds when the window is narrow, sooner with the transfers
    // open beside the page; a click on its foot decides instead, until the
    // app closes.
    property var navChoice: undefined
    // Under 1140 px the open transfers and the unfolded sidebar would leave
    // the page under 460 px: there it is one or the other.
    readonly property bool navOrPanel: panelShown && width < Theme.compactWindow
    readonly property bool navCompact: navChoice !== undefined && !navOrPanel ? navChoice
                                        : width < (panelShown ? Theme.dockMinWindow : Theme.compactWindow)

    // A page from the navigation: over the picture while it plays (the same
    // page again closes it), in the main area otherwise.
    function goTo(name) {
        if (streamOnScreen) {
            overSection = overSection === name ? "" : name
            return
        }
        overSection = ""
        view = name
    }
    // The saved consoles: their cards, or — while Remote Play's picture is on
    // screen, where the cards make way for it — their list over the picture,
    // to choose another for the pages while the session goes on.
    function showConsoles() {
        if (streamOnScreen) {
            settingsDialog.loadValues()
            settingsDialog.section = 0
            settingsDialog.open()
            return
        }
        showHome()
    }
    // The consoles — or, while Remote Play plays, the picture alone.
    // Settings, open at one section (the hints that name a setting).
    function openSettings(section) {
        settingsDialog.loadValues()
        settingsDialog.section = section
        settingsDialog.open()
    }
    function showHome() {
        overSection = ""
        view = "home"
    }
    function togglePanel() {
        if (streamFullscreen) {
            queueOverPicture = !queueOverPicture
            return
        }
        if (window.panelAllowed)
            window.panelVisible = !window.panelVisible
        else
            toast.show(window.panelLockReason, "info")
    }
    // F6 and Shift+F6: the keyboard to the next pane, in reading order
    // (sidebar, toolbar, page, transfers), at its first control.
    function nextPane(step) {
        var panes = [sideNav, topBar, sheet, transfersPlate].filter(function (p) { return p.visible })
        var at = -1
        for (var i = 0; i < panes.length; ++i)
            for (var p = activeFocusItem; p; p = p.parent)
                if (p === panes[i])
                    at = i
        var pane = panes[(at + step + panes.length) % panes.length]
        var first = pane.nextItemInFocusChain(true)
        if (first)
            first.forceActiveFocus(Qt.TabFocusReason)
    }

    function setStreamFullscreen(isActive) {
        if (streamFullscreen === isActive)
            return
        streamFullscreen = isActive
        window.visibility = isActive ? Window.FullScreen : Window.Windowed
    }

    // F9 shows and hides the side panel.
    Shortcut {
        sequence: "F9"
        onActivated: window.togglePanel()
    }
    Shortcut {
        sequence: "F6"
        onActivated: window.nextPane(1)
    }
    Shortcut {
        sequence: "Shift+F6"
        onActivated: window.nextPane(-1)
    }
    Shortcut {
        sequence: "Ctrl+,"
        onActivated: settingsDialog.loadValues(), settingsDialog.open()
    }
    // The log one shortcut away: when something goes wrong, it is the
    // first place to look.
    Shortcut {
        sequence: "Ctrl+L"
        onActivated: diagnosticsDialog.open()
    }
    // F11 enters and leaves full screen; Esc only leaves (inside the stream,
    // Esc ends the session — see StreamVideo.qml).
    Shortcut {
        sequence: "F11"
        onActivated: window.setStreamFullscreen(!window.streamFullscreen)
    }
    // Ctrl+1 to Ctrl+8: the pages, in the navigation's order (the store,
    // ShadowMountPlus and NOVA only where the navigation shows them).
    readonly property var pageOrder: ["home", "games"]
        .concat(typeof store !== "undefined" && store !== null ? ["store"] : [])
        .concat(["saves", "trophies", "payloads"])
        .concat(typeof shadowMount !== "undefined" && shadowMount !== null && shadowMount.ps5 ? ["shadowmount"] : [])
        .concat(novaState.built ? ["nova"] : [])
    Repeater {
        model: 8
        Item {
            required property int index
            Shortcut {
                sequence: "Ctrl+" + (index + 1)
                enabled: index < window.pageOrder.length
                onActivated: index === 0 ? window.showHome() : window.goTo(window.pageOrder[index])
            }
        }
    }

    // Focus that a dialog leaves goes back where it was before the dialog
    // (Qt hands it to the window itself), and a control Tab reaches below the
    // fold of a scrolling view is brought into sight.
    property Item pageFocus: null
    onActiveFocusItemChanged: {
        const item = activeFocusItem
        if (!item)
            return
        if (!item.parent || item === window.contentItem) {
            Qt.callLater(window.focusPage)
            return
        }
        let inDialog = false
        for (let p = item; p; p = p.parent)
            inDialog = inDialog || p === window.overlay
        if (!inDialog)
            pageFocus = item
        window.reveal(item)
    }
    // Later, and only while nothing else has it: what had it may be losing it because it is being destroyed, and drawing it
    // after that ends the app.
    function focusPage() {
        const now = activeFocusItem
        if (pageFocus && pageFocus.visible && pageFocus.enabled && (!now || !now.parent || now === window.contentItem))
            pageFocus.forceActiveFocus()
    }
    function reveal(item) {
        for (let p = item.parent; p; p = p.parent) {
            // Not a scrolling view; or the item fills it (a text area): it scrolls itself.
            if (p.contentItem === undefined || p.contentY === undefined || p.flickableDirection === undefined
                    || item.height + 24 > p.height)
                continue
            const at = item.mapToItem(p.contentItem, 0, 0)
            if (at.y - 12 < p.contentY)
                p.contentY = Math.max(p.originY, at.y - 12)
            else if (at.y + item.height + 12 > p.contentY + p.height)
                p.contentY = Math.max(p.originY, Math.min(at.y + item.height + 12 - p.height,
                                                          p.originY + p.contentHeight - p.height))
        }
    }

    // The background the glass takes its light from: the room, or under the
    // Orbit theme its scene, standing still (one frame) while Remote Play
    // streams, while the window cannot be seen or is not the active one, and when
    // its animation is Off.
    Loader {
        anchors.fill: parent
        sourceComponent: Theme.orbit ? orbitRoom : glassRoom
    }
    // The theme's three inputs: Motion is the saved background_animation
    // ("on" is Full), for the whole interface; the pixel ratio; the renderer.
    Binding { target: Theme; property: "motion"; value: ["reduced", "off"].indexOf(app.backgroundAnimation) >= 0 ? app.backgroundAnimation : "full" }
    Binding { target: Theme; property: "dpr"; value: Screen.devicePixelRatio }
    Binding { target: Theme; property: "lowWindow"; value: window.height < 600 }
    Binding { target: Theme; property: "software"; value: typeof softwareRendering !== "undefined" && softwareRendering === true }
    // Nobody sees what moves behind the panes: a picture on the stage, or a
    // window hidden, folded or behind another.
    readonly property bool away: window.visibility === Window.Minimized
                                 || !window.visible || window.visibility === Window.Hidden
                                 || Qt.application.state === Qt.ApplicationInactive
                                 || Qt.application.state === Qt.ApplicationHidden
                                 || Qt.application.state === Qt.ApplicationSuspended
    readonly property bool resting: away || window.anyStreaming
    Component {
        id: glassRoom
        GlassBackground {}
    }
    Component {
        id: orbitRoom
        OrbitBackground {
            scenePalette: Theme.orbitPalette
            fps: Orbit.frameRate(Theme.software && Theme.motion === "full" ? "reduced" : app.backgroundAnimation, window.anyStreaming,
                                 window.visibility === Window.Minimized, window.away)
        }
    }

    // Over the background at rest, a light that follows the game's sound.
    Loader {
        objectName: "soundLight"
        anchors.fill: parent
        active: app.soundLight && window.anyStreaming && !window.streamFullscreen && !window.away
                && Theme.motion === "full" && !Theme.software && GraphicsInfo.api !== GraphicsInfo.Software
        sourceComponent: SoundLight { sessions: [stream, stream2].filter(one => one) }
    }

    // The panes, straight on the backdrop with Theme.paneGap around and
    // between them: the sidebar; the toolbar band; the page, with its status
    // line; the transfers. In full screen only the picture.
    RowLayout {
        anchors.fill: parent
        anchors.margins: window.streamFullscreen ? 0 : Theme.paneGap
        spacing: window.streamFullscreen ? 0 : Theme.paneGap

        // ───────────────────────────── the sidebar
        SideNav {
            id: sideNav
            visible: !window.streamFullscreen
            Layout.fillHeight: true
            Layout.preferredWidth: visible ? (compact ? Theme.sideNavCompact : Theme.sideNavWidth) : 0
            compact: window.navCompact
            transfers: transferPanel.activeCount
            transfersOpen: window.panelShown
            transfersAllowed: window.panelAllowed
            onFoldToggled: {
                var fold = !window.navCompact
                if (!fold && window.navOrPanel)
                    window.panelVisible = false
                window.navChoice = fold
            }
            onTransfersToggled: window.togglePanel()
            onLogRequested: diagnosticsDialog.open()
            onSettingsRequested: { settingsDialog.loadValues(); settingsDialog.open() }
            onCustomThemeRequested: {
                settingsDialog.loadValues()
                settingsDialog.section = 4
                settingsDialog.open()
            }
            Behavior on Layout.preferredWidth {
                NumberAnimation { duration: Theme.normal; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.ease }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: Theme.paneGap

            // ───────────────────────────── the toolbar
            TopBar {
                id: topBar
                visible: !window.streamFullscreen
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.toolbarHeight
                transfers: transferPanel.activeCount
                transfersOpen: window.panelShown
                transfersAllowed: window.panelAllowed
                onTransfersToggled: window.togglePanel()
                onLogRequested: diagnosticsDialog.open()
            }

            // No spacing of its own: each pane after the page brings its
            // gap, so a closed one (0 wide) leaves none.
            RowLayout {
                id: workRow
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // ───────────────────────────── the page
                Plate {
                    id: sheet
                    level: "content"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    // In full screen the picture has the whole window.
                    // Solid with a picture in it: the sheet's colour at the picture's corners is, and the light behind shows through no other.
                    color: window.streamFullscreen ? "transparent" : window.anyStreaming ? Theme.over(fill, Theme.backdropBase) : fill
                    border.width: window.streamFullscreen ? 0 : Theme.hairline
                    radius: window.streamFullscreen ? 0 : Theme.radiusPane

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 0

                        Item {
                            id: pageArea
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            // Nothing of a page is drawn past its pane.
                            clip: !window.streamFullscreen
                            // Another page fades in (Theme.normal; at once under Motion Off).
                            NumberAnimation {
                                id: pageFade
                                target: pageArea
                                property: "opacity"
                                from: 0
                                to: 1
                                duration: Theme.normal
                            }
                            Connections {
                                target: window
                                function onViewChanged() { pageFade.restart() }
                            }

                            // Each page's place (the pages themselves are further
                            // down: over Remote Play they move into the overlay).
                            PageSlot {
                                id: gamesSlot
                                anchors.fill: parent
                                visible: window.view === "games"
                            }
                            PageSlot {
                                id: savesSlot
                                anchors.fill: parent
                                visible: window.view === "saves"
                            }
                            PageSlot {
                                id: trophiesSlot
                                shortHeight: 0
                                anchors.fill: parent
                                visible: window.view === "trophies"
                            }
                            PageSlot {
                                id: payloadsSlot
                                anchors.fill: parent
                                visible: window.view === "payloads"
                            }
                            PageSlot {
                                id: storeSlot
                                anchors.fill: parent
                                visible: window.view === "store"
                            }
                            PageSlot {
                                id: shadowMountSlot
                                anchors.fill: parent
                                visible: window.view === "shadowmount"
                            }
                            PageSlot {
                                id: novaSlot
                                // It scrolls itself.
                                shortHeight: 0
                                anchors.fill: parent
                                visible: window.view === "nova"
                            }

                            Item {
                                anchors.fill: parent
                                visible: window.view !== "games" && window.view !== "saves" && window.view !== "store"
                                         && window.view !== "payloads" && window.view !== "trophies"
                                         && window.view !== "shadowmount" && window.view !== "nova"

                                StreamArea {
                                    id: streamArea
                                    anchors.fill: parent
                                    // Back to the home page: whatever was open on top of
                                    // the cards gets out of the way of the console just
                                    // registered.
                                    onRegisteredHere: {
                                        settingsDialog.close()
                                    }
                                }

                                // A page over the picture, while Remote Play plays.
                                SectionOverlay {
                                    id: sectionOverlay
                                    // The picture's box, not the page's: nothing of it crosses that edge.
                                    x: streamArea.stageX
                                    y: streamArea.stageY
                                    width: streamArea.stageW
                                    height: streamArea.stageH
                                    section: window.overSection
                                    title: window.sectionTitle(window.overSection)
                                    iconName: window.sectionIcon(window.overSection)
                                    onClosed: window.overSection = ""
                                }
                            }
                        }

                        // ── A notice's own room, under the page: it never
                        // sits over what can be clicked. Over a picture that
                        // plays it takes none (the picture keeps its size).
                        Item {
                            visible: toast.visible && !toast.over && !toast.overPicture
                            Layout.fillWidth: true
                            implicitHeight: toast.height + Theme.space2
                        }

                        // ── The status line, at the foot of the page: the
                        // console's state in its word and icon, the last
                        // message, this PC's address and the version.
                        Item {
                            id: statusLine
                            Layout.fillWidth: true
                            visible: !window.streamFullscreen
                            implicitHeight: visible ? Theme.statusHeight : 0
                            readonly property string mood: window.consoleMood
                            // Not answering: a click opens the log.
                            readonly property bool opensLog: mood === "offline"

                            Rectangle {
                                anchors.top: parent.top
                                width: parent.width
                                height: Theme.hairline
                                color: Theme.divider
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: Theme.space6
                                anchors.rightMargin: Theme.space6
                                spacing: Theme.space2

                                Icon {
                                    visible: statusLine.mood.length > 0 || app.statusMessage.length > 0
                                    name: statusLine.mood.length > 0 ? Theme.stateIcon(statusLine.mood) : "info"
                                    size: Theme.iconInline
                                    color: statusLine.mood.length > 0 ? Theme.stateTone(statusLine.mood) : Theme.textSecondary
                                    spinning: statusLine.mood === "busy"
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    visible: statusLine.mood.length > 0
                                    text: Theme.stateWord(statusLine.mood)
                                    color: Theme.stateText(statusLine.mood)
                                    font: Theme.typeCaption
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    visible: statusLine.mood.length > 0 && app.statusMessage.length > 0
                                    text: "·"
                                    color: Theme.textTertiary
                                    font: Theme.typeCaption
                                }
                                ElideText {
                                    Layout.fillWidth: true
                                    text: app.statusMessage
                                    color: Theme.textSecondary
                                    font: Theme.typeCaption
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    // On a narrow page the address alone: the message keeps some words.
                                    text: statusLine.width < Theme.stateViewWidth ? app.httpServerAddress
                                                                                  : qsTr("Local HTTP: %1").arg(app.httpServerAddress)
                                    color: Theme.textSecondary
                                    font: Theme.typeMonoSmall
                                }
                                // Nor the version there (it is in Settings, too).
                                Text {
                                    textFormat: Text.PlainText
                                    visible: statusLine.width >= Theme.stateViewWidth
                                    text: "·"
                                    color: Theme.textTertiary
                                    font: Theme.typeCaption
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    visible: statusLine.width >= Theme.stateViewWidth
                                    text: "v" + app.version
                                    color: Theme.textSecondary
                                    font: Theme.typeMonoSmall
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                visible: statusLine.opensLog
                                cursorShape: Qt.PointingHandCursor
                                hoverEnabled: true
                                onClicked: diagnosticsDialog.open()
                                ToolTip.visible: containsMouse
                                ToolTip.delay: Theme.tooltipDelay
                                ToolTip.text: qsTr("Open the log (Ctrl+L)")
                            }
                        }
                    }
                }

                // ───────────────────────────── the transfers
                // The queue and the console's files, in their own pane beside
                // the page, at every width.
                Item {
                    id: panelDock
                    Layout.fillHeight: true
                    // Always in the row, 0 wide (and without the gap) when
                    // closed: a row that gains an item it had hidden could keep
                    // a stale geometry (DEN-01).
                    readonly property int fullWidth: window.panelShown ? Theme.paneGap + window.panelWidth
                                                   : window.railShown ? Theme.paneGap + Theme.sideNavCompact : 0
                    Layout.preferredWidth: fullWidth
                    Layout.minimumWidth: fullWidth
                }
                Plate {
                    id: transfersPlate
                    objectName: "transfersPane"
                    parent: panelDock
                    anchors.fill: parent
                    anchors.leftMargin: Theme.paneGap
                    level: "content"
                    visible: window.panelShown

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.space3
                        anchors.rightMargin: Theme.space3
                        anchors.topMargin: Theme.space4
                        anchors.bottomMargin: Theme.space3
                        spacing: Theme.space3

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space2
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                Eyebrow { text: qsTr("Transfers") }
                                // The console the files and the queue are
                                // of: a click chooses another.
                                ConsoleSwitch {
                                    Layout.fillWidth: true
                                    heading: true
                                }
                            }
                            // The queue's packages paused or going on: only
                            // while there is something to pause (or resume).
                            StyledToolButton {
                                Layout.alignment: Qt.AlignTop
                                visible: transferPanel.taskActive > 0 || app.queuePaused
                                chip: true
                                iconName: transferPanel.paused ? "play" : "pause"
                                Accessible.name: transferPanel.paused ? qsTr("Resume the queue") : qsTr("Pause the queue")
                                ToolTip.visible: hovered
                                ToolTip.delay: Theme.tooltipDelay
                                ToolTip.text: Accessible.name
                                onClicked: transferPanel.togglePause()
                            }
                            StyledToolButton {
                                Layout.alignment: Qt.AlignTop
                                chip: true
                                iconName: "close"
                                ToolTip.visible: hovered
                                ToolTip.delay: Theme.tooltipDelay
                                ToolTip.text: qsTr("Hide the transfers (F9)")
                                onClicked: window.panelVisible = false
                            }
                        }

                        // Queue and files as a segmented control. Without FTP on
                        // the console there is only the queue: no tabs. With
                        // nothing in the queue there is only the file list: the
                        // queue's tab comes back with its first job.
                        TabBar {
                            id: tabs
                            visible: !window.ftpAbsent && transferPanel.cardCount > 0
                            Layout.fillWidth: true
                            currentIndex: demoTab
                            spacing: 0
                            background: ShelfTile.TabTrack {}

                            StyledTab {
                                flush: false
                                text: transferPanel.activeCount > 0 ? qsTr("Queue (%1)").arg(transferPanel.activeCount)
                                                                    : qsTr("Queue")
                            }
                            StyledTab { text: qsTr("Files (FTP)") }
                        }

                        PageStack {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            currentIndex: window.ftpAbsent ? 0 : transferPanel.cardCount === 0 ? 1 : tabs.currentIndex

                            TransferPanel { id: transferPanel }
                            FtpBrowser { }
                        }
                    }
                }

                // The transfers closed while jobs go on: a narrow pane with
                // them instead, until they are done.
                Plate {
                    parent: panelDock
                    level: "content"
                    x: Theme.paneGap
                    width: Theme.sideNavCompact
                    height: parent.height
                    visible: window.railShown

                    QueueRail {
                        anchors.fill: parent
                        anchors.margins: Theme.space1
                        panel: transferPanel
                        onOpenRequested: window.panelVisible = true
                    }
                }
            }
        }
    }

    // The transfers over the picture, in full screen: the column the panel
    // folds to, at the right edge. A click leaves full screen and opens the
    // panel.
    Plate {
        id: jobsOverPicture
        level: "overlay"
        visible: window.streamFullscreen && window.queueOverPicture
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.rightMargin: Theme.space4
        width: Theme.sideNavCompact
        // Ends above the bar at the picture's foot.
        height: Math.min(parent.height - 2 * (streamArea.barRoom + Theme.space3), 120 + 70 * Math.max(1, transferPanel.cardCount))
        QueueRail {
            anchors.fill: parent
            anchors.margins: Theme.space1
            panel: transferPanel
            onOpenRequested: {
                window.queueOverPicture = false
                window.setStreamFullscreen(false)
                if (window.panelAllowed)
                    window.panelVisible = true
            }
        }
    }

    // ───────────────────────────── the pages
    // In their place in the main area, or — over Remote Play — in the overlay.
    GamesView {
        parent: window.overSection === "games" ? sectionOverlay.slot : gamesSlot.contentItem
        anchors.fill: parent
        visible: window.view === "games" || window.overSection === "games"
        framed: window.overSection !== "games"
        onBack: window.closeSection()
    }
    SavesView {
        parent: window.overSection === "saves" ? sectionOverlay.slot : savesSlot.contentItem
        anchors.fill: parent
        visible: window.view === "saves" || window.overSection === "saves"
        framed: window.overSection !== "saves"
        onBack: window.closeSection()
    }
    TrophiesView {
        parent: window.overSection === "trophies" ? sectionOverlay.slot : trophiesSlot.contentItem
        anchors.fill: parent
        visible: window.view === "trophies" || window.overSection === "trophies"
        framed: window.overSection !== "trophies"
        onBack: window.closeSection()
    }
    PayloadsView {
        id: payloadsView
        onAskingChanged: if (!asking) nexHenDialog.ask()
        parent: window.overSection === "payloads" ? sectionOverlay.slot : payloadsSlot.contentItem
        anchors.fill: parent
        visible: window.view === "payloads" || window.overSection === "payloads"
        framed: window.overSection !== "payloads"
        onBack: window.closeSection()
    }
    Loader {
        // Only in builds with the store.
        active: typeof store !== "undefined" && store !== null
        parent: window.overSection === "store" ? sectionOverlay.slot : storeSlot.contentItem
        anchors.fill: parent
        visible: window.view === "store" || window.overSection === "store"
        sourceComponent: StoreView {
            framed: window.overSection !== "store"
            onBack: window.closeSection()
        }
    }
    Loader {
        // Only in builds with ShadowMountPlus's page (experimental).
        active: typeof shadowMount !== "undefined" && shadowMount !== null
        parent: window.overSection === "shadowmount" ? sectionOverlay.slot : shadowMountSlot.contentItem
        anchors.fill: parent
        visible: window.view === "shadowmount" || window.overSection === "shadowmount"
        sourceComponent: ShadowMountView {
            framed: window.overSection !== "shadowmount"
            onBack: window.closeSection()
        }
    }
    // NOVA on the console in use: read here once, for the page and wherever else its state shows.
    NovaState { id: novaState }
    Loader {
        // Only in builds with NOVA (experimental).
        active: novaState.built
        parent: window.overSection === "nova" ? sectionOverlay.slot : novaSlot.contentItem
        anchors.fill: parent
        visible: window.view === "nova" || window.overSection === "nova"
        sourceComponent: NovaView {
            framed: window.overSection !== "nova"
        }
    }

    // Dragging over the window shows the overlay. It is the application's
    // only DropArea: having one more per zone seemed natural but does not
    // work — this one keeps hold of the drag and the zones never see it.
    DropArea {
        anchors.fill: parent
        onEntered: function(drag) {
            // Logged before any decision: if this never shows up in the
            // diagnostics, Windows did not deliver the event, and then the
            // problem is not here.
            app.noteDrag("entered", drag.hasUrls)
            // A row of the FTP list being dragged: it is for the list's
            // folders, not an upload.
            if (!drag.hasUrls || drag.formats.indexOf("application/x-orbislink-ftp-path") >= 0) {
                drag.accepted = false
                return
            }
            overlay.show(drag.x, drag.y)
            drag.accept()
        }
        onPositionChanged: function(drag) { overlay.movePointer(drag.x, drag.y) }
        onExited: overlay.hide()
        onDropped: function(drop) {
            app.noteDrag("dropped", drop.hasUrls)
            if (drop.hasUrls && overlay.dropAt(drop.x, drop.y, drop.urls)) {
                drop.accept()
            } else {
                overlay.hide()
                // A drop that missed both targets says so, rather than vanish.
                if (drop.hasUrls)
                    toast.show(qsTr("Nothing was sent: drop the files on “Install directly” or “Send over FTP”."), "warn")
            }
        }
    }

    DropOverlay {
        id: overlay
        // Used by the automatic drag test (--selftest-drag).
        objectName: "dropOverlay"
        active: demoOverlay
    }

    SettingsDialog {
        id: settingsDialog
        objectName: "settingsDialog"
        onAboutToLoad: streamArea.commitForget(true) // it lists the consoles, and edits the one in use
        onPrepareConsole: {
            settingsDialog.close()
            prepareDialog.begin()
        }
    }
    DiagnosticsDialog { id: diagnosticsDialog; objectName: "diagnosticsDialog" }
    // How to turn an installer on, asked for: it always opens.
    property bool installerHelpSeen: false
    function showInstallerHelp() {
        installerHelpSeen = false
        app.showInstallerHelp()
    }
    UploadConflictDialog { id: uploadConflictDialog }
    ServiceHelpDialog {
        id: serviceHelpDialog
        onOpenPayloads: window.showSection("payloads")
        onClosed: nexHenDialog.ask()
    }
    PrepareDialog {
        id: prepareDialog
        objectName: "prepareDialog"
    }
    UpdateDialog { id: updateDialog }
    DiscDropDialog { id: discDropDialog }
    // An install waits for nexHEN, and that console can take it now.
    ConfirmDialog {
        id: nexHenDialog
        objectName: "nexHenDialog"
        readonly property var asked: payloads.nexHenQuestion
        otherText: qsTr("Not now")
        confirmText: qsTr("Send nexHEN")
        confirmIcon: "zap"
        // One window at a time: each waits for the other to close.
        property var heldHelp: null
        function ask() {
            if (!asked.address || serviceHelpDialog.visible || payloadsView.asking)
                return
            payload = asked.address
            heading = qsTr("Send nexHEN to %1?").arg(asked.name)
            body = asked.text
            open()
        }
        onAskedChanged: asked.address ? ask() : close()
        onConfirmed: (address) => payloads.answerNexHen(address, true)
        onClosed: {
            // The button closes it before it confirms: by then that answer was taken, and this one is of nothing.
            Qt.callLater(function(address) { payloads.answerNexHen(address, false) }, payload)
            if (heldHelp && !(heldHelp[0] === "ftp" ? app.canUseFtp : app.canInstallDirectly)) // else it came meanwhile
                app.serviceHelp(heldHelp[0], heldHelp[1], heldHelp[2])
            heldHelp = null
        }
    }
    ConfirmDialog {
        id: foreignTaskConfirm
        objectName: "foreignTaskConfirm"
        body: qsTr("The console already has a task for this, and this app did not start it. It may be another device's, "
                   + "whose install would stop, or one left by an older OrbisLink.")
        confirmText: qsTr("Remove and install")
        onConfirmed: (id) => app.retryTask(id, true)
    }

    // Before closing stops what still runs: asked once, and not at all when nothing does.
    property bool closeAgreed: false
    property int shownAs: Window.Windowed
    onVisibilityChanged: if (visibility !== Window.Minimized && visibility !== Window.Hidden) shownAs = visibility
    onClosing: (close) => {
        const question = closeAgreed ? "" : app.closingQuestion()
        if (question.length === 0)
            return
        close.accepted = false
        if (visibility === Window.Minimized)
            visibility = shownAs
        closeConfirm.body = question
        closeConfirm.open()
    }
    ConfirmDialog {
        id: closeConfirm
        objectName: "closeConfirm"
        heading: qsTr("Close OrbisLink?")
        confirmText: qsTr("Close")
        onConfirmed: { window.closeAgreed = true; window.close() }
    }
    Timer { // what it asks about may end meanwhile
        interval: 1000
        repeat: true
        running: closeConfirm.opened
        onTriggered: if (app.closingQuestion().length === 0) closeConfirm.close()
    }

    Connections {
        target: app
        function onUpdateAvailable(version) { updateDialog.open() }
        function onUploadConflicts(conflicts, otherConsole) { uploadConflictDialog.begin(conflicts, otherConsole) }
        // The installer's help as the queue starts waiting for it comes up
        // once: after that the queue's banner has it.
        function onServiceHelp(kind, title, text) {
            if (nexHenDialog.visible) {
                nexHenDialog.heldHelp = [kind, title, text]
                return
            }
            var queueWaits = kind !== "ftp" && app.waitingForInstaller
            if (queueWaits && window.installerHelpSeen)
                return
            if (queueWaits)
                window.installerHelpSeen = true
            serviceHelpDialog.begin(kind, title, text)
        }
        function onForeignTaskAsked(id, title) {
            foreignTaskConfirm.payload = id
            foreignTaskConfirm.heading = qsTr("Remove the console's task for %1?").arg(title)
            foreignTaskConfirm.open()
        }
        // PS1/PS2 disc images dropped to install: converted once confirmed.
        function onDiscsDropped(paths, nothingElse) { games.findDiscs(paths, nothingElse) }
        // Files were queued: show where they can be followed.
        function onShowPanel(which) {
            window.panelVisible = true
            tabs.currentIndex = which === "files" ? 1 : 0
        }
    }

    Connections {
        target: games
        function onDiscsFound(discs) { discDropDialog.begin(discs) }
    }

    // Only for screenshots and for the full-screen test.
    Timer {
        running: typeof demoFullscreen !== "undefined" && demoFullscreen
        interval: 1200
        onTriggered: {
            window.setStreamFullscreen(true)
            console.log("DIAG full screen: visibility=" + window.visibility
                        + " expected=" + Window.FullScreen
                        + " bar=" + window.streamFullscreen)
        }
    }

    Timer {
        running: typeof demoLog !== "undefined" && demoLog
        interval: 1800
        onTriggered: diagnosticsDialog.open()
    }

    // Screenshot only: shows the update dialog without needing a new
    // published release.
    Timer {
        running: typeof demoUpdate !== "undefined" && demoUpdate
        interval: 1500
        onTriggered: { app.loadDemoUpdate(); updateDialog.open() }
    }

    // The theme comes from the settings and changes in real time.
    function applyTheme() {
        if (typeof demoTheme !== "undefined" && demoTheme.length > 0) {
            Theme.apply(demoTheme)
            applySystemFrame()
            return
        }
        var values = app.settingsMap()
        // A picture of one's own gives its colours first (when asked to);
        // the colours changed by hand go on top of them.
        var colours = {}
        if (app.backgroundUrl.length > 0 && app.backgroundPalette && values.theme.indexOf("orbit-") !== 0)
            colours = Theme.paletteFrom(values.theme, app.backgroundTones)
        var own = app.themeColors
        for (var key in own)
            colours[key] = own[key]
        Theme.apply(values.theme, colours)
        applySystemFrame()
    }

    // The title bar and frame are drawn by the system, not by us, and on
    // Windows they are white by default. This asks it to follow the theme —
    // and, where the system knows how, to use its own translucent
    // material.
    function applySystemFrame() {
        if (typeof chrome === "undefined" || !chrome)
            return
        // The frame takes the sidebar's and the toolbar's surface: the point
        // is for it to look like the same chrome.
        chrome.applyTheme(Theme.backdropBase, Theme.textPrimary, Theme.surfaceChrome,
                          !Theme.light, Theme.name === "glass")
    }

    Connections {
        target: app
        function onSettingsChanged() { window.applyTheme() }
        function onThemeColorsChanged() { window.applyTheme() }
        function onBackgroundChanged() { window.applyTheme() }
    }

    Component.onCompleted: {
        noteServices()
        applyTheme()
        // Never larger than the screen's work area (a 1366x768 laptop at
        // 150 %); not offscreen, where the screen is a stand-in.
        if (Qt.platform.pluginName !== "offscreen" && Screen.desktopAvailableWidth > 0) {
            width = Math.min(width, Screen.desktopAvailableWidth)
            height = Math.min(height, Screen.desktopAvailableHeight - Theme.space10)
        }
        // Under Theme.dockMinWindow the page starts with the whole width: the
        // transfers wait closed (a screenshot of one of their tabs opens them).
        if (width < Theme.dockMinWindow && !(typeof demoTab !== "undefined" && demoTab > 0))
            panelVisible = false
        if (demoSectionOn) {
            overSection = demoSection
            return
        }
        if (typeof demoSettings !== "undefined" && demoSettings) {
            settingsDialog.loadValues()
            if (typeof demoSettingsSection !== "undefined")
                settingsDialog.section = demoSettingsSection
            settingsDialog.open()
            return
        }
        if (typeof demoWizard !== "undefined" && demoWizard) {
            prepareDialog.begin()
            return
        }
        // First launch: instead of an empty window with everything red, what
        // there is to do. The flag is stored as it closes.
        var values = app.settingsMap()
        if (!values.firstRunDone)
            prepareDialog.begin()
    }

    Connections {
        target: app
        function onNotify(title, message, error) {
            toast.show(title + (message.length > 0 ? " — " + message : ""), error)
        }
    }

    // How Connect, Reconnect or Remove NOVA ended, unless NOVA's page is in sight and says it itself: it does only of the
    // console in use, which may be another by now.
    Connections {
        target: novaState.built ? nova : null
        function onSetupEnded(message, error) {
            var inSight = (window.view === "nova" || window.overSection === "nova") && Theme.openDialogs.length === 0
            if (!inSight || novaState.message !== message)
                toast.show(message, error)
        }
    }

    // Every other tooltip of the app (the attached ToolTip, one instance
    // shared by all) in the app's look: a small overlay pane with wrapped
    // text, not the Basic style's plain box across the window.
    Item {
        id: tooltipLook
        Component {
            id: tooltipBackground
            Plate {
                level: "overlay"
                radius: Theme.radiusRow
            }
        }
        Component {
            id: tooltipContent
            Item {
                required property ToolTip control
                implicitWidth: Math.min(Theme.listRowWidth - Theme.space6, label.implicitWidth)
                implicitHeight: label.implicitHeight
                Text {
                    id: label
                    textFormat: Text.PlainText
                    width: parent.width
                    text: parent.control.text
                    // Tooltips repeat console text (names cut short): never markup.
                    color: Theme.textPrimary
                    font: Theme.typeCaption
                    wrapMode: Text.WordWrap
                }
            }
        }
        Component.onCompleted: {
            var shared = ToolTip.toolTip
            // Made inside the tooltip's own item, where the style's parts live.
            var host = shared.background ? shared.background.parent : shared.contentItem.parent
            // The style's own label stays alive, hidden, still bound to the
            // text: cut its binding so it never lays console text out as markup.
            var styleLabel = shared.contentItem
            shared.background = tooltipBackground.createObject(host)
            shared.contentItem = tooltipContent.createObject(host, { control: shared })
            if (styleLabel) {
                styleLabel.textFormat = Text.PlainText
                styleLabel.text = ""
            }
            shared.padding = Theme.space2
            shared.leftPadding = Theme.space3
            shared.rightPadding = Theme.space3
            shared.margins = Theme.space3
        }
    }

    // The notices: one Toast at the bottom centre of the page's pane, in a room
    // the page gives it (above) or, over a playing picture, clear of the
    // bar at its foot and of the jobs at its side.
    // `show(message, error)`: error true, false (done) or a tone ("info",
    // "warn").
    Toast {
        id: toast
        objectName: "toast"
        // Over an open window, not behind it, also when it opens or closes with the notice up.
        readonly property bool over: Theme.openDialogs.length > 0
        readonly property Item room: over ? sheet.Overlay.overlay : sheet
        parent: over ? noticeWindow.contentItem : sheet
        readonly property bool overPicture: streamArea.playing && window.view === "home" && window.overSection.length === 0
        // Between the corners of a window tall enough for its three lines to reach the close button, which stays in reach.
        readonly property var under: over ? Theme.openDialogs[Theme.openDialogs.length - 1] : null
        readonly property Item closes: under && under.header && under.header.closeButton ? under.header.closeButton : null
        width: Math.min(implicitWidth, closes && closes.visible && under.y + closes.y < 3 * Theme.lineBody + 3 * Theme.space2
                        ? under.width - 2 * (Theme.space4 + Theme.controlHeight + Theme.space2)
                        : room.width - 2 * Theme.space4
                          - (overPicture && jobsOverPicture.visible ? 2 * (jobsOverPicture.width + Theme.space4) : 0))
        readonly property real placeX: Math.round((room.width - width) / 2)
        // At the top over a window, whose buttons are at its foot.
        readonly property real placeY: over ? Theme.space2 : room.height - statusLine.implicitHeight - height
                                       - (overPicture ? streamArea.height - streamArea.barTop + Theme.space3 : Theme.space2)
        x: over ? 0 : placeX
        y: over ? 0 : placeY
    }
    // An open window takes every press outside it, the notice's Undo and close too, unless the notice is a window as well.
    Popup {
        id: noticeWindow
        parent: Overlay.overlay
        z: 1000
        visible: toast.over && toast.opacity > 0
        closePolicy: Popup.NoAutoClose
        padding: 0
        background: null
        contentItem: Item {}
        x: toast.placeX
        y: toast.placeY
        width: toast.width
        height: toast.height
    }
}
